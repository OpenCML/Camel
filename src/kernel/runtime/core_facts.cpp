// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The core's kinds of graph fact (camel/runtime/core_facts.h): their registration, computation,
 * text and encoded forms.
 *
 * Encoded forms (persist.h) are short and process-independent: no OperId, TypeId or pointer.
 * A type code is its name (typeCodeToString), read back by comparing with every code's name.
 */

#include "camel/runtime/core_facts.h"

#include "camel/facts/core_kinds.h"

#include "camel/facts/loop_effect.h"
#include "camel/facts/registration.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/graph.h"

#include "effect_walk.h"
#include "effect_walk_detail.h"

#include "camel/core/operator_semantics.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/operator_instance.h"
#include "camel/utils/log.h"

#include <charconv>
#include <format>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>

/// This file logs without the `_S` forms, so the scope the macros read comes from here
/// (`camel/utils/log.h`, `CAMEL_LOG_SCOPE`): a debug build expands `CAMEL_LOG_DEBUG` and needs the
/// name to exist, and a release build compiles the line out.
CAMEL_LOG_SCOPE("core")

namespace camel::runtime::fact {

/// The graph library is `camel::graph`; `camel::runtime` also declares an empty `graph` namespace
/// (runtime/graph.h), which would otherwise shadow it for unqualified names in this namespace.
namespace graph = ::camel::graph;

namespace sem = camel::core::sem;
using camel::core::type::TypeCode;

namespace {

// ---- Shape readers -------------------------------------------------------------------------

struct ShapeReaders {
    std::shared_mutex mutex;
    std::vector<ShapeReader> readers;
};

ShapeReaders &shapeReaders() {
    static ShapeReaders instance;
    return instance;
}

// ---- Small text helpers --------------------------------------------------------------------

std::string flags(std::initializer_list<bool> bits) {
    std::string out;
    for (bool bit : bits) {
        out += bit ? '1' : '0';
    }
    return out;
}

std::optional<std::vector<bool>> unflags(std::string_view text, size_t count) {
    if (text.size() != count) {
        return std::nullopt;
    }
    std::vector<bool> bits;
    for (char c : text) {
        if (c != '0' && c != '1') {
            return std::nullopt;
        }
        bits.push_back(c == '1');
    }
    return bits;
}

std::optional<int64_t> integer(std::string_view text) {
    int64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

/// The type code named `name` (typeCodeToString), among the codes a tensor's elements have.
std::optional<TypeCode> typeCodeNamed(std::string_view name) {
    for (TypeCode code : {TypeCode::Int32, TypeCode::Int64, TypeCode::Float32, TypeCode::Float64,
                          TypeCode::Bool}) {
        if (camel::core::type::typeCodeToString(code) == name) {
            return code;
        }
    }
    return std::nullopt;
}

} // namespace

// ---- core.shape ------------------------------------------------------------------------------

/// "float32|2,3", "-|2,-1" (unknown element type; an extent nobody stated is -1, the spelling this
/// form has always used), "float32|?" (unknown rank).
std::string encodeShape(const TensorShape &shape) {
    std::string out = shape.dtype ? camel::core::type::typeCodeToString(*shape.dtype) : "-";
    out += '|';
    if (!shape.dims) {
        return out + "?";
    }
    for (size_t i = 0; i < shape.dims->size(); ++i) {
        out += std::format("{}{}", i ? "," : "", (*shape.dims)[i].value_or(-1));
    }
    return out;
}

std::optional<TensorShape> decodeShape(std::string_view text) {
    const size_t bar = text.find('|');
    if (bar == std::string_view::npos) {
        return std::nullopt;
    }
    TensorShape shape;
    if (const std::string_view code = text.substr(0, bar); code != "-") {
        shape.dtype = typeCodeNamed(code);
        if (!shape.dtype) {
            return std::nullopt;
        }
    }
    std::string_view dims = text.substr(bar + 1);
    if (dims == "?") {
        return shape;
    }
    shape.dims.emplace();
    while (!dims.empty()) {
        const size_t comma = dims.find(',');
        const auto extent  = integer(dims.substr(0, comma));
        if (!extent) {
            return std::nullopt;
        }
        // -1 is the spelling this form gives an extent nobody stated; a real extent is never
        // negative, so the two cannot be confused.
        shape.dims->push_back(*extent < 0 ? std::nullopt : std::optional<int64_t>(*extent));
        dims = comma == std::string_view::npos ? std::string_view{} : dims.substr(comma + 1);
    }
    return shape;
}

std::string encodeReorder(const Reorder &r) {
    return flags({r.regroup, r.permute, r.blockIdentity, r.contract, r.changePrecision});
}

std::optional<Reorder> decodeReorder(std::string_view text) {
    const auto bits = unflags(text, 5);
    if (!bits) {
        return std::nullopt;
    }
    return Reorder{(*bits)[0], (*bits)[1], (*bits)[2], (*bits)[3], (*bits)[4]};
}

// ---- core.effects ----------------------------------------------------------------------------

std::string encodeEffects(const EffectSummary &e) {
    return flags({e.external, e.writesVariables, e.mayFault, e.mayNotTerminate});
}

std::optional<EffectSummary> decodeEffects(std::string_view text) {
    const auto bits = unflags(text, 4);
    if (!bits) {
        return std::nullopt;
    }
    return EffectSummary{
        .external        = (*bits)[0],
        .writesVariables = (*bits)[1],
        .mayFault        = (*bits)[2],
        .mayNotTerminate = (*bits)[3],
    };
}

// ---- Graph binding and frozen graph conversion -----------------------------------------------

/// The frozen graph an anchor names. The graph itself carries its content; what it reaches through
/// a call or a function value is the store's `GraphAccess` (the reader below), not a program held
/// by the computation.
const GCGraph *bindGraph(const facts::Anchor &anchor, facts::ReadLog &log) {
    if (anchor.graph == nullptr) {
        log.uncovered();
        return nullptr;
    }
    const GCGraph *graph = dynamic_cast<const GCGraph *>(anchor.graph);
    if (graph == nullptr) {
        log.uncovered();
    }
    return graph;
}

/// The graph an anchor names, either representation: the four readings that go through the shared
/// view (`effects`, `footprint`, `commute`, `terminates`) answer a draft with the one algorithm.
const graph::Graph *bindAnyGraph(const facts::Anchor &anchor, facts::ReadLog &log) {
    if (anchor.graph == nullptr) {
        log.uncovered();
        return nullptr;
    }
    return anchor.graph;
}

/// The effect walk's reader over the store's graph access: every question about another graph is
/// the owner's answer for the graph it is asked about, the same answer `ResourceOwner` reads.
struct GraphAccessReader {
    using Graph = camel::graph::Graph;
    using Node  = gc_node_ref_t;

