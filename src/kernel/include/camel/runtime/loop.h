// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The LOOP node as its consumers see it (docs/design/structures/repetition.cn.md, section 6; the
 * node card in docs/design/graph-model/model.cn.md 4.1). A loop is an expression with a state
 * (design principles 4.3):
 *
 *     loop s1 = a1, ..., sk = ak (for x in xs)? (while c)? do b
 *
 * is one LOOP node in the graph it is written in, with
 *   Norm inputs   xs (For, ForWhile), then a1 ... ak; a space written as several sequences with
 *                 a stream links the rounds' upper bound after the space, so the state follows
 *                 that bound;
 *   With inputs   the results of its regions (the body's, the condition's) and the round port;
 *   Order         its order predecessors carry ordering;
 *   payload       the form, its collection count, and the regions (LoopCond, LoopBody).
 * The condition region takes s1 ... sk (its ports) and gives a bool; the body region takes the
 * element of the round -- for a space of several sequences with a stream, the round's number and
 * one port per stream component -- then s1 ... sk, and gives the next value of each slot the loop
 * collects (see below), after the k state values. Without collection slots the body gives the
 * next state alone: the value when k = 1, the k-tuple when k > 1, and the LOOP node's value is
 * the last state.
 *
 * Collection slots. The source syntax gives a LOOP node s typed collection slots, and a graph
 * producer may give it slots too. The slots carry the value the loop hands out: a loop that
 * declares a state, and whose body does not end in a spread, has one slot holding the state
 * after each round -- the value when the head writes one state, the tuple when it writes
 * several; a state that starts `[]` and that the body only appends to is the same slot, its
 * array grown in one pass, each round's state a prefix of it. A head that declares no state and
 * whose body gives a value has one slot holding the round's value (a comprehension is built as
 * a collecting loop of this kind), and a body ending in a spread (`...`) has one holding the
 * run. A loop whose value is delivered as a stream hands its positions out one at a time and
 * collects nothing. Each round the body then also produces one value per slot, and the loop
 * collects them into one array per slot, in round order. The node's value is (state_1, ...,
 * state_k, array_1, ..., array_s): the state components first, so a consumer that does not care
 * about the tape can read the state at its usual position. The payload's collectionCount is s;
 * the element type of slot c is the c-th trailing component of the body region's result tuple;
 * and the node's value type is the tuple that names both. The count is explicit because the
 * state type alone cannot tell e.g. k = 2 from k = 1 plus a collection slot of the same type.
 *
 * Semantics: s = (a1, ..., ak); each round: [While, ForWhile] if !c(s) stop; [For, ForWhile]
 * if no element is left stop, else x = the next element; v = b([x,] s), which is the next state
 * (the k-tuple) followed by the s collected values; s = the first k of v; the collected values
 * are appended to their arrays. The rounds run strictly one after the other; each is one
 * activation of the condition region and one of the body region, in the frame of the graph.
 *
 * Ownership. A LoopView is a view of one graph in either form: a frozen graph or the draft a
 * builder holds. It holds the read-only face of that graph (`camel::graph::GraphView`) and the
 * node, and is valid as long as the graph it was made in is -- the view keeps the adapter it
 * built for the graph, not the graph itself (camel/runtime/graph.h, draft.h). The condition and
 * the body are regions of that graph; nodes are named by their ids (gc_node_ref_t), types by Type
 * pointers.
 */

#pragma once

#include "camel/core/loop_kind.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace camel::runtime {

using camel::core::LoopKind;

class GraphDraft;

