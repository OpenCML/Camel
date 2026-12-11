// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The placement query (docs/design/gpu/README.cn.md 2.2): one node in, one answer out.
//
// A node's placement is the fact it carries itself; when it carries none, the fact of the
// nearest region around it (a tagged block, an arm, a loop body); when that carries none, the
// fact of the function body (region 0); when nothing says either, the host. The answer is the
// only way a Tiles pass asks where code runs: reading `tiles.placement` directly is a defect.

#pragma once

#include "camel/runtime/graph.h"

#include "camel/graph/graph_view.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace camel::core::context {
class Context;
}
namespace camel::runtime {
class Program;
}

namespace camel::tiles {

/// No region was consulted: the answer came from the node itself, or from nothing at all.
inline constexpr uint32_t kNoPlacementRegion = static_cast<uint32_t>(-1);

/// What the query answers for one node.
///
/// Host and the two device answers are the three outcomes the plan names. `GpuRequired` is
/// the function body's own `#gpu`: the graph, as a unit, runs on the device, so a caller may
/// not treat it as a host helper. `Gpu` is a device fact written on the node or a nested
/// region of a function whose body is not `#gpu`: the code is on the device, but the graph's
/// placement as a unit is still the host's. Both are device answers; the distinction records
/// which scope asked, so a later pass does not have to search the region chain again.
enum class Placement : uint8_t { Host, Gpu, GpuRequired };

/// Where the answer came from.
enum class PlacementScope : uint8_t { Default, Node, Region, Body };

struct PlacementDecision {
    Placement placement  = Placement::Host;
    PlacementScope scope = PlacementScope::Default;
    /// The `tiles.placement` Symbol as written: "gpu", "cpu", or empty when no fact was found.
    /// A value that is neither label is reported here and answered as Host.
    std::string fact;
    /// The region the fact was read from: kNoPlacementRegion for a node fact or no fact, 0 for
    /// the function body, a block/arm/loop region id otherwise.
    uint32_t region = kNoPlacementRegion;

    bool onDevice() const { return placement != Placement::Host; }
};

const char *placementName(Placement placement);
const char *placementScopeName(PlacementScope scope);

/// The placement of `node` in `view` (docs/design/gpu/README.cn.md 2.2). The graph is read through
/// the view: the fact of the node is `attrsOf`, the nearest region's is `region(r).attrs`, the
/// body's is region 0's, and the region chain is `regionOf`/`region(r).parent`. Nothing here reads
/// a representation field, so the answer is the same for a frozen graph and for a draft.
PlacementDecision placementOf(const camel::graph::GraphView &view, camel::graph::NodeRef node);

/// The placement the graph's body (region 0) carries: what a tag written on the function says.
/// Host with an empty fact when the body carries none. This is the graph's placement as a unit,
/// which the runtime of a call needs to know without looking at one of its nodes.
PlacementDecision bodyPlacementOf(const camel::graph::GraphView &view);

/// Whether any node, block or body region of `view` carries the placement fact.
bool hasPlacementFact(const camel::graph::GraphView &view);

/// Whether any graph of `program` carries the placement fact.
bool hasPlacementFact(const runtime::Program &program);

/// Whether `node` holds a function the compiler can see: a constant whose type is a function names
/// the graph it is of, and that is the operand an expansion pass can act on — a `grad` call whose
/// function is such a constant is a call the pipeline could have expanded before this pass, while a
/// function value only the run produces cannot be expanded by any pass. The answer is the kernel's
/// own reader (`GCGraph::staticFunctionGraphOf`): a constant of another type names no graph, so an
/// argument written at a call site (`with_grad(loss)<1.5>`) is not mistaken for a function.
bool holdsStaticFunction(const runtime::GCGraph &graph, runtime::gc_node_ref_t node);

/// The graph a call node reaches, whether it names it (`Func`) or holds it as a value (`Call`).
/// Null when the node is not a call, or when the callee is a value only the run knows: that call
/// reaches no one graph, so no placement answer (and no residency answer) can name its unit.
const runtime::GCGraph *calleeGraphOf(
    const runtime::Program &program, const runtime::GCGraph &graph, runtime::gc_node_ref_t id);

/// `TILES_PLACEMENT` lines, one JSON object per graph, for the pass that reads the fact. Empty
/// when the program has no placement fact at all, so an untagged program's output is unchanged.
std::string placementReport(const runtime::Program &program);

/// Materialize distinct direct-call units when an untagged graph is reached at both placements.
const runtime::Program *
specializePlacementCalls(core::context::Context &context, const runtime::Program &program);

/// Which nodes a `#gpu` scope covers (docs/design/gpu/README.cn.md 2.3): the body of a function
/// whose body placement is `GpuRequired`, and, transitively, the bodies of the functions it
/// calls. A node covered by a scope owes the device an answer: the compiler never runs it on the
/// host in silence, and code written in an arm or a loop of a covered graph is a segment of that
/// region rather than a reason to fall back.
class GpuScopes {
  public:
    /// The scopes of the graphs of `program`. `everyNodeOnDevice` answers `covers` for every node
    /// the program did not place on the host by a fact of its own: the reading a pass that outlines
    /// for the device asks for, because the regions it cuts are regions it means to execute.
    explicit GpuScopes(const runtime::Program &program, bool everyNodeOnDevice = false);

    /// Whether `node` of `graph` is in a scope. A node with a placement fact of its own is not
    /// in one when that fact is `cpu`: `#cpu` inside a scope is the written way out.
    bool covers(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) const;

    /// The scope that covers `graph`, or nullptr when none does.
    const runtime::GCGraph *scopeOf(const runtime::GCGraph &graph) const;

    /// The scope the source wrote for `graph`: the highest graph of the chain of body facts it
    /// belongs to. `specializePlacementCalls` stamps the same body fact on a function only the
    /// device calls (design 2.3), and a stamp makes that function a unit of its own in `scopeOf`;
    /// the promise a `#gpu` scope makes is the one written above it (design 2.4), so a message
    /// about that function names the written scope, not the unit. Null when no body fact covers
    /// `graph` -- a graph in a scope only by being called is answered by `scopeOf`, whose scope is
    /// the written one.
    const runtime::GCGraph *writtenScopeOf(const runtime::GCGraph &graph) const;

  private:
    std::unordered_map<const runtime::GCGraph *, const runtime::GCGraph *> scopeOf_;
    std::unordered_map<const runtime::GCGraph *, const runtime::GCGraph *> writtenScopeOf_;
    bool everyNode_ = false;
};

} // namespace camel::tiles