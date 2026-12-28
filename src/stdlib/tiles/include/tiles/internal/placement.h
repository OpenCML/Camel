// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The placement query (docs/design/targets/gpu/placement.cn.md 2): one node in, one answer out.
//
// A node's placement is the fact it carries itself; when it carries none, the fact of the
// nearest region around it (a tagged block, an arm, a loop body); when that carries none, the
// fact of the function body (region 0); when nothing says either, the host. The answer is the
// only way a Tiles pass asks where code runs: reading the `on` fact directly is a defect.

#pragma once

#include "camel/core/node_attrs.h"
#include "camel/runtime/graph.h"

#include "camel/graph/graph_view.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::core::context {
class Context;
}
namespace camel::runtime {
class Program;
struct ResourceOwner;
}

namespace camel::tiles {

/// No region was consulted: the answer came from the node itself, or from nothing at all.
inline constexpr uint32_t kNoPlacementRegion = static_cast<uint32_t>(-1);

/// What the query answers for one node.
///
/// Host and the two device answers are the three outcomes the plan names. `GpuRequired` is
/// the function body's own `#on(tiles::gpu(0))`: the graph, as a unit, runs on the device, so a
/// caller may not treat it as a host helper. `Gpu` is a device fact written on the node or a nested
/// region of a function whose body is not `#on(tiles::gpu(0))`: the code is on the device, but the
/// graph's placement as a unit is still the host's. Both are device answers; the distinction
/// records which scope asked, so a later pass does not have to search the region chain again.
enum class Placement : uint8_t { Host, Gpu, GpuRequired };

/// Where the answer came from.
enum class PlacementScope : uint8_t { Default, Node, Region, Body };

struct PlacementDecision {
    Placement placement  = Placement::Host;
    PlacementScope scope = PlacementScope::Default;
    /// The place fact as the report reads it: "tiles.gpu(0)", "host", the generic tuple of a
    /// place Tiles does not know, or empty when no fact was found. The kernel stores the generic
    /// `(kind, index)` tuple; only a place this library defines is spelled as a place.
    std::string fact;
    /// The region the fact was read from: kNoPlacementRegion for a node fact or no fact, 0 for
    /// the function body, a block/arm/loop region id otherwise.
    uint32_t region = kNoPlacementRegion;

    bool onDevice() const { return placement != Placement::Host; }
};

const char *placementName(Placement placement);
const char *placementScopeName(PlacementScope scope);

/// The kernel's `on` fact for a place: the generic tuple `(kind, index)`. A writer names the
/// place it means; the report and the reader decide how to spell it.
core::attr::AttrValueId placeFactValue(std::string_view kind, int64_t index);

/// The placement of `node` in `view` (docs/design/targets/gpu/placement.cn.md 2). The graph is read
/// through the view: the fact of the node is `attrsOf`, the nearest region's is `region(r).attrs`,
/// the body's is region 0's, and the region chain is `regionOf`/`region(r).parent`. Nothing here
/// reads a representation field, so the answer is the same for a frozen graph and for a draft.
PlacementDecision placementOf(const camel::graph::GraphView &view, camel::graph::NodeRef node);

/// The placement the graph's body (region 0) carries: what a tag written on the function says.
/// Host with an empty fact when the body carries none. This is the graph's placement as a unit,
/// which the runtime of a call needs to know without looking at one of its nodes.
PlacementDecision bodyPlacementOf(const camel::graph::GraphView &view);

/// Whether any node, block or body region of `view` carries the placement fact.
bool hasPlacementFact(const camel::graph::GraphView &view);

/// Whether any graph of the owner carries the placement fact.
bool hasPlacementFact(const runtime::ResourceOwner &graphs);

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
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph, runtime::gc_node_ref_t id);

/// `TILES_PLACEMENT` lines, one JSON object per graph, for the pass that reads the fact. Empty
/// when the program has no placement fact at all, so an untagged program's output is unchanged.
std::string placementReport(const runtime::ResourceOwner &graphs);

/// Materialize distinct direct-call units when an untagged graph is reached at both placements.
const runtime::Program *
specializePlacementCalls(core::context::Context &context, const runtime::Program &program);

/// Which nodes a `#on(tiles::gpu(0))` scope covers (docs/design/targets/gpu/placement.cn.md):
/// the body of a function whose body placement is `GpuRequired`, and, transitively, the bodies
/// of the functions it calls. A node covered by a scope owes the device an answer: the compiler
/// never runs it on the host in silence, and code written in an arm or a loop of a covered graph
/// is a segment of that region rather than a reason to fall back.
class GpuScopes {
  public:
    /// The scopes of the graphs of the owner. `everyNodeOnDevice` answers `covers` for every node
    /// the owner did not place on the host by a fact of its own: the reading a pass that outlines
    /// for the device asks for, because the regions it cuts are regions it means to execute.
    explicit GpuScopes(const runtime::ResourceOwner &graphs, bool everyNodeOnDevice = false);

    /// Whether `node` of `graph` is in a scope. A node with a placement fact of its own is not
    /// in one when that fact is the explicit host place: `#on(host)` inside a scope is the
    /// written way out.
    bool covers(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) const;

    /// The scope that covers `graph`, or nullptr when none does.
    const runtime::GCGraph *scopeOf(const runtime::GCGraph &graph) const;

    /// The scope the source wrote for `graph`: the highest graph of the chain of body facts it
    /// belongs to. `specializePlacementCalls` stamps the same body fact on a function only the
    /// device calls (design 2.3), and a stamp makes that function a unit of its own in `scopeOf`;
    /// the promise a `#on(tiles::gpu(0))` scope makes is the one written above it (design 2.4), so
    /// a message about that function names the written scope, not the unit. Null when no body fact
    /// covers `graph` -- a graph in a scope only by being called is answered by `scopeOf`, whose
    /// scope is the written one.
    const runtime::GCGraph *writtenScopeOf(const runtime::GCGraph &graph) const;

  private:
    std::unordered_map<const runtime::GCGraph *, const runtime::GCGraph *> scopeOf_;
    std::unordered_map<const runtime::GCGraph *, const runtime::GCGraph *> writtenScopeOf_;
    bool everyNode_ = false;
};

/// One `on` fact `tiles::compile` must refuse when it runs, with the node it was read from.
/// `place` is the place as written (for a known place its readable spelling, e.g.
/// `tiles.gpu(1)`), `node` the node number and `scope` the written scope or graph it belongs to.
struct UnavailablePlace {
    std::string place;
    uint64_t node = 0;
    std::string scope;
    uint64_t origin = 0;
};

/// The places a pass claiming `scopes` cannot run: every `tiles.gpu(i)` with `i != 0`, wherever
/// it is written, and every place Tiles does not define inside a claimed scope. A foreign place
/// outside any claimed scope is the host's: no pass claims it and the program keeps its values.
/// One entry is returned per place and scope, with the first node carrying it.
std::vector<UnavailablePlace>
unavailablePlaces(const runtime::ResourceOwner &graphs, const GpuScopes &scopes);

} // namespace camel::tiles