/// Where a loop's values sit: its k state values first, then its s collection slots. A loop's
/// value and its body's per-round result put them in the same places, so both are answered here
/// rather than by each reader adding the offset itself (docs/design/structures/repetition.cn.md,
/// section 6).
///
/// A plain value with no pointer in it: the executors and the plan keep a copy beside the numbers
/// they already hold, so an answer is a copy of a record and never a call back into a graph.
struct LoopLayout {
    size_t stateCount      = 0; // k
    size_t collectionCount = 0; // s
    /// The collection slots the masks speak about: the plan fills the masks below only for a loop
    /// with at most this many slots (`collectionReaders`, `ExecPlan`), and a loop with more is not
    /// marked at all -- the masks stay 0, so every round is kept in every slot and the loop is
    /// correct, only larger. One number, read by the plan that fills the masks and by the readers
    /// that act on them.
    static constexpr std::size_t kMarkedCollections = 8;
    /// Which collection slots nothing reads: bit `c` is set when the program reads slot `c`'s value
    /// nowhere, so the rounds are not stored and the loop hands out the empty array it started the
    /// slot with (docs/reference/repetition.cn.md 2.1: what nobody reads is not kept).
    /// The plan decides it from the frozen graph, where every reader the program has is in it.
    /// Reading a *state* member says nothing about a collection slot, so it is not a reader of one.
    /// A slot read only at its end is not in this mask: it is read, so what it keeps is the
    /// question `lastOnlyCollections` answers.
    uint64_t unreadCollections = 0;
    /// Which collection slots are read only as one cell can answer them: bit `c` is set when every
    /// reader of slot `c` asks the emptiness of the array or its last element and nothing else
    /// (`OperShape::LastElement` or `OperShape::Emptiness`). One cell then answers for every round
    /// -- the last round's value -- because the only questions left are "is it empty" and "what is
    /// its last element" (docs/reference/repetition.cn.md 2.1).
    /// A slot read with `OperShape::LengthOnly` is NOT marked here: its answer is the number of
    /// rounds the array holds, and one cell would answer 1; it is `lengthOnlyCollections` instead.
    /// A slot whose round hands out a run is not marked either (the body region's record says which
    /// kind of exit the round makes, `GCRegionExit`), and a loop with more than
    /// `kMarkedCollections` slots is not marked at all.
    uint64_t lastOnlyCollections = 0;
    /// Which collection slots are read only for their length: bit `c` is set when every reader of
    /// slot `c` asks `OperShape::LengthOnly` and nothing else. The number of rounds answers that
    /// reader, so a lowering need not keep the rounds at all; a slot whose round hands out a run,
    /// or a loop with more than `kMarkedCollections` slots, is not marked. The masks state what
    /// the program reads; a reader that does not use this answer still keeps every round and
    /// answers the same.
    uint64_t lengthOnlyCollections = 0;

    /// k + s: the number of components of a value that wraps its state.
    size_t valueComponentCount() const { return stateCount + collectionCount; }
    /// The index of the j-th state value in the layout.
    size_t stateValueIndex(size_t j) const { return j; }
    /// The index of the array collected by slot c.
    size_t collectionValueIndex(size_t c) const { return stateCount + c; }
    /// The index of the j-th state value in the body's per-round result.
    size_t bodyStateResultIndex(size_t j) const { return j; }
    /// The index of the c-th collected value in the body's per-round result.
    size_t bodyCollectionResultIndex(size_t c) const { return stateCount + c; }
};

class LoopView {
  public:
    /// The LOOP node `node` of a frozen graph, and of the draft a builder holds; asserts that the
    /// node is one. Each builds the adapter the view reads (`FrozenGraphAdapter`,
    /// `DraftGraphAdapter`) and keeps it: the answers below are spans and ids of that graph, so the
    /// adapter has to outlive the view.
    LoopView(const GCGraph &graph, gc_node_ref_t node);
    LoopView(const GraphDraft &draft, gc_node_ref_t node);
    /// The node of a graph already read through a view: the caller keeps the adapter alive.
    explicit LoopView(const camel::graph::GraphView &view, gc_node_ref_t node);

    gc_node_ref_t node() const { return node_; }

