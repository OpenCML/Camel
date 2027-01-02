// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Dependency-convex region partitioning; eligibility comes from the semantic planner.

#pragma once
#include "camel/core/operator.h"
#include "camel/core/slot.h"
#include "camel/runtime/committed_graphs.h"
#include "camel/runtime/draft_fwd.h"
#include "camel/runtime/graph_txn.h"
#include "tiles/internal/residency.h"
#include <cstddef>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
class Function;
namespace camel::core::context {
class Context;
} // namespace camel::core::context
namespace camel::runtime {
class GCGraph;
class Program;
struct ResourceOwner;
} // namespace camel::runtime
namespace camel::facts {
class Store;
} // namespace camel::facts

namespace camel::tiles {
class GpuScopes;
// Two checks of the same lowering family have the same fault predicate for these SSA inputs.
struct RegionFaultDomain {
    unsigned family;
    std::vector<size_t> operands;
    bool operator==(const RegionFaultDomain &) const = default;
};
struct RegionNode {
    // The value dependencies: the operands and the context arguments the node reads. These are
    // the edges a region boundary is about, and the only ones it uploads or downloads.
    std::vector<size_t> inputs;
    // The dependencies that only order the node in its block (its control edges). They carry no
    // value, so a region that holds the node reads nothing through them, but they order it and
    // keep it live exactly as any other edge does.
    std::vector<size_t> order;
    bool eligible = false;
    bool output   = false;
    bool embedded = false; // Static values embedded into extracted functions.
    // The control region the node runs in (`ControlRegions::controlOf`): 0 for the body, the Arm
    // of a PICK or a part of a LOOP otherwise. A region never spans two of them, because the code
    // in an arm runs only when that arm is taken: each one is a segment of its own
    // (docs/design/targets/gpu/compile.cn.md 2), and the node that owns it (PICK, its merge, LOOP)
    // stays on the host.
    uint32_t control = 0;
    std::optional<RegionFaultDomain> faultDomain;
    bool fixedProjection = false; // A statically typed tuple field read with no ordering edges.
};
struct Segment {
    std::vector<size_t> members; // In dependency order, independent of source node numbering.
    std::vector<size_t> inputs;
    std::vector<size_t> outputs;
    std::vector<size_t> metadataInputs; // Host-only integer lists used to specialize the plan.
};
// Includes CPU nodes in cycle checks. Unreachable nodes are excluded. The caller marks
// all observable roots (including effect/control roots) and all dependency edge kinds.
// The result contains node IDs only: no GC pointers or references to the source graph.
std::vector<Segment> partitionRegions(const std::vector<RegionNode> &nodes);
struct RegionDraft {
    std::unique_ptr<runtime::GraphTransaction> graph;
    std::vector<size_t> parameters; // Source IDs; constant boundary values are embedded.
    std::vector<runtime::gc_node_ref_t> sourceToNode;
};
// Source and static values must remain rooted; use under NoCollectionScope until
// encoding/attaching the graph. The returned draft is not a GC root by itself.
// `id` is the graph number the extracted graph takes: the transaction is opened with it, so the
// number is decided here, at extraction, and a caller that only reads the result for a report
// passes kInvalidGraphId and spends none (which is what that path did before there was a choice).
RegionDraft extractRegion(
    const runtime::GCGraph &source, const Segment &region,
    runtime::GraphId id = runtime::kInvalidGraphId, bool safeFp = false);

struct SegmentAnalysis {
    std::vector<Segment> regions;
    std::vector<std::string> exclusions;
    // What crosses each segment's boundary, decided by the residency conclusion
    // (`tiles/internal/residency.h`) from the placement facts of the same graph, not from the
    // regions themselves.
    ResidencyPlan residency;
    struct RuntimeShapeInput {
        runtime::gc_node_ref_t node;
        size_t operand;
    };
    std::optional<RuntimeShapeInput> runtimeShape;
    // Empty unless a reader fills it; the default keeps every braced initialization of the whole
    // analysis complete when it names only the fields it means.
    std::vector<runtime::gc_node_ref_t> hostShapeNodes{};
};
/// A capability census can examine every operator. Compilation may only replace nodes
/// selected by the program's placement and specializes their shapes at invocation.
enum class RegionSelection { Capabilities, PlacedDevice };

class HostValues;

SegmentAnalysis analyzeRegions(
    const runtime::ResourceOwner &graphs,
    const std::shared_ptr<camel::core::context::Context> &context, const runtime::GCGraph &graph,
    camel::facts::Store &facts, const GpuScopes *scopes = nullptr,
    RegionSelection selection = RegionSelection::Capabilities, const HostValues *host = nullptr,
    const runtime::Program *program = nullptr);
std::string loopEligibility(
    const runtime::ResourceOwner &graphs,
    const std::shared_ptr<camel::core::context::Context> &context, const runtime::GCGraph &graph,
    runtime::gc_node_ref_t node, camel::facts::Store &facts);
/// Whether `oper` is one of the forms that computes nothing of its own: a conversion, a
/// construction, and the two member reads the front end writes as operators (`:op/cast`,
/// `:op/fill`, `:op/access`, `:op/access_key`). Their result is a value the region already holds,
/// read under a type, built from a template, or selected through a member, so the specialization
/// answers them where the value lives and no device program is missing for one
/// (`graph_regions.cpp`, `compiler.cpp`).
bool structuralOperator(core::OperId oper);
/// Whether running the operator touches nothing the device has to leave on the host: it reaches no
/// resource and nothing outside the program. Read off the footprint the operator record carries
/// (`camel/core/operator_record.h`: `external` the reach the clause states, `ResourceSpec::none`
/// the reading that no access is declared and nothing is allocated), not off the clause's own
/// promise `pure`, which answers "the clause states no write" -- the operator's answer about
/// itself, and not the question a `#on(tiles::gpu(0))` scope asks. This is a placement question,
/// not the scheduling one
/// (`core.arrangeable`, `camel/facts/arrangeable.h`): whether the device can run the operator, not
/// whether a pass may move it.
bool touchesNothing(core::OperId oper);
/// The reason a `#on(tiles::gpu(0))` scope must refuse `id`, as the diagnostic prints it, or an
/// empty string when it must not. `id`'s eligibility answer (`analysis.exclusions[id]`) decides: a
/// shape or element type the back end refuses is `"no device program for this shape"`; an operator
/// with no lowering at any shape is `"no device program for this operator"`. Unresolved types and
/// index instances are not refusals (a run with the actual arguments may still produce a program),
/// and neither are host effects nor the structural host code (branches, calls, loop bodies).
const char *gpuRefusal(
    const runtime::GCGraph &graph, const SegmentAnalysis &analysis, runtime::gc_node_ref_t id);
struct SegmentDeviceOps {
    operator_t upload, execute, download;
    std::string uploadUri = "tiles:upload", executeUri, downloadUri = "tiles:download";
    bool blocks = false;
};
void registerRegionPass(SegmentDeviceOps preferred);
// The pass that reads a program's operator surface and prints it grouped by whether a
// `#on(tiles::gpu(0))` scope can run it (`modules/tiles/src/census.cpp`).
void registerCensusPass();
// Rewrites the graphs reachable from `root`, a graph of `program`, and returns the program of
// the rewritten graphs (`program` itself when no region was outlined, `count` is 0 then); null
// executor produces ordinary CPU CALL nodes. Non-null executors use the supplied stable
// operator URI and packed arguments. With `refuseGpuScopes`, everything a `#on(tiles::gpu(0))`
// scope holds that the device cannot run leaves the graphs unrewritten, and `error` receives the
// error value that names the scope and every such operator (NullSlot when nothing was refused): a
// scope is
// `(f: F) => F!` (design principles 10.1), so the refusal is the pass's error value
// (`GpuScopeUnsupported`), not a diagnostic. A scope holding a macro operator no pass expanded is
// still a diagnostic (9.2: the repair is a pass), and `error` stays NullSlot for it.
const runtime::Program *outlineRegions(
    core::context::Context &context, const runtime::Program *program, runtime::GCGraph *root,
    operator_t executor, const std::string &uri, size_t &count,
    const SegmentDeviceOps *device = nullptr, bool refuseGpuScopes = false, slot_t *error = nullptr,
    bool outlinesForDevice = false, bool safeFp = false, std::ostream *placement = nullptr);
// The declarations over the bodies `outlineRegions` rewrote: it gave them a device submission, and
// a caller reads what a call reaches from the callee's type, not from its body (analysis 4.1).
// Every graph whose body now reaches past its clause has the clause widened to say it, then its
// callers, until nothing grows. Returns `program` itself when every declaration already covers its
// body. Both passes that publish what they outlined call it (`tiles::compile` and the outline test
// passes): a published program's types are what its callers read. When `out` is non-null it
// receives the handoff from the versions of `program` to the versions the last commit delivered;
// a graph no round changed has no entry.
const runtime::Program *settleDeclarations(
    core::context::Context &context, const runtime::Program *program,
    runtime::CommittedGraphs *out = nullptr);
// The test callbacks and the executors a region test pass needs: the passes are registered by the
// test module, while the callbacks are the operators this module executes.
struct RegionTestKernels {
    operator_t run;
    operator_t nativeCall;
    operator_t compiledCall;
    SegmentDeviceOps device;
    SegmentDeviceOps host;
    SegmentDeviceOps preferred;
};
RegionTestKernels regionTestKernels();
// Registers the operator metadata of `tiles:test_call` and `tiles:test_compiled_call`.
void registerRegionTestOperators();
slot_t testNativeCall(ArgsView &with, ArgsView &norm, core::context::Context &context);
slot_t testCompiledCall(ArgsView &with, ArgsView &norm, core::context::Context &context);

/// The calls this module writes for a segment of a cut scope: the operators that call the graph
/// of the function value they receive (`OperatorTraits::callsGraphs`, op-semantics 11.4), which
/// are the ones `SegmentDeviceOps` names and `outlineRegions` writes. A report operator asked
/// about a graph a pass has cut reads these calls, never the wrapper: each one carries the graph
/// of its segment as its context argument, and the wrapper is not a program of its own.
bool isRegionExec(core::OperId oper);
struct RegionSegment {
    // The call to the segment, in the graph that holds it.
    runtime::gc_node_ref_t call = 0;
    // The graph the call carries. Never null: a call without one is not a segment call.
    Function *graph = nullptr;
};
// The segments a graph a pass has cut is made of, in graph order; empty for a graph no pass has
// cut. `RegionSegment::graph` is the `Function` the call carries, out of the graph's static
// values, so the caller keeps them rooted (a `NoCollectionScope` covers a report).
std::vector<RegionSegment> regionSegments(const runtime::GCGraph &graph);

// Inspect one function graph without executing it or initializing CUDA. This is
// candidate analysis with extracted drafts, not automatic graph execution. `segments` are the
// calls `regionSegments` found: a scope a pass has already cut reports them as segments of their
// own, and never as nodes the region analysis excluded.
std::string inspectRegions(
    const ::Function &function, const std::shared_ptr<camel::core::context::Context> &context,
    camel::facts::Store &facts, std::span<const RegionSegment> segments = {});
} // namespace camel::tiles