    const facts::GraphAccess *graphs = nullptr;

    uint32_t nodeCount(const Graph *graph) const { return graph->view().nodeSlotCount(); }
    bool hasNode(const Graph *graph, gc_node_ref_t ref) const {
        return graph->view().contains(ref);
    }
    GCNodeKind nodeKind(const Graph *graph, gc_node_ref_t ref) const {
        return camel::graph::storedKindOf(graph->view().kindOf(ref));
    }
    uint32_t nodeRegion(const Graph *graph, gc_node_ref_t ref) const {
        return graph->view().regionOf(ref);
    }
    std::optional<uint32_t> regionParent(const Graph *graph, uint32_t region) const {
        if (region >= graph->view().regionCount()) {
            return std::nullopt;
        }
        const uint32_t parent = graph->view().region(region).parent;
        if (parent == camel::graph::kNoRegion) {
            return std::nullopt;
        }
        return parent;
    }
    EffectSummary operatorEffect(const Graph *graph, gc_node_ref_t ref) const {
        return effectSummaryOfOperator(graph->view().operatorOf(ref), graph, ref);
    }
    const camel::graph::Graph *calleeOf(const Graph &graph, gc_node_ref_t ref) const {
        if (graphs == nullptr || !graphs->callee) {
            return nullptr;
        }
        return graphs->callee(graph, static_cast<facts::NodeId>(ref));
    }
    /// A cache hit's declaration placeholder whose body the program does not hold yet: the owner's
    /// answer (`GraphAccess::bodyAbsent`), the same mark the compiler's body judgment reads
    /// (`runtime::graphIsCachedPlaceholder`).
    bool bodyAbsent(const Graph *graph) const {
        return graphs != nullptr && graphs->bodyAbsent && graphs->bodyAbsent(*graph);
    }
    /// A cache hit's placeholder whose body is not here: the unit cache's record answers when the
    /// owner supplies one (a unit's record: the unit cache's graph record), otherwise no record.
    std::optional<camel::facts::RecordedEffectTerms> recordedEffects(const Graph *graph) const {
        if (graphs == nullptr || !graphs->recordedFacts) {
            return std::nullopt;
        }
        const auto record = graphs->recordedFacts(*graph);
        return record ? std::optional<camel::facts::RecordedEffectTerms>(record->effects)
                      : std::nullopt;
    }
    /// A `try` block's graph turns the faults that arise in it into error values at its exit.
    bool faultsBecomeErrors(const Graph *graph) const {
        return graphExitBehaviorOf(*graph) == GraphExitBehavior::FaultsBecomeErrors;
    }
    effectwalk::detail::OperandClause callClauseOf(const Graph &graph, gc_node_ref_t ref) const {
        return effectwalk::detail::callClause(graph, ref);
    }
    EffectSummary loopEffectOf(const Graph *graph, gc_node_ref_t ref) const {
        const camel::facts::LoopEffectTerms terms =
            camel::facts::loopFormEffect(graph->view(), ref);
        EffectSummary out;
        out.mayFault        = terms.mayFault;
        out.mayNotTerminate = terms.mayNotTerminate;
        return out;
    }
    std::vector<uint32_t> loopRegionsOf(const Graph *graph, gc_node_ref_t ref) const {
        return graph->view().regionsOwnedBy(ref);
    }
};

/// The resource walk's owner over the store's graph access: calls and function values resolve by
/// graph, and the facts store keeps the answers. The owner has no program and no footprint cache of
/// its own; a cached footprint is the caller's, never the fact's.
ResourceOwner resourceOwnerOf(const facts::GraphAccess &graphs) {
    ResourceOwner owner;
    owner.callee = [&graphs](
                       const camel::graph::Graph &graph,
                       gc_node_ref_t node) -> const camel::graph::Graph * {
        return graphs.callee ? graphs.callee(graph, static_cast<facts::NodeId>(node)) : nullptr;
    };
    owner.functionTarget = [&graphs](
                               const camel::graph::Graph &graph,
                               gc_node_ref_t node) -> const camel::graph::Graph * {
        return graphs.functionTarget
                   ? graphs.functionTarget(graph, static_cast<facts::NodeId>(node))
                   : nullptr;
    };
    return owner;
}

const GCGraph *frozenGraphOf(const graph::Graph &graph, facts::ReadLog &log) {
    const GCGraph *frozen = dynamic_cast<const GCGraph *>(&graph);
    if (frozen == nullptr) {
        log.uncovered();
    }
    return frozen;
}

std::optional<EffectSummary> computeGraphEffects(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const graph::Graph *graph = bindAnyGraph(anchors[0], log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    return effectwalk::ofGraph(GraphAccessReader{&graphs}, graph);
}

// ---- core.nodeEffects, core.regionEffects, core.operatorEffects -------------------------------

std::optional<EffectSummary> computeNodeEffects(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const graph::Graph *graph = bindAnyGraph(anchors[0], log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    return effectwalk::ofNode(
        GraphAccessReader{&graphs},
        graph,
        static_cast<gc_node_ref_t>(anchors[0].node));
}

/// A region is not something a fact can be anchored on, so the answer is stored at the node that
/// owns the regions and each field is that region's own summary.  merge's arms and a LOOP's body
/// and condition are all of the regions a node of a graph can run; the walk is the same one the
/// graph's summary takes (`effectwalk::ofRegion` is `EffectWalk::ofNodes` at a region), so a reader
/// here and `core.effects` cannot disagree about the nodes they both cover.
std::optional<RegionEffects> computeRegionEffects(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const GCGraph *bound = bindGraph(anchors[0], log);
    if (bound == nullptr) {
        return std::nullopt;
    }
    const GCGraph &graph     = *bound;
    const gc_node_ref_t node = static_cast<gc_node_ref_t>(anchors[0].node);
    const GraphAccessReader reader{&graphs};
    // The view answers "is this a node of this graph" and "which kind it is": a removed record is
    // not a node of the view (`contains`), and the dispatch below asks the same face, so this read
    // does not touch the record's `kind` column at all.
    if (!graph.view().contains(node)) {
        return std::nullopt;
    }
    RegionEffects effects;
    switch (graph.view().kindOf(node)) {
    case camel::graph::NodeKind::Pick: {
        for (const uint32_t arm : ControlRegions(graph).armsOf(node)) {
            if (arm != 0) {
                effects.arms |= effectwalk::ofRegion(reader, &graph, arm);
            }
        }
        return effects;
    }
    case camel::graph::NodeKind::Loop: {
        const LoopView view(graph, node);
        effects.body = effectwalk::ofRegion(reader, &graph, view.bodyRegion());
        effects.cond = effectwalk::ofRegion(reader, &graph, view.condRegion());
        return effects;
    }
    case camel::graph::NodeKind::Each: {
        // An each runs its body, and its condition when a comprehension wrote an `if`; both are
        // regions of this graph, so each field is that region's own summary exactly as the loop's
        // are. An each without an `if` has no condition region (0), and a field for a region that
        // is not there stays empty: reading region 0 would answer with the graph's own body.
        const ControlRegions control(graph);
        const uint32_t body = control.eachBodyOf(node);
        const uint32_t cond = control.eachCondOf(node);
        if (body != 0) {
            effects.body = effectwalk::ofRegion(reader, &graph, body);
        }
        if (cond != 0) {
            effects.cond = effectwalk::ofRegion(reader, &graph, cond);
        }
        return effects;
    }
    case camel::graph::NodeKind::Join: {
        // A join runs its segments in order, one after another: the effects of the join are all of
        // them, unioned. They stand where a repetition's body does -- the one region summary the
        // union of a sequence of regions fills.
        for (const uint32_t segment : graph.view().regionsOwnedBy(node)) {
            if (segment != 0) {
                effects.body |= effectwalk::ofRegion(reader, &graph, segment);
            }
        }
        return effects;
    }
    // The eleven kinds are written out, the seven that run no region included: a kind added later
    // is a compile error (-Wswitch), and a reader cannot quietly stop knowing about one.
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Oper:
    case camel::graph::NodeKind::Func:
    case camel::graph::NodeKind::Call:
    case camel::graph::NodeKind::Bind:
    case camel::graph::NodeKind::Gate:
        // A node that runs no region has no answer here: an empty one would read as "asked, and
        // its regions have no effects" rather than "this node runs no regions".
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<EffectSummary> computeOperatorEffects(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const GCGraph *bound = bindGraph(anchors[0], log);
    if (bound == nullptr) {
        return std::nullopt;
    }
    const GCGraph &graph     = *bound;
    const gc_node_ref_t node = static_cast<gc_node_ref_t>(anchors[0].node);
    // Whether the place is a node and whether it is an OPER are both the view's answers.
    if (!graph.view().contains(node) || graph.view().kindOf(node) != camel::graph::NodeKind::Oper) {
        return std::nullopt;
    }
    const auto *body = graph.nodeBodyAs<GCOperBody>(node);
    if (body == nullptr) {
        return std::nullopt;
    }
    // The operator's effect at this node -- the union of the accesses its declaration states and
    // the ones its function operand brings (design principles 3.3). Asking it at the node is what
    // makes this fact and `core.nodeEffects` one answer about that node.
    return effectSummaryOfOperator(body->oper, &graph, node);
}

/// The three effect kinds are read at the anchors a pass names -- the node whose effects it is
/// about, the node whose regions it runs -- and nothing reads them in bulk. Saying so here keeps
/// `computeFacts` from walking every node of every graph to fill a store no consumer asks, and
/// keeps the shape of the dump (how many facts a graph has of which kind) what it was: a reader
/// that wants one asks one.
std::vector<std::vector<facts::Anchor>>
noBulkAnchors(const graph::Graph &, const facts::GraphAccess &) {
    return {};
}

// ---- core.portNeedsWholeSequence -------------------------------------------------------------

/// The ports of a body graph are where `core.portNeedsWholeSequence` has an answer: a PORT node is
/// where the body names one of its parameters, so the reading is asked at the port and stored
/// there.
std::vector<std::vector<facts::Anchor>>
portAnchors(const graph::Graph &graphArg, const facts::GraphAccess &) {
    const auto *graph = dynamic_cast<const GCGraph *>(&graphArg);
    if (graph == nullptr) {
        return {};
    }
    std::vector<std::vector<facts::Anchor>> all;
    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        if (graph->view().kindOf(ref) != camel::graph::NodeKind::Port) {
            continue;
        }
        all.push_back({facts::Anchor{&graphArg, static_cast<facts::NodeId>(ref)}});
    }
    return all;
}

std::optional<bool> computePortNeedsWholeSequence(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    if (anchors[0].graph == nullptr) {
        log.uncovered();
        return std::nullopt;
    }
    const GCGraph *graph = frozenGraphOf(*anchors[0].graph, log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    const gc_node_ref_t port = static_cast<gc_node_ref_t>(anchors[0].node);
    if (!graph->view().contains(port) ||
        graph->view().kindOf(port) != camel::graph::NodeKind::Port) {
        return std::nullopt;
    }
    CAMEL_LOG_DEBUG(
        "core.portNeedsWholeSequence computes graph '{}' port {}",
        graph->name(),
        static_cast<unsigned>(port));
    return portConsumersNeedWholeSequence(*graph, static_cast<camel::graph::NodeRef>(port));
}

// ---- core.loopDomain -------------------------------------------------------------------------

/// The number of elements a `for` takes along the first dimension of the array `node` holds as a
/// constant: `shape[0]`, which is the element count of a rank-1 array and the row count of a
/// higher-rank one (design principles 7.4: `t[i]` takes the i-th along the first dimension).
/// The extent is stated once: "`core.loopDomain`'s `extent` is
/// `shape[0]`, the rows of a constant array and the element count at rank 1, and every reader
/// shares that one fact". A numeric array is the tensor kind and the `for` takes its elements
/// itself, so the iterable of a loop over an array is the array, and its length is read where the
/// value is written.
std::optional<int64_t> constantLength(const GCGraph &graph, gc_node_ref_t node) {
    const GCNode *n = graph.node(node);
    if (n == nullptr) {
        return std::nullopt;
    }
    // The kind is the view's answer; the slot index and the type below are the record's payload,
    // which this read still asks of the record (a constant's static half is not a kind question).
    if (!graph.view().contains(node) || graph.view().kindOf(node) != camel::graph::NodeKind::Data ||
        n->dataIndex >= 0 || graph.staticArea() == nullptr || n->dataType() == nullptr ||
        n->dataType()->code() != TypeCode::Array) {
        return std::nullopt;
    }
    const auto *array = camel::core::rtdata::fromSlot<::Array *>(
        graph.staticArea()->get<slot_t>(size_t(-n->dataIndex)));
    // `size()` is the first dimension (`extents_[0]`), the number of rows the loop walks, for an
    // array of any rank (runtime/rtdata/array.h).
    return array ? std::optional<int64_t>(static_cast<int64_t>(array->size())) : std::nullopt;
}

std::optional<LoopDomain> computeLoopDomain(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &, facts::ReadLog &log) {
    if (anchors.size() != 2 || anchors[0].graph == nullptr) {
        log.uncovered();
        return std::nullopt;
    }
    const GCGraph *graph = frozenGraphOf(*anchors[0].graph, log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    const gc_node_ref_t node = static_cast<gc_node_ref_t>(anchors[0].node);
    // A place the graph does not have is not a LOOP: the view answers whether it holds a node at
    // all and which kind it is, so the record read below is reached only for a node the view names.
    if (!graph->view().contains(node) ||
        graph->view().kindOf(node) != camel::graph::NodeKind::Loop) {
        return std::nullopt;
    }
    const LoopView loop(*graph, node);
    if (anchors[1].graph != anchors[0].graph) {
        return std::nullopt;
    }
    LoopDomain domain{.kind = loop.kind()};
    if (const auto iterable = loop.iterable()) {
        domain.iterable    = *iterable;
        domain.extent      = constantLength(*graph, *iterable);
        domain.elementPort = loop.bodyElementParam();
    }
    return domain;
}

std::vector<std::vector<facts::Anchor>>
loopAnchors(const graph::Graph &graphArg, const facts::GraphAccess &) {
    const auto *graph = dynamic_cast<const GCGraph *>(&graphArg);
    if (graph == nullptr) {
        return {};
    }
    std::vector<std::vector<facts::Anchor>> all;
    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        // A removed record answers Data to the view, so it is skipped here as it was skipped
        // when the record's kind was read directly.
        if (graph->view().kindOf(ref) != camel::graph::NodeKind::Loop) {
            continue;
        }
        const LoopView loop(*graph, ref);
        const gc_node_ref_t element =
            loop.bodyElementParam().value_or(static_cast<gc_node_ref_t>(facts::kWholeGraph));
        all.push_back(
            {facts::Anchor{&graphArg, static_cast<facts::NodeId>(ref)},
             facts::Anchor{&graphArg, static_cast<facts::NodeId>(element)}});
    }
    return all;
}

// ---- core.resources --------------------------------------------------------------------------

std::optional<NodeResources> computeResources(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const GCGraph *graph = bindGraph(anchors[0], log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    NodeResources r =
        resourcesOf(resourceOwnerOf(graphs), *graph, static_cast<gc_node_ref_t>(anchors[0].node));
    return r.none() ? std::nullopt : std::optional<NodeResources>(std::move(r));
}

std::vector<std::vector<facts::Anchor>>
resourcesAnchors(const graph::Graph &graphArg, const facts::GraphAccess &graphs) {
    const auto *graph = dynamic_cast<const GCGraph *>(&graphArg);
    if (graph == nullptr) {
        return {};
    }
    const ResourceOwner owner = resourceOwnerOf(graphs);
    std::vector<std::vector<facts::Anchor>> all;
    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        if (!resourcesOf(owner, *graph, ref).none()) {
            all.push_back({facts::Anchor{&graphArg, static_cast<facts::NodeId>(ref)}});
        }
    }
    return all;
}

// ---- core.footprint, core.commute, core.terminates ---------------------------------------------
//
// The region-level footprint questions, kept at the node that owns the code: a LOOP's or an EACH's
// answer is one round, any other node's is itself (resources.h, footprintOfNode). The region
// question is the same reading over the nodes the region holds, so no second walk is written here.

std::optional<RegionFootprint> computeFootprint(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const graph::Graph *graph = bindAnyGraph(anchors[0], log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    return footprintOfNode(
        resourceOwnerOf(graphs),
        *graph,
        static_cast<gc_node_ref_t>(anchors[0].node));
}

std::optional<bool> computeCommute(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const graph::Graph *graph = bindAnyGraph(anchors[0], log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    return nodeCommutesWithItself(
        resourceOwnerOf(graphs),
        *graph,
        static_cast<gc_node_ref_t>(anchors[0].node));
}

std::optional<bool> computeTerminates(
    std::span<const facts::Anchor> anchors, const facts::GraphAccess &graphs, facts::ReadLog &log) {
    if (anchors.empty()) {
        log.uncovered();
        return std::nullopt;
    }
    const graph::Graph *graph = bindAnyGraph(anchors[0], log);
    if (graph == nullptr) {
        return std::nullopt;
    }
    return !effectwalk::ofNode(
                GraphAccessReader{&graphs},
                graph,
                static_cast<gc_node_ref_t>(anchors[0].node))
                .mayNotTerminate;
}

void registerShapeReader(ShapeReader reader) {
    ShapeReaders &r = shapeReaders();
    std::unique_lock lock(r.mutex);
    r.readers.push_back(std::move(reader));
}

std::optional<TensorShape> shapeOfType(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return std::nullopt;
    }
    ShapeReaders &r = shapeReaders();
    std::shared_lock lock(r.mutex);
    for (const ShapeReader &reader : r.readers) {
        if (auto shape = reader(type)) {
            return shape;
        }
    }
    return std::nullopt;
}

// ---- Readers ------------------------------------------------------------------------------------
//
// The one way a pass, a module or a tool gets an effect answer. Each asks the fact store and never
// computes: `effect_walk.h` is not reachable from outside this file, so "the reader computes its own
// copy" is not a mistake a later change can make quietly. The answer is absent only when the kind
// has nothing at the anchor -- a red, because a reader that guessed would be a second answer to the
// question this one is asked.

namespace {

[[noreturn]] void rejectMissing(const char *kind, const graph::Graph &graph, gc_node_ref_t node) {
    throw std::logic_error(
        std::format(
            "{} has no answer for node {} of graph '{}': nothing may compute a second one here",
            kind,
            static_cast<unsigned>(node),
            graph.view().name()));
}

} // namespace

EffectSummary graphEffects(facts::Store &facts, const graph::Graph *graph) {
    if (graph == nullptr) {
        return {};
    }
    const facts::Anchor anchor{graph, facts::kWholeGraph};
    const auto summary = facts.obtain<EffectSummary>(facts::effectsKind(), anchor);
    if (!summary) {
        throw std::logic_error(
            std::format(
                "core.effects has no answer for graph '{}': nothing may compute a second one here",
                graph->view().name()));
    }
    return *summary;
}

EffectSummary nodeEffects(facts::Store &facts, const graph::Graph &graph, gc_node_ref_t node) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(node)};
    const auto summary = facts.obtain<EffectSummary>(facts::nodeEffectsKind(), anchor);
    if (!summary) {
        rejectMissing("core.nodeEffects", graph, node);
    }
    return *summary;
}

RegionFootprint
footprintOfNode(facts::Store &facts, const graph::Graph &graph, gc_node_ref_t node) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(node)};
    const auto footprint = facts.obtain<RegionFootprint>(facts::footprintKind(), anchor);
    if (!footprint) {
        rejectMissing("core.footprint", graph, node);
    }
    return *footprint;
}

bool nodeCommutesWithItself(facts::Store &facts, const graph::Graph &graph, gc_node_ref_t node) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(node)};
    const auto commutes = facts.obtain<bool>(facts::commuteKind(), anchor);
    if (!commutes) {
        rejectMissing("core.commute", graph, node);
    }
    return *commutes;
}

bool nodesCommute(
    facts::Store &facts, const graph::Graph &graph, gc_node_ref_t a, gc_node_ref_t b) {
    if (a == b) {
        return nodeCommutesWithItself(facts, graph, a);
    }
    // Two different pieces of code: each footprint is the fact of its node (so a node is read once
    // and dropped with what it read), and the pair is judged by the one `footprintsCommute` the
    // self-question also uses. The pair is not kept: the answer is a comparison of two cached
    // footprints, and it cannot be stale while either of them is valid.
    const RegionFootprint left  = footprintOfNode(facts, graph, a);
    const RegionFootprint right = footprintOfNode(facts, graph, b);
    return footprintsCommute(resourceOwnerOf(facts.access()), graph, left, right);
}

bool nodeTerminates(facts::Store &facts, const graph::Graph &graph, gc_node_ref_t node) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(node)};
    const auto terminates = facts.obtain<bool>(facts::terminatesKind(), anchor);
    if (!terminates) {
        rejectMissing("core.terminates", graph, node);
    }
    return *terminates;
}