    LoopKind kind() const { return kind_; }
    /// k, the number of values of the state.
    size_t stateCount() const { return stateCount_; }
    /// The type of the j-th value of the state (the type of the body graph's j-th state port).
    camel::core::type::Type *stateType(size_t j) const;
    /// s, the number of typed values the loop collects into arrays each round: 0 for a loop that
    /// collects nothing (one that keeps only its last state, or hands its positions out as a
    /// stream); the source gives the slots of a loop that hands out a sequence (see above), and a
    /// graph producer may give the node slots too.
    size_t collectionCount() const { return collectionCount_; }
    /// True when the loop's value is a tuple: k > 1, or the loop collects (k + s components).
    bool valueIsTuple() const { return stateCount_ > 1 || collectionCount_ > 0; }
    /// The type of the loop's value: the state type when k = 1 and s = 0; otherwise the tuple
    /// (state_0, ..., state_{k-1}, array_0, ..., array_{s-1}).
    camel::core::type::Type *valueType() const;
    /// k + s: the number of components of the loop's value when valueIsTuple().
    size_t valueComponentCount() const { return layout_.valueComponentCount(); }
    /// The layout those two counts describe, at the places a value and a body result put them.
    LoopLayout layout() const { return layout_; }
    /// The index of the j-th state value in the loop's value tuple.
    size_t stateValueIndex(size_t j) const { return layout_.stateValueIndex(j); }
    /// The index of the array collected by slot c in the loop's value tuple.
    size_t collectionValueIndex(size_t c) const { return layout_.collectionValueIndex(c); }
    /// Slot c's array type (an ArrayType) and the type of the values it holds.
    camel::core::type::Type *collectionArrayType(size_t c) const;
    camel::core::type::Type *collectionElemType(size_t c) const;

    // ---- Inputs of the LOOP node (in the graph it is written in) ----

    /// For, ForWhile: the array iterated over (Norm input 0).
    std::optional<gc_node_ref_t> iterable() const;
    /// The first value of the j-th value of the state: the Norm input after the iterable and,
    /// when the space is several sequences with a stream, after the rounds' upper bound.
    gc_node_ref_t initialState(size_t j) const;

    // ---- The two regions ----

    /// While, ForWhile: the condition region; 0 for For.
    uint32_t condRegion() const { return condRegion_; }
    uint32_t bodyRegion() const { return bodyRegion_; }

    // ---- What the regions hold and read ----

    /// The Port node, of type int64, whose slot a back end counts the rounds of the loop in (the
    /// last With input of the node).
    gc_node_ref_t roundPort() const { return view_.inputs(node_, camel::graph::PortGroup::Context).back(); }
    /// The nodes of the condition and of the body region, the regions inside them included, and
    /// the round port, in node order.
    std::vector<gc_node_ref_t> regionNodes() const;
    /// The nodes outside the two regions that nodes inside them read, in the order they are first
    /// read: besides the round's ports (the element and the state), what a round uses and what a
    /// consumer that lifts the loop into another representation has to pass in.
    ///
    /// A constant is not a capture. A node whose value is known at build time -- a `DATA` of the
    /// static area (a literal, a folded literal, a static value the builder materialized) or any
    /// node the graph marks `constant` -- is evaluated where it is read, in place, so it is left
    /// out unless `constants` asks for it. A value that is merely loop-invariant (a parameter, a
    /// module value read through a capture port, a variable's cell) is not constant and stays an
    /// input (design principles 4.3).
    std::vector<gc_node_ref_t> externalInputs(bool constants = false) const;

    // ---- Correspondence between the node and the ports of its regions ----

    /// The condition region's j-th port (the j-th value of the state).
    gc_node_ref_t condStateParam(size_t j) const;
    /// For, ForWhile: the body region's first port, the element of the round.
    std::optional<gc_node_ref_t> bodyElementParam() const;
    /// The body region's port of the j-th value of the state. For a space of several sequences with
    /// a stream, it follows the round's number and one port per stream component.
    gc_node_ref_t bodyStateParam(size_t j) const;

    // ---- The next state and the collected values ----

