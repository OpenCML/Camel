// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The kinds of graph fact the core computes (camel/facts/facts.h; docs/internals/facts.cn.md,
 * sections 4). All are registered by the core with the owner `core`, from the kernel's
 * analysis install entry (`camel_install_kernel_analysis()`, which walks the generated kernel
 * table), and computed on demand:
 *
 *   core.effects      Graph, (ii) the effect summary of a graph, through what it calls and the
 *                                 loops it runs (effectwalk::ofGraph). Encodable.
 *   core.nodeEffects  Node, (ii)  what running one node does besides computing its value: an
 *                                 operator's record, the graph a call names, the conservative
 *                                 answer for a call through a value, and what a loop's form, its
 *                                 space and its regions say about fault and non-termination (a
 *                                 `while` may not end, a `for` over an array or an interval ends
 *                                 with it, a `for` over a stream may fault and may not end, and
 *                                 the fault of either is what its condition, filter and body may
 *                                 fault). Read on demand; nothing reads it in bulk.
 *   core.regionEffects Node, (ii) the regions a control node runs -- a merge's arms, a LOOP's body
 *                                 and condition, an EACH's body and condition -- each with its own
 *                                 summary. A region is not an
 *                                 anchor a fact can name, so the answer is kept at its owner.
 *   core.operatorEffects Node, (ii) the effect of the operator a node runs, read at the node: the
 *                                 accesses its record states united with the ones its function
 *                                 operand brings. What `graph.is_pure` asks for.
 *   core.footprint    Node, (ii)  what the code a node stands for does to resources: a LOOP or an
 *                                 EACH is the nodes of the regions it owns -- one round -- and any
 *                                 other node is itself (resources.h, footprintOfNode). The region
 *                                 question is the same reading over `regionNodes`. Read on demand.
 *   core.commute      Node, (ii)  whether two copies of that code commute: `accessesConflict` over
 *                                 the one footprint, each access meeting another only where the
 *                                 resources are shared (`footprintsCommute`). Read on demand.
 *   core.terminates   Node, (ii)  whether running the node is known to end: the negation of
 *                                 `mayNotTerminate` in `core.nodeEffects`. Read on demand.
 *   core.loopDomain   CrossGraph, (ii)  a LOOP node and its body graph (design 11.3): the form,
 *                                 the Sequential dim of For/ForWhile, `t < len(xs)`, with the
 *                                 extent — `shape[0]`, the rows of a constant array — and the
 *                                 element port of the body graph that reads xs(t); While has no
 *                                 bound.
 *   core.permissions  Node, (i)   the numeric permissions the program granted the node: graph
 *                                 content (GCGraph::nodePermissions), read, never stored.
 *                                 Encodable.
 *   core.resources    Node, (ii)  what the node does to resources besides computing its value
 *                                 (camel/runtime/resources.h, resourcesOf): its accesses, each
 *                                 with the node whose value names the resource, how its result
 *                                 relates to them, what it allocates, whether it has an external
 *                                 effect. Only at the nodes that touch something. Reads
 *                                 declarations; reads the graphs a FUNC, CALL or LOOP runs (the
 *                                 anchor's revision covers them).
 *
 * The prefix `tiles.` is reserved to the module tiles (facts.h, registerKind): its analyses
 * register their own kinds and store them with their target's hash (class iii).
 */

#pragma once

#include "camel/core/index_semantics.h"
#include "camel/core/loop_kind.h"
#include "camel/core/oper_shape.h"
#include "camel/core/type/base.h"
#include "camel/facts/core_kinds.h"
#include "camel/facts/facts.h"
#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/resources.h"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::runtime::fact {

/// The value of core.shape. `dims` is nullopt when the rank is unknown; an extent nobody stated is
/// an absent entry of the vector (plan section 5.3 of the arrays-memory design: the transitional
/// `-1` sentinel is gone). The text form of the kind (`encode`/`decode`) still spells an absent
/// extent as `-1`, which is the spelling its readers already parse.
struct TensorShape {
    std::optional<camel::core::type::TypeCode> dtype;
    std::optional<std::vector<std::optional<int64_t>>> dims;
    bool operator==(const TensorShape &) const = default;
};

/// How the core reads the shape of a value of a type it does not define (a tensor): the module
/// that defines the type registers one when it loads. nullopt: not a type of that module.
using ShapeReader = std::function<std::optional<TensorShape>(const camel::core::type::Type *)>;
void registerShapeReader(ShapeReader reader);
/// The shape of a value of `type`, by the registered readers; nullopt when none knows it.
std::optional<TensorShape> shapeOfType(const camel::core::type::Type *type);

/// The value of core.instance: the instance, nullopt when the facts at the node give none;
/// `text` is its canonical text (sem::toString), which is what two instances are compared by.
struct NodeInstance {
    std::optional<camel::core::sem::IndexedInstance> instance;
    std::string text;
    bool operator==(const NodeInstance &other) const { return text == other.text; }
};

/// The value of core.reorder.
struct Reorder {
    bool regroup = false, permute = false, blockIdentity = false, contract = false,
         changePrecision = false;
    bool operator==(const Reorder &) const = default;
};

/// The value of core.loopDomain (design 11.3).
struct LoopDomain {
    camel::core::LoopKind kind = camel::core::LoopKind::While;
    /// For, ForWhile: the node (of the graph with the LOOP) that is the array iterated over.
    std::optional<gc_node_ref_t> iterable;
    /// For, ForWhile: how many elements the loop takes from that array along its first dimension
    /// when the array is a constant of the graph — `shape[0]`, the element count of a rank-1
    /// array and the row count of a higher-rank one (design principles 7.4: the extent is
    /// `shape[0]`, one fact for every reader). The
    /// iterable of a loop over an array is the array itself (the core takes an array's elements,
    /// no module's `__iter__`), so a constant array gives its own length.
    std::optional<int64_t> extent;
    /// For, ForWhile: the body graph's port of the element, which reads xs(t).
    std::optional<gc_node_ref_t> elementPort;
    bool operator==(const LoopDomain &) const = default;
};

/// The effects of running `graph` once: the `core.effects` fact (nullptr: none). This is the
/// graph-level answer, through the graphs it calls and the loops it runs; the store's graph access
/// resolves what it calls. The graph may be a draft or a frozen graph: the answer is the same fact,
/// computed once, and a call to a cache-hit placeholder whose body is not here answers the
/// conservative summary (the walk does not read the empty declaration as a pure body).
EffectSummary graphEffects(camel::facts::Store &facts, const camel::graph::Graph *graph);
/// What running one node of `graph` does besides computing its value: the `core.nodeEffects` fact.
/// An operator's answer is its record's, a call's is the graph it names, a call through a value is
/// the conservative one, and a loop's is what its form, its space and its regions say: a `while`
/// may not end, a `for` over an array or an interval ends with it, a `for` over a stream may fault
/// and may not end, and what it may fault is what a stream pull, its condition, its filter and its
/// body may fault. A branch, and a loop's body, are regions of this graph, so what runs inside
/// them is in `regionEffectsOf` and not here. The graph may be a draft or a frozen graph, and the
/// same facts answer both.
EffectSummary
nodeEffects(camel::facts::Store &facts, const camel::graph::Graph &graph, gc_node_ref_t node);

/// What the code a node stands for does to resources: the `core.footprint` fact (camel/runtime/
/// resources.h, `footprintOfNode`). A LOOP or an EACH is the nodes of the regions it owns -- one
/// round; any other node is itself. A region is not an anchor a fact can name, so the answer is
/// kept at the node that owns it and the region question is the same reading asked of the nodes
/// the region holds (`footprintOfRegion`). It is always answered, empty when the code touches
/// nothing: the negative answer is the fact's. The reading goes through the shared view, so a
/// draft node and a published one get the same answer; the store their graph belongs to decides
/// when that answer is dropped.
RegionFootprint
footprintOfNode(camel::facts::Store &facts, const camel::graph::Graph &graph, gc_node_ref_t node);

/// Whether two copies of the node's code commute -- the rounds of a repetition, the accesses of any
/// other node: the `core.commute` fact. It is `footprintsCommute` over the node's own footprint
/// read once, so a reader and `footprintOfNode` cannot disagree about what the node does.
bool nodeCommutesWithItself(
    camel::facts::Store &facts, const camel::graph::Graph &graph, gc_node_ref_t node);

/// Whether the code of `a` commutes with the code of `b`: the two node footprints (each the fact
/// `footprintOfNode` reads, so a node's own code is read once), judged by `footprintsCommute`.
/// `a == b` is `nodeCommutesWithItself` -- the rounds of the same code. The pair is not a fact of
/// its own; what can be stale is either footprint, and both are the store's.
bool nodesCommute(
    camel::facts::Store &facts, const camel::graph::Graph &graph, gc_node_ref_t a, gc_node_ref_t b);

/// Whether running the node is known to end: the `core.terminates` fact, the negation of the one
/// flag of `core.nodeEffects` (`mayNotTerminate`: a `while` may not end, a `for` over a stream may
/// not end, a call through a value may run for ever, and a loop's rounds are its regions').
bool nodeTerminates(
    camel::facts::Store &facts, const camel::graph::Graph &graph, gc_node_ref_t node);

/// What running one node of `graph` does to the resources it reaches: the `core.resources` fact
/// (camel/runtime/resources.h, `resourcesOf`). Absent means the node touches no resource at all --
/// no access, nothing allocated, no effect outside the program, and nothing its function operand
/// brings -- which is the kind's own answer at such a node and not a missing fact: the store keeps
/// no value for a node whose whole reading is "nothing", and every reader of this one wants the
/// negative answer, so it is stated here once rather than left to each caller to interpret an empty
/// value. This is the union the node-role registry reads (architecture 2.3): the accesses the
/// operator's record states united with the ones its function operand's clause brings, read off the
/// value the declaration names.
std::optional<NodeResources>
nodeResourcesOf(camel::facts::Store &facts, const GCGraph &graph, gc_node_ref_t node);

/// Whether a consumer of the value a parameter carries into a body graph needs the whole sequence:
/// the `core.portNeedsWholeSequence` fact, stored at the body graph's PORT node -- the place the
/// body names the parameter at, so the answer is the function's own and a reader of the fact asks
/// it once (design: a body's use of its parameter is the body's fact, not something each caller
/// re-derives).
///
/// The question is what the consumers need, not which element they take. A consumer that takes only
/// the last element (the operator shape that says so), one that asks the length, and one that takes
/// an element by an index computed from that length all need no more than an end and an extent, so
/// the body answers false for them; a value passed on whole, iterated over (`for e in x`), compared
/// or returned is a consumer of the sequence and answers true. A body that asks only the length
/// needs no element at all and still answers false: the length is not the sequence.
///
/// Absent at every node that is not a PORT, and the reader answers true there: nothing states that
/// a node which is not a parameter of a body leaves the sequence whole.
///
/// This is the body's own reading and does not follow the calls the body makes: whether a callee
/// needs the whole sequence of *its* parameter is that body's fact, asked at its own port.
bool portNeedsWholeSequence(camel::facts::Store &facts, const GCGraph &graph, gc_node_ref_t port);

/// Whether the reader `reader` reads no element of the value it reads -- the rule
/// `core.portNeedsWholeSequence` is computed from, stated once for both of its callers.
///
/// The reading is the operator's shape and nothing else: a read of the last element takes that
/// element and reads nothing before it, and a read of the length reads no element at all (a length
/// is not an element). Every other shape reads its operand -- an element read takes one, a
/// construction takes its fields, a conversion and an entering take the value -- and so does a node
/// with no shape at all. Where the reader stands is not asked: the shape is the operator's, so it
/// answers the same wherever the operator stands, and an index the program computed is a reader of
/// the sequence like any other.
///
/// It is read off `camel::graph::GraphView`, the face a draft graph and a frozen graph share, so a
/// reader that has the graph at compile time (the builder deciding whether a loop may own its state
/// in place) and the fact's own computation at run time ask the same implementation rather than two
/// that must be kept in step. Neither `Program` nor a fact store is needed: the answer is the
/// body's own reading of the graph it is asked about. The two callers are in different libraries,
/// so the rule is defined here in the header rather than in one translation unit.
///
/// A reader of a sequence that a loop owns in place is asked a different question of the same
/// shape -- whether one cell answers it, which the emptiness and the last element are and a read of
/// the length is not -- and the loop layout states its own set (`exec_plan.cpp#readingOf`, where
/// the count a slot keeps is decided). Two questions, two lists: a shape added to one is judged for
/// the other by hand, and neither list is derived from the other.
inline bool readsOnlyTheEndOf(const camel::graph::Graph &graph, camel::graph::NodeRef reader) {
    const camel::graph::GraphView &view = graph.view();
    if (!view.contains(reader)) {
        return false;
    }
    switch (view.shapeOf(reader)) {
    case camel::ops::OperShape::LastElement:
    case camel::ops::OperShape::LengthOnly:
    case camel::ops::OperShape::Emptiness:
        return true;
    case camel::ops::OperShape::None:
    case camel::ops::OperShape::Conversion:
    case camel::ops::OperShape::Clone:
    case camel::ops::OperShape::Construction:
    case camel::ops::OperShape::Access:
    case camel::ops::OperShape::Entering:
    case camel::ops::OperShape::Refining:
        return false;
    }
}

/// Whether the consumers of the value the port `port` names need the whole sequence: `false` when
/// every one of them answers `readsOnlyTheEndOf`, `true` when any does not, when the value is
/// handed to a reader with a shape that reads its operand, and at a node that is not a port at all
/// (nothing states that a node which is not a parameter of a body leaves the sequence whole).
inline bool
portConsumersNeedWholeSequence(const camel::graph::Graph &graph, camel::graph::NodeRef port) {
    const camel::graph::GraphView &view = graph.view();
    if (!view.contains(port) || view.kindOf(port) != camel::graph::NodeKind::Port) {
        return true;
    }
    for (camel::graph::NodeRef user : view.users(port, camel::graph::PortGroup::Normal)) {
        if (!readsOnlyTheEndOf(graph, user)) {
            return true;
        }
    }
    for (camel::graph::NodeRef user : view.users(port, camel::graph::PortGroup::Context)) {
        if (!readsOnlyTheEndOf(graph, user)) {
            return true;
        }
    }
    return false;
}

/// The effects of the regions a control node runs (`core.regionEffects`): a merge's arms, a LOOP's
/// body and condition, an EACH's body and condition. Empty for every other node. A region is not an
/// anchor a fact can name, so the answer is stored at the node that owns the regions and each field
/// is the region's own summary.
struct RegionEffects {
    /// merge: the union of its arms.
    EffectSummary arms;
    /// LOOP: its body region. EACH: its body region.
    EffectSummary body;
    /// LOOP: its condition region. EACH: its condition region, when a comprehension wrote an `if`.
    EffectSummary cond;
    bool operator==(const RegionEffects &) const = default;
};
RegionEffects regionEffectsOf(camel::facts::Store &facts, const GCGraph &graph, gc_node_ref_t node);

/// The effect of the operator the node runs, read at the node: the `core.operatorEffects` fact, and
/// the answer `graph.is_pure` asks for. It is the same reading `core.nodeEffects` takes at an
/// operation node -- the accesses the declaration states united with the ones the node's function
/// operand brings (design principles 3.3) -- so the two facts cannot disagree about that node.
EffectSummary
operatorEffectsOf(camel::facts::Store &facts, const GCGraph &graph, gc_node_ref_t node);

/// Text forms of the values (what camel inspect --facts prints as "value").
std::string toString(const TensorShape &shape);
std::string toString(const Reorder &reorder);
std::string toString(const EffectSummary &effects);
std::string toString(const RegionEffects &effects);
std::string toString(const RegionFootprint &footprint);
std::string toString(const LoopDomain &domain);

/// The portable text form of a shape ("float32|2,3", "-|2,-1", "float32|?") and of a reorder
/// freedom ("contract", "regroup, permute"), and the values those texts read back to. A fact's
/// text must not depend on the registration that wrote it, so the framework's kind for each
/// (`camel/facts/core_kinds.h`) states the same coder these functions give.
std::string encodeShape(const TensorShape &shape);
std::optional<TensorShape> decodeShape(std::string_view text);
std::string encodeReorder(const Reorder &reorder);
std::optional<Reorder> decodeReorder(std::string_view text);

} // namespace camel::runtime::fact