std::optional<NodeResources>
nodeResourcesOf(facts::Store &facts, const GCGraph &graph, gc_node_ref_t node) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(node)};
    const auto resources = facts.obtain<NodeResources>(facts::resourcesKind(), anchor);
    return resources ? std::optional<NodeResources>(*resources) : std::nullopt;
}

RegionEffects regionEffectsOf(facts::Store &facts, const GCGraph &graph, gc_node_ref_t node) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(node)};
    const auto effects = facts.obtain<RegionEffects>(facts::regionEffectsKind(), anchor);
    if (!effects) {
        rejectMissing("core.regionEffects", graph, node);
    }
    return *effects;
}

EffectSummary operatorEffectsOf(facts::Store &facts, const GCGraph &graph, gc_node_ref_t node) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(node)};
    const auto summary = facts.obtain<EffectSummary>(facts::operatorEffectsKind(), anchor);
    if (!summary) {
        rejectMissing("core.operatorEffects", graph, node);
    }
    return *summary;
}

bool portNeedsWholeSequence(facts::Store &facts, const GCGraph &graph, gc_node_ref_t port) {
    const facts::Anchor anchor{&graph, static_cast<facts::NodeId>(port)};
    const auto whole = facts.obtain<bool>(facts::portNeedsWholeSequenceKind(), anchor);
    return whole ? *whole : true;
}