    /// The body's result node: the next state, followed by the s collected values when the loop
    /// collects (so a tuple whenever valueIsTuple(); otherwise the state itself when k = 1). It
    /// is the value the result of the body region forwards.
    gc_node_ref_t nextState() const;
    /// The c-th value the body gives this round for a slot the loop already collects: the value the
    /// body's result writes at place `bodyCollectionResultIndex(c)`, read the way the state values
    /// beside it are. It is what a producer that adds slots after the ones a loop has keeps in
    /// place, so the slots already collected and the new ones follow one order. Invalid for a loop
    /// that does not collect, and for `c` past the slots it has.
    gc_node_ref_t collectionSlotValue(size_t c) const;
    /// The node the body (condition) ends in: nextState(), or a GATE in front of it that orders
    /// the value after the statements of the body.
    gc_node_ref_t bodyResult() const;
    gc_node_ref_t condResult() const;
    /// The type of the body graph's result: the state type when it does not collect, the
    /// (state_0, ..., state_{k-1}, elem_0, ..., elem_{s-1}) tuple when it does.
    camel::core::type::Type *bodyResultType() const;

  private:
    /// The facts every constructor takes from the graph: that the node is a LOOP, the form it
    /// declares, the two parts it owns, and how many values of state it has.
    void adopt();

    // Declared before the view it holds: the adapter is what the view reads, so it is built first
    // and destroyed last (`view_` binds into it).
    std::unique_ptr<camel::graph::GraphView> owned_;
    const camel::graph::GraphView &view_;
    gc_node_ref_t node_;
    // `adopt()`, which every constructor calls before the view answers anything, writes these from
    // the node; the initializers are here because the declaration is where a reader looks for what
    // a member is before any graph has been read, and `While` is the enum's zero.
    LoopKind kind_          = LoopKind::While;
    size_t stateCount_      = 0;
    size_t collectionCount_ = 0;
    // Where the state begins in the node's Norm inputs and in the body region's ports: the upper
    // bound a space of several sequences with a stream links after the space, and the round's
    // number and stream component ports the body takes before the state, are not values of it.
    size_t stateInputOffset_ = 0;
    size_t bodyStateOffset_  = 0;
    uint32_t condRegion_ = 0;
    uint32_t bodyRegion_ = 0;
    // The two counts above, in the form a reader takes a place out of. `adopt()` writes the three
    // together, so the layout cannot say anything the node did not.
    LoopLayout layout_;
};

/// The LOOP node `node` of a frozen graph, and of the draft a builder holds (asserts that it is
/// one).
inline LoopView loopOf(const GCGraph &graph, gc_node_ref_t node) { return LoopView(graph, node); }
inline LoopView loopOf(const GraphDraft &draft, gc_node_ref_t node) { return LoopView(draft, node); }

/// Reads component `index` of a finished loop's value (the layout LoopView describes): the value
/// itself for a loop that does not wrap it, else the tuple's component. One place so consumers
/// such as autodiff never re-derive the layout.
slot_t loopValueComponent(const LoopView &loop, slot_t value, size_t index);
/// The j-th state value of a finished loop, and the array collected by slot c.
slot_t loopStateValue(const LoopView &loop, slot_t value, size_t j);
slot_t loopCollectedValue(const LoopView &loop, slot_t value, size_t c);

/// Checks the LOOP node `node` of `graph` against its graphs and throws std::runtime_error with
/// what is wrong (docs/design/graph-model/model.cn.md I13; op-semantics I18, I19): the condition
/// graph has the k state ports and returns bool; the body graph has (the element and) the k state
/// ports and returns the state; both have the same capture ports, as many as the node has With
/// inputs, of the same types; each first value can be assigned to its state; the element port has
/// the iterated array's element type. I20 holds by construction (EffectSummary is computed from the
/// nodes).
void validateRuntimeLoopInterface(const Program &program, const GCGraph *graph, gc_node_ref_t node);

/// Gives up the in-place write of a loop body's array state: every update in `body` (the nodes of
/// its region `region`, when the body is one) that is the form a loop owns its state with (design
/// principles 3.5: `:struct/append_arr_owned`, or the in-place form of an operator) becomes its
/// copying form, and the count is returned.
///
/// A party that needs the loop's tape (its collection slots) calls this first: an in-place loop
/// appends into one array, so every tape entry would be the same final array. This is a
/// fallback, never a refusal — the program is legal in both forms — and it changes neither the
/// loop's value nor its derivatives, only the allocations per round.
size_t fallBackToCopyingUpdates(GraphDraft &body, uint32_t region = 0);

} // namespace camel::runtime