std::string toString(const TensorShape &shape) {
    std::string out = shape.dtype ? camel::core::type::typeCodeToString(*shape.dtype) : "?";
    if (!shape.dims) {
        return out + " [rank ?]";
    }
    out += " [";
    for (size_t i = 0; i < shape.dims->size(); ++i) {
        const std::optional<int64_t> extent = (*shape.dims)[i];
        out += (i ? ", " : "") + (extent ? std::to_string(*extent) : std::string("?"));
    }
    return out + "]";
}

std::string toString(const Reorder &r) {
    std::string out;
    for (const auto &[on, name] : {std::pair{r.regroup, "regroup"},
                                   std::pair{r.permute, "permute"},
                                   std::pair{r.blockIdentity, "block_identity"},
                                   std::pair{r.contract, "contract"},
                                   std::pair{r.changePrecision, "change_precision"}}) {
        if (on) {
            out += (out.empty() ? "" : ", ") + std::string(name);
        }
    }
    return out.empty() ? "in order" : out;
}

std::string toString(const RegionEffects &e) {
    return std::format("arms({}) body({}) cond({})", toString(e.arms), toString(e.body), toString(e.cond));
}

std::string toString(const EffectSummary &e) {
    std::string out;
    for (const auto &[on, name] : {std::pair{e.external, "external"},
                                   std::pair{e.writesVariables, "writes variables"},
                                   std::pair{e.mayFault, "may fault"},
                                   std::pair{e.mayNotTerminate, "may not terminate"}}) {
        if (on) {
            out += (out.empty() ? "" : ", ") + std::string(name);
        }
    }
    return out.empty() ? "none" : out;
}

std::string toString(const RegionFootprint &f) {
    std::string out;
    for (const auto &[on, name] :
         {std::pair{f.writes, "writes"},
          std::pair{f.external, "external"},
          std::pair{f.unknown, "unknown"},
          std::pair{!f.declared, "undeclared"}}) {
        if (on) {
            out += (out.empty() ? "" : ", ") + std::string(name);
        }
    }
    if (out.empty()) {
        out = "none";
    }
    const std::string count =
        std::format("{} {}", f.accesses.size(), f.accesses.size() == 1 ? "access" : "accesses");
    return out + ", " + count;
}

std::string toString(const LoopDomain &d) {
    std::string out = camel::core::loopKindName(d.kind);
    if (!d.iterable) {
        return out + ": rounds unbounded (no sequence)";
    }
    out += std::format(": t sequential, t < len(node {})", *d.iterable);
    if (d.extent) {
        out += std::format(" = {}", *d.extent);
    }
    if (d.elementPort) {
        out += std::format("; element port {} reads xs(t)", *d.elementPort);
    }
    return out;
}

} // namespace camel::runtime::fact

namespace camel::facts {

CAMEL_FACT_KIND(
    camel::facts, effectsKind,
    ::camel::facts::registerKind<::camel::runtime::EffectSummary>(
        ::camel::facts::Kind<::camel::runtime::EffectSummary>{
            .key               = "core.effects",
            .owner             = "core",
            .cls               = ::camel::facts::Class::Derived,
            .scope             = ::camel::facts::Scope::Graph,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = true,
            .compute           = ::camel::runtime::fact::computeGraphEffects,
            .print =
                [](const ::camel::runtime::EffectSummary &e) {
                    return ::camel::runtime::fact::toString(e);
                },
            .encode = ::camel::runtime::fact::encodeEffects,
            .decode = ::camel::runtime::fact::decodeEffects,
        }));

CAMEL_FACT_KIND(
    camel::facts, nodeEffectsKind,
    ::camel::facts::registerKind<::camel::runtime::EffectSummary>(
        ::camel::facts::Kind<::camel::runtime::EffectSummary>{
            .key               = "core.nodeEffects",
            .owner             = "core",
            .cls               = ::camel::facts::Class::Derived,
            .scope             = ::camel::facts::Scope::Node,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = true,
            .compute           = ::camel::runtime::fact::computeNodeEffects,
            .print =
                [](const ::camel::runtime::EffectSummary &e) {
                    return ::camel::runtime::fact::toString(e);
                },
            .anchorsIn = ::camel::runtime::fact::noBulkAnchors,
        }));

CAMEL_FACT_KIND(
    camel::facts, regionEffectsKind,
    ::camel::facts::registerKind<::camel::runtime::fact::RegionEffects>(
        ::camel::facts::Kind<::camel::runtime::fact::RegionEffects>{
            .key               = "core.regionEffects",
            .owner             = "core",
            .cls               = ::camel::facts::Class::Derived,
            .scope             = ::camel::facts::Scope::Node,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = true,
            .compute           = ::camel::runtime::fact::computeRegionEffects,
            .print =
                [](const ::camel::runtime::fact::RegionEffects &e) {
                    return ::camel::runtime::fact::toString(e);
                },
            .anchorsIn = ::camel::runtime::fact::noBulkAnchors,
        }));

CAMEL_FACT_KIND(
    camel::facts, operatorEffectsKind,
    ::camel::facts::registerKind<::camel::runtime::EffectSummary>(
        ::camel::facts::Kind<::camel::runtime::EffectSummary>{
            .key               = "core.operatorEffects",
            .owner             = "core",
            .cls               = ::camel::facts::Class::Derived,
            .scope             = ::camel::facts::Scope::Node,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = true,
            .compute           = ::camel::runtime::fact::computeOperatorEffects,
            .print =
                [](const ::camel::runtime::EffectSummary &e) {
                    return ::camel::runtime::fact::toString(e);
                },
            .anchorsIn = ::camel::runtime::fact::noBulkAnchors,
        }));

CAMEL_FACT_KIND(
    camel::facts, footprintKind,
    ::camel::facts::registerKind<::camel::runtime::RegionFootprint>(
        ::camel::facts::Kind<::camel::runtime::RegionFootprint>{
            .key               = "core.footprint",
            .owner             = "core",
            .cls               = ::camel::facts::Class::Derived,
            .scope             = ::camel::facts::Scope::Node,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = true,
            .compute           = ::camel::runtime::fact::computeFootprint,
            .print =
                [](const ::camel::runtime::RegionFootprint &f) {
                    return ::camel::runtime::fact::toString(f);
                },
            .anchorsIn = ::camel::runtime::fact::noBulkAnchors,
        }));

CAMEL_FACT_KIND(
    camel::facts, commuteKind,
    ::camel::facts::registerKind<bool>(::camel::facts::Kind<bool>{
        .key               = "core.commute",
        .owner             = "core",
        .cls               = ::camel::facts::Class::Derived,
        .scope             = ::camel::facts::Scope::Node,
        .dependence        = ::camel::facts::Dependence::Anchors,
        .readsDeclarations = true,
        .compute           = ::camel::runtime::fact::computeCommute,
        .print     = [](bool commutes) { return std::string(commutes ? "commutes" : "conflicts"); },
        .anchorsIn = ::camel::runtime::fact::noBulkAnchors,
    }));

CAMEL_FACT_KIND(
    camel::facts, terminatesKind,
    ::camel::facts::registerKind<bool>(::camel::facts::Kind<bool>{
        .key               = "core.terminates",
        .owner             = "core",
        .cls               = ::camel::facts::Class::Derived,
        .scope             = ::camel::facts::Scope::Node,
        .dependence        = ::camel::facts::Dependence::Anchors,
        .readsDeclarations = true,
        .compute           = ::camel::runtime::fact::computeTerminates,
        .print =
            [](bool terminates) {
                return std::string(terminates ? "terminates" : "may not terminate");
            },
        .anchorsIn = ::camel::runtime::fact::noBulkAnchors,
    }));

CAMEL_FACT_KIND(
    camel::facts, loopDomainKind,
    ::camel::facts::registerKind<::camel::runtime::fact::LoopDomain>(
        ::camel::facts::Kind<::camel::runtime::fact::LoopDomain>{
            .key               = "core.loopDomain",
            .owner             = "core",
            .cls               = ::camel::facts::Class::Derived,
            .scope             = ::camel::facts::Scope::CrossGraph,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = false,
            .compute           = ::camel::runtime::fact::computeLoopDomain,
            .print =
                [](const ::camel::runtime::fact::LoopDomain &d) {
                    return ::camel::runtime::fact::toString(d);
                },
            .anchorsIn = ::camel::runtime::fact::loopAnchors,
        }));

CAMEL_FACT_KIND(
    camel::facts, resourcesKind,
    ::camel::facts::registerKind<::camel::runtime::NodeResources>(
        ::camel::facts::Kind<::camel::runtime::NodeResources>{
            .key               = "core.resources",
            .owner             = "core",
            .cls               = ::camel::facts::Class::Derived,
            .scope             = ::camel::facts::Scope::Node,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = true,
            .compute           = ::camel::runtime::fact::computeResources,
            .print =
                [](const ::camel::runtime::NodeResources &r) {
                    return ::camel::runtime::toString(r);
                },
            .anchorsIn = ::camel::runtime::fact::resourcesAnchors,
        }));

CAMEL_FACT_KIND(
    camel::facts, portNeedsWholeSequenceKind,
    ::camel::facts::registerKind<bool>(::camel::facts::Kind<bool>{
        .key               = "core.portNeedsWholeSequence",
        .owner             = "core",
        .cls               = ::camel::facts::Class::Derived,
        .scope             = ::camel::facts::Scope::Node,
        .dependence        = ::camel::facts::Dependence::Anchors,
        .readsDeclarations = true,
        .compute           = ::camel::runtime::fact::computePortNeedsWholeSequence,
        .print             = [](bool whole) { return std::string(whole ? "whole" : "end"); },
        .anchorsIn         = ::camel::runtime::fact::portAnchors,
    }));

} // namespace camel::facts

namespace camel::runtime {

std::function<std::optional<camel::facts::FunctionSlotClause>(
    const camel::graph::Graph &, gc_node_ref_t, const camel::core::sem::ResourceBinding &)>
functionSlotClauseLookup(const camel::facts::GraphAccess &graphs) {
    // The owner's answer for the value behind a function slot is the access's `functionTarget`,
    // copied out so that the hook does not keep the access (or its owner) alive. `functionValueAt`
    // is the lookup the resource analysis itself reads, so a fact and a reach judgment agree on
    // the body and the clause of the slot.
    std::function<const camel::graph::Graph *(const camel::graph::Graph &, gc_node_ref_t)> target;
    if (graphs.functionTarget) {
        const auto functionTarget = graphs.functionTarget;
        target                    = [functionTarget](
                                        const camel::graph::Graph &graph,
                                        gc_node_ref_t node) -> const camel::graph::Graph                    *{
            return functionTarget(graph, static_cast<camel::facts::NodeId>(node));
        };
    }
    return [target = std::move(target)](
               const camel::graph::Graph &graph,
               gc_node_ref_t node,
               const camel::core::sem::ResourceBinding &slot)
               -> std::optional<camel::facts::FunctionSlotClause> {
        ResourceOwner owner;
        owner.functionTarget                    = target;
        const std::optional<FunctionValueAt> at = functionValueAt(owner, graph, node, slot);
        if (!at.has_value()) {
            return std::nullopt;
        }
        return camel::facts::FunctionSlotClause{
            at->body,
            at->site.clause.has_value() ? &*at->site.clause : nullptr};
    };
}

} // namespace camel::runtime
