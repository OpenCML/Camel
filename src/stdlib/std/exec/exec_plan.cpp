// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Computation of the execution plan of a graph version (camel/runtime/exec_plan.h).
 */

#include "camel/runtime/exec_plan.h"
#include "camel/core/mm.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/exec_plan_store.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/storage_reuse.h"
#include "camel/runtime/terminal_readers.h"

#include "camel/execute/fork_points.h"

#include "camel/core/context/frame.h"
#include "camel/core/context/unreturned_copies.h"
#include "camel/core/error/fault_state.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/ref.h"

#include "camel/execute/fault_inputs.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/observer.h"
#include "camel/execute/shaped_operators.h"
#include "camel/facts/arrangeable.h"
#include "camel/facts/control_regions.h"
#include "camel/facts/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/profile.h"
#include "camel/runtime/control_regions.h"
#include "camel/utils/type.h"
#include "runtime/graph_build.h"
#include "slot_rows_internal.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <format>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>

namespace camel::runtime {

namespace {

/// The face a reader asks about the graph's **content** (`graph/graph_view.h`): a node's kind, its
/// ports, its users, the operator it names, the type of its value, the region it is in. What the
/// plan is about -- the runtime slot a node writes (`dataIndex`, section 13) and the execution plan
/// itself -- is not on that face, and the functions below that need one keep the representation for
/// it while asking the face for everything else.
using View     = camel::graph::GraphView;
using ViewKind = camel::graph::NodeKind;

gc_data_idx_t dataIndexOf(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    ASSERT(node != nullptr, "Execution plan node lookup resolved to null.");
    return node->dataIndex;
}

/// One bound of the pair of integers that is the sequence of a loop that iterates an interval
/// (`camel::core::LoopIterableForm::Interval`): the bound's integer, and where the plan reads it
/// (ExecLoop::IntervalBound).
using IntervalBound = ExecLoop::IntervalBound;

/// The bound a node of the pair stands for. A bound the graph computes is the slot the node
/// writes; one nothing computes -- the constant the front end wrote, or the constant a pass folded
/// a computation into -- is the value itself, which the plan reads without a frame slot.
IntervalBound boundOf(const GCGraph &graph, gc_node_ref_t ref) {
    const View &view                    = graph.view();
    const camel::core::type::Type *type = view.typeOf(ref);
    if (view.kindOf(ref) == ViewKind::Data && type != nullptr &&
        type->code() == camel::core::type::TypeCode::Int64) {
        // The two halves of a DATA node's one field (`dataIndex`) are two questions: a negative
        // value indexes the static area, which is the graph's content, and the face answers the
        // *value* at it (`constantOf`) without handing the array out (graph_view.h says why). A
        // slot nothing writes (NullSlot) is not a bound, which is what the index test said before.
        const std::optional<::slot_t> constant = view.constantOf(ref);
        if (constant.has_value() && *constant != NullSlot) {
            return IntervalBound{
                .slot       = 0,
                .value      = camel::core::rtdata::fromSlot<int64_t>(*constant),
                .isConstant = true};
        }
    }
    // The other half, a non-negative `dataIndex`, is the runtime slot: section 13's, and not on the
    // face.
    return IntervalBound{.slot = dataIndexOf(graph, ref), .value = 0, .isConstant = false};
}

/// The two bounds of the interval, in order: the pair is a value, so the construction the front end
/// builds for `for i in a..b` and the constant holding the same two integers (a pass may fold the
/// pair) are read alike (GCGraph::intervalBoundsOf, intervalPairValuesOf). Nothing when `ref` is
/// not such a pair.
std::optional<std::pair<IntervalBound, IntervalBound>>
intervalBoundsOf(const GCGraph &graph, gc_node_ref_t ref) {
    if (const auto pair = graph.intervalBoundsOf(ref)) {
        return std::pair{boundOf(graph, pair->first), boundOf(graph, pair->second)};
    }
    if (const auto values = graph.intervalPairValuesOf(ref)) {
        return std::pair{
            IntervalBound{.slot = 0, .value = values->first, .isConstant = true},
            IntervalBound{.slot = 0, .value = values->second, .isConstant = true}};
    }
    return std::nullopt;
}

} // namespace

std::vector<ExecNode> ExecPlan::nodesOfTopo() const {
    const size_t count = topo.size();
    std::vector<ExecNode> nodes(count);
    for (size_t idx = 0; idx < count; ++idx) {
        const gc_node_ref_t ref = topo[idx];
        ExecNode &en            = nodes[idx];
        en.ref                  = ref;
        en.node                 = graph->node(ref);
        ASSERT(en.node != nullptr, "Execution plan node lookup resolved to null.");
        auto norm = graph->normInputsOf(ref);
        auto with = graph->withInputsOf(ref);
        if (step[idx] == ExecStep::BranchHead) {
            // The head reads the selector (the first normal input) and the values the cases
            // compare with.
            norm = norm.first(1);
        } else if (step[idx] == ExecStep::BranchMerge) {
            // The merge reads the value of each arm (the normal inputs after the selector).
            with = norm.subspan(1);
            norm = {};
        }
        en.norm      = norm.data();
        en.normCount = static_cast<uint32_t>(norm.size());
        en.with      = with.data();
        en.withCount = static_cast<uint32_t>(with.size());
        if (en.node->hasPayload()) {
            en.body = graph->nodePayloadBytes(ref).data();
        }
        if (graph->view().kindOf(ref) == camel::graph::NodeKind::Pick) {
            en.armCount = graph->armCountOf(ref);
        }
        en.shape = camel::runtime::inlineShapeOf(*graph, ref);
    }
    return nodes;
}

namespace {

/// How the loop `ref` reads its collection slots: a bit per slot in each of two masks, the answer
/// asked once here, where the loop node and the frozen graph are both in hand (every reader the
/// program has is in that graph).
///
/// `unread`: nothing reads the slot at all -- no non-member user of the loop's value (a reader of
/// the whole value, or of the sequence as a sequence), no user of a member read of that slot, and
/// the graph's exit does not take the value the function hands out. A member read of a *state*
/// member is not a reader of any collection slot and does not keep one: the rounds of the
/// collections are a different part of the value. A delivery read takes the loop's value itself,
/// not one member of it, so it keeps every round of every slot.
///
/// `lastOnly`: every reader of the slot can be answered by one cell -- it asks the emptiness
/// (`OperShape::Emptiness`) or takes the last element (`OperShape::LastElement`) and nothing else.
/// One cell is the value the last round produced, so it answers both, and one cell is all the slot
/// keeps. A reader that counts the elements (`OperShape::LengthOnly`) is not one of these: its
/// answer is the number of rounds the array holds, and one cell would answer 1 (
/// docs/reference/repetition.cn.md 2.1).
///
/// `lengthOnly`: every reader of the slot asks only its length. The number of rounds answers it,
/// so a lowering need not keep any round; a slot whose round hands out a run is not marked.
struct CollectionReaders {
    uint64_t unread     = 0;
    uint64_t lastOnly   = 0;
    uint64_t lengthOnly = 0;
};

CollectionReaders collectionReaders(
    const camel::graph::GraphView &view, const GCGraph &graph, camel::graph::NodeRef ref,
    size_t stateCount, size_t collectionCount, const CalleeGraphOf &calleeOf,
    const CalleeSequenceUseOf &sequenceUseOf) {
    CollectionReaders marks;
    if (collectionCount == 0 || collectionCount > camel::runtime::LoopLayout::kMarkedCollections) {
        return marks;
    }
    // 0: not a member read; 1: a member read of a state; 2 or more: the index+2 of a collection.
    const auto memberOf = [&](camel::graph::NodeRef node) -> std::optional<std::int64_t> {
        if (view.shapeOf(node) != camel::ops::OperShape::Access) {
            return std::nullopt;
        }
        const auto keys = view.inputs(node, camel::graph::PortGroup::Context);
        if (keys.empty()) {
            return std::nullopt;
        }
        const std::optional<slot_t> key = view.constantOf(keys.front());
        if (!key.has_value()) {
            return std::nullopt;
        }
        return camel::core::rtdata::fromSlot<std::int64_t>(*key);
    };
    // What a reader of the slot's array asks of it: nothing (`Nothing`); one cell, because the
    // answer is only where the sequence ends -- its last element or its emptiness (`EndOnly`);
    // the number of rounds (`CountOnly`); or the value itself (`Whole`). The masks below are what
    // the answer turns into: a slot read only by `EndOnly` readers keeps one cell, one read only
    // by `CountOnly` readers keeps a count, and one read by `Whole` readers keeps every round.
    // Readers of different kinds make it `Whole`.
    //
    // A reader can be a body-less operator or a call to a function whose body asks the same
    // question of its sequence parameter; the latter states it as the program fact
    // `core.sequenceUse`, asked through the caller's `sequenceUseOf`. A function that just passes
    // the sequence on, or asks only its first element or its count, is not known to be answerable
    // by one cell here, so it keeps the whole sequence. The call must take the slot as its first
    // ordinary input (a sequence parameter is the first); as any other argument it is a whole use.
    //
    // This is not the set of readers that read no element -- a read of the length reads none and
    // answers a number rather than a value -- so it is stated apart from
    // `camel/runtime/core_facts.h#readsOnlyTheEndOf`, which asks whether a reader needs an element
    // of the value. Two questions, two lists: a shape added to one is judged for the other by hand.
    enum Reading : uint8_t { Nothing = 0, EndOnly = 1, CountOnly = 2, Whole = 3 };
    std::vector<uint8_t> reading(collectionCount, Nothing);
    const auto readingOf = [&](camel::graph::NodeRef slotValue) -> uint8_t {
        bool read       = false;
        bool endOnly    = false;
        bool countOnly  = false;
        bool whole      = false;
        for (const auto group :
             {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
            for (const camel::graph::NodeRef inner : view.users(slotValue, group)) {
                read                              = true;
                const camel::graph::NodeKind kind = view.kindOf(inner);
                if (kind == camel::graph::NodeKind::Func || kind == camel::graph::NodeKind::Call) {
                    const auto norm       = view.inputs(inner, camel::graph::PortGroup::Normal);
                    const GCGraph *callee = calleeOf ? calleeOf(graph, inner) : nullptr;
                    const camel::core::SequenceUse use = callee != nullptr && sequenceUseOf
                                                             ? sequenceUseOf(*callee)
                                                             : camel::core::SequenceUse::None;
                    if (!norm.empty() && norm.front() == slotValue &&
                        (use == camel::core::SequenceUse::Last ||
                         use == camel::core::SequenceUse::LastOr)) {
                        endOnly = true;
                    } else {
                        whole = true;
                    }
                    continue;
                }
                const camel::ops::OperShape shape = view.shapeOf(inner);
                if (shape == camel::ops::OperShape::LastElement ||
                    shape == camel::ops::OperShape::Emptiness) {
                    endOnly = true;
                } else if (shape == camel::ops::OperShape::LengthOnly) {
                    countOnly = true;
                } else {
                    whole = true;
                }
            }
        }
        if (!read) {
            return Nothing;
        }
        if (whole || (endOnly && countOnly)) {
            return Whole;
        }
        return countOnly ? CountOnly : EndOnly;
    };
    const auto mergeReading = [](uint8_t was, uint8_t now) -> uint8_t {
        if (was == now || now == Nothing) {
            return was;
        }
        if (was == Nothing) {
            return now;
        }
        return Whole;
    };
    for (const auto group : {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
        for (const camel::graph::NodeRef user : view.users(ref, group)) {
            const std::optional<std::int64_t> member = memberOf(user);
            if (!member.has_value()) {
                return marks; // the value itself is read: every round of every slot is kept
            }
            if (*member < static_cast<std::int64_t>(stateCount)) {
                continue; // a state member: it says nothing about the collections
            }
            const size_t slot = static_cast<size_t>(*member) - stateCount;
            if (slot >= collectionCount) {
                return marks; // a member this layout does not name: keep everything rather than
                              // guess
            }
            reading[slot] = mergeReading(reading[slot], readingOf(user));
        }
    }
    // An exit that is itself an end-only reader consumes the collection member it reads; it does
    // not hand that member out. The member read is the reader's first ordinary input, and the
    // reader's answer is the element or the default, never the sequence (`sequenceUse` of the
    // callee, or the operator shape for a body-less reader). Only an exit input that is not
    // consumed this way is a member the function hands out.
    const auto consumedByExitReader = [&](camel::graph::NodeRef exitNode,
                                          camel::graph::NodeRef memberRead) -> bool {
        const std::span<const camel::graph::NodeRef> norm =
            view.inputs(exitNode, camel::graph::PortGroup::Normal);
        if (norm.empty() || norm.front() != memberRead) {
            return false;
        }
        const camel::graph::NodeKind kind = view.kindOf(exitNode);
        if (kind == camel::graph::NodeKind::Func || kind == camel::graph::NodeKind::Call) {
            const GCGraph *callee              = calleeOf ? calleeOf(graph, exitNode) : nullptr;
            const camel::core::SequenceUse use = callee != nullptr && sequenceUseOf
                                                     ? sequenceUseOf(*callee)
                                                     : camel::core::SequenceUse::None;
            return use == camel::core::SequenceUse::Last || use == camel::core::SequenceUse::LastOr;
        }
        const camel::ops::OperShape shape = view.shapeOf(exitNode);
        return shape == camel::ops::OperShape::LastElement ||
               shape == camel::ops::OperShape::Emptiness;
    };
    const camel::runtime::gc_node_ref_t exit = graph.exitNodeRef();
    if (exit != camel::runtime::kInvalidNodeRef) {
        const auto exitRef = static_cast<camel::graph::NodeRef>(exit);
        // The exit taking the loop's value is not the same question as which member of that value
        // the program is handed: a collecting loop's value is the tuple of its states and its
        // collection slots, and what says which of them the exit hands out is the same member read
        // `memberOf` answers for every other reader above -- the operator's shape and its constant
        // place -- and not the exit's type. A type that coincides with one state member's does not
        // make a read of another member a read of that state. A state member handed out keeps no
        // round; any other member, or no member at all (the whole value read), keeps every round.
        // The rule only ever narrows what is kept: a value whose members nobody names is not
        // guessed to be unread.
        // What keeps a misread out of this branch is not `matches == 1`:
        // `exec_plan.cpp#collectionReaders` turns down any reader that is not a member read and
        // keeps every round, and `builder_control.cpp#accessedPartOf` requires the value type of a
        // member read to be the type of the member it reads. `matches == 1` only declines to narrow
        // when two members share a type -- it narrows less, it does not misread.
        const std::optional<std::int64_t> handedOut = memberOf(exitRef);
        for (const auto group :
             {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
            for (const camel::graph::NodeRef into : view.inputs(exitRef, group)) {
                if (into == ref) {
                    if (!handedOut.has_value() ||
                        *handedOut >= static_cast<std::int64_t>(stateCount)) {
                        return marks; // the value itself is handed out: every round is kept
                    }
                    continue;
                }
                const std::optional<std::int64_t> member = memberOf(into);
                if (member.has_value() && *member >= static_cast<std::int64_t>(stateCount) &&
                    !consumedByExitReader(exitRef, into)) {
                    return marks; // the exit takes a collected member: it is read
                }
            }
        }
    }
    for (size_t c = 0; c < collectionCount; ++c) {
        if (reading[c] == Nothing) {
            marks.unread |= (uint64_t{1} << c);
        } else if (reading[c] == EndOnly) {
            marks.lastOnly |= (uint64_t{1} << c);
        } else if (reading[c] == CountOnly) {
            marks.lengthOnly |= (uint64_t{1} << c);
        }
    }
    return marks;
}

/// The value behind the GATEs that order it after statements is `camel::runtime::valueBehindGates`:
/// the first ordinary input, then the first context input, then nothing (camel/runtime/graph.h).
/// The walk has no step guard, because a graph is acyclic.
using camel::runtime::valueBehindGates;

/// Whether the value of `node` is read only by the node at `reader` (one reference, the reader's):
/// a value nothing else reads can be left unmade. It asks the face only (`inputs`): the two runs of
/// a node's input table are `inputs(Normal)` and `inputs(Context)`.
bool readOnlyBy(
    const View &graph, std::span<const gc_node_ref_t> live, gc_node_ref_t node,
    gc_node_ref_t reader) {
    size_t seen = 0;
    for (gc_node_ref_t at : live) {
        for (gc_node_ref_t input : graph.inputs(at, camel::graph::PortGroup::Normal)) {
            if (input == node && ++seen > 1) {
                return false;
            }
        }
        for (gc_node_ref_t input : graph.inputs(at, camel::graph::PortGroup::Context)) {
            if (input == node && ++seen > 1) {
                return false;
            }
        }
    }
    // The one reference is the reader's own with input (the region's result).
    for (gc_node_ref_t input : graph.inputs(reader, camel::graph::PortGroup::Context)) {
        if (input == node) {
            return true;
        }
    }
    return false;
}

/// Whether the value of `node` is read only by the node at `reader`, as one of its ordinary
/// inputs: a value a construction takes as an operand and nothing else reads. `readOnlyBy` asks the
/// same of a value the reader takes as its region result (a context input); this is the operand's
/// half, and both count the same way (every reference in the plan is that one reference).
bool readOnlyByOperand(
    const View &graph, std::span<const gc_node_ref_t> live, gc_node_ref_t node,
    gc_node_ref_t reader) {
    size_t seen = 0;
    for (gc_node_ref_t at : live) {
        for (gc_node_ref_t input : graph.inputs(at, camel::graph::PortGroup::Normal)) {
            if (input == node && ++seen > 1) {
                return false;
            }
        }
        for (gc_node_ref_t input : graph.inputs(at, camel::graph::PortGroup::Context)) {
            if (input == node && ++seen > 1) {
                return false;
            }
        }
    }
    if (seen != 1) {
        return false;
    }
    for (gc_node_ref_t input : graph.inputs(reader, camel::graph::PortGroup::Normal)) {
        if (input == node) {
            return true;
        }
    }
    return false;
}

/// The tuple a loop's state is wrapped in, read from the type its node writes.
///
/// A repetition that collects its rounds, and one that wraps the state without delivering it,
/// writes the tuple itself. One whose own value is a stream writes the stream: its positions are
/// the states the head declares (a subset of the loop's state when the body writes a carried
/// `var`), while its terminal is the whole state. The state tuple is therefore the stream's
/// terminal for a delivering loop that hands out one value a round, and its element for a
/// delivered round that hands out a run (the body's run and state, as before). `nullptr` for a
/// node that writes anything else: there is no state tuple to plan against, and a reader that
/// took one out of a type that is not a tuple would be reading another type's bytes.
const camel::core::type::TupleType *
stateTupleOf(const camel::core::type::Type *type, bool terminal = false) {
    if (type == nullptr) {
        return nullptr;
    }
    if (type->code() == camel::core::type::TypeCode::Stream) {
        const auto *stream = static_cast<const camel::core::type::StreamType *>(type);
        type               = terminal ? stream->terminalType() : stream->elemType();
        if (type == nullptr) {
            return nullptr;
        }
    }
    if (type->code() != camel::core::type::TypeCode::Tuple) {
        return nullptr;
    }
    return static_cast<const camel::core::type::TupleType *>(type);
}

/// Plans a loop of several values of state as its k components (ExecLoop::stateComponents): the
/// body ends in a tuple construction whose only reader is the LOOP node, and every component is a
/// value a node of the body writes. Then the construction is not run (plan.elidedAt) and the state
/// lives in the body's own slots: the tuple that is the loop's value was made once, when the loop
/// started.
///
/// The question this asks is about the *body*: is the tuple it returns an artefact of the state
/// being several values (design principles 4.3) or a value in its own right? Only when nothing
/// but the loop reads it, and every component is computed inside the body (not a port and not a
/// captured value: the state is written into those slots every round), is it the former.
///
/// A loop that keeps only the last round's entry of a collection
/// (`LoopLayout::lastOnlyCollections`) is planned the same way when every entry is a state
/// component itself or the tuple of the first d components (the body's value of a `for` whose head
/// declares the state): the round's result is the state's k components and the entries after them,
/// both its construction and the entry tuple's are artefacts of the state being several values --
/// the entry is the last state made into a value when the loop leaves -- so both are elided and the
/// tape's one cell is written at the exit from the loop's value tuple (ExecLoop::lastOnlyEntryKind,
/// loop_frame.h `lastOnlyEntryOf`). A loop that collects more, delivers a collection, or hands out
/// a run per round is not one of these.
///
/// A repetition that delivers its rounds as a stream is planned the same way when its sequence is
/// read only for the last round or the count (the plan's sequence-use fact of every reader,
/// terminal_readers.h `loopDeliveredSequenceAsksLastOrCountWith`) and the positions are the state
/// the head declares: the tuple the body makes is the position each round hands out, and while any
/// round's tuple can be read it is the round's value rather than an artefact of the state being
/// several values. When `last`/`last_or` asks the last round alone and a count asks the round count
/// alone, no earlier round's tuple is read: the tuple is the state the loop leaves with, and the
/// loop's one value tuple, made when the loop starts and brought up to date from the components a
/// round writes, is the only one a round hands out. A reader of the first round reads a position
/// before the state the loop keeps, so such a sequence is none of these.
bool planStateComponents(
    const GCGraph &graph, const ControlRegions &regions, ExecPlan &plan, uint32_t bodyRegion,
    gc_node_ref_t loopRef, ExecLoop &loop, const CalleeGraphOf &calleeOf,
    const CalleeSequenceUseOf &sequenceUseOf) {
    const size_t states      = loop.stateCount;
    const size_t collections = loop.collectionCount;
    const size_t components  = states + collections;
    if (loop.terminalRecord || states < 2 || loop.valueType == nullptr ||
        loop.valueType->size() != components || loop.handsOutARun) {
        return false;
    }
    if (loop.delivers) {
        // A delivered sequence's positions are the state the round hands out: a loop that collects,
        // or whose positions expose only part of the state, hands out a value per round that is not
        // the state the loop keeps.
        if (collections != 0 || loop.positionCount != 0) {
            return false;
        }
        const camel::runtime::terminal_readers_detail::SequenceFactReader facts(sequenceUseOf);
        if (!camel::runtime::terminal_readers_detail::loopDeliveredSequenceAsksLastOrCountWith(
                graph,
                calleeOf,
                facts,
                loopRef)) {
            return false;
        }
    }
    // A loop that collects keeps the last round's entry alone in every collection slot: a slot
    // nothing reads or one read only for its length is not last-only, and a loop with more slots
    // than the layout marks is not marked at all.
    if (collections != 0) {
        if (collections > camel::runtime::LoopLayout::kMarkedCollections) {
            return false;
        }
        const uint64_t all = (uint64_t{1} << collections) - 1;
        if ((loop.layout.lastOnlyCollections & all) != all) {
            return false;
        }
    }
    const auto results = graph.view().inputs(loopRef, camel::graph::PortGroup::Context);
    ASSERT(!results.empty(), "A LOOP node has the result of its body region.");
    const gc_node_ref_t bodyValue = valueBehindGates(graph, results.front());
    const GCNode *fill            = graph.node(bodyValue);
    if (fill == nullptr || camel::execute::shapeOfOperation(graph, bodyValue) !=
                               camel::execute::OperShape::Construction) {
        return false;
    }
    const camel::core::type::Type *fillType = fill->dataType();
    if (fillType == nullptr || fillType->code() != camel::core::type::TypeCode::Tuple) {
        return false;
    }
    const auto *fillTupleType = static_cast<const camel::core::type::TupleType *>(fillType);
    if (fillTupleType->size() != components) {
        return false;
    }
    for (size_t j = 0; j < states; ++j) {
        const camel::core::type::Type *component = fillTupleType->typeAt(j);
        if (component == nullptr || component != loop.valueType->typeAt(j)) {
            return false;
        }
    }
    // The entry of a collection slot c is the element type of the array the loop's value holds
    // there: the round's collected value has that type, and the tape holds it.
    std::vector<const camel::core::type::Type *> entryTypes(collections, nullptr);
    for (size_t c = 0; c < collections; ++c) {
        const camel::core::type::Type *valueType = loop.valueType->typeAt(states + c);
        if (valueType == nullptr || valueType->code() != camel::core::type::TypeCode::Array) {
            return false;
        }
        const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(valueType);
        entryTypes[c]         = arrayType->elemType();
        if (entryTypes[c] == nullptr || fillTupleType->typeAt(states + c) != entryTypes[c]) {
            return false;
        }
    }
    // The template of the construction is a constant: the tuple is made from it, so it holds no
    // value of the body's.
    const auto made = camel::runtime::fillPayloadOf(graph, bodyValue);
    if (!made.has_value()) {
        return false;
    }
    const GCNode *source = graph.node(made->tmpl);
    // A removed place is not a Data record, and the view answers Data for it; the conjunction
    // keeps that record's answer the one it had (false here) instead of reading it as a constant.
    if (source == nullptr || !(graph.view().contains(made->tmpl) &&
                               graph.view().kindOf(made->tmpl) == camel::graph::NodeKind::Data)) {
        return false;
    }
    if (made->slots.size() != components || made->values.size() != components) {
        return false;
    }
    if (!readOnlyBy(graph.view(), plan.topo, bodyValue, loopRef)) {
        return false;
    }
    // Every component is a value the body computes in a slot of its own: not a port (the state is
    // written into the ports every round) and not a constant of the static area.
    std::vector<gc_data_idx_t> stateSlots(states, 0);
    std::vector<gc_node_ref_t> stateNodes(states, kInvalidNodeRef);
    std::vector<gc_node_ref_t> entryNodes(collections, kInvalidNodeRef);
    for (size_t i = 0; i < components; ++i) {
        const size_t component    = static_cast<size_t>(made->slots[i]);
        const gc_node_ref_t input = made->values[i];
        const GCNode *node        = graph.node(input);
        if (component >= components || node == nullptr ||
            graph.view().kindOf(input) == camel::graph::NodeKind::Port || node->dataIndex == 0 ||
            !regions.within(regions.controlOf(input), bodyRegion)) {
            return false;
        }
        if (component < states) {
            if (stateSlots[component] != 0) {
                return false;
            }
            stateSlots[component] = node->dataIndex;
            stateNodes[component] = input;
        } else {
            if (entryNodes[component - states] != kInvalidNodeRef) {
                return false;
            }
            entryNodes[component - states] = input;
        }
    }
    for (gc_data_idx_t slot : stateSlots) {
        if (slot == 0) {
            return false;
        }
    }
    // The entry of a last-only collection is the last round's value, and the exit makes it again
    // from the state the loop keeps: the component itself when the round's value is that one
    // value, or the tuple of the first d components when it is the state tuple the head declares.
    // Nothing else is a value the loop's state still holds when it leaves.
    std::vector<gc_node_ref_t> elidedEntries;
    for (size_t c = 0; c < collections; ++c) {
        const gc_node_ref_t entry = entryNodes[c];
        if (entry == kInvalidNodeRef) {
            return false;
        }
        bool fromComponent = false;
        for (size_t j = 0; j < states; ++j) {
            if (stateNodes[j] != entry) {
                continue;
            }
            if (loop.valueType->typeAt(j) != entryTypes[c]) {
                return false;
            }
            loop.lastOnlyEntryKind[c]  = 1;
            loop.lastOnlyEntryField[c] = static_cast<uint8_t>(j);
            fromComponent              = true;
            break;
        }
        if (fromComponent) {
            continue;
        }
        // The body's value tuple: a construction of the first d state components, read only by the
        // round result. It is the state tuple a `for` declares, made again each round for the
        // tape's one cell; the exit makes it once.
        const GCNode *entryFill = graph.node(entry);
        if (entryFill == nullptr || camel::execute::shapeOfOperation(graph, entry) !=
                                        camel::execute::OperShape::Construction) {
            return false;
        }
        const camel::core::type::Type *entryFillType = entryFill->dataType();
        if (entryFillType == nullptr ||
            entryFillType->code() != camel::core::type::TypeCode::Tuple ||
            entryFillType != entryTypes[c]) {
            return false;
        }
        const auto *entryTupleType =
            static_cast<const camel::core::type::TupleType *>(entryFillType);
        const size_t fields = entryTupleType->size();
        if (fields == 0 || fields > states) {
            return false;
        }
        const auto entryMade = camel::runtime::fillPayloadOf(graph, entry);
        if (!entryMade.has_value() || entryMade->slots.size() != fields ||
            entryMade->values.size() != fields) {
            return false;
        }
        for (size_t f = 0; f < fields; ++f) {
            if (static_cast<size_t>(entryMade->slots[f]) != f ||
                entryMade->values[f] != stateNodes[f] || entryTupleType->typeAt(f) == nullptr ||
                entryTupleType->typeAt(f) != loop.valueType->typeAt(f)) {
                return false;
            }
        }
        if (!readOnlyByOperand(graph.view(), plan.topo, entry, bodyValue)) {
            return false;
        }
        loop.lastOnlyEntryKind[c]  = 2;
        loop.lastOnlyEntryField[c] = static_cast<uint8_t>(fields);
        elidedEntries.push_back(entry);
    }
    // Where the constructions are in the plan, so that a back end that walks the plan skips them.
    const auto topoOf = [&plan](gc_node_ref_t node) -> size_t {
        if (node >= plan.topoIndexByRef.size()) {
            return plan.topo.size();
        }
        const uint32_t at = plan.topoIndexByRef[node];
        return at == ExecPlan::kNotInPlan ? plan.topo.size() : static_cast<size_t>(at);
    };
    const size_t bodyTopo = topoOf(bodyValue);
    if (bodyTopo == plan.topo.size()) {
        return false;
    }
    for (gc_node_ref_t entry : elidedEntries) {
        if (topoOf(entry) == plan.topo.size()) {
            return false;
        }
    }
    if (plan.elidedAt.empty()) {
        plan.elidedAt.assign(plan.topo.size(), 0);
    }
    plan.elidedAt[bodyTopo] = 1;
    for (gc_node_ref_t entry : elidedEntries) {
        plan.elidedAt[topoOf(entry)] = 1;
    }
    loop.elidedFillNode   = bodyValue;
    loop.stateComponents  = true;
    loop.stateSlotsOffset = static_cast<uint32_t>(plan.loopSlots.size());
    for (gc_data_idx_t slot : stateSlots) {
        plan.loopSlots.push_back(slot);
    }
    return true;
}

/// The JOIN nodes of `graph`: their segment ranges in plan order, the slot each segment's result
/// is read from, and whether that segment hands out a run. A join is one piece of the plan like a
/// loop: its segments are the nodes its regions own, in the order of their indices, and the JOIN
/// node follows them.
void buildJoinTables(const GCGraph &graph, ExecPlan &plan) {
    const View &view = graph.view();
    std::optional<camel::runtime::ControlRegions> regions;
    for (uint32_t li = 0; li < plan.topo.size(); ++li) {
        const gc_node_ref_t ref = plan.topo[li];
        if (view.kindOf(ref) != camel::graph::NodeKind::Join) {
            continue;
        }
        if (!regions) {
            regions.emplace(graph);
        }
        ExecJoin join;
        join.position                     = li;
        join.slot                         = dataIndexOf(graph, ref);
        join.origin                       = view.originOf(ref);
        const std::vector<uint32_t> owned = view.regionsOwnedBy(ref);
        if (owned.empty()) {
            throw std::logic_error(
                "A JOIN node owns no segment: the literal that made it has no piece to run.");
        }
        for (const uint32_t region : owned) {
            const camel::graph::RegionRecord record = view.region(region);
            ExecJoinSegment segment;
            segment.begin = UINT32_MAX;
            segment.end   = 0;
            for (uint32_t at = 0; at < li; ++at) {
                const uint32_t control = regions->controlOf(plan.topo[at]);
                if (regions->within(control, region)) {
                    segment.begin = std::min(segment.begin, at);
                    segment.end   = std::max(segment.end, at + 1);
                }
            }
            if (record.result == kInvalidNodeRef) {
                throw std::logic_error("A JOIN segment has no result node.");
            }
            segment.resultSlot = dataIndexOf(graph, record.result);
            segment.spread     = record.exit == camel::graph::RegionExit::Spread;
            // A segment whose result the graph had already made (a parameter, a value computed
            // before the literal) owns no node of the plan: it is an empty range at the place the
            // segment stands, and its result comes from the captures below.
            const uint32_t resultControl = regions->controlOf(record.result);
            bool resultInside            = false;
            for (const uint32_t ownedRegion : owned) {
                if (regions->within(resultControl, ownedRegion)) {
                    resultInside = true;
                    break;
                }
            }
            if (!resultInside && segment.resultSlot != 0) {
                if (std::find(join.inputSlots.begin(), join.inputSlots.end(), segment.resultSlot) ==
                    join.inputSlots.end()) {
                    join.inputSlots.push_back(segment.resultSlot);
                }
            }
            join.segments.push_back(segment);
        }
        join.begin = UINT32_MAX;
        for (const ExecJoinSegment &segment : join.segments) {
            if (segment.begin != UINT32_MAX) {
                join.begin = std::min(join.begin, segment.begin);
            }
        }
        if (join.begin == UINT32_MAX) {
            join.begin = li;
        }
        // What the segments read from outside the join is what a recipe has to hold: a consumption
        // runs the segments in a frame of its own, where those values are not computed. Graph
        // parameters are put back too (`recipeParameterSlots`); a slot named twice is written
        // twice to the same value, which is harmless.
        for (uint32_t at = join.begin; at < li; ++at) {
            const gc_node_ref_t node = plan.topo[at];
            const uint32_t control   = regions->controlOf(node);
            bool inside              = false;
            for (const uint32_t segment : owned) {
                if (regions->within(control, segment)) {
                    inside = true;
                    break;
                }
            }
            if (!inside) {
                continue;
            }
            for (auto inputs : {graph.normInputsOf(node), graph.withInputsOf(node)}) {
                for (const gc_node_ref_t input : inputs) {
                    const uint32_t inputControl = regions->controlOf(input);
                    bool inputInside            = false;
                    for (const uint32_t segment : owned) {
                        if (regions->within(inputControl, segment)) {
                            inputInside = true;
                            break;
                        }
                    }
                    if (inputInside) {
                        continue;
                    }
                    const gc_data_idx_t slot = dataIndexOf(graph, input);
                    if (slot != 0 &&
                        std::find(join.inputSlots.begin(), join.inputSlots.end(), slot) ==
                            join.inputSlots.end()) {
                        join.inputSlots.push_back(slot);
                    }
                }
            }
        }
        // A JOIN nested in this one's segment runs in this join's recipe frame as well: what it
        // captures is read from that frame, so this join has to hold and carry those values too.
        // Its own `inputSlots` already name them, including anything a deeper JOIN needs.
        for (const ExecJoin &nested : plan.joins) {
            if (nested.position < join.begin || nested.position >= li) {
                continue;
            }
            for (const gc_data_idx_t slot : nested.inputSlots) {
                if (std::find(join.inputSlots.begin(), join.inputSlots.end(), slot) ==
                    join.inputSlots.end()) {
                    join.inputSlots.push_back(slot);
                }
            }
        }
        // A segment that hands its terminal to the next one holds a port gate with no data input
        // (`followed_by`): the join's runtime writes the terminal into that port's slot before the
        // next segment runs. A gate with an input is the builder's forwarding of a captured value,
        // not a terminal port, and belongs to `inputSlots` below.
        for (size_t k = 0; k < join.segments.size(); ++k) {
            const ExecJoinSegment &segment = join.segments[k];
            if (segment.begin == UINT32_MAX) {
                continue;
            }
            for (uint32_t at = segment.begin; at < segment.end; ++at) {
                const gc_node_ref_t node = plan.topo[at];
                if (view.kindOf(node) != camel::graph::NodeKind::Gate ||
                    !graph.normInputsOf(node).empty() || !graph.withInputsOf(node).empty()) {
                    continue;
                }
                if (regions->controlOf(node) != owned[k]) {
                    continue;
                }
                const gc_data_idx_t slot = dataIndexOf(graph, node);
                // The port is read by the segment after the one that hands the terminal out.
                if (slot != 0 && k + 1 < join.segments.size()) {
                    plan.joinTerminals.push_back(
                        {static_cast<uint32_t>(plan.joins.size()),
                         static_cast<uint32_t>(k + 1),
                         slot});
                }
            }
        }
        // The segments are the join's one piece of the order: the first starts where the join
        // starts, each next starts where the one before ended, and the JOIN node ends the last.
        uint32_t expected = join.begin;
        for (const ExecJoinSegment &segment : join.segments) {
            const uint32_t begin = segment.begin == UINT32_MAX ? expected : segment.begin;
            const uint32_t end   = segment.begin == UINT32_MAX ? expected : segment.end;
            if (begin != expected) {
                throw std::logic_error(
                    std::format(
                        "A JOIN's segments are not one contiguous range in the execution order: "
                        "the segment of join #{} at {} starts at {} where {} was expected.",
                        plan.joins.size(),
                        li,
                        begin,
                        expected));
            }
            expected = end;
        }
        if (expected != li) {
            throw std::logic_error(
                std::format(
                    "A JOIN's segments end at {} but its node stands at {} in the execution "
                    "order: a node outside the join sits between them.",
                    expected,
                    li));
        }
        plan.joins.push_back(std::move(join));
    }
}

/// The loops of `graph` that are regions of it: where their ranges are in the plan and which
/// slots a round reads and writes.
void buildLoopTables(
    const GCGraph &graph, ExecPlan &plan, const CalleeGraphOf &calleeOf = {},
    const CalleeSequenceUseOf &sequenceUseOf = {}) {
    const View &view = graph.view();
    struct Event {
        uint32_t position;
        uint32_t loopEnd;
        uint32_t code;
    };
    std::vector<Event> events;
    std::vector<uint32_t> guarded; // the repetitions that get a guard record
    std::optional<ControlRegions> regions;
    uint32_t streamLoops = 0; // the place of each stream-space loop in the frame's table
    // The frame is the graph's: after its value slots and its branch slots it holds, per loop
    // that collects, one slot per array the loop collects, in the order of the loops. The graph
    // places them (`frameTailOf`); the plan keeps the slot each loop's own begin at, counted in
    // the order of the nodes because the loops below are walked in the plan's order.
    const camel::runtime::FrameTail frameTail = camel::runtime::frameTailOf(graph);
    std::vector<gc_data_idx_t> collectionBegin(graph.nodeCount(), 0);
    {
        std::size_t next = frameTail.collectionBegin;
        for (gc_node_ref_t node = 0; node < graph.nodeCount(); ++node) {
            collectionBegin[node] = static_cast<gc_data_idx_t>(next);
            if (view.kindOf(node) == ViewKind::Loop) {
                const uint32_t held = view.loopFormOf(node).collectionCount;
                if (camel::runtime::loopValueHoldsCollectionSlots(view.typeOf(node), held)) {
                    next += held;
                }
            }
        }
    }
    for (uint32_t li = 0; li < plan.topo.size(); ++li) {
        const gc_node_ref_t ref = plan.topo[li];
        // A repetition is asked by the face: its kind, its form, the regions it owns and the ports
        // it reads are the view's answers (graph_view.h). Two kinds are repetitions this chain
        // runs -- a LOOP, which carries state, and an EACH, which has none.
        const ViewKind kind = view.kindOf(ref);
        const bool each     = kind == ViewKind::Each;
        if (kind != ViewKind::Loop && !each) {
            continue;
        }
        // A loop is its regions (design principles 4.3): a LOOP node without a body region is not
        // a loop this plan can run, and there is no other form for it to be. The two regions come
        // back from `regionsOwnedBy`, and which is which is on each region's own record; a region
        // the graph does not have is 0, as `loopRegionOf` answered one. An EACH owns a body and,
        // when its comprehension wrote an `if`, a condition.
        uint32_t condRegion   = 0;
        uint32_t filterRegion = 0;
        uint32_t bodyRegion   = 0;
        std::vector<uint32_t> keyRegions;
        std::vector<uint32_t> eachCondRegions;
        for (const camel::graph::RegionId owned : view.regionsOwnedBy(ref)) {
            const camel::graph::RegionRecord record = view.region(owned);
            if (record.kind == camel::graph::RegionKind::LoopCond ||
                record.kind == camel::graph::RegionKind::EachCond) {
                if (record.kind == camel::graph::RegionKind::EachCond) {
                    eachCondRegions.push_back(owned);
                }
                condRegion = owned;
            } else if (record.kind == camel::graph::RegionKind::LoopFilter) {
                filterRegion = owned;
            } else if (record.kind == camel::graph::RegionKind::LoopBody) {
                bodyRegion = owned;
            } else if (record.kind == camel::graph::RegionKind::EachBody) {
                bodyRegion = owned;
            } else if (record.kind == camel::graph::RegionKind::EachKey) {
                keyRegions.push_back(owned);
            }
        }
        if (bodyRegion == 0) {
            continue;
        }
        if (!regions) {
            regions.emplace(graph);
        }
        const bool keyed = each && !keyRegions.empty();
        ExecLoop loop;
        loop.position = li;
        if (each) {
            // An EACH: the record a LOOP uses, with no state and -- when its comprehension wrote an
            // `if` -- a condition region of its own, and the join its payload names. The rounds'
            // results fill the node's value instead of carrying it. `Arrived` is its own plan join:
            // it appends the kept results by arrival, while `Position` writes each at its round's
            // place and `Keep` appends by round order. A sequence read by `->first` stops at the
            // needed position by demand, so the plan needs no join of its own for that read.
            const EachJoin join = graph.eachBodyOf(ref).join;
            loop.join           = join == EachJoin::Arrived ? ExecLoop::Join::Arrived
                                  : join == EachJoin::Keep  ? ExecLoop::Join::Keep
                                                            : ExecLoop::Join::Position;
            loop.iterates = true;
            loop.hasCond  = condRegion != 0;
        } else {
            // The form of the loop is one record, not three accessors (LoopForm).
            const camel::graph::LoopForm form = view.loopFormOf(ref);
            loop.iterates                     = camel::core::loopHasIterable(form.kind);
            loop.hasCond                      = condRegion != 0;
            loop.hasFilter                    = filterRegion != 0;
            loop.collectionCount              = form.collectionCount;
        }
        const std::span<const gc_node_ref_t> norm =
            view.inputs(ref, camel::graph::PortGroup::Normal);
        if (keyed) {
            // A keyed EACH runs through the keyed route: its key and condition regions are its
            // own, and the generic per-round condition path is not used. The join stays the
            // regular collection; the key regions are what distinguish the construct.
            loop.keyed           = true;
            loop.join            = ExecLoop::Join::Position;
            loop.hasCond         = false;
            loop.hasFilter       = false;
            condRegion           = 0;
            filterRegion         = 0;
            loop.keyedResultType = view.typeOf(ref);
            for (const gc_node_ref_t source : norm) {
                const gc_node_ref_t behind          = valueBehindGates(graph, source);
                const camel::core::type::Type *type = view.typeOf(behind);
                ExecEachKeyedSource entry;
                entry.slot = dataIndexOf(graph, behind);
                entry.stream =
                    type != nullptr && type->code() == camel::core::type::TypeCode::Stream;
                if (type != nullptr) {
                    if (entry.stream) {
                        const auto *streamType =
                            dynamic_cast<const camel::core::type::StreamType *>(type);
                        entry.elementType =
                            streamType != nullptr ? streamType->elemType() : nullptr;
                    } else if (type->code() == camel::core::type::TypeCode::Array) {
                        const auto *arrayType =
                            dynamic_cast<const camel::core::type::ArrayType *>(type);
                        entry.elementType =
                            arrayType != nullptr ? arrayType->firstDimensionElement() : nullptr;
                    }
                }
                if (entry.elementType == nullptr) {
                    throw std::logic_error(
                        std::format(
                            "Runtime graph '{}' has a keyed EACH source that is neither an array "
                            "nor a stream at position {} ({}). This is a defect of the compiler, "
                            "not an error of the program.",
                            view.name(),
                            li,
                            view.originOf(ref)));
                }
                loop.keyedSources.push_back(entry);
            }
            const auto keyedKeyTypeOf = [&](uint32_t region) {
                return view.typeOf(view.region(region).result);
            };
            const auto addKeyedRegion = [&](uint32_t region, bool key) {
                ExecEachKeyedRegion entry;
                entry.resultSlot =
                    dataIndexOf(graph, valueBehindGates(graph, view.region(region).result));
                entry.portOffset = UINT32_MAX;
                if (key) {
                    loop.keyedKeys.push_back(entry);
                } else {
                    loop.keyedConds.push_back(entry);
                }
                return &(key ? loop.keyedKeys.back() : loop.keyedConds.back());
            };
            (void)keyedKeyTypeOf;
            for (uint32_t region : keyRegions) {
                addKeyedRegion(region, true);
            }
            for (uint32_t region : eachCondRegions) {
                addKeyedRegion(region, false);
            }
            if (!keyRegions.empty()) {
                loop.keyedKeyType = keyedKeyTypeOf(keyRegions.front());
            }
        }
        // A space written as several sequences, one of them a stream: its components are read each
        // on its own, so a stream component needs a consumption of its own -- a stream is pulled,
        // and two components pulled through one consumption would read each other's elements -- and
        // the shortest counted component is the rounds' upper bound, linked as the loop's second
        // normal input, after the space (builder_control.cpp). The EACH and the LOOP take the same
        // space, so this reading is the same for both; what differs is where the state begins.
        const camel::core::type::Type *spaceType =
            loop.iterates ? view.typeOf(valueBehindGates(graph, norm.front())) : nullptr;
        uint32_t streamFields = 0;
        if (spaceType != nullptr && spaceType->code() == camel::core::type::TypeCode::Tuple) {
            const auto *spaceTuple = dynamic_cast<const camel::core::type::TupleType *>(spaceType);
            if (spaceTuple != nullptr && !spaceTuple->isTagged()) {
                for (size_t field = 0; field < spaceTuple->size(); ++field) {
                    const camel::core::type::Type *fieldType = spaceTuple->typeAt(field);
                    if (fieldType != nullptr &&
                        fieldType->code() == camel::core::type::TypeCode::Stream) {
                        ++streamFields;
                    }
                }
            }
        }
        // A LOOP's state count and layout are the graph's answer for the same node, read once where
        // the node is in hand (`LoopView`): the bound a space of several sequences with a stream
        // links after the space, and the body's stream component ports, are not state. An EACH
        // carries no state and no collection slot: its rounds fill the node's value instead of
        // carrying one, so its record says so with the empty layout. The bound is the one input
        // the state count does not account for.
        const bool tuplePulls = !each && streamFields > 0;
        size_t capExtra       = 0;
        const GCNode *loopNode = graph.node(ref);
        loop.terminalRecord    = loopNode != nullptr && loopNode->isTerminalRecord();
        if (each) {
            loop.stateCount = 0;
            loop.layout     = camel::runtime::LoopLayout{0, 0};
        } else {
            const camel::runtime::LoopView loopView(graph, ref);
            loop.stateCount = static_cast<uint32_t>(loopView.stateCount());
            loop.layout     = loopView.layout();
            capExtra        = norm.size() - (loop.iterates ? 1 : 0) - loop.stateCount;
        }
        // Which region ends a round, and -- read here once, where the graph is in hand -- which
        // kind of exit the round makes: one value, or a run the value joins element by element (the
        // builder wrote the kind into that region's record, `GCRegionExit`). Both a LOOP and an
        // EACH keep it: an EACH of a spread body flattens the runs exactly as a LOOP does. The
        // driver reads the answer off this record; a round is the hot path and does not ask the
        // graph again for a fact its plan was built with.
        loop.bodyRegion   = bodyRegion;
        loop.handsOutARun = view.region(bodyRegion).exit == camel::graph::RegionExit::Spread;
        if (!each && loop.collectionCount != 0 && !loop.terminalRecord) {
            // How the collection slots are read is a question about storage, asked of the frozen
            // graph, where every reader is in it: the rounds of a slot with no reader are not
            // stored, a slot whose readers ask only the emptiness or the last element keeps one
            // cell, and a slot whose readers ask only its length keeps a count
            // (`LoopLayout::unreadCollections`, `lastOnlyCollections` and
            // `lengthOnlyCollections`; the driver's `takeLoopRound` reads the first two).
            const CollectionReaders readers = collectionReaders(
                view,
                graph,
                ref,
                loop.layout.stateCount,
                loop.layout.collectionCount,
                calleeOf,
                sequenceUseOf);
            loop.layout.unreadCollections = readers.unread;
            // A round that hands out a run puts a whole array in the slot's place, so the cell a
            // slot read only at its end would keep is the run and not its last element, and its
            // length is the run's length rather than the number of rounds: such a slot keeps every
            // element the rounds handed out (`LoopLayout::lastOnlyCollections` and
            // `LoopLayout::lengthOnlyCollections`).
            loop.layout.lastOnlyCollections   = loop.handsOutARun ? 0 : readers.lastOnly;
            loop.layout.lengthOnlyCollections = loop.handsOutARun ? 0 : readers.lengthOnly;
        }
        // The node's runtime slot is the plan's own subject (section 13), read as every other slot
        // in this file is; the type it writes is the face's answer.
        // What the construct hands the program says how it hands it over: a repetition whose own
        // value is a stream delivers its sequence a round at a time as the rounds make it, and one
        // whose value is an array collects the rounds before answering (`streams note 1.1`). The
        // reading is structural -- the type of the node -- so the record carries it and the graph
        // stores nothing.
        {
            const camel::core::type::Type *valueType = view.typeOf(ref);
            loop.delivers =
                valueType != nullptr && valueType->code() == camel::core::type::TypeCode::Stream;
        }
        if (loop.delivers) {
            // A delivering construct's own rounds are the producer segment; whether they can run
            // before the consumer asks is one question about the whole repetition, answered here
            // where the graph is in hand and read by a scheduler that prefetches (streams note
            // 2.3). A construct that is not known to be freely arrangeable stays pull-only.
            loop.producerMayRunFirst = camel::facts::nodeIsFreelyArrangeable(graph, ref);
        }
        loop.stateSlot = dataIndexOf(graph, ref);
        if (!each && (loop.stateCount > 1 || loop.collectionCount != 0)) {
            // The state layout a terminal-record loop keeps is its body's result type, not the
            // node's value type: that value is the record `(terminal, rounds)`, while the body's
            // result is still the state (and, for a collecting loop, the round's collection
            // values) the frames bind. The source loop's node type no longer names it. A
            // delivering loop's state is the terminal its stream names, while its positions are
            // the declared states.
            loop.valueType =
                loop.terminalRecord
                    ? stateTupleOf(view.typeOf(view.region(bodyRegion).result))
                    : stateTupleOf(view.typeOf(ref), loop.delivers && !loop.handsOutARun);
            if (loop.valueType == nullptr && loop.delivers && loop.handsOutARun) {
                // A stream-delivering loop whose round hands out a run: its own value is the stream
                // of the run's elements, while the body's result is the state values and the run
                // after them. The layout the frames read is the body's result type, the one the
                // activity takes the run out of.
                loop.valueType = dynamic_cast<const camel::core::type::TupleType *>(
                    view.typeOf(view.region(bodyRegion).result));
            }
        }
        if (loop.delivers && !loop.handsOutARun && loop.stateCount > 1 &&
            loop.valueType != nullptr) {
            // A delivering LOOP's stream positions are the states the head declares, while the
            // body's round result (and the loop's state) also carries the vars the body writes.
            // Name how many leading state components the positions take: a single declared
            // state -- even one whose type is a tuple -- is one position, and a tuple of
            // positions matches the leading state types. The rest is the state the delivered
            // rounds are handed over with, not a position they expose.
            const auto *stream =
                dynamic_cast<const camel::core::type::StreamType *>(view.typeOf(ref));
            const camel::core::type::Type *position =
                stream != nullptr ? stream->elemType() : nullptr;
            if (position != nullptr) {
                uint32_t positions = 0;
                bool matched       = false;
                if (position == loop.valueType) {
                    positions = loop.stateCount;
                    matched   = true;
                } else if (loop.valueType->size() > 0 && position == loop.valueType->typeAt(0)) {
                    positions = 1;
                    matched   = true;
                } else if (position->code() == camel::core::type::TypeCode::Tuple) {
                    const auto *positionTuple =
                        static_cast<const camel::core::type::TupleType *>(position);
                    if (positionTuple->size() > 0 && positionTuple->size() <= loop.stateCount) {
                        positions = static_cast<uint32_t>(positionTuple->size());
                        matched   = true;
                        for (size_t j = 0; j < positions; ++j) {
                            if (positionTuple->typeAt(j) != loop.valueType->typeAt(j)) {
                                matched = false;
                                break;
                            }
                        }
                    }
                } else {
                    positions = 1;
                    matched   = true;
                }
                if (matched && positions < loop.stateCount) {
                    loop.positionCount = positions;
                }
            }
        }
        loop.origin = view.originOf(ref);
        if (loop.iterates) {
            loop.iterableSlot = dataIndexOf(graph, valueBehindGates(graph, norm.front()));
            // A stream's elements do not exist until they are asked for, so the repetition reads
            // through an activity the frame keeps -- an EACH as much as a LOOP: a space is a space
            // whichever repetition walks it, and the element of its round comes out of the same
            // consumption. The plan names the activity by the ordinal of the stream-space
            // repetitions: the frame's table is a dense array, and the topo index a `position`
            // holds is not dense.
            if (spaceType != nullptr && spaceType->code() == camel::core::type::TypeCode::Stream) {
                loop.cursorSlot  = streamLoops;
                loop.cursorCount = 1;
                ++streamLoops;
            } else if (each || tuplePulls) {
                // The space written as several sequences is one tuple-typed node
                // (`for (x, y) in (a, b)`), walked by an EACH or by a LOOP: its components are read
                // each on its own, and a component that is a stream needs a consumption of its own,
                // because a stream is pulled and two components pulled through one consumption
                // would read each other's elements. The count is the number of stream fields and
                // the ordinal is where the first of them sits in the frame's table; a space with no
                // stream field keeps the counted path below (`cursorSlot` answers UINT32_MAX, which
                // says it is not one).
                if (streamFields > 0) {
                    loop.cursorSlot  = streamLoops;
                    loop.cursorCount = streamFields;
                    streamLoops += streamFields;
                    // The counted components' shortest is the rounds' upper bound: the builder
                    // computes it and links it as the loop's second normal input, after the space.
                    // A space of streams only has no such bound (`hasSpaceCap` stays false), and
                    // its rounds end when one of the streams does; the two states are not the same,
                    // and a bound of 0 is a real one (no round at all).
                    if (each ? norm.size() >= 2 : capExtra == 1) {
                        loop.hasSpaceCap = true;
                        loop.spaceCap    = boundOf(graph, norm[1]);
                    }
                }
            }
            // The form of the space is the node's own payload, both for a LOOP and for an EACH: an
            // array, or a range iterated by index (设计 4.2, "范围直接按下标迭代，不先转成数组").
            // One field, one reading: an EACH that iterates a range and a LOOP that iterates one
            // take the same path below.
            const camel::core::LoopIterableForm iterableForm =
                each ? (graph.eachBodyOf(ref).spaceForm == 1
                            ? camel::core::LoopIterableForm::Interval
                            : camel::core::LoopIterableForm::Array)
                     : view.loopFormOf(ref).iterableForm;

            if (iterableForm == camel::core::LoopIterableForm::Interval) {
                // The sequence is the pair of the interval's two bounds: the loop computes the
                // element of a round from them and the round number, and no array of the interval
                // is ever built (`for i in a..b`, design principles 6.2).
                loop.intervalIterates = true;
                // The pair is read where the iterable is, behind the gates that order it after
                // statements (line above). A bound of it that is a constant is read as that
                // constant; one the graph computes is read from its slot.
                // An EACH's range space names its two bounds as normal inputs 1 and 2, after the
                // space (the graph builder links them there, builder_control.cpp); a LOOP's space
                // is the pair itself, which `intervalBoundsOf` reads. Both are the two integers
                // below.
                const auto bounds =
                    each && norm.size() >= 3
                        ? std::optional{std::pair{boundOf(graph, norm[1]), boundOf(graph, norm[2])}}
                        : intervalBoundsOf(graph, valueBehindGates(graph, norm.front()));
                // A loop that iterates an interval and has no pair of bounds behind it is a graph
                // the front end never builds and no pass may make: the two integers it would read
                // are not there, and reading them anyway takes the trip count of the loop from
                // whatever the frame happens to hold -- a wrong number of rounds, or a number so
                // large that the run never ends, on one machine and not on another. It is reported
                // instead (main.cpp prints an exception from here as the compiler's own defect),
                // because ASSERT is compiled out of a release build and the alternative is that
                // read.
                if (!bounds.has_value()) {
                    throw std::runtime_error(
                        std::format(
                            "Runtime graph '{}' iterates an interval with no pair of bounds behind "
                            "node {} ({}): the two bounds of `for i in a..b` are the pair the loop "
                            "node reads first -- a construction or the constant holding the same "
                            "two "
                            "integers -- and a pass removed it. This is a defect of the compiler, "
                            "not an error of the program.",
                            view.name(),
                            ref,
                            view.originOf(ref)));
                }
                loop.intervalFrom = bounds->first;
                loop.intervalTo   = bounds->second;
            }
        }
        const auto results = view.inputs(ref, camel::graph::PortGroup::Context);
        ASSERT(
            loop.keyed ? results.size() >= 2 && results.size() <= 64
                       : results.size() == (loop.hasCond ? 3u : 2u),
            "A loop of regions reads the results of its regions and its round.");
        if (loop.keyed && (results.size() < 2 || results.size() > 64)) {
            throw std::logic_error(
                std::format(
                    "Runtime graph '{}' has a keyed EACH at position {} with {} context inputs, "
                    "which cannot be its body, key results, condition results and round. This is a "
                    "defect of the compiler, not an error of the program.",
                    view.name(),
                    li,
                    results.size()));
        }
        loop.roundSlot      = dataIndexOf(graph, results.back());
        // The round slot holds the number of rounds: a plain word to the frame, replaced every
        // round without a counted value to settle (loop_frame.h, `loopScalarSlotSet`).
        ASSERT(
            !isCountedType(view.typeOf(results.back())),
            "A loop's round port holds the round number, an integer value.");
        loop.bodyResultNode = valueBehindGates(graph, results[0]);
        loop.bodyResultSlot = dataIndexOf(graph, loop.bodyResultNode);
        if (loop.delivers || loop.terminalRecord) {
            // The node's own slot is the delivered stream (the recipe in the frame the stream is
            // made in); the producer keeps the round's value in the body's result slot instead,
            // which has the round's type and is what the collector traces
            // (`ExecLoop::roundValueSlot`). A terminal-record loop's node slot is its record, so
            // its state (or last delivered value) is kept in the body's result slot the same way.
            loop.roundValueSlot = loop.bodyResultSlot;
        }
        if (loop.delivers && loop.handsOutARun) {
            // A round that hands out a run whose value is a stream hands its elements on while the
            // round is still the producer's own: the run is consumed in the activation table, at a
            // place after the space's own cursors and before the next repetition's. An array run
            // needs no activation; its elements are read at the round's index like an array space.
            const camel::core::type::Type *runType = nullptr;
            if (each) {
                runType = view.typeOf(view.region(bodyRegion).result);
            } else if (loop.valueType != nullptr) {
                if (const auto *tupleType =
                        dynamic_cast<const camel::core::type::TupleType *>(loop.valueType)) {
                    runType = tupleType->typeAt(loop.layout.bodyCollectionResultIndex(0));
                }
            }
            if (runType != nullptr && runType->code() == camel::core::type::TypeCode::Stream) {
                // An Arrived EACH over a counted space keeps a window of its rounds' stream runs
                // live together: the runs are opened as the rounds end and read round-robin, so
                // consecutive elements come from different rounds until one ends. A stream space
                // is pulled one round at a time and keeps the one run.
                if (each && loop.join == camel::runtime::ExecLoop::Join::Arrived && loop.delivers &&
                    loop.cursorSlot == UINT32_MAX) {
                    loop.runWindow     = camel::runtime::kEachRunWindow;
                    loop.runCursorSlot = streamLoops;
                    streamLoops += loop.runWindow;
                } else {
                    loop.runCursorSlot = streamLoops++;
                }
            }
        }
        if (loop.hasCond) {
            loop.condResultNode = valueBehindGates(graph, results[1]);
            loop.condResultSlot = dataIndexOf(graph, loop.condResultNode);
        }
        if (loop.hasFilter) {
            // The filter's value is the result of its own region; it is not a With input of the
            // LOOP, so the body's and the condition's results keep the places they had.
            const camel::graph::RegionRecord filterRecord = view.region(filterRegion);
            loop.filterResultNode = valueBehindGates(graph, filterRecord.result);
            loop.filterResultSlot = dataIndexOf(graph, loop.filterResultNode);
        }
        if (!loop.terminalRecord && !loop.keyed && loop.collectionCount != 0 &&
            camel::runtime::loopValueHoldsCollectionSlots(view.typeOf(ref), loop.collectionCount)) {
            // The collection arrays are kept in the frame's collection slots, one per collected
            // value, placed by the graph: the plan names their indices and the rows that fill
            // them write these slots.
            loop.collectionSlotList.reserve(loop.collectionCount);
            for (uint32_t c = 0; c < loop.collectionCount; ++c) {
                loop.collectionSlotList.push_back(collectionBegin[ref] + c);
            }
        }
        loop.slotsOffset = static_cast<uint32_t>(plan.loopSlots.size());
        // Which slots of this table hold no counted value is a fact of their types, known here
        // once: a round that writes one of them is a plain word store (ExecLoop::scalarPorts),
        // and the accessor that settles a replaced counted value is not asked for it.
        uint64_t scalarPorts = 0;
        const auto keepSlot  = [&](gc_data_idx_t slot, gc_node_ref_t value) {
            const uint32_t index = static_cast<uint32_t>(plan.loopSlots.size()) - loop.slotsOffset;
            plan.loopSlots.push_back(slot);
            if (index < 64 && !isCountedType(view.typeOf(value))) {
                scalarPorts |= (uint64_t{1} << index);
            }
        };
        for (size_t j = 0; j < loop.stateCount; ++j) {
            // The values after the space: one of them is the bound of a space of several sequences
            // whose streams the run pulls, and the state begins after it.
            const gc_node_ref_t first = norm[j + (loop.iterates ? 1 : 0) + capExtra];
            keepSlot(dataIndexOf(graph, first), first);
        }
        if (loop.hasCond) {
            for (gc_node_ref_t port : view.regionParameters(condRegion)) {
                keepSlot(dataIndexOf(graph, port), port);
            }
        }
        if (loop.keyed) {
            for (size_t r = 0; r < keyRegions.size(); ++r) {
                loop.keyedKeys[r].portOffset =
                    static_cast<uint32_t>(plan.loopSlots.size()) - loop.slotsOffset;
                for (gc_node_ref_t port : view.regionParameters(keyRegions[r])) {
                    keepSlot(dataIndexOf(graph, port), port);
                }
            }
            for (size_t r = 0; r < eachCondRegions.size(); ++r) {
                loop.keyedConds[r].portOffset =
                    static_cast<uint32_t>(plan.loopSlots.size()) - loop.slotsOffset;
                for (gc_node_ref_t port : view.regionParameters(eachCondRegions[r])) {
                    keepSlot(dataIndexOf(graph, port), port);
                }
            }
        }
        // Where the body's part of the table starts: the state's first values and, when the loop
        // has a condition, that region's ports came before it. A reader that needs the element's
        // declared type takes `slots[bodyPortsOffset]` (loop_frame.h, `elementType`) instead of
        // adding the counts up itself: the table's order is the plan's, not a value's layout.
        loop.bodyPortsOffset = static_cast<uint32_t>(plan.loopSlots.size()) - loop.slotsOffset;
        for (gc_node_ref_t port : view.regionParameters(bodyRegion)) {
            keepSlot(dataIndexOf(graph, port), port);
        }
        if (loop.hasFilter) {
            // The filter's ports follow the body's: the same element ports (the element, or the
            // round number and stream components of a paired space), then the state's k. Keeping
            // them after the body leaves the offsets every existing reader uses untouched.
            loop.filterPortsOffset =
                static_cast<uint32_t>(plan.loopSlots.size()) - loop.slotsOffset;
            const std::span<const gc_node_ref_t> filterPorts = view.regionParameters(filterRegion);
            loop.filterPortCount = static_cast<uint32_t>(filterPorts.size());
            for (gc_node_ref_t port : filterPorts) {
                keepSlot(dataIndexOf(graph, port), port);
            }
        }
        loop.scalarPorts = scalarPorts;
        if (each || tuplePulls) {
            // The body's ports are the round's element and, for an EACH, the round's index: the
            // second port, which the round binds from its round number. A space of several
            // sequences binds one port per stream component after those (`pullTupleRound`).
            const std::span<const gc_node_ref_t> ports = view.regionParameters(bodyRegion);
            if (each) {
                loop.indexPortSlot = ports.size() > 1 ? dataIndexOf(graph, ports[1]) : 0;
            }
            // How many ports the body declares, for a reader that has to know where the segment
            // ends: the ports a round binds are this many, and they begin at `bodyPortsOffset`. A
            // space written as several sequences binds one port per stream component after the
            // round's number (and, for an EACH, its index), and the parallel back end copies a
            // block's frame by slots it must not carry -- both read this count rather than counting
            // a region's ports again.
            loop.bodyPortCount = static_cast<uint32_t>(ports.size());
            // An EACH's condition has ports of its own and the round binds them from its element
            // and its round number, not from a state it does not have: the count is what says where
            // the body's ports begin in `plan.loopSlots` (loop_frame.h, `bindEachRound`).
            if (each && loop.hasCond) {
                loop.condPortCount =
                    static_cast<uint32_t>(view.regionParameters(condRegion).size());
            }
        }
        // The ranges: the nodes of the condition, then those of the body, then the LOOP node.
        uint32_t condFirst = li, condLast = li, bodyFirst = li, bodyLast = li;
        uint32_t filterFirst = li, filterLast = li;
        // The same four numbers with a region's port nodes left out. They are separate from the
        // four above and not a replacement for them: those say where a round *begins*
        // (`ExecLoop::begin`), and the plan emits the loop's first event at that position, which is
        // how the bytecode's pc-to-origin table lines up with the nodes. A port node declares what
        // the round is given; it neither runs nor belongs to a round's work, so it is not one of
        // the nodes the "one contiguous piece" reading below is about -- but moving the round's
        // beginning to leave it out moved every later pc's origin with it.
        uint32_t checkCondFirst = li, checkCondLast = li, checkBodyFirst = li, checkBodyLast = li;
        uint32_t checkFilterFirst = li, checkFilterLast = li;
        std::vector<std::pair<uint32_t, uint32_t>> keyedKeyRanges(keyRegions.size(), {li, li});
        std::vector<std::pair<uint32_t, uint32_t>> keyedCondRanges(
            eachCondRegions.size(),
            {li, li});
        for (uint32_t at = 0; at < li; ++at) {
            const uint32_t control = regions->controlOf(plan.topo[at]);
            const bool regionPort  = view.kindOf(plan.topo[at]) == camel::graph::NodeKind::Port &&
                                     control != 0 && view.regionOf(plan.topo[at]) == control;
            if (loop.keyed) {
                bool keyedMember = false;
                for (size_t r = 0; r < keyRegions.size(); ++r) {
                    if (regions->within(control, keyRegions[r])) {
                        keyedKeyRanges[r].first  = std::min(keyedKeyRanges[r].first, at);
                        keyedKeyRanges[r].second = at + 1;
                        keyedMember              = true;
                    }
                }
                for (size_t r = 0; r < eachCondRegions.size(); ++r) {
                    if (regions->within(control, eachCondRegions[r])) {
                        keyedCondRanges[r].first  = std::min(keyedCondRanges[r].first, at);
                        keyedCondRanges[r].second = at + 1;
                        keyedMember               = true;
                    }
                }
                if (keyedMember) {
                    condFirst = std::min(condFirst, at);
                    condLast  = at + 1;
                    if (!regionPort) {
                        checkCondFirst = std::min(checkCondFirst, at);
                        checkCondLast  = at + 1;
                    }
                } else if (regions->within(control, bodyRegion)) {
                    bodyFirst = std::min(bodyFirst, at);
                    bodyLast  = at + 1;
                    if (!regionPort) {
                        checkBodyFirst = std::min(checkBodyFirst, at);
                        checkBodyLast  = at + 1;
                    }
                }
            } else if (condRegion != 0 && regions->within(control, condRegion)) {
                condFirst = std::min(condFirst, at);
                condLast  = at + 1;
                if (!regionPort) {
                    checkCondFirst = std::min(checkCondFirst, at);
                    checkCondLast  = at + 1;
                }
            } else if (filterRegion != 0 && regions->within(control, filterRegion)) {
                filterFirst = std::min(filterFirst, at);
                filterLast  = at + 1;
                if (!regionPort) {
                    checkFilterFirst = std::min(checkFilterFirst, at);
                    checkFilterLast  = at + 1;
                }
            } else if (regions->within(control, bodyRegion)) {
                bodyFirst = std::min(bodyFirst, at);
                bodyLast  = at + 1;
                if (!regionPort) {
                    checkBodyFirst = std::min(checkBodyFirst, at);
                    checkBodyLast  = at + 1;
                }
            }
        }
        if (loop.keyed) {
            for (size_t r = 0; r < loop.keyedKeys.size(); ++r) {
                loop.keyedKeys[r].begin = keyedKeyRanges[r].first;
                loop.keyedKeys[r].end   = keyedKeyRanges[r].second;
            }
            for (size_t r = 0; r < loop.keyedConds.size(); ++r) {
                loop.keyedConds[r].begin = keyedCondRanges[r].first;
                loop.keyedConds[r].end   = keyedCondRanges[r].second;
            }
            loop.keyedBodyBegin = bodyFirst;
            loop.keyedBodyEnd   = bodyLast;
        }
        // The nodes of the loop: the nodes of its condition and those of its body. They are one
        // piece of the execution order -- one unbroken range that ends at the LOOP node that ends a
        // round -- because a round begins at the first of them and the LOOP node ends it: a node
        // that is not one of them, standing inside that range, runs as part of every round.
        //
        // Where the condition stands *inside* that range is not this question. A graph may make the
        // condition out of what the body's nodes make (`[body ...] [cond ...] [body ...]`), and the
        // set of the loop's nodes is still one range; the plan runs it because the Test fires where
        // the condition's nodes have run (ExecLoop::condEnd). What must not happen is a node of
        // somebody else in between, and `intruder` below is the first such node.
        //
        // A release build compiles the assertion out, and the tables this function makes are what
        // every back end runs with. So the same question is asked twice: the assertion stops a
        // debug build where the plan is made, and the error value below is the answer a release
        // build has
        // -- the plan is refused, the pass that asked for it fails instead of reporting success,
        // and no interpreter walks a table that says a round starts somewhere its nodes do not.
        const bool condEmpty     = condLast == li && condFirst == li;
        const bool filterEmpty   = filterLast == li && filterFirst == li;
        const bool bodyEmpty     = bodyLast == li && bodyFirst == li;
        const bool filterPresent = filterRegion != 0; // a region with a result is never empty
        // The piece the reading below measures is the one the round's *work* occupies: a hole where
        // a port stands is not a node of somebody else's in the middle of the loop. The numbers are
        // the port-excluded pair, falling back to the pair above when a region holds nothing else.
        const uint32_t condSpanFirst   = checkCondFirst != li ? checkCondFirst : condFirst;
        const uint32_t filterSpanFirst = checkFilterFirst != li ? checkFilterFirst : filterFirst;
        const uint32_t bodySpanFirst   = checkBodyFirst != li ? checkBodyFirst : bodyFirst;
        const uint32_t condSpanEnd     = checkCondLast != li ? checkCondLast : condLast;
        const uint32_t filterSpanEnd   = checkFilterLast != li ? checkFilterLast : filterLast;
        const uint32_t bodySpanEnd     = checkBodyLast != li ? checkBodyLast : bodyLast;
        const uint32_t spanFirst =
            std::min(condSpanFirst, std::min(filterSpanFirst, bodySpanFirst));
        const uint32_t spanEnd = std::max(condSpanEnd, std::max(filterSpanEnd, bodySpanEnd));
        uint32_t intruder = li;
        for (uint32_t at = spanFirst; at < li && intruder == li; ++at) {
            const uint32_t control = regions->controlOf(plan.topo[at]);
            bool member = (condRegion != 0 && regions->within(control, condRegion)) ||
                          (filterRegion != 0 && regions->within(control, filterRegion)) ||
                          regions->within(control, bodyRegion);
            if (loop.keyed) {
                for (uint32_t region : keyRegions) {
                    member = member || regions->within(control, region);
                }
                for (uint32_t region : eachCondRegions) {
                    member = member || regions->within(control, region);
                }
            }
            const bool regionPort = view.kindOf(plan.topo[at]) == camel::graph::NodeKind::Port &&
                                    control != 0 && view.regionOf(plan.topo[at]) == control;
            if (!member && !regionPort) {
                intruder = at;
            }
        }
        const bool oneRange = intruder == li;
        ASSERT(oneRange, "The nodes of a loop are not one range in the execution order.");
        const uint32_t index = static_cast<uint32_t>(plan.loops.size());
        if (!oneRange) {
            const gc_node_ref_t intruderRef = plan.topo[intruder];
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has a loop whose nodes are not one contiguous range in the "
                    "execution order: loop #{} is the LOOP node {} ({}), at position {}, and its "
                    "nodes are [{}, {}) -- the node {} ({}) at position {} is not one of them, and "
                    "it stands between the loop's nodes and the LOOP node that ends a round. A "
                    "round "
                    "begins at the first of the loop's nodes and the LOOP node ends it, so a plan "
                    "this table describes would run that node as part of every round. This plan "
                    "cannot be run. This is a defect of the compiler, not an error of the program.",
                    view.name(),
                    index,
                    ref,
                    view.originOf(ref),
                    li,
                    spanFirst,
                    spanEnd,
                    intruderRef,
                    view.originOf(intruderRef),
                    intruder));
        }
        // A loop whose body ends in a tuple nothing reads keeps the state as its components
        // instead of making the tuple again every round (ExecLoop::stateComponents); a loop that
        // keeps only the last round's entry fills its one tape cell when it leaves instead
        // (ExecLoop::lastOnlyEntryKind), the plan eliding the constructions of both. An EACH has
        // no state to keep, so the question is not asked of it.
        if (!each) {
            planStateComponents(
                graph,
                *regions,
                plan,
                bodyRegion,
                ref,
                loop,
                calleeOf,
                sequenceUseOf);
        }
        // Who returns the own reference of the round's result: the table's one answer
        // (`ExecLoop::RoundReturn`, read by the handover, the round rows and the loop-owned state
        // table), taken here where the loop's shape is complete.
        if (loop.join != camel::runtime::ExecLoop::Join::Loop) {
            loop.roundReturn = camel::runtime::ExecLoop::RoundReturn::Each;
        } else if (loop.terminalRecord) {
            loop.roundReturn = camel::runtime::ExecLoop::RoundReturn::TerminalRecord;
        } else if (loop.delivers && (loop.stateCount == 0 || loop.collectionCount != 0)) {
            // The rows at the loop position wait for the run's reader. The handover returns the
            // round result where it runs (`takeLoopRound`: a collecting loop that does not hand
            // out a run); a delivering loop whose value the round sets as its own leaves it to
            // the reader of the run (`Delivered`).
            loop.roundReturn = loop.collectionCount != 0 && !loop.handsOutARun
                                   ? camel::runtime::ExecLoop::RoundReturn::Handover
                                   : camel::runtime::ExecLoop::RoundReturn::Delivered;
        } else if (loop.stateComponents) {
            loop.roundReturn = camel::runtime::ExecLoop::RoundReturn::StateComponents;
        } else if (loop.collectionCount == 0 && loop.stateCount > 0) {
            loop.roundReturn = camel::runtime::ExecLoop::RoundReturn::FrameState;
        } else {
            loop.roundReturn = camel::runtime::ExecLoop::RoundReturn::Rows;
        }
        // A filter runs after the condition and the element pull and before the body. The condition
        // range `[begin, condEnd)` therefore includes the filter, and `condEnd` is still the body's
        // start: the analyses that read a round's body off that range keep reading it. The test
        // that pulls the element fires before the filter nodes (`testAt`), and the filter's own
        // event fires at `condEnd`, where the body starts.
        const bool hasFilterNodes = filterPresent && !filterEmpty;
        const uint32_t bodyStart  = hasFilterNodes ? filterLast : (!bodyEmpty ? bodyFirst : li);
        const uint32_t testAt     = (!condEmpty) ? (hasFilterNodes ? filterFirst : bodyStart)
                                                 : (hasFilterNodes ? filterFirst : bodyStart);
        loop.begin =
            !condEmpty ? condFirst : (hasFilterNodes ? filterFirst : (!bodyEmpty ? bodyFirst : li));
        loop.condEnd = bodyStart;
        loop.testAt  = testAt;
        if (loop.keyed) {
            loop.begin   = std::min(loop.begin, bodyFirst);
            loop.testAt  = bodyFirst;
            loop.condEnd = bodyFirst;
        }
        events.push_back({loop.begin, li, execLoopEventCode(index, ExecLoopEvent::Begin)});
        // An EACH with a condition gets a guard record (ExecLoop::guard) after the repetitions.
        if (each && loop.hasCond) {
            guarded.push_back(index);
        }
        if (!loop.keyed) {
            events.push_back({loop.testAt, li, execLoopEventCode(index, ExecLoopEvent::Test)});
        }
        if (hasFilterNodes) {
            events.push_back({loop.condEnd, li, execLoopEventCode(index, ExecLoopEvent::Filter)});
        }
        events.push_back({li, li, execLoopEventCode(index, ExecLoopEvent::End)});
        plan.loops.push_back(loop);
    }
    // The test an EACH with a condition makes before its condition runs: one more record, after the
    // repetitions, whose one event is a Test at the repetition's first node.
    for (const uint32_t parent : guarded) {
        ExecLoop guard                = plan.loops[parent];
        guard.guard                   = true;
        guard.hasCond                 = false;
        // The ports a condition reads are the repetition's, and the guard binds them from the round
        // it pulled (`loopTest`), so the count a repetition with a space that is pulled was planned
        // with stays on the guard. A counted space binds them at the end of the round before
        // (`loopEnd`), and the guard is passed over there.
        const uint32_t at             = static_cast<uint32_t>(plan.loops.size());
        plan.loops[parent].guardIndex = at;
        events.push_back({guard.begin, guard.position, execLoopEventCode(at, ExecLoopEvent::Test)});
        plan.loops.push_back(guard);
    }
    if (plan.loops.empty()) {
        return;
    }
    for (ExecLoop &loop : plan.loops) {
        loop.slots = plan.loopSlots.data() + loop.slotsOffset;
        if (loop.stateComponents) {
            loop.stateSlots = plan.loopSlots.data() + loop.stateSlotsOffset;
        }
        if (!loop.collectionSlotList.empty()) {
            loop.collectionSlots = loop.collectionSlotList.data();
        }
    }
    std::stable_sort(events.begin(), events.end(), [&plan](const Event &a, const Event &b) {
        if (a.position != b.position) {
            return a.position < b.position;
        }
        if (a.loopEnd != b.loopEnd) {
            return a.loopEnd > b.loopEnd; // the outer loop first
        }
        const ExecLoopEvent eventA = execLoopEventOf(a.code);
        const ExecLoopEvent eventB = execLoopEventOf(b.code);
        if (eventA != eventB) {
            return eventA < eventB;
        }
        return plan.loops[execLoopIndexOf(a.code)].guard &&
               !plan.loops[execLoopIndexOf(b.code)].guard; // the guard first
    });
    plan.loopEventOffsets.assign(plan.topo.size() + 1, 0);
    for (const Event &event : events) {
        ++plan.loopEventOffsets[event.position + 1];
        plan.loopEvents.push_back(event.code);
    }
    for (size_t i = 1; i < plan.loopEventOffsets.size(); ++i) {
        plan.loopEventOffsets[i] += plan.loopEventOffsets[i - 1];
    }
}

void planValueUses(
    const GCGraph &graph, ExecPlan &plan, ValueUses &uses, const runtime::CalleeGraphOf &calleeOf);
void planRefRows(
    const GCGraph &graph, ExecPlan &plan, const ValueUses &uses,
    const std::vector<uint32_t> &forkReturnAt, const runtime::CalleeGraphOf &calleeOf);
bool rowsOfValueAreExecuted(const ExecPlan &plan, gc_node_ref_t value) noexcept;

/// Whether the value `value` is one this graph **made**, so that handing it to an update can be a
/// hand-over rather than a read out of something that already names it.
///
/// The second half of the proof `nothingElseReadsIt` states, and the half that two cases on this
/// tree say is missing where it is absent: a value *read out of a container* is the container's,
/// and no count of the value reveals the container. Two shapes, one fact:
///
///   * `b.xs` -- a field read is a node of its own (an access, `OperShape::Access`) that writes the
///     field into its slot, and `var b = a` is a second name of the struct, whose leaves are not
///     counted for it at all
///     (`test/cases/consistency/new_values/two_names_for_a_struct.cml`: the append wrote
///     where `a` still pointed, and the case printed `a [9, 2]` instead of `a [1, 2]`);
///   * `rows[1]` on a `int[][]` -- an element read hands out the inner array itself, the same
///     object the outer array holds, and `rows` is still a name of it
///     (`test/cases/consistency/new_values/value_used.cml`: `[[0], [1, 2]]` instead of
///     `[[0], [1]]`).
///
/// The answer accepted here is the narrow one that is true today: a copy (a value made for one
/// holder), a construction (an aggregate made from its inputs), and another *update* -- an operator
/// that names an in-place form makes a new value out of the one it was given (`:struct/append_arr`
/// clones when it is not handed storage, `array:sort_l` sorts into a clone, `:op/set_index` writes
/// into one), so a chain of rebindings stays in place. Every other producer -- a constant, a `var`
/// read, a port, a field read, an element read, a cast
/// -- answers false; the update then copies, unless this graph's only reader of a `var` parameter
/// or captured value is the update, which leaves the decision to the array's own count
/// (`planStorageReuse`). A call's return (a `CALL`, or the `FUNC` of a direct
/// call) is not accepted either: the callee may
/// hand back an array it holds (a constant of its own, a captured value), and the plan cannot see
/// from here whether it made the array for this call (`return [0, 0]` hands every caller the one
/// constant, and a write in place would edit the program's own literal).
///
/// This is deliberately narrower than "the graph says nothing else reads it": the day a value read
/// out of a container is counted for the second name, the clause comes off and the two cases above
/// keep their readings because the *count* then says so at run time.
bool valueMadeHere(
    const GCGraph &graph, const camel::core::OperatorTable &table, gc_node_ref_t value) {
    const GCNode *node = graph.node(value);
    if (node == nullptr) {
        return false;
    }
    // A copy and a construction are values made for one holder (plan 2.3: the operation is what
    // makes the answer true, not the node kind it was built as).
    switch (camel::execute::shapeOfOperation(graph, value)) {
    case camel::execute::OperShape::Clone:
    case camel::execute::OperShape::Construction:
        return true;
    default:
        break;
    }
    // The kind is the view's; the nine that do not write in place are written out so a kind added
    // later stops the build here (-Wswitch) instead of falling into a `default:`.
    switch (graph.view().kindOf(value)) {
    case camel::graph::NodeKind::Oper: {
        const auto *body = graph.nodeBodyAs<GCOperBody>(value);
        return body != nullptr && table.inPlaceForm(body->uri()).has_value();
    }
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Func:
    case camel::graph::NodeKind::Call:
    case camel::graph::NodeKind::Bind:
    case camel::graph::NodeKind::Pick:
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
    case camel::graph::NodeKind::Gate:
        return false;
    }
}

/// Whether the graph shows that nothing but the update `update` reads the value `value` -- the
/// proof an update needs before it may reuse that value's storage (design principles 3.5: at the
/// old value's last use a "returns a new value" operation happens in place, and that is a
/// guarantee, not an optimisation).
///
/// It is the caller's half of value semantics: the
/// argument binding is a holder, handed on at the caller's last use and added otherwise, so reuse
/// in place happens only at count one. A value nothing else reads is handed on -- the count stays
/// what it was, one -- and the update writes in its storage. Where this answers false the count is
/// the one that decides, at run time, inside the form itself.
///
/// Read as "no other reader at all", not as "the last use in this linear order". The proof has to
/// hold under the partial order a parallel back end runs in, and only the graph's edges order two
/// nodes: a reader the walk placed earlier is ordered after the update by nothing, and reading it
/// as "already done" is a misreading. No other reader is
/// a fact the edges cannot take away, so nothing here asks about order.
///
/// "Reads it" counts the nodes that *carry* the value as well as the value itself: a merge hands on
/// the arm's value, a GATE passes its input through, a port hands on what it was given
/// (Builder-level facts: `carried` in planValueUses, `forwardsItsValue`).
/// A carrier's reader is therefore not yet a reader of the value, and the walk follows them until
/// it reaches a node that ends the value: the update, or something that keeps it (a store into a
/// cell, a container that packs it, a call, a `var` read).
///
/// Three shapes it must not answer "yes" for, and each falls out of a different clause:
///
///   * a constant -- a `Data` node carries nothing, so it is not a carrier of itself and the value
///     is not one this graph makes. A static value is the program's and never written in place;
///   * a `var` parameter -- a port with no input of its own carries nothing, so the same clause
///     answers false, and the array stays the caller's;
///   * the value the graph returns -- `keptByProgram`: the caller takes it over, so it outlives the
///     update even though no node in this graph reads it again.
///
/// This is one of the two halves. The other is `valueMadeHere`: "nothing else in this graph reads
/// it" is not yet "nobody else names it", because a container names what it holds and this graph
/// does not count that.
bool nothingElseReadsIt(
    const ValueUses &uses, const std::vector<std::vector<gc_node_ref_t>> &carriersOf,
    const std::vector<std::vector<gc_node_ref_t>> &users, gc_node_ref_t value,
    gc_node_ref_t update) {
    if (value >= uses.carried.size() || value >= users.size()) {
        return false;
    }
    const std::vector<gc_node_ref_t> &carriedByTheValue = uses.carried[value];
    if (carriedByTheValue.empty() || carriedByTheValue.front() != value) {
        return false; // not a value this graph makes: a constant, a port, a carrier of another
    }
    if (value < uses.keptByProgram.size() && uses.keptByProgram[value] != 0) {
        return false; // the program keeps it: the caller's reference outlives this graph
    }
    size_t reads = 0;
    for (const gc_node_ref_t carrier : carriersOf[value]) {
        if (carrier >= users.size()) {
            continue;
        }
        for (const gc_node_ref_t user : users[carrier]) {
            if (user == update) {
                ++reads; // the update hands itself the value; exactly one such read is the proof
                continue;
            }
            if (user >= uses.carried.size()) {
                return false;
            }
            const std::vector<gc_node_ref_t> &carriedOn = uses.carried[user];
            if (std::find(carriedOn.begin(), carriedOn.end(), value) == carriedOn.end()) {
                return false; // a reader that does not carry the value on: it keeps it
            }
        }
    }
    return reads == 1;
}

/// Where a repetition's body ends, checked against the graph rather than against the plan's own
/// ranges. A round runs `[begin, position)`: the condition's range, the test at `condEnd`, then the
/// body, and the node at `position` ends the round and starts the next one at `begin` (`ExecLoop`).
/// So every node the graph puts in the body has its position inside `[condEnd, position)`, and a
/// range that stopped one short would leave the body's last node outside it.
///
/// The rows that come due at the round's end are laid at `position` for exactly that reason, and
/// they are applied when the loop leaves and not where the node runs (`rowsRunAtRegionExit`,
/// `applyRefEntriesForLoopExit`), so a body that stops short would run them before their last
/// reader. The nodes are asked of the graph (`regionNodes`) and not read back out of the range: a
/// range checked against itself holds for any range.
void checkLoopBodyRanges(const GCGraph &graph, const ExecPlan &plan) {
    const camel::graph::GraphView &view = graph.view();
    std::unordered_map<gc_node_ref_t, uint32_t> whereIn;
    whereIn.reserve(plan.topo.size());
    for (uint32_t at = 0; at < plan.topo.size(); ++at) {
        whereIn.emplace(plan.topo[at], at);
    }
    for (size_t li = 0; li < plan.loops.size(); ++li) {
        const ExecLoop &loop = plan.loops[li];
        if (loop.guard) {
            continue; // a guard record is no repetition of its own
        }
        if (loop.begin > loop.condEnd || loop.condEnd >= loop.position ||
            loop.position >= plan.topo.size()) {
            throw std::logic_error(
                std::format(
                    "loop {}: the chain [{}, {}) and the node at {} do not form a range",
                    li,
                    loop.begin,
                    loop.condEnd,
                    loop.position));
        }
        const gc_node_ref_t ref           = plan.topo[loop.position];
        const camel::graph::NodeKind kind = view.kindOf(ref);
        if (kind != camel::graph::NodeKind::Loop && kind != camel::graph::NodeKind::Each) {
            throw std::logic_error(
                std::format(
                    "loop {}: the plan puts node #{} (kind {}) at the position the round ends at",
                    li,
                    static_cast<uint32_t>(ref),
                    static_cast<int>(kind)));
        }
        uint32_t bodyRegion = loop.bodyRegion;
        if (bodyRegion == 0) {
            // An EACH keeps no body region of its own in the record: the graph is asked, and only
            // where it answers one region, so that a repetition with more than one cannot be read
            // as if the first were its body.
            const std::vector<camel::graph::RegionId> owned = view.regionsOwnedBy(ref);
            if (owned.size() == 1) {
                bodyRegion = owned.front();
            }
        }
        if (bodyRegion == 0) {
            continue; // the graph answers no body region for this repetition
        }
        for (const camel::graph::NodeRef node : view.regionNodes(bodyRegion)) {
            const auto it = whereIn.find(node);
            if (it == whereIn.end()) {
                continue; // a node the plan runs nowhere has no position of its own
            }
            if (it->second < loop.condEnd || it->second >= loop.position) {
                throw std::logic_error(
                    std::format(
                        "loop {}: body node #{} sits at position {}, outside [{}, {})",
                        li,
                        static_cast<uint32_t>(node),
                        it->second,
                        loop.condEnd,
                        loop.position));
            }
        }
    }
}

/// Where each in-place update runs and whether it reuses the storage of the value it is given
/// (docs/design/values/semantics.cn.md 2). The update node is the copying form of an
/// operator that has an in-place one. The plan asks three things of the value the update is given:
/// that this graph *made* it (`valueMadeHere`), that nothing but this update reads it
/// (`nothingElseReadsIt`), and that this update is the value's last use. Where all three hold the
/// storage is handed over (StorageReuse::Input) and the node runs the in-place form. A `var`
/// formal (normal or `with`) that this update uses for the last time is the caller's value: the
/// plan cannot prove it has no other holder, so it leaves the decision to the array's own count
/// (StorageReuse::ByArrayCount), and the update copies when the caller still holds it. A captured
/// value is not a formal: the closure owns its reference and a count of one does not prove the
/// caller no longer holds the value, so an update of a capture is planned Copy. Every other
/// update copies, including one of a local value the graph did not make and one whose value is
/// read again after the update: whether the old value is still observed is a property of the
/// graph, answered here by the same last-use answer the frame slots use (design principles 3.5,
/// "都证明不了就拷贝"). An update that is already in its in-place form decides for itself at run
/// time, from the array's own count, and the plan records nothing for it.

/// Whether `value` is a `var` formal the caller handed in and may still hold: a normal `var`
/// parameter or a declared `var` `with` formal. Captures and non-`var` formals answer false; a
/// capture is the closure's own reference (a count of one proves nothing about the caller), and a
/// non-`var` formal's update is left to copy until the count readings after the loop rewrite.
bool varFormalThatMayBeHandedOn(const GCGraph &graph, gc_node_ref_t value) {
    if (value == kInvalidNodeRef) {
        return false;
    }
    const std::optional<camel::runtime::PortPlacement> placement =
        camel::runtime::portPlacement(graph, value);
    if (!placement.has_value()) {
        return false;
    }
    const camel::core::type::FunctionType *signature = graph.funcType();
    switch (placement->group) {
    case camel::graph::PortGroup::Normal:
        return signature != nullptr && placement->index < signature->normTypesCount() &&
               signature->normIsVarAt(placement->index);
    case camel::graph::PortGroup::Context:
        return signature != nullptr && placement->index < declaredWithPorts(graph) &&
               placement->index < signature->withTypesCount() &&
               signature->withIsVarAt(placement->index);
    case camel::graph::PortGroup::Capture:
        return false;
    }
    return false;
}

/// The chain of the group's region subtree that runs each topo position, or UINT32_MAX when the
/// position is outside those chains (the continuation, or a region no chain of the group runs).
/// A position in a region nested inside a chain is still a read of that outer chain: the inner
/// fork marks it too late for the outer continuation.
std::vector<uint32_t>
groupChainAt(const ExecPlan &plan, uint32_t r, const ExecPlan::ExecRegion &group, uint32_t count) {
    std::vector<uint32_t> chainAt(count, UINT32_MAX);
    const auto chainOfNode = [&](gc_node_ref_t node) -> int64_t {
        if (node >= plan.topoIndexByRef.size()) {
            return -1;
        }
        const uint32_t produced = plan.topoIndexByRef[node];
        if (produced == ExecPlan::kNotInPlan) {
            return -1;
        }
        for (uint32_t c = 0; c < group.chainCount; ++c) {
            const uint32_t begin = plan.regionChainStarts[group.chainBegin + c];
            const uint32_t end   = plan.regionChainStarts[group.chainBegin + c + 1];
            for (uint32_t k = begin; k < end; ++k) {
                const uint32_t itemIndex = plan.regionItems[group.itemBegin + plan.regionChains[k]];
                const gc_node_ref_t member = plan.items[itemIndex].node;
                if (member < plan.topoIndexByRef.size() &&
                    plan.topoIndexByRef[member] == produced) {
                    return c;
                }
            }
        }
        return -1;
    };
    for (uint32_t c = 0; c < group.chainCount; ++c) {
        const uint32_t begin = plan.regionChainStarts[group.chainBegin + c];
        const uint32_t end   = plan.regionChainStarts[group.chainBegin + c + 1];
        for (uint32_t k = begin; k < end; ++k) {
            const uint32_t itemIndex = plan.regionItems[group.itemBegin + plan.regionChains[k]];
            const gc_node_ref_t node = plan.items[itemIndex].node;
            if (node < plan.topoIndexByRef.size()) {
                const uint32_t position = plan.topoIndexByRef[node];
                if (position < chainAt.size()) {
                    chainAt[position] = c;
                }
            }
        }
    }
    for (uint32_t position = 0; position < count; ++position) {
        if (chainAt[position] != UINT32_MAX || position >= plan.topo.size()) {
            continue;
        }
        const gc_node_ref_t node = plan.topo[position];
        if (node >= plan.regionOf.size()) {
            continue;
        }
        int32_t owner = plan.regionOf[node];
        while (owner != ExecPlan::kNoRegion && owner != static_cast<int32_t>(r)) {
            const auto &owned = plan.regions[owner];
            if (owned.parent == static_cast<int32_t>(r)) {
                if (owned.parentItem < group.itemCount) {
                    const uint32_t parentItemIndex = group.itemBegin + owned.parentItem;
                    const int64_t chain            = chainOfNode(plan.items[parentItemIndex].node);
                    if (chain >= 0) {
                        chainAt[position] = static_cast<uint32_t>(chain);
                    }
                }
                break;
            }
            if (owned.parent < 0) {
                break;
            }
            owner = owned.parent;
        }
    }
    return chainAt;
}

void planStorageReuse(
    const GCGraph &graph, ExecPlan &plan, const CalleeGraphOf &calleeOf, bool withSlotTable) {
    const size_t count = plan.topo.size();
    plan.storageReuseAt.assign(count, StorageReuse::None);
    // The uses of every value first: this walk and the references that come back read one answer
    // ( the last use is computed here, not written twice).
    ValueUses valueUses;
    planValueUses(graph, plan, valueUses, calleeOf);
    const auto &table      = camel::core::OperatorTable::instance();
    const size_t nodeCount = graph.nodeCount();
    // Who reads each value, along the data edges (the two data roles, `normal` and `with`, are
    // the same edge kind here: docs/design/evaluation/evaluation.cn.md 2).
    std::vector<std::vector<gc_node_ref_t>> users(nodeCount);
    for (size_t idx = 0; idx < count; ++idx) {
        if (plan.step[idx] == ExecStep::BranchHead) {
            continue; // the branch is read and written once, at its merge
        }
        const gc_node_ref_t at = plan.topo[idx];
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(graph, at)) {
            if (predecessor.kind == camel::execute::ExecutionPredecessor::Kind::Data &&
                predecessor.node < users.size()) {
                users[predecessor.node].push_back(at);
            }
        }
    }
    // Who carries a value: the value's own node and every node that only hands it on (a merge, a
    // GATE, a port, `:enum/field`, an element read outside an array). A value's readers are read
    // off the carriers one step further out, which is what `nothingElseReadsIt` walks. Built once,
    // in one pass over the carriers the uses walk already found.
    std::vector<std::vector<gc_node_ref_t>> carriersOf(nodeCount);
    for (size_t at = 0; at < nodeCount; ++at) {
        for (const gc_node_ref_t carriedValue : valueUses.carried[at]) {
            if (carriedValue < carriersOf.size()) {
                carriersOf[carriedValue].push_back(static_cast<gc_node_ref_t>(at));
            }
        }
    }
    // The decision of every update node, written into the column before anything counts it. The
    // counts are read off that column afterwards (`planUpdateMarks`): an update the operator table
    // gives an in-place form is an update whose form asks the array itself, and the plan writes no
    // decision for it -- it is not one of the three counts, and counting it would make the profile
    // report a decision nobody made (`camel/runtime/operator_reuse.h`, `--copies` prints it).
    for (size_t idx = 0; idx < count; ++idx) {
        const gc_node_ref_t at = plan.topo[idx];
        const GCNode *node     = graph.node(at);
        if (node == nullptr || graph.view().kindOf(at) != camel::graph::NodeKind::Oper) {
            continue;
        }
        const auto *body = graph.nodeBodyAs<GCOperBody>(at);
        if (body == nullptr) {
            continue;
        }
        if (table.plainForm(body->uri()).has_value()) {
            continue;
        }
        if (!table.inPlaceForm(body->uri()).has_value()) {
            continue;
        }
        const auto norm = graph.normInputsOf(at);
        const gc_node_ref_t given =
            norm.empty() ? kInvalidNodeRef : valueBehindGates(graph, norm.front());
        // The same last-use answer the frame rows use: the update is the value's last use only
        // when it is the last position the walk recorded for that value.
        bool lastUseOfValue = false;
        if (given != kInvalidNodeRef && given < valueUses.usesAt.size()) {
            const std::vector<uint32_t> &uses = valueUses.usesAt[given];
            lastUseOfValue = !uses.empty() && *std::max_element(uses.begin(), uses.end()) == idx;
        }
        if (given != kInvalidNodeRef && lastUseOfValue && valueMadeHere(graph, table, given) &&
            nothingElseReadsIt(valueUses, carriersOf, users, given, at)) {
            plan.storageReuseAt[idx] = StorageReuse::Input;
        } else if (
            given != kInvalidNodeRef && lastUseOfValue &&
            varFormalThatMayBeHandedOn(graph, given)) {
            // The caller's `var` formal may still hold the array; the plan leaves the last-use
            // update to the array's own count, which copies when the caller has not handed it on.
            plan.storageReuseAt[idx] = StorageReuse::ByArrayCount;
        } else {
            plan.storageReuseAt[idx] = StorageReuse::Copy;
        }
    }
    // The loop states have a rule of their own -- a state is the round's own array when the chain
    // the round writes it through proves it -- and their decisions are written here, after this
    // walk's, because the walk cannot see a state's chain as one value: its updates are in-place
    // forms, which this walk leaves undecided (`planLoopStateReuse`).
    planLoopStateReuse(graph, plan);
    // Which loop states take their first value over instead of making a second name of it, and
    // which states the entry copies. The entry copies an array only for a state the plan answers in
    // place and does not take over: the rounds write that array, so the loop needs its own storage
    // from the first write, while a state the plan replaces each round starts as a name and makes
    // no entry copy (the array's own count decides at the write). A state the graph already copies
    // in front of the loop has that copy and makes no other at the entry.
    for (ExecLoop &loop : plan.loops) {
        if (loop.position >= plan.topo.size()) {
            continue;
        }
        const GCNode *node = graph.node(plan.topo[loop.position]);
        if (node == nullptr || node->kind != GCNodeKind::Loop) {
            continue; // a guard record is no repetition of its own
        }
        loop.handedStates =
            camel::runtime::loopStatesHandingOverTheirFirstValue(graph, plan.topo[loop.position]);
        loop.entryCopyStates =
            camel::runtime::loopStatesNeedingEntryCopy(graph, plan.topo[loop.position]);
        loop.ownStateRounds =
            camel::runtime::loopStatesReturningOwnValue(graph, plan.topo[loop.position]);
    }
    // A fork group is a region's chains or a repetition body's chains. Where a value is read by
    // two of the group's chains, the plan proves Copy for every update of it inside the group and
    // moves the value's give-back rows to the group's join. The top-level region records the
    // group for the reading but keeps its rows where they are (`returnAt == topo.size()`); its
    // join rows are left for a later step.
    plan.forkShared.clear();
    plan.forkSharedChains.clear();
    plan.forkSharedUpdates.clear();
    std::vector<uint32_t> forkReturnAt(count, UINT32_MAX);
    struct ForkGroup {
        bool loop         = false;
        uint32_t index    = 0;
        uint32_t returnAt = 0;
        std::vector<std::vector<uint32_t>> chains; // topo positions
    };
    std::vector<ForkGroup> groups;
    for (uint32_t r = 0; r < plan.regions.size(); ++r) {
        const ExecPlan::ExecRegion &region = plan.regions[r];
        if (region.chainCount < 2) {
            continue;
        }
        ForkGroup group;
        group.loop     = false;
        group.index    = r;
        group.returnAt = static_cast<uint32_t>(count);
        if (region.parent >= 0) {
            const ExecPlan::ExecRegion &parent = plan.regions[static_cast<size_t>(region.parent)];
            if (region.parentItem < parent.itemCount) {
                const uint32_t parentItem = plan.regionItems[parent.itemBegin + region.parentItem];
                const ExecPlan::ExecItem &item = plan.items[parentItem];
                if (item.kind == ExecPlan::ExecItemKind::Branch &&
                    item.branch < plan.branches.size()) {
                    group.returnAt = plan.branches[item.branch].merge;
                }
            }
        }
        group.chains.resize(region.chainCount);
        for (uint32_t c = 0; c < region.chainCount; ++c) {
            const uint32_t begin = plan.regionChainStarts[region.chainBegin + c];
            const uint32_t end   = plan.regionChainStarts[region.chainBegin + c + 1];
            for (uint32_t k = begin; k < end; ++k) {
                const uint32_t itemIndex =
                    plan.regionItems[region.itemBegin + plan.regionChains[k]];
                const gc_node_ref_t node = plan.items[itemIndex].node;
                const uint32_t position  = node < plan.topoIndexByRef.size()
                                               ? plan.topoIndexByRef[node]
                                               : ExecPlan::kNotInPlan;
                if (position < count) {
                    group.chains[c].push_back(position);
                }
            }
        }
        groups.push_back(std::move(group));
    }
    for (const ExecPlan::PlanForkPoint &point : plan.forkPoints) {
        if (point.chainCount < 2 ||
            point.chainBegin + point.chainCount > plan.forkPointChainStarts.size() - 1) {
            continue;
        }
        ForkGroup group;
        group.loop     = true;
        group.index    = point.loopIndex;
        group.returnAt = point.position;
        group.chains.resize(point.chainCount);
        for (uint32_t c = 0; c < point.chainCount; ++c) {
            const uint32_t begin = plan.forkPointChainStarts[point.chainBegin + c];
            const uint32_t end   = plan.forkPointChainStarts[point.chainBegin + c + 1];
            for (uint32_t k = begin; k < end; ++k) {
                const uint32_t position = plan.forkPointChainItems[k];
                if (position < count) {
                    group.chains[c].push_back(position);
                }
            }
        }
        groups.push_back(std::move(group));
    }
    auto recordShared = [&](const ForkGroup &group,
                            gc_node_ref_t value,
                            const std::vector<uint32_t> &inGroup,
                            std::vector<uint32_t>
                                chainList) {
        if (chainList.size() < 2) {
            return;
        }
        std::sort(chainList.begin(), chainList.end());
        ExecPlan::ForkShared record;
        record.value      = value;
        record.region     = group.loop ? ExecPlan::kNoRegion : group.index;
        record.loopIndex  = group.loop ? group.index : UINT32_MAX;
        record.returnAt   = group.returnAt;
        record.chainBegin = static_cast<uint32_t>(plan.forkSharedChains.size());
        // A region's chains are the chain tables' columns (`regionChainStarts`), the ones the
        // region's own `chainBegin` opens: the record names the column of each chain, as the
        // hand-off marks do. A repetition body's chain table is its fork point's.
        const uint32_t chainBase = group.loop ? 0 : plan.regions[group.index].chainBegin;
        for (uint32_t c : chainList) {
            plan.forkSharedChains.push_back(chainBase + c);
        }
        record.chainCount  = static_cast<uint32_t>(chainList.size());
        record.updateBegin = static_cast<uint32_t>(plan.forkSharedUpdates.size());
        for (uint32_t position : inGroup) {
            const gc_node_ref_t update = plan.topo[position];
            const GCNode *node         = graph.node(update);
            if (node == nullptr || graph.view().kindOf(update) != camel::graph::NodeKind::Oper) {
                continue;
            }
            const auto *body = graph.nodeBodyAs<GCOperBody>(update);
            if (body == nullptr) {
                continue;
            }
            const std::string_view uri = body->uri();
            if (!table.plainForm(uri).has_value() && !table.inPlaceForm(uri).has_value()) {
                continue; // declared-only reuse has no form the plan can switch
            }
            const auto norm = graph.normInputsOf(update);
            const gc_node_ref_t given =
                norm.empty() ? kInvalidNodeRef : valueBehindGates(graph, norm.front());
            if (given == kInvalidNodeRef) {
                continue;
            }
            bool readsValue = given == value;
            if (!readsValue && given < valueUses.carried.size()) {
                const auto &sources = valueUses.carried[given];
                readsValue = std::find(sources.begin(), sources.end(), value) != sources.end();
            }
            if (!readsValue) {
                continue;
            }
            const auto known = std::find(
                plan.forkSharedUpdates.begin() + record.updateBegin,
                plan.forkSharedUpdates.end(),
                update);
            if (known != plan.forkSharedUpdates.end()) {
                continue;
            }
            plan.forkSharedUpdates.push_back(update);
            plan.storageReuseAt[position] = StorageReuse::Copy;
        }
        record.updateCount =
            static_cast<uint32_t>(plan.forkSharedUpdates.size()) - record.updateBegin;
        plan.forkShared.push_back(record);
    };
    for (const ForkGroup &group : groups) {
        std::vector<uint32_t> chainAt(count, UINT32_MAX);
        for (uint32_t c = 0; c < group.chains.size(); ++c) {
            for (uint32_t position : group.chains[c]) {
                chainAt[position] = c;
            }
        }
        for (size_t value = 0; value < valueUses.usesAt.size(); ++value) {
            const std::vector<uint32_t> &uses = valueUses.usesAt[value];
            if (uses.size() < 2) {
                continue;
            }
            std::vector<uint32_t> inGroup;
            std::vector<uint32_t> chainList;
            std::vector<uint8_t> seen(group.chains.size(), 0);
            for (uint32_t position : uses) {
                if (position >= count || chainAt[position] == UINT32_MAX) {
                    continue;
                }
                inGroup.push_back(position);
                const uint32_t c = chainAt[position];
                if (seen[c] == 0) {
                    seen[c] = 1;
                    chainList.push_back(c);
                }
            }
            recordShared(group, static_cast<gc_node_ref_t>(value), inGroup, std::move(chainList));
        }
        // A loop state reaches its body through a port, and the port's carried value is not
        // known when the uses walk runs: read the state's body uses from the port's reads inside
        // the repetition, so a loop state shared by two chains is one group too.
        if (group.loop) {
            const ExecLoop &loop = plan.loops[group.index];
            if (loop.stateCount > 0 && loop.bodyRegion != 0) {
                const auto ports = graph.view().regionParameters(loop.bodyRegion);
                if (ports.size() >= loop.stateCount) {
                    const size_t first = ports.size() - loop.stateCount;
                    for (size_t j = 0; j < loop.stateCount; ++j) {
                        const gc_node_ref_t port = ports[first + j];
                        if (port >= nodeCount) {
                            continue;
                        }
                        std::vector<uint8_t> carries(nodeCount, 0);
                        carries[port] = 1;
                        std::vector<uint32_t> inGroup;
                        std::vector<uint32_t> chainList;
                        std::vector<uint8_t> seen(group.chains.size(), 0);
                        for (uint32_t p = loop.condEnd; p < loop.position && p < count; ++p) {
                            const gc_node_ref_t at = plan.topo[p];
                            if (at >= nodeCount) {
                                continue;
                            }
                            bool reads = false;
                            for (const gc_node_ref_t pred :
                                 dataPredecessorsReadAsValues(graph, at)) {
                                if (pred < carries.size() && carries[pred] != 0) {
                                    reads = true;
                                    break;
                                }
                            }
                            if (!reads) {
                                continue;
                            }
                            if (chainAt[p] != UINT32_MAX) {
                                inGroup.push_back(p);
                                const uint32_t c = chainAt[p];
                                if (seen[c] == 0) {
                                    seen[c] = 1;
                                    chainList.push_back(c);
                                }
                            }
                            if (forwardsItsValue(graph.view(), at)) {
                                carries[at] = 1;
                            }
                        }
                        recordShared(group, port, inGroup, std::move(chainList));
                    }
                }
            }
        }
    }
    // The hand-off table: for each chain of a region's fork group, every value the chain reads
    // that it did not produce itself (a value another chain made, a formal or capture, or a value
    // the continuation outside the group holds). The producer is the plan's own answer (topo
    // order and the region tree); the hand-off marks this table before offering a chain.
    plan.forkSharedMarks.resize(
        plan.regionChainStarts.empty() ? 0 : plan.regionChainStarts.size() - 1);
    if (const auto *runtimeType = graph.runtimeDataType(); runtimeType != nullptr) {
        for (uint32_t r = 0; r < plan.regions.size(); ++r) {
            const ExecPlan::ExecRegion &group = plan.regions[r];
            if (group.chainCount < 2) {
                continue;
            }
            const auto chainOfNode = [&](camel::runtime::gc_node_ref_t node) -> int64_t {
                if (node >= plan.topoIndexByRef.size()) {
                    return -1;
                }
                const uint32_t produced = plan.topoIndexByRef[node];
                if (produced == ExecPlan::kNotInPlan) {
                    return -1;
                }
                for (uint32_t c = 0; c < group.chainCount; ++c) {
                    const uint32_t begin = plan.regionChainStarts[group.chainBegin + c];
                    const uint32_t end   = plan.regionChainStarts[group.chainBegin + c + 1];
                    for (uint32_t k = begin; k < end; ++k) {
                        const uint32_t itemIndex =
                            plan.regionItems[group.itemBegin + plan.regionChains[k]];
                        const camel::runtime::gc_node_ref_t member = plan.items[itemIndex].node;
                        if (member < plan.topoIndexByRef.size() &&
                            plan.topoIndexByRef[member] == produced) {
                            return c;
                        }
                    }
                }
                return -1;
            };
            const auto producerChain = [&](camel::runtime::gc_node_ref_t value) -> int64_t {
                uint32_t owner =
                    value < plan.regionOf.size() ? plan.regionOf[value] : ExecPlan::kNoRegion;
                if (owner == ExecPlan::kNoRegion) {
                    owner = r;
                }
                while (owner != ExecPlan::kNoRegion && owner != r) {
                    const auto &owned = plan.regions[owner];
                    if (owned.parent < 0) {
                        return -1;
                    }
                    if (owned.parent == static_cast<int32_t>(r)) {
                        if (owned.parentItem >= group.itemCount) {
                            return -1;
                        }
                        const uint32_t parentItemIndex =
                            plan.regionItems[group.itemBegin + owned.parentItem];
                        return chainOfNode(plan.items[parentItemIndex].node);
                    }
                    owner = static_cast<uint32_t>(owned.parent);
                }
                return chainOfNode(value);
            };
            std::vector<uint32_t> chainAt = groupChainAt(plan, r, group, count);
            uint32_t groupStart           = count;
            for (uint32_t c = 0; c < group.chainCount; ++c) {
                const size_t chainIndex = group.chainBegin + c;
                if (chainIndex < plan.regionChainHeadPlaces.size()) {
                    groupStart = std::min(groupStart, plan.regionChainHeadPlaces[chainIndex]);
                }
            }
            for (size_t value = 0; value < valueUses.usesAt.size(); ++value) {
                const auto &uses = valueUses.usesAt[value];
                if (uses.empty()) {
                    continue;
                }
                std::vector<uint8_t> seen(group.chainCount, 0);
                std::vector<uint32_t> chainList;
                for (uint32_t position : uses) {
                    if (position >= chainAt.size() || chainAt[position] == UINT32_MAX) {
                        continue;
                    }
                    const uint32_t c = chainAt[position];
                    if (seen[c] == 0) {
                        seen[c] = 1;
                        chainList.push_back(c);
                    }
                }
                if (chainList.empty()) {
                    continue;
                }
                const GCNode *node = graph.node(static_cast<gc_node_ref_t>(value));
                if (node == nullptr || node->dataIndex == 0) {
                    continue;
                }
                // A capture is a value the frame holds in its static area before any chain runs:
                // its node has a negative data index like a graph constant, but a constant is
                // the graph's static area's own and is shared at publication, while a capture
                // travels with the frame the chains share. Mark the frame's static slot for it.
                const bool capture = node->dataIndex < 0 && value < plan.topoIndexByRef.size() &&
                                     plan.topoIndexByRef[value] != ExecPlan::kNotInPlan;
                if (node->dataIndex < 0 && !capture) {
                    continue;
                }
                const auto *type =
                    capture ? node->dataType()
                            : (static_cast<size_t>(node->dataIndex) < runtimeType->size()
                                   ? runtimeType->typeAt(static_cast<size_t>(node->dataIndex))
                                   : nullptr);
                if (type == nullptr || !type->isGCTraced()) {
                    continue;
                }
                const int64_t producer  = producerChain(static_cast<gc_node_ref_t>(value));
                const uint32_t produced = value < plan.topoIndexByRef.size()
                                              ? plan.topoIndexByRef[value]
                                              : ExecPlan::kNotInPlan;
                if (producer < 0 && !capture) {
                    // A value the continuation makes after the fork is not in its slot yet when
                    // the chain is offered: its slot still holds whatever came before it. Mark it
                    // at the place that makes it (not here) or not at all; marking the old slot
                    // would share an array the continuation may still rewrite in place. A formal,
                    // a capture or a data constant is in its slot before the fork however late
                    // its use is placed in the walk.
                    const camel::graph::NodeKind valueKind =
                        graph.view().kindOf(static_cast<gc_node_ref_t>(value));
                    const bool alwaysPresent = valueKind == camel::graph::NodeKind::Data ||
                                               valueKind == camel::graph::NodeKind::Port ||
                                               valueKind == camel::graph::NodeKind::Func ||
                                               valueKind == camel::graph::NodeKind::Bind;
                    if (!alwaysPresent && produced != ExecPlan::kNotInPlan &&
                        produced >= groupStart) {
                        continue;
                    }
                }
                bool marked = false;
                for (const uint32_t c : chainList) {
                    // The producing chain also reads the value (it is the continuation that keeps
                    // running while the others are offered), so its frame must be marked too. Only
                    // a value it makes after the fork is not in the slot at the offer; a capture
                    // is in the frame's static area before the fork.
                    if (!capture && producer == static_cast<int64_t>(c) &&
                        produced != ExecPlan::kNotInPlan && produced >= groupStart) {
                        continue;
                    }
                    auto &marks = plan.forkSharedMarks[group.chainBegin + c];
                    const ExecPlan::ForkSharedMark mark{.slot = node->dataIndex, .type = type};
                    if (std::find(marks.begin(), marks.end(), mark) == marks.end()) {
                        marks.push_back(mark);
                    }
                    marked = true;
                }
                if (!marked) {
                    continue;
                }
                // A value marked shared for another chain cannot be written in place by an update
                // the plan proved in place (`Input`): the plan runs the copying form instead, so
                // the writer does not reuse the operand's storage. An update the plan left to the
                // array's own count (`ByArrayCount`, a `var` formal's last use) keeps that answer:
                // the marked array's count is in its shared state and answers "not alone", so the
                // in-place form the node names copies by itself (Array::writeAnswer).
                for (const uint32_t position : uses) {
                    if (position >= count) {
                        continue;
                    }
                    if (plan.storageReuseAt[position] != StorageReuse::Input) {
                        continue;
                    }
                    const gc_node_ref_t at = plan.topo[position];
                    const GCNode *useNode  = graph.node(at);
                    if (useNode == nullptr ||
                        graph.view().kindOf(at) != camel::graph::NodeKind::Oper) {
                        continue;
                    }
                    const auto *body = graph.nodeBodyAs<GCOperBody>(at);
                    if (body == nullptr || !table.inPlaceForm(body->uri()).has_value()) {
                        continue;
                    }
                    plan.storageReuseAt[position] = StorageReuse::Copy;
                }
            }
            // A fork inside a loop shares the loop's own state with the continuation until the
            // loop ends, whether or not a node use names it; the loop-exit give-back and the
            // continuation's call tail both reach it. Mark the loop's state slots for every chain.
            for (const ExecLoop &loop : plan.loops) {
                if (groupStart < loop.begin || groupStart > loop.position) {
                    continue;
                }
                const auto markStateSlot = [&](gc_data_idx_t slot) {
                    if (slot <= 0 || static_cast<size_t>(slot) >= runtimeType->size()) {
                        return;
                    }
                    const auto *type = runtimeType->typeAt(static_cast<size_t>(slot));
                    if (type == nullptr || !type->isGCTraced()) {
                        return;
                    }
                    for (uint32_t c = 0; c < group.chainCount; ++c) {
                        auto &marks = plan.forkSharedMarks[group.chainBegin + c];
                        const ExecPlan::ForkSharedMark mark{.slot = slot, .type = type};
                        if (std::find(marks.begin(), marks.end(), mark) == marks.end()) {
                            marks.push_back(mark);
                        }
                    }
                };
                markStateSlot(loop.stateSlot);
                markStateSlot(loop.roundValueSlot);
                if (loop.stateSlots != nullptr) {
                    for (uint32_t j = 0; j < loop.stateCount; ++j) {
                        markStateSlot(loop.stateSlots[j]);
                    }
                }
            }
        }
    }
    // The other table of the same walk: the references that come back, and the holds that balance
    // them. Same walk, same order -- `planRefRows` reads the uses above and the last-use column.
    planRefRows(graph, plan, valueUses, forkReturnAt, calleeOf);
    // Whether a round of a loop applies any reference row, and where: the rows a round applies
    // are those at the loop node's own position and those at the body result's gate, and nothing
    // else (`applyRefEntriesForLoopRound`). The gate is the first Gate/Port below the loop node in
    // its range that names the body result's slot; the plan build finds it here, where the range
    // and the rows are in hand, so a round neither walks the range for it nor settles whether its
    // loop has rows at all from a record this pass wrote.
    for (camel::runtime::ExecLoop &loop : plan.loops) {
        loop.roundRefRows =
            loop.position < plan.topo.size() && !plan.refActionsAt(loop.position).empty();
        loop.bodyGatePosition = UINT32_MAX;
        if (loop.position >= plan.topo.size() || loop.bodyResultSlot == 0) {
            continue;
        }
        for (uint32_t position = loop.position; position-- > loop.begin;) {
            const gc_node_ref_t at = plan.topo[position];
            if (at >= graph.nodeCount()) {
                continue;
            }
            const camel::runtime::GCNode *atNode = graph.node(at);
            if (atNode == nullptr || (atNode->kind != camel::runtime::GCNodeKind::Gate &&
                                      atNode->kind != camel::runtime::GCNodeKind::Port)) {
                continue;
            }
            for (const ExecPlan::RefAction &action : plan.refActionsAt(position)) {
                if (action.slot == loop.bodyResultSlot) {
                    loop.bodyGatePosition = position;
                    loop.roundRefRows     = true;
                    break;
                }
            }
            break;
        }
    }
    // A loop whose state is its components makes its value tuple once, when it starts: the FILL
    // that would make it every round is elided (`ExecPlan::elidedAt`, `ExecLoop::elidedFillNode`),
    // and so is the round's value tuple when the loop keeps only a last round's entry
    // (`ExecLoop::lastOnlyEntryKind`). The slot a FILL would write stays empty in a back end that
    // skips it. The rows that give either tuple back (at the loop position or at the body result's
    // gate) name an elided value and say so, and `applyRefEntriesForLoopRound` skips them for such
    // a back end: the slot holds no tuple there and the row would read it a round. (A row of the
    // state's own components is kept by `applyRefActions`: a component's base stays in its state
    // slot, whatever the row says.) A back end that runs the FILL (the macro evaluator) has the
    // tuple in the slot and runs them. The exit rows are the same rows and stay as they are: a back
    // end that runs the fill gives the tuple back there, one that elides it finds nothing.
    const auto isElidedValue = [&plan](gc_node_ref_t value) {
        if (value >= plan.topoIndexByRef.size()) {
            return false;
        }
        const uint32_t at = plan.topoIndexByRef[value];
        return at != ExecPlan::kNotInPlan && at < plan.elidedAt.size() && plan.elidedAt[at] != 0;
    };
    for (camel::runtime::ExecLoop &loop : plan.loops) {
        if (loop.elidedFillNode == kInvalidNodeRef) {
            continue;
        }
        const auto markFillRow = [&](uint32_t position) {
            if (position >= plan.topo.size()) {
                return;
            }
            const auto rows = plan.refActionsAt(position);
            for (size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].kind == ExecPlan::RefEntryKind::GiveBack &&
                    isElidedValue(rows[i].value)) {
                    plan.refActions[plan.refActionOffsets[position] + i].elidedStateFill = true;
                }
            }
        };
        markFillRow(loop.position);
        if (loop.bodyGatePosition != UINT32_MAX) {
            markFillRow(loop.bodyGatePosition);
        }
    }
    // A formal or a capture is read at a call tail by the reference rows, which name no node use;
    // mark it after `planRefRows` has named the references. The graph reads it, so a chain that
    // reads it and the continuation share it before the fork.
    if (const auto *runtimeType = graph.runtimeDataType(); runtimeType != nullptr) {
        std::vector<uint32_t> slotProduced(runtimeType->size(), ExecPlan::kNotInPlan);
        std::vector<gc_node_ref_t> slotValue(runtimeType->size(), kInvalidNodeRef);
        for (size_t value = 0; value < graph.nodeCount(); ++value) {
            const GCNode *node = graph.node(static_cast<gc_node_ref_t>(value));
            if (node != nullptr && node->dataIndex > 0 &&
                static_cast<size_t>(node->dataIndex) < slotProduced.size() &&
                value < plan.topoIndexByRef.size()) {
                slotProduced[node->dataIndex] = plan.topoIndexByRef[value];
                slotValue[node->dataIndex]    = static_cast<gc_node_ref_t>(value);
            }
        }
        for (uint32_t r = 0; r < plan.regions.size(); ++r) {
            const ExecPlan::ExecRegion &group = plan.regions[r];
            if (group.chainCount < 2) {
                continue;
            }
            uint32_t groupStart = count;
            for (uint32_t c = 0; c < group.chainCount; ++c) {
                const size_t chainIndex = group.chainBegin + c;
                if (chainIndex < plan.regionChainHeadPlaces.size()) {
                    groupStart = std::min(groupStart, plan.regionChainHeadPlaces[chainIndex]);
                }
            }
            const std::vector<uint32_t> chainAt = groupChainAt(plan, r, group, count);
            const auto shareValue               = [&](gc_node_ref_t value) {
                const GCNode *node = graph.node(value);
                if (node == nullptr || node->dataIndex <= 0 ||
                    static_cast<size_t>(node->dataIndex) >= runtimeType->size()) {
                    return;
                }
                const auto *type = runtimeType->typeAt(static_cast<size_t>(node->dataIndex));
                if (type == nullptr || !type->isGCTraced()) {
                    return;
                }
                for (uint32_t c = 0; c < group.chainCount; ++c) {
                    auto &marks = plan.forkSharedMarks[group.chainBegin + c];
                    const ExecPlan::ForkSharedMark mark{.slot = node->dataIndex, .type = type};
                    if (std::find(marks.begin(), marks.end(), mark) == marks.end()) {
                        marks.push_back(mark);
                    }
                }
                if (value < valueUses.usesAt.size()) {
                    for (const uint32_t position : valueUses.usesAt[value]) {
                        if (position >= count) {
                            continue;
                        }
                        if (plan.storageReuseAt[position] != StorageReuse::Input) {
                            continue;
                        }
                        const gc_node_ref_t at = plan.topo[position];
                        if (graph.node(at) == nullptr ||
                            graph.view().kindOf(at) != camel::graph::NodeKind::Oper) {
                            continue;
                        }
                        const auto *body = graph.nodeBodyAs<GCOperBody>(at);
                        if (body == nullptr || !table.inPlaceForm(body->uri()).has_value()) {
                            continue;
                        }
                        plan.storageReuseAt[position] = StorageReuse::Copy;
                    }
                }
            };
            for (const uint32_t position : plan.refIncomingPositions) {
                if (position < plan.topo.size()) {
                    shareValue(plan.topo[position]);
                }
            }
            for (size_t value = 0; value < plan.refBorrowedAt.size(); ++value) {
                if (plan.refBorrowedAt[value] != 0) {
                    shareValue(static_cast<gc_node_ref_t>(value));
                }
            }
            // A call tail or a loop exit names a frame slot in its reference rows and no node use:
            // a loop state, a call argument, a borrow the use walk never reaches. Mark the slots
            // those rows reach, when the value is in the frame before the fork. The rows of a chain
            // are read at every position the chain runs: its own items and those of the regions
            // nested in them, the same mapping the use walk above is given.
            for (uint32_t c = 0; c < group.chainCount; ++c) {
                for (uint32_t position = 0; position < count; ++position) {
                    if (chainAt[position] != c) {
                        continue;
                    }
                    for (const ExecPlan::RefAction &action : plan.refActionsAt(position)) {
                        if (action.fromStatic) {
                            // A static-area value is the graph's constant, shared at publication;
                            // it is not a fork-group value.
                            continue;
                        }
                        if (action.usesProduced) {
                            continue;
                        }
                        if (action.slot < 0) {
                            // A capture: the frame holds it in its static area before the fork,
                            // whatever position the walk gives the value's node. A call tail or a
                            // loop exit gives a reference to it; mark the slot the chains share.
                            const GCNode *node = action.value < graph.nodeCount()
                                                     ? graph.node(action.value)
                                                     : nullptr;
                            const auto *type   = node == nullptr ? nullptr : node->dataType();
                            if (type != nullptr && type->isGCTraced()) {
                                for (uint32_t cc = 0; cc < group.chainCount; ++cc) {
                                    auto &marks = plan.forkSharedMarks[group.chainBegin + cc];
                                    const ExecPlan::ForkSharedMark mark{
                                        .slot = action.slot,
                                        .type = type};
                                    if (std::find(marks.begin(), marks.end(), mark) ==
                                        marks.end()) {
                                        marks.push_back(mark);
                                    }
                                }
                            }
                            continue;
                        }
                        if (action.slot == 0 ||
                            static_cast<size_t>(action.slot) >= runtimeType->size()) {
                            continue;
                        }
                        const uint32_t produced = slotProduced[action.slot];
                        if (produced != ExecPlan::kNotInPlan && produced >= groupStart) {
                            continue;
                        }
                        if (slotValue[action.slot] != kInvalidNodeRef) {
                            shareValue(slotValue[action.slot]);
                            continue;
                        }
                        const auto *type = runtimeType->typeAt(static_cast<size_t>(action.slot));
                        if (type == nullptr || !type->isGCTraced()) {
                            continue;
                        }
                        for (uint32_t cc = 0; cc < group.chainCount; ++cc) {
                            auto &marks = plan.forkSharedMarks[group.chainBegin + cc];
                            const ExecPlan::ForkSharedMark mark{.slot = action.slot, .type = type};
                            if (std::find(marks.begin(), marks.end(), mark) == marks.end()) {
                                marks.push_back(mark);
                            }
                        }
                    }
                }
            }
        }
    }
    // The counts of the decision, for the profile report (`std::profile`): updates that reuse the
    // storage of the value they are given, updates left to the array's own count, and updates that
    // copy. Counted from the column once every decision is in it, so the three numbers describe the
    // graph the plan runs and not the one a walk over it has seen so far.
    camel::profile::planUpdateMarks(
        plan.storageReuseCount(StorageReuse::Input),
        plan.storageReuseCount(StorageReuse::ByArrayCount),
        plan.storageReuseCount(StorageReuse::Copy));
    // The table of the rows every back end runs (slot-ownership.cn.md): computed for every plan,
    // and checked against the executor's reading of it before the plan is handed out. A graph the
    // table refuses carries the refusal and no rows, and the refusal is what the check reports.
    if (withSlotTable) {
        planSlotRows(graph, plan, valueUses, calleeOf);
        if (plan.slotRowRefusal.empty()) {
            validateSlotRowsForExecution(graph, plan);
        }
        // The cut was made before the rows existed; order its chains now by what the rows do to
        // the frame's slots (drop waits for the chains that read the slot; read chains stay
        // parallel).
        orderRegionChainsByRows(plan);
    }
#ifndef NDEBUG
    // Every new plan is checked in a debug build: a table the walk wrote that does not hold its
    // own rows is a defect of the walk, and the sweep would only see it for the programs it
    // compiles. A graph the table refused is not a failure here -- the refusal is the answer it
    // gives.
    if (withSlotTable) {
        const ExecPlan::SlotCheck check = plan.checkSlotOwnership(graph);
        if (check.checked && !check.passed) {
            throw std::logic_error(
                std::format(
                    "the slot table of graph '{}' fails its check: {}",
                    graph.name(),
                    check.reason));
        }
    }
#endif
    checkLoopBodyRanges(graph, plan);
}

/// The values the graph answers with: the reference the caller takes over when the graph returns.
///
/// The plan resolves the tail through the forwarding nodes (`tailValueRef`), so the value named
/// there is the one the caller takes. A read of a field or element is not a forwarder for this
/// fact: its own value is the answer, while the operand it read keeps its last use at the read.
/// A tail branch answers through the arm that is taken, so every arm's result is one of these;
/// an arm that is a read answers what the read reads, not the container the read took it from.
/// `kept` is marked for each such value (a value the plan does not count stays unmarked: it has
/// no rows).
void markTailKeptValues(
    const GCGraph &graph, gc_node_ref_t tailValue, bool tailIsBranch,
    const std::vector<std::vector<gc_node_ref_t>> &carried,
    const std::vector<std::vector<gc_node_ref_t>> &incomingCarried, std::vector<uint8_t> &kept) {
    const size_t nodeCount = graph.nodeCount();
    if (tailValue == kInvalidNodeRef || tailValue >= nodeCount) {
        return;
    }
    std::vector<gc_node_ref_t> pending{tailValue};
    std::vector<uint8_t> walked(nodeCount, 0);
    while (!pending.empty()) {
        const gc_node_ref_t at = pending.back();
        pending.pop_back();
        if (at >= nodeCount || walked[at] != 0) {
            continue;
        }
        walked[at] = 1;
        const bool branch = at == tailValue ? tailIsBranch : graph.view().isBranchValue(at);
        if (branch) {
            for (const gc_node_ref_t arm : graph.view().armResultsOf(at)) {
                const gc_node_ref_t value = valueBehindGates(graph, arm);
                if (value != kInvalidNodeRef && value < nodeCount) {
                    pending.push_back(value);
                }
            }
            continue;
        }
        for (const gc_node_ref_t value : carried[at]) {
            if (value < nodeCount) {
                kept[value] = 1;
            }
        }
        for (const gc_node_ref_t value : incomingCarried[at]) {
            if (value < nodeCount) {
                kept[value] = 1;
            }
        }
    }
}

/// The arm results of the tail branch chain: the values a merge hands on as the graph's answer.
/// A kept arm result is read after the branch head by the arm that carries it; its last row clears
/// the arm slot after the merge has copied the answer to the merge's own slot, so a kept result the
/// chosen arm does not carry cannot leave its slot standing when its last row has already given
/// the kept reference back.
void markTailArmResults(
    const GCGraph &graph, gc_node_ref_t tailValue, bool tailIsBranch,
    std::vector<uint8_t> &isArmResult) {
    const size_t nodeCount = graph.nodeCount();
    if (tailValue == kInvalidNodeRef || tailValue >= nodeCount) {
        return;
    }
    std::vector<gc_node_ref_t> pending{tailValue};
    std::vector<uint8_t> walked(nodeCount, 0);
    while (!pending.empty()) {
        const gc_node_ref_t at = pending.back();
        pending.pop_back();
        if (at >= nodeCount || walked[at] != 0) {
            continue;
        }
        walked[at]        = 1;
        const bool branch = at == tailValue ? tailIsBranch : graph.view().isBranchValue(at);
        if (!branch) {
            continue;
        }
        for (const gc_node_ref_t arm : graph.view().armResultsOf(at)) {
            const gc_node_ref_t value = valueBehindGates(graph, arm);
            if (value == kInvalidNodeRef || value >= nodeCount) {
                continue;
            }
            if (graph.view().isBranchValue(value)) {
                pending.push_back(value);
                continue;
            }
            isArmResult[value] = 1;
        }
    }
}

/// The uses of every value, and route 4's "position of the last use" column.
///
/// The rule is written out in the header; what this function adds is the one thing the edges have
/// to be walked for: a merge's uses belong to the arms' values, because the merge hands on one of
/// them, and only that arm's value is the one whose reference comes back.
///
/// It is called from planStorageReuse, so that the last use
/// is computed once, not written a second time: the two walks read the same edges
/// (executionPredecessorsOf, the one shared answer to "whose value runs first"), so they are one
/// walk with two tables rather than two walks that must agree.
void planValueUses(
    const GCGraph &graph, ExecPlan &plan, ValueUses &uses, const runtime::CalleeGraphOf &calleeOf) {
    const size_t count     = plan.topo.size();
    const size_t nodeCount = graph.nodeCount();
    auto &carried          = uses.carried;
    auto &further          = uses.further;
    auto &usesAt           = uses.usesAt;
    auto &keptByProgram    = uses.keptByProgram;
    auto &incomingCarried  = uses.incomingCarried;
    auto &incomingFormal   = uses.incomingFormal;
    auto &externalValue    = uses.externalValue;
    carried.assign(nodeCount, {});
    further.assign(nodeCount, {});
    usesAt.assign(nodeCount, {});
    keptByProgram.assign(nodeCount, 0);
    incomingCarried.assign(nodeCount, {});
    incomingFormal.assign(nodeCount, 0);
    externalValue.assign(nodeCount, 0);
    uses.handoffAt.assign(nodeCount, {});
    uses.externalUses.clear();
    plan.lastUseAt.assign(count, ExecPlan::kNoLastUse);

    // The ports a call binds. A normal or declared `with` port is a formal the callee owns; it is
    // the value the caller handed off. A capture port (a closure's captured value, or a trailing
    // `with` port past the declared ones) is external: the closure owns the reference, and a call
    // that passes it on retains its own copy. Seed both so a reader of a port is a use of the port
    // and not of a value that has no producer; keep them out of `carried` so the storage-reuse
    // walk's answer for a `var` parameter stays the one it was.
    {
        auto seed = [&](gc_node_ref_t port) {
            if (port >= nodeCount) {
                return;
            }
            if (incomingCarried[port].empty()) {
                incomingCarried[port].push_back(port);
            }
        };
        for (const gc_node_ref_t port : graph.normPorts()) {
            if (port < nodeCount) {
                incomingFormal[port] = 1;
            }
            seed(port);
        }
        // The declared `with` ports are the graph's formals; a graph's captures are its closure
        // ports, marked external below.
        const auto with = graph.withPorts();
        for (const gc_node_ref_t port : with) {
            if (port >= nodeCount) {
                continue;
            }
            incomingFormal[port] = 1;
            seed(port);
        }
        for (const gc_node_ref_t port : graph.closureNodes()) {
            if (port < nodeCount) {
                externalValue[port] = 1;
            }
            seed(port);
        }
        // A loop's element ports are borrowed from the space the loop walks: the loop holds that
        // space while the rounds run, and a call inside a round that passes an element on retains
        // its own copy. Mark the element and round-index ports external like captures, so a region
        // call takes its copy at the call instead of returning the one the space holds. The state
        // ports after them are the round's state, accounted for by the loop, and stay unseeded
        // here.
        for (const camel::runtime::ExecLoop &loop : plan.loops) {
            if (!loop.iterates || loop.guard || loop.position >= plan.topo.size()) {
                continue;
            }
            const gc_node_ref_t loopNode = plan.topo[loop.position];
            for (const camel::graph::RegionId region : graph.view().regionsOwnedBy(loopNode)) {
                const std::span<const gc_node_ref_t> ports = graph.view().regionParameters(region);
                const size_t statePorts = std::min<size_t>(loop.stateCount, ports.size());
                for (size_t at = 0; at < ports.size() - statePorts; ++at) {
                    const gc_node_ref_t port = ports[at];
                    if (port < nodeCount) {
                        externalValue[port] = 1;
                    }
                    seed(port);
                }
            }
        }
    }

    // The values each node carries: `{its own}` for a producer, the union of its inputs for a node
    // that only carries a value on (a merge, a GATE, a port). A constant carries nothing: the
    // program holds it, and the graph neither takes nor gives it. A region's exit GATE carries only
    // what its **first** input carries: the normal inputs after it are the writes it waits on, and
    // `dataPredecessorsReadAsValues` says why that is not a use.
    for (size_t idx = 0; idx < count; ++idx) {
        if (plan.step[idx] == ExecStep::BranchHead) {
            continue; // the branch is read and written once, at its merge
        }
        const gc_node_ref_t at = plan.topo[idx];
        if (at >= nodeCount) {
            continue;
        }
        const GCNode *node = graph.node(at);
        // A removed place is not a constant, and the view answers `Data` for it; the conjunction
        // keeps `continue` for the records this test was written for.
        if (node == nullptr || (graph.view().contains(at) &&
                                graph.view().kindOf(at) == camel::graph::NodeKind::Data)) {
            continue; // a constant is the program's: the graph neither takes nor gives it
        }
        if (incomingFormal[at] || externalValue[at]) {
            continue; // a formal or capture port: seeded above, not a value this graph makes
        }
        // A part of a packed call's value that stands for a `var` argument (`runtime::
        // handedBackPlaceOf`) is read here as the value it is, not folded into the caller's place.
        // A member read answers a value of its own: it retains the member it answers, so its
        // reference is its own to give back, and a read of it is a use of that value. The callee's
        // update of the place copies when the value has another holder (the caller keeps one for
        // its later reads, the callee for its rounds): the member read then answers the copy while
        // the place still names the old array, and the reference the callee's formal takes over
        // and gives back is the copy's. The place keeps the rows of the call that reads it; the
        // part carries and answers itself (`markTailKeptValues` reads a member read the same way).
        if (!forwardsItsValue(graph.view(), at)) {
            carried[at].push_back(at);
            continue;
        }
        for (const gc_node_ref_t predecessor : dataPredecessorsReadAsValues(graph, at)) {
            for (const gc_node_ref_t value : carried[predecessor]) {
                if (std::find(carried[at].begin(), carried[at].end(), value) == carried[at].end()) {
                    carried[at].push_back(value);
                }
            }
            for (const gc_node_ref_t value : further[predecessor]) {
                if (std::find(further[at].begin(), further[at].end(), value) == further[at].end()) {
                    further[at].push_back(value);
                }
            }
            for (const gc_node_ref_t value : incomingCarried[predecessor]) {
                if (std::find(incomingCarried[at].begin(), incomingCarried[at].end(), value) ==
                    incomingCarried[at].end()) {
                    incomingCarried[at].push_back(value);
                }
            }
        }
    }

    // Who keeps what out of the graph: the program, when the value is the graph's result. The plan
    // resolves the result through the forwarding nodes (tailValueRef), so the value named there is
    // the one whose reference the caller takes over. A read of a field or element is not a
    // forwarder for this fact: its own value is the result the caller takes, while the operand it
    // read keeps its last use at the read; a tail branch resolves the same way through the arm
    // that is taken (`markTailKeptValues`).
    if (plan.tailValueRef != kInvalidNodeRef && plan.tailValueRef < nodeCount) {
        markTailKeptValues(
            graph,
            plan.tailValueRef,
            plan.tailValueIsBranch,
            carried,
            incomingCarried,
            keptByProgram);
    }
    for (const gc_node_ref_t tailCall : plan.tailCalls) {
        if (tailCall < nodeCount) {
            keptByProgram[tailCall] = 1;
        }
    }

    // The root graph keeps its values by the same rule as every other graph: a reference comes
    // back at the value's last use and is handed to its caller where the graph returns it. The
    // modules' top-level values are ordinary nodes of the root graph: a function that uses one
    // captures it and counts it, and an edit that inlines a function into the root changes no
    // value's owner. No value is marked kept for being in the root graph; the values kept above
    // (`markTailKeptValues`, `tailCalls`) are the graph's result, which its caller takes over.

    // A value's uses, by position: every node that reads it (through forwarding) is one use. A read
    // a gate takes to order a write is not one of these (`dataPredecessorsReadAsValues`). A
    // container that holds the value takes its own count when it is built or written, so the
    // container's later reads are not uses of this value: the reference the graph gives back
    // belongs to the value's own last use.
    for (size_t idx = 0; idx < count; ++idx) {
        if (plan.step[idx] == ExecStep::BranchHead) {
            continue; // the branch is read and written once, at its merge
        }
        const gc_node_ref_t at = plan.topo[idx];
        if (at >= nodeCount) {
            continue;
        }
        for (const gc_node_ref_t predecessor : dataPredecessorsReadAsValues(graph, at)) {
            for (const gc_node_ref_t value : carried[predecessor]) {
                usesAt[value].push_back(static_cast<uint32_t>(idx));
            }
            for (const gc_node_ref_t value : further[predecessor]) {
                usesAt[value].push_back(static_cast<uint32_t>(idx));
            }
            for (const gc_node_ref_t value : incomingCarried[predecessor]) {
                usesAt[value].push_back(static_cast<uint32_t>(idx));
            }
        }
    }

    // A JOIN's segment result is read by the consumption of the join, not by a node of this graph:
    // `openJoin` runs the segment and then reads its result out of the segment's slot. The use is
    // therefore not among the edges above, and a zero-use row at the producer would give the stream
    // or array back before the join could read it. Such a result is kept by the join's own frame
    // until the consumption ends. Only a result the segment makes is marked here; a result made
    // before the join is one of its captures and keeps the use its own node gives it.
    {
        const View &view = graph.view();
        std::optional<camel::runtime::ControlRegions> regions;
        for (size_t li = 0; li < count; ++li) {
            const gc_node_ref_t ref = plan.topo[li];
            if (view.kindOf(ref) != camel::graph::NodeKind::Join) {
                continue;
            }
            if (!regions) {
                regions.emplace(graph);
            }
            const std::vector<uint32_t> owned = view.regionsOwnedBy(ref);
            for (const uint32_t region : owned) {
                const gc_node_ref_t result = view.region(region).result;
                if (result >= nodeCount || carried[result].empty() ||
                    carried[result].front() != result) {
                    continue;
                }
                const uint32_t resultControl = regions->controlOf(result);
                for (const uint32_t ownedRegion : owned) {
                    if (regions->within(resultControl, ownedRegion)) {
                        keptByProgram[result] = 1;
                        break;
                    }
                }
            }
        }
    }

    // A JOIN reads the values its segments take from outside the join when it writes its recipe, at
    // the JOIN node's own position (`writeJoinRecipe`; the outer walk has already skipped the
    // segments by then). That read is a use of each captured value, even when no executed node in
    // the segment reads it as data: a stream recipe written just before the join would otherwise
    // look unused and its slot would be cleared before the recipe could capture it.
    for (const ExecJoin &join : plan.joins) {
        std::vector<gc_node_ref_t> captured;
        for (const gc_data_idx_t slot : join.inputSlots) {
            for (size_t ref = 0; ref < nodeCount && ref < plan.dataIndexByRef.size(); ++ref) {
                if (plan.dataIndexByRef[ref] != slot ||
                    (carried[ref].empty() && incomingCarried[ref].empty())) {
                    continue;
                }
                for (const gc_node_ref_t value : carried[ref]) {
                    if (std::find(captured.begin(), captured.end(), value) == captured.end()) {
                        captured.push_back(value);
                    }
                }
                for (const gc_node_ref_t value : incomingCarried[ref]) {
                    if (std::find(captured.begin(), captured.end(), value) == captured.end()) {
                        captured.push_back(value);
                    }
                }
            }
        }
        for (const gc_node_ref_t value : captured) {
            usesAt[value].push_back(static_cast<uint32_t>(join.position));
        }
    }

    // At a call, a formal argument is handed off, not given back at the call. The caller's
    // reference moves to the callee's formal (design `values-and-memory` 3: "实参在调用者最后一次
    // 用到它的地方移交，否则加一；被调者持有形参，在最后一次使用之后交还"). A constant or a
    // capture is the exception the same section states: its read is borrowed, so the caller cannot
    // transfer the pool's or the closure's reference -- it retains a copy at the call and hands
    // that copy off. Both are recorded here, at the call position, and the row builder below turns
    // them into `Handoff` and `Retain` rows instead of the give-back that non-handoff uses keep.
    {
        auto constantOf = [&](auto &&self, gc_node_ref_t ref) -> gc_node_ref_t {
            if (ref >= nodeCount) {
                return kInvalidNodeRef;
            }
            const GCNode *node = graph.node(ref);
            if (node == nullptr) {
                return kInvalidNodeRef;
            }
            if (node->kind == GCNodeKind::Data) {
                return ref;
            }
            if (!forwardsItsValue(graph.view(), ref)) {
                return kInvalidNodeRef;
            }
            gc_node_ref_t found = kInvalidNodeRef;
            for (const gc_node_ref_t predecessor : dataPredecessorsReadAsValues(graph, ref)) {
                if (predecessor >= nodeCount || !further[predecessor].empty() ||
                    !carried[predecessor].empty() || !incomingCarried[predecessor].empty()) {
                    return kInvalidNodeRef;
                }
                const gc_node_ref_t constant = self(self, predecessor);
                if (constant == kInvalidNodeRef) {
                    return kInvalidNodeRef;
                }
                if (found != kInvalidNodeRef && found != constant) {
                    return kInvalidNodeRef;
                }
                found = constant;
            }
            return found;
        };
        for (size_t idx = 0; idx < count; ++idx) {
            if (plan.step[idx] == ExecStep::BranchHead) {
                continue;
            }
            const gc_node_ref_t at = plan.topo[idx];
            if (at >= nodeCount) {
                continue;
            }
            const camel::graph::NodeKind kind = graph.view().kindOf(at);
            if (kind != camel::graph::NodeKind::Func && kind != camel::graph::NodeKind::Call) {
                continue;
            }
            const GCGraph *target = calleeOf ? calleeOf(graph, at) : nullptr;
            const std::span<const gc_node_ref_t> normArgs = graph.normInputsOf(at);
            const std::span<const gc_node_ref_t> withArgs = graph.withInputsOf(at);
            size_t declared = target != nullptr ? declaredWithPorts(*target) : 0;
            if (target == nullptr && kind == camel::graph::NodeKind::Call && !withArgs.empty()) {
                // An indirect CALL has no callee graph yet; its function value carries the
                // callee's signature. The plan and the runtime read the `with` formals from the
                // same rule so that the caller and the callee agree on what they hand off.
                const camel::core::type::Type *calleeType = graph.view().typeOf(withArgs.front());
                const camel::core::type::FunctionType *calleeSignature =
                    calleeType != nullptr &&
                            calleeType->code() == camel::core::type::TypeCode::Function
                        ? static_cast<const camel::core::type::FunctionType *>(calleeType)
                        : nullptr;
                declared =
                    camel::runtime::indirectCallWithArguments(graph, at, calleeSignature).handedOff;
            }
            // A call inside a repetition can pass the round's state port on to the callee: the
            // one state value a round carries, or one of the components a loop holds its state
            // in. Either port is not seeded as an incoming value (the loop owns the state's base,
            // in the round's value slot or in the component's own slot), so it is external to
            // this value walk; the call retains a copy and hands that copy off rather than moving
            // the loop's base. The callee's formal still needs a reference of its own, whichever
            // of the two ways the loop keeps its state.
            std::vector<uint8_t> loopStatePort(nodeCount, 0);
            std::vector<uint8_t> stateComponentPort(nodeCount, 0);
            for (const camel::runtime::ExecLoop &loop : plan.loops) {
                if (loop.stateCount == 0 || loop.bodyRegion == 0) {
                    continue;
                }
                const std::span<const gc_node_ref_t> ports =
                    graph.view().regionParameters(loop.bodyRegion);
                if (ports.size() < loop.stateCount) {
                    continue;
                }
                const bool components =
                    loop.roundReturn == camel::runtime::ExecLoop::RoundReturn::StateComponents;
                const size_t first = ports.size() - loop.stateCount;
                for (size_t j = 0; j < loop.stateCount; ++j) {
                    const gc_node_ref_t port = ports[first + j];
                    if (port >= nodeCount) {
                        continue;
                    }
                    if (components) {
                        stateComponentPort[port] = 1;
                    } else {
                        loopStatePort[port] = 1;
                    }
                }
            }
            auto statePortBehind = [&](auto &&self, gc_node_ref_t ref) -> gc_node_ref_t {
                if (ref >= nodeCount) {
                    return kInvalidNodeRef;
                }
                if (loopStatePort[ref] != 0 || stateComponentPort[ref] != 0) {
                    return ref;
                }
                if (!forwardsItsValue(graph.view(), ref)) {
                    return kInvalidNodeRef;
                }
                for (const gc_node_ref_t predecessor : dataPredecessorsReadAsValues(graph, ref)) {
                    const gc_node_ref_t found = self(self, predecessor);
                    if (found != kInvalidNodeRef) {
                        return found;
                    }
                }
                return kInvalidNodeRef;
            };
            auto noteArgument     = [&](gc_node_ref_t pred) {
                if (pred >= nodeCount) {
                    return;
                }
                gc_node_ref_t constant = kInvalidNodeRef;
                if (carried[pred].empty() && incomingCarried[pred].empty() &&
                    further[pred].empty()) {
                    constant = constantOf(constantOf, pred);
                }
                if (constant != kInvalidNodeRef) {
                    if (valueIsCounted(graph.view(), constant)) {
                        uses.externalUses.push_back(
                            ValueUses::ExternalUse{
                                .value       = constant,
                                .position    = static_cast<uint32_t>(idx),
                                .staticValue = true});
                    }
                    return; // a constant was never a use row of its own
                }
                // A branch can carry a captured value and a value this graph makes behind one
                // argument. The call reads whichever arm is taken, and the uses of the call in
                // `usesAt` are the union of all three carrier tables. The handoff must be that
                // same union: taking only the first non-empty table would hand off the captured
                // alternative and give the produced arm's reference back at the call, leaving the
                // argument the callee actually reads without a reference of its own.
                std::vector<gc_node_ref_t> values;
                const auto appendValues = [&](const std::vector<gc_node_ref_t> &from) {
                    for (const gc_node_ref_t value : from) {
                        if (std::find(values.begin(), values.end(), value) == values.end()) {
                            values.push_back(value);
                        }
                    }
                };
                appendValues(further[pred]);
                appendValues(incomingCarried[pred]);
                appendValues(carried[pred]);
                if (values.empty()) {
                    const gc_node_ref_t statePort = statePortBehind(statePortBehind, pred);
                    if (statePort != kInvalidNodeRef) {
                        if (valueIsCounted(graph.view(), statePort)) {
                            uses.externalUses.push_back(
                                ValueUses::ExternalUse{
                                    .value       = statePort,
                                    .position    = static_cast<uint32_t>(idx),
                                    .staticValue = false});
                        }
                        return;
                    }
                    ASSERT(
                        !valueIsCounted(graph.view(), pred),
                        std::format(
                            "Counted call argument has no holder: graph '{}', node {}, argument "
                            "{}.",
                            graph.view().name(),
                            at,
                            pred));
                    return;
                }
                for (const gc_node_ref_t value : values) {
                    if (value >= nodeCount || !valueIsCounted(graph.view(), value)) {
                        continue;
                    }
                    if (externalValue[value]) {
                        uses.externalUses.push_back(
                            ValueUses::ExternalUse{
                                .value       = value,
                                .position    = static_cast<uint32_t>(idx),
                                .staticValue = false});
                    } else {
                        ++uses.handoffAt[value][static_cast<uint32_t>(idx)];
                    }
                }
            };
            for (const gc_node_ref_t arg : normArgs) {
                noteArgument(arg);
            }
            if (kind == camel::graph::NodeKind::Func) {
                const size_t formals = std::min(declared, withArgs.size());
                for (size_t at = 0; at < formals; ++at) {
                    noteArgument(withArgs[at]);
                }
            } else if (declared != 0 && !withArgs.empty()) {
                // CALL's first with argument is the function value; the declared `with` formals
                // follow it. Trailing capture arguments stay give-back uses (captures are owned by
                // the closure, not moved by the call).
                const size_t formals = std::min(declared, withArgs.size() - 1);
                for (size_t at = 0; at < formals; ++at) {
                    noteArgument(withArgs[at + 1]);
                }
            }
        }
    }

    // Route 4's column, filled from the same walk: for every value this graph makes, the position
    // after which it is never read again. A value nothing reads has no such position and says so
    // instead of naming its own.
    for (size_t idx = 0; idx < count; ++idx) {
        if (plan.step[idx] == ExecStep::BranchHead) {
            continue; // the branch is read and written once, at its merge
        }
        const gc_node_ref_t value = plan.topo[idx];
        if (value >= nodeCount) {
            continue;
        }
        const bool made = !carried[value].empty() && carried[value].front() == value;
        const bool incoming =
            !incomingCarried[value].empty() && incomingCarried[value].front() == value;
        if (!made && !incoming) {
            continue;
        }
        if (!usesAt[value].empty()) {
            plan.lastUseAt[idx] = *std::max_element(usesAt[value].begin(), usesAt[value].end());
        }
    }
}

/// Whether the plan runs the position `at` more than once while the value made at `produced` is
/// held from outside that repetition: a loop's round runs its range again, and this value's
/// production is not in the range that repeats here.
///
/// The count is one last use on the execution order (design principles 3.5:
/// the analysis is the plan's, once, and every back end follows it), and the execution
/// order of a loop is not linear -- its round's range [begin, position] is run again. That changes
/// nothing for a value the round itself makes: its holds and its give-backs are both inside the
/// range, so they balance per round. It changes everything for a value the range reads from
/// outside: the plan takes its holds once, before the loop, while the use recurs every round, so a
/// give-back placed at that use releases the value at the end of the first round and the second
/// round reads a value the count already said was dead. With a `Ref` handle that is
/// `state::get` on a disposed box, "the value is not a reference", on the second round of a loop
/// that read it correctly on the first.
///
/// The answer for such a use is not another position inside the round: the loop's frame is one of
/// the value's holders until the loop ends, and the one position of the plan that runs once at that
/// moment is the LOOP node's own position -- every other position the round runs is run again, and
/// the LOOP node is not an operator, so the count is not applied there by a back end. It is applied
/// there by the loop itself: `loopEnd` (camel/execute/loop_frame.h) hands the rows laid at the LOOP
/// node's position to `applyRefEntriesForLoopExit` when the loop leaves.
///  This function names that loop -- the outermost one
/// whose round runs the use and does not make the value, because that is the last round the value
/// must live through -- and `nullopt` when the use is not inside such a loop.
///
/// A value a CALL or a construction makes, whose hold has to be taken inside a loop's round, has a
/// position before the loop that writes a row of it: the position is the loop's own (the paragraph
/// above), so the shape is closed:
/// `test/cases/para/core/call_box_before_loop_gives_its_box_back.cml` makes a box by a call
/// *before* a loop, reads it on every round and by nothing after, and reads `created=1 released=1
/// live=0` on nvm, fvm, jit and prl
/// (`test/cases/para/core/call_box_gives_its_boxes_back.cml` covers the call *inside* a round,
/// `released=10 live=0`).
///
/// A value a *round* makes and the graph keeps -- `last = escaped_box(i)` inside the round, read
/// after the loop -- is measured by `test/cases/para/core/box_of_a_round_gives_each_box_back.cml`:
/// the four boxes (one before the loop and one in each of three rounds) each give their count back,
/// reading `created=4 released=4 live=0` on nvm, fvm, jit and prl, and the read after the loop
/// prints 2.
std::optional<uint32_t> loopRepeatingOver(const ExecPlan &plan, size_t produced, size_t at) {
    std::optional<uint32_t> exit;
    for (const ExecLoop &loop : plan.loops) {
        if (at < loop.begin || at > loop.position) {
            continue;
        }
        if (produced >= loop.begin && produced <= loop.position) {
            continue; // the value is one of the round's own: hold and give-back are per round
        }
        if (!exit || loop.position > *exit) {
            exit = loop.position;
        }
    }
    return exit;
}

/// `--gc-check counts`: the copy rows of every value balance on their own, and every counted
/// formal of a direct callee has exactly one Handoff row at the call position. The first names a
/// copy given back with none taken; the second names a call whose argument reference has no row,
/// with the graph, call node, callee and the number of counted formals and handoff rows.
void verifyRefCopyRows(
    const ExecPlan &plan, const GCGraph &graph, const runtime::CalleeGraphOf &calleeOf) {
    if (!camel::core::mm::allocatorChecks().checkCounts) {
        return;
    }
    const size_t values = plan.topoIndexByRef.size();
    std::vector<uint32_t> retained(values, 0);
    std::vector<uint32_t> given(values, 0);
    for (const ExecPlan::RefAction &action : plan.refActions) {
        if (action.value >= values) {
            continue;
        }
        if (action.kind == ExecPlan::RefEntryKind::Retain) {
            retained[action.value] += action.count;
        } else if (!action.returnsBase) {
            given[action.value] += action.count;
        }
    }
    for (size_t value = 0; value < values; ++value) {
        if (retained[value] == given[value]) {
            continue;
        }
        std::fprintf(
            stderr,
            "C694 plan copy balance: value=%zu topo=%zu retained=%u given=%u graph=%.*s\n",
            value,
            plan.topoIndexByRef[value],
            retained[value],
            given[value],
            (int)graph.view().name().size(),
            graph.view().name().data());
        for (const ExecPlan::RefAction &action : plan.refActions) {
            if (action.value != value) {
                continue;
            }
            std::fprintf(
                stderr,
                "C694 plan row: slot=%u count=%u kind=%d returnsBase=%d releasesSlot=%d "
                "usesProduced=%d\n",
                (unsigned)action.slot,
                action.count,
                (int)action.kind,
                (int)action.returnsBase,
                (int)action.releasesSlot,
                (int)action.usesProduced);
        }
    }
    if (!calleeOf) {
        return;
    }
    for (size_t at = 0; at < plan.directCallTargetIds.size(); ++at) {
        if (plan.directCallTargetIds[at] == kInvalidGraphId) {
            continue;
        }
        const GCGraph *callee = calleeOf(graph, plan.topo[at]);
        if (callee == nullptr) {
            continue;
        }
        size_t countedFormals = 0;
        for (const gc_node_ref_t port : callee->view().ports(camel::graph::PortGroup::Normal)) {
            if (valueIsCounted(callee->view(), port)) {
                ++countedFormals;
            }
        }
        for (const gc_node_ref_t port : callee->view().ports(camel::graph::PortGroup::Context)) {
            if (valueIsCounted(callee->view(), port)) {
                ++countedFormals;
            }
        }
        size_t handoffs = 0;
        for (const ExecPlan::RefEntry &entry : plan.refEntriesAt(at)) {
            if (entry.kind == ExecPlan::RefEntryKind::Handoff) {
                ++handoffs;
            }
        }
        if (handoffs == countedFormals) {
            continue;
        }
        std::fprintf(
            stderr,
            "C694 plan call handoff: graph=%.*s node=%zu callee=%.*s countedFormals=%zu "
            "handoffRows=%zu\n",
            (int)graph.view().name().size(),
            graph.view().name().data(),
            (size_t)plan.topo[at],
            (int)callee->view().name().size(),
            callee->view().name().data(),
            countedFormals,
            handoffs);
    }
}

/// The references that come back and the holds they are balanced by, as rows of the plan. The rule
/// is written out in the header; the placement of the rows is what the last-use column is for: a
/// reference packed into another value comes back where that value's own last use is, so the column
/// is the one answer both tables read.
void planRefRows(
    const GCGraph &graph, ExecPlan &plan, const ValueUses &uses,
    const std::vector<uint32_t> &forkReturnAt, const runtime::CalleeGraphOf &calleeOf) {
    const size_t count        = plan.topo.size();
    const size_t nodeCount    = graph.nodeCount();
    const auto &carried       = uses.carried;
    const auto &further         = uses.further;
    const auto &incomingCarried = uses.incomingCarried;
    const auto &externalValue   = uses.externalValue;
    const auto &usesAt        = uses.usesAt;
    const auto &keptByProgram = uses.keptByProgram;
    // The values the tail branch chain hands on. Their kept reference lives through the arm's
    // last row, which clears the arm slot after the merge has carried the answer on.
    std::vector<uint8_t> tailArmResult(nodeCount, 0);
    if (plan.tailValueIsBranch && plan.tailValueRef != kInvalidNodeRef &&
        plan.tailValueRef < nodeCount) {
        markTailArmResults(graph, plan.tailValueRef, plan.tailValueIsBranch, tailArmResult);
    }
    plan.refHoldsAt.assign(count, 0);
    plan.refProducedAt.assign(count, 0);
    plan.refKeptAt.assign(count, 0);
    plan.refTransfersOperandAt.assign(count, 0);
    {
        const auto &operatorTable = camel::core::OperatorTable::instance();
        for (size_t idx = 0; idx < count && idx < plan.storageReuseAt.size(); ++idx) {
            const GCNode *node = graph.node(plan.topo[idx]);
            if (node == nullptr ||
                graph.view().kindOf(plan.topo[idx]) != camel::graph::NodeKind::Oper) {
                continue;
            }
            const auto *body = graph.nodeBodyAs<GCOperBody>(plan.topo[idx]);
            if (body == nullptr) {
                continue;
            }
            const camel::runtime::StorageReuse reuse = plan.storageReuseAt[idx];
            if (reuse == camel::runtime::StorageReuse::Input ||
                reuse == camel::runtime::StorageReuse::ByArrayCount ||
                operatorTable.reusesOperand(body->uri())) {
                plan.refTransfersOperandAt[idx] = 1;
            }
        }
    }
    // Appended in topo order by the walk below, so the list is sorted and unique. With no
    // incoming reference formal it stays empty: `applyRefIncomingFormals` walks it at a call, and
    // a graph with no such formal walks nothing instead of a column as long as its node table.
    plan.refIncomingPositions.clear();
    plan.refExternalAt.assign(nodeCount, 0);
    plan.refBorrowedAt.assign(nodeCount, 0);
    // A value the graph reads but does not own and that can carry a count is borrowed from its
    // owner (a capture port or a `with` port); the graph's return rule reads this fact.
    // A constant is the program's and is not one of these: the graph arena keeps its compile-time
    // values for the life of the program, so a return of one takes no reference.
    for (size_t value = 0; value < nodeCount; ++value) {
        if (externalValue[value] != 0 && valueIsCounted(graph.view(), value)) {
            plan.refBorrowedAt[value] = 1;
        }
    }
    plan.refGiveBackOffsets.assign(count + 1, 0);
    plan.refEntryOffsets.assign(count + 1, 0);
    plan.refEntries.clear();
    plan.refGiveBacks.clear();
    plan.refEntryFormalGiveBacks.clear();

    // The rows, in topo order so that the table is a function of the graph and nothing else. A
    // give-back row is laid out with one question only the planner asks: whether it is the last row
    // of a kept arm result of a tail branch. That question decides whether the row returns the
    // slot's base, and no back end reads it, so it stays beside the plan's row and not in it.
    struct PlannedGiveBack {
        ExecPlan::RefGiveBack row;
        bool keptRelease = false;
    };
    std::vector<std::vector<PlannedGiveBack>> rows(count);
    struct HoldRow {
        gc_node_ref_t value;
        uint32_t count;
        bool preCall;
    };
    struct HandoffRow {
        gc_node_ref_t value;
        bool returnsBase;
        bool releasesSlot;
    };
    // The holds, one per reference taken beyond a value's own, by the position that takes it; and
    // the handoffs, by the call position where the reference moves to the formal.
    std::vector<std::vector<HoldRow>> holds(count);
    std::vector<std::vector<HandoffRow>> handoffRows(count);
    // The references a value's frame is holding when it reaches a branch head: its base (when it
    // has one) plus the copies prefetched before the branch. The arm-release table is laid from
    // this number, not from the rows, because a per-round retain is taken inside the loop and is
    // not part of what is held before the branch.
    std::unordered_map<gc_node_ref_t, uint32_t> heldAtStart;
    for (size_t idx = 0; idx < count; ++idx) {
        if (plan.step[idx] == ExecStep::BranchHead) {
            continue; // the branch is read and written once, at its merge
        }
        const gc_node_ref_t value = plan.topo[idx];
        if (value >= nodeCount) {
            continue; // a node the plan does not run
        }
        const bool incomingFormal = uses.incomingFormal[value] != 0;
        if (uses.externalValue[value] != 0) {
            continue; // a capture port: its rows are the call-site retain+handoff ones, below
        }
        // The values the table carries: `{its own}` for a producer, the union of its inputs for a
        // carrier (a merge, a GATE or a port). A formal port is not made here: it arrives with the
        // call, and the plan's incoming base is the reference the caller transferred.
        const bool made    = !carried[value].empty() && carried[value].front() == value;
        if (!made && !incomingFormal) {
            continue; // a forwarder, a port, a constant, or a value nothing counts
        }
        const bool counted = valueIsCounted(graph.view(), value);
        if (!counted) {
            // A value whose type the count owns nothing of has no base, no hold and no row to plan:
            // the run answers each of its rows from the slot's type and skips it, so a row laid for
            // it is only read and skipped -- once per node of every round of a loop it sits in.
            continue;
        }
        const bool produced = made && !incomingFormal;
        const std::vector<uint32_t> &usePositions = usesAt[value];
        const uint32_t useCount                   = static_cast<uint32_t>(usePositions.size());
        const bool kept                           = keptByProgram[value] != 0;
        // Ordinary straight-line values: every use is a borrow. The one reference is the base in
        // this value's slot; a use that stores the value in another holder takes its own reference
        // at the operator, and only a call handoff or the last use needs a row. A value that
        // crosses a loop, branch, join or fork keeps the round-aware rows below until those rows
        // are rewritten with the loop and stream holders. A Bind use is a slot that owns its value,
        // not a borrow.
        auto positionIsStructured = [&plan](uint32_t position) noexcept {
            for (const ExecLoop &loop : plan.loops) {
                if (position >= loop.begin && position <= loop.position) {
                    return true;
                }
            }
            for (const ExecBranch &branch : plan.branches) {
                if (position >= branch.head && position <= branch.merge) {
                    return true;
                }
            }
            for (const ExecJoin &join : plan.joins) {
                if (position >= join.begin && position <= join.position) {
                    return true;
                }
            }
            return false;
        };
        bool borrowReads =
            (produced || incomingFormal) && !positionIsStructured(static_cast<uint32_t>(idx));
        uint32_t lastUsePosition = 0;
        for (const uint32_t position : usePositions) {
            if (!borrowReads) {
                break;
            }
            if (positionIsStructured(position)) {
                borrowReads = false;
                break;
            }
            if (position < forkReturnAt.size() && forkReturnAt[position] != UINT32_MAX) {
                borrowReads = false;
                break;
            }
            const GCNode *user = graph.node(plan.topo[position]);
            if (user != nullptr && user->kind == GCNodeKind::Bind) {
                borrowReads = false;
                break;
            }
            lastUsePosition = std::max(lastUsePosition, position);
        }
        // A use the plan runs more than once while the value it reads is made outside that
        // repetition cannot have its row at the use: the round would run it again and give the
        // reference back at the end of the first round. It is due at the exit of the outermost
        // loop that repeats over it (`loopRepeatingOver`), which is the one position of the
        // plan that runs once when the reading stops. One row per use, because each use holds
        // a reference of its own: two loops that each read the value give back at their own
        // exits, and neither one's exit is the other's.
        //
        // A fork group holds the value through the group's join: two of its chains read it
        // while they may run at once, so a use inside the group returns the reference only
        // there. A top-level group keeps its per-use rows (its join row is left for a later
        // step).
        //
        // A formal argument is different: its reference moves to the callee's formal at the
        // call, so the row is a handoff at the call position and not a give-back at a loop exit.
        // An argument read once and left there transfers its base; one read again (a loop, or a
        // second use) leaves the base for the other rows and hands off a copy taken at the call.
        uint32_t held         = 0;
        uint32_t handoffCount = 0;
        uint32_t perRound     = 0;
        std::vector<uint32_t> repeatedHandoffPositions;
        std::unordered_map<uint32_t, uint32_t> remainingHandoffs = uses.handoffAt[value];
        size_t lastGiveAt                                        = SIZE_MAX;
        size_t lastGiveIndex                                     = 0;
        size_t lastHandoffAt                                     = SIZE_MAX;
        size_t lastHandoffIndex                                  = 0;
        bool lastHandoffRepeated                                 = false;
        std::optional<uint32_t> lastHandoffExit;
        const auto addGiveRow = [&](uint32_t at, ExecPlan::RefGiveBack row) {
            if (lastGiveAt == SIZE_MAX || at >= lastGiveAt) {
                lastGiveAt    = at;
                lastGiveIndex = rows[at].size();
            }
            rows[at].push_back(PlannedGiveBack{.row = row});
        };
        for (const uint32_t usePosition : usePositions) {
            if (auto hand = remainingHandoffs.find(usePosition);
                hand != remainingHandoffs.end() && hand->second != 0) {
                --hand->second;
                const auto exit =
                    counted ? loopRepeatingOver(plan, idx, usePosition) : std::optional<uint32_t>{};
                // The row is at the call itself; it is not hoisted to a loop's exit, because the
                // callee owns the reference only for this round. A repeated handoff also retains a
                // copy at the call (below), so the caller's base survives the round.
                const size_t rowIndex = handoffRows[usePosition].size();
                handoffRows[usePosition].push_back(
                    HandoffRow{.value = value, .returnsBase = false, .releasesSlot = false});
                if (lastHandoffAt == SIZE_MAX || usePosition >= lastHandoffAt) {
                    lastHandoffAt       = usePosition;
                    lastHandoffIndex    = rowIndex;
                    lastHandoffRepeated = exit.has_value();
                    lastHandoffExit     = exit;
                }
                if (exit.has_value()) {
                    ++perRound;
                    repeatedHandoffPositions.push_back(usePosition);
                }
                ++handoffCount;
                ++held;
                continue;
            }
            if (borrowReads && usePosition != lastUsePosition) {
                continue; // a read before the last one only borrows the base
            }
            const auto exit =
                counted ? loopRepeatingOver(plan, idx, usePosition) : std::optional<uint32_t>{};
            const uint32_t joinAt =
                usePosition < forkReturnAt.size() ? forkReturnAt[usePosition] : UINT32_MAX;
            const uint32_t at = joinAt != UINT32_MAX ? joinAt : (exit ? *exit : usePosition);
            addGiveRow(at, ExecPlan::RefGiveBack{.value = value, .at = plan.topo[at], .count = 1});
            ++held;
        }
        if (useCount == 0 && !kept) {
            // Born with a reference nothing reads: it comes back as soon as the value exists, at
            // the node that made it. A formal with no reader gives its base back at entry.
            addGiveRow(
                idx,
                ExecPlan::RefGiveBack{.value = value, .at = plan.topo[idx], .count = 1});
            ++held;
        }
        // Which row moves the base: the last give-back if one runs after every handoff, the last
        // handoff if it is read once, or a give-back at the loop's exit when the last handoff
        // repeats and nothing later reads the value. A kept value transfers no base at all; a
        // kept tail arm result clears its arm slot at its last give-back, with the merge's own
        // slot holding the answer the caller takes over.
        enum class BaseMode : uint8_t { Kept, KeptRelease, Give, Handoff, Synthetic };
        BaseMode baseMode = BaseMode::Give;
        if (kept) {
            baseMode = tailArmResult[value] != 0 ? BaseMode::KeptRelease : BaseMode::Kept;
        } else if (handoffCount == 0) {
            baseMode = BaseMode::Give;
        } else if (lastGiveAt != SIZE_MAX && lastGiveAt >= lastHandoffAt) {
            // A give-back at the same position is the post-call row of the callee function value
            // or another use; it runs after the pre-call handoffs.
            baseMode = BaseMode::Give;
        } else if (lastHandoffRepeated) {
            baseMode = BaseMode::Synthetic;
        } else {
            baseMode = BaseMode::Handoff;
        }
        if (baseMode == BaseMode::Synthetic) {
            ASSERT(lastHandoffExit.has_value(), "A repeated handoff names the loop it repeats in.");
            addGiveRow(
                *lastHandoffExit,
                ExecPlan::RefGiveBack{
                    .value = value,
                    .at    = plan.topo[*lastHandoffExit],
                    .count = 1});
            ++held;
        }
        // Mark the one row that clears the slot and returns the base. A value the graph keeps
        // leaves its reference in the slot for the caller; none of its rows may clear it.
        if (baseMode == BaseMode::Give) {
            if (lastGiveAt != SIZE_MAX) {
                rows[lastGiveAt][lastGiveIndex].row.releasesSlot = true;
            }
        } else if (baseMode == BaseMode::KeptRelease) {
            // An arm result the tail PICK may hand on: its last use empties the arm slot. The row
            // still gives back the use it counts (not the base), and the slot's emptied hold and
            // any prefetched copies left for the unselected arm come back with it. The chosen
            // arm's result reference is copied to the PICK's slot at the merge before this row
            // runs, so the caller takes the one reference over from there. The planner's own mark
            // says this row returns no base; the plan's row only says it releases the slot.
            if (lastGiveAt != SIZE_MAX) {
                rows[lastGiveAt][lastGiveIndex].row.releasesSlot = true;
                rows[lastGiveAt][lastGiveIndex].keptRelease      = true;
            }
        } else if (baseMode == BaseMode::Handoff) {
            handoffRows[lastHandoffAt][lastHandoffIndex].releasesSlot = true;
            handoffRows[lastHandoffAt][lastHandoffIndex].returnsBase  = produced || incomingFormal;
        } else if (baseMode == BaseMode::Synthetic) {
            rows[lastGiveAt][lastGiveIndex].row.releasesSlot = true;
        }
        // The holds the plan takes, beyond the reference a value is born with: one for each
        // reference it gives back or hands off, less that own reference, and one more when the
        // graph keeps it. Every row is written now -- there is no position that cannot take one --
        // and a loop's exits are counted one each because each of them gives one back. A repeated
        // handoff takes its copies at the calls (one per round), so the producer's prefetch leaves
        // those out.
        const uint32_t copies = static_cast<uint32_t>(held + (kept ? 1u : 0u)) - 1u;
        ASSERT(copies >= perRound, "A repeated handoff takes more copies than the value holds.");
        const uint32_t prefetch = copies - perRound;
        if (prefetch != 0) {
            holds[idx].push_back(
                HoldRow{.value = value, .count = prefetch, .preCall = incomingFormal});
            plan.refHoldsAt[idx] += prefetch;
        }
        for (const uint32_t position : repeatedHandoffPositions) {
            holds[position].push_back(HoldRow{.value = value, .count = 1, .preCall = true});
            plan.refHoldsAt[position] += 1;
        }
        heldAtStart[value] = (produced || incomingFormal ? 1u : 0u) + prefetch;
        // A formal's base is the incoming reference the caller transferred; it is not produced
        // here. Every other counted value the plan names is born with a reference of its own: an
        // operator's result is owned, and a call's result is handed back by the callee's frame.
        if (produced) {
            plan.refProducedAt[idx] = 1;
        }
        if (incomingFormal) {
            plan.refIncomingPositions.push_back(static_cast<uint32_t>(idx));
        }
        plan.refKeptAt[idx] = kept ? 1 : 0;
    }
    // A formal nothing reads is no input of any node the exit depends on, so the order the plan is
    // laid in (`computeExecutionOrder`) names no port for it and the walk above lays no row. Its
    // base still arrives with the call and is this graph's, as a zero-use formal the walk names
    // arrives owning: the entry gives it back, the same row that formal gets, or the caller's
    // handed-off reference stays in the port slot the frame never returns. The rows are built
    // here rather than from the walk because there is no position to key them by.
    const auto addUnlaidFormal = [&](gc_node_ref_t port) {
        if (port >= nodeCount || uses.incomingFormal[port] == 0 || uses.externalValue[port] != 0) {
            return;
        }
        if (port < plan.topoIndexByRef.size() &&
            plan.topoIndexByRef[port] != ExecPlan::kNotInPlan) {
            return;
        }
        if (!valueIsCounted(graph.view(), port)) {
            return;
        }
        const GCNode *node = graph.node(port);
        if (node == nullptr || node->dataIndex == 0) {
            return;
        }
        plan.refEntryFormalGiveBacks.push_back(
            ExecPlan::RefAction{
                .slot         = node->dataIndex,
                .count        = 1,
                .kind         = ExecPlan::RefEntryKind::GiveBack,
                .usesProduced = false,
                .releasesSlot = true,
                .returnsBase  = true,
                .preCall      = true,
                .value        = port});
    };
    for (const gc_node_ref_t port : graph.normPorts()) {
        addUnlaidFormal(port);
    }
    for (const gc_node_ref_t port : graph.withPorts()) {
        addUnlaidFormal(port);
    }
    // The call-site rows for a constant or a capture: a constant is borrowed from the static area
    // and a capture is borrowed from the closure, so neither can transfer its base. The caller
    // retains a copy at the call and hands that copy off; the callee's formal then holds it like
    // any other incoming formal.
    for (const ValueUses::ExternalUse &external : uses.externalUses) {
        if (external.value >= nodeCount || external.position >= count) {
            continue;
        }
        const GCNode *node = graph.node(external.value);
        if (node == nullptr || !valueIsCounted(graph.view(), external.value)) {
            continue;
        }
        plan.refExternalAt[external.value] = 1;
        if (external.value < plan.dataIndexByRef.size()) {
            plan.dataIndexByRef[external.value] = node->dataIndex;
        }
        holds[external.position].push_back(
            HoldRow{.value = external.value, .count = 1, .preCall = true});
        plan.refHoldsAt[external.position] += 1;
        handoffRows[external.position].push_back(
            HandoffRow{.value = external.value, .returnsBase = false, .releasesSlot = false});
    }
    plan.refGiveBackAt.assign(count, 0);
    // The planner's mark for each give-back, in the order the plan's rows are laid out: the plan's
    // row says a kept arm result releases its slot, and this says the row is that kept arm result
    // and so returns no base. Only the entry-to-action step below reads it.
    std::vector<uint8_t> keptGiveBack;
    keptGiveBack.reserve(rows.size());
    for (size_t idx = 0; idx < count; ++idx) {
        plan.refGiveBackOffsets[idx] = static_cast<uint32_t>(plan.refGiveBacks.size());
        for (const PlannedGiveBack &planned : rows[idx]) {
            const ExecPlan::RefGiveBack &row = planned.row;
            plan.refGiveBacks.push_back(row);
            keptGiveBack.push_back(planned.keptRelease ? 1 : 0);
            // The same schedule as a per-position count: what an instruction emitted at this
            // position would do -- the holds taken are the table's copies, these are the
            // give-backs.
            plan.refGiveBackAt[idx] += row.count;
        }
    }
    plan.refGiveBackOffsets[count] = static_cast<uint32_t>(plan.refGiveBacks.size());

    // The same schedule as the entries a back end reads, one row per thing to do. The holds are the
    // references beyond a value's own that the position takes, the give-backs the rows just laid
    // out, in the same order at the same positions. The planner's mark for each entry stays beside
    // the entries here, aligned with them: it is not one of the plan's columns.
    std::vector<uint8_t> keptEntry;
    keptEntry.reserve(plan.refEntries.size() + plan.refEntryFormalGiveBacks.size());
    plan.refEntryOffsets[0] = 0;
    for (size_t idx = 0; idx < count; ++idx) {
        for (const HoldRow &hold : holds[idx]) {
            plan.refEntries.push_back(
                ExecPlan::RefEntry{
                    .kind    = ExecPlan::RefEntryKind::Retain,
                    .value   = hold.value,
                    .count   = hold.count,
                    .preCall = hold.preCall});
            keptEntry.push_back(0);
        }
        for (const HandoffRow &row : handoffRows[idx]) {
            plan.refEntries.push_back(
                ExecPlan::RefEntry{
                    .kind         = ExecPlan::RefEntryKind::Handoff,
                    .value        = row.value,
                    .count        = 1,
                    .releasesSlot = row.releasesSlot,
                    .preCall      = true,
                    .returnsBase  = row.returnsBase});
            keptEntry.push_back(0);
        }
        size_t giveBack = plan.refGiveBackOffsets[idx];
        for (const ExecPlan::RefGiveBack &row : plan.refGiveBacksAt(idx)) {
            // A zero-use formal's give-back is its entry row: it runs with the other entry rows
            // when the frame arrives, not again when the walk passes the port.
            const bool incomingEntry = plan.isIncomingRefFormal(row.value) &&
                                       row.value < plan.topoIndexByRef.size() &&
                                       plan.topoIndexByRef[row.value] == idx;
            plan.refEntries.push_back(
                ExecPlan::RefEntry{
                    .kind         = ExecPlan::RefEntryKind::GiveBack,
                    .value        = row.value,
                    .count        = row.count,
                    .releasesSlot = row.releasesSlot,
                    .preCall      = incomingEntry});
            keptEntry.push_back(keptGiveBack[giveBack++]);
        }
        plan.refEntryOffsets[idx + 1] = static_cast<uint32_t>(plan.refEntries.size());
    }
    // The entry give-back of a formal the walk has no position for is a row of the same entry
    // schedule, appended after the position ranges: it runs at the call entry with the other entry
    // rows (`applyRefIncomingFormals`), and no position names it.
    for (const ExecPlan::RefAction &action : plan.refEntryFormalGiveBacks) {
        plan.refEntries.push_back(
            ExecPlan::RefEntry{
                .kind         = ExecPlan::RefEntryKind::GiveBack,
                .value        = action.value,
                .count        = action.count,
                .releasesSlot = true,
                .preCall      = true});
        keptEntry.push_back(0);
    }

    // The same rows with the plan-side questions already answered: which slot a row reads, whether
    // that read is the value the position just made, and how many holds it takes or gives back. The
    // run then asks only about the frame -- the slot's code, the slot's value, the object --
    // because those are the frame's answers and not the graph's. A row whose value no position
    // produces, or whose value has no slot, is dropped here: it could never have fired at run time.
    plan.refActionOffsets.assign(count + 1, 0);
    plan.refActions.clear();
    // One answer to "does this value bring the slot's own reference": a produced value's last
    // give-back returns that base reference and every other give-back returns a copy.
    const auto valueIsProduced = [&plan](gc_node_ref_t value) {
        const size_t position =
            value < plan.topoIndexByRef.size() ? plan.topoIndexByRef[value] : ExecPlan::kNotInPlan;
        return position != ExecPlan::kNotInPlan && position < plan.refProducedAt.size() &&
               plan.refProducedAt[position] != 0;
    };
    for (size_t idx = 0; idx < count; ++idx) {
        size_t entryIndex = plan.refEntryOffsets[idx];
        for (const ExecPlan::RefEntry &entry : plan.refEntriesAt(idx)) {
            // The entry's own planner mark, read before any `continue` so that it stays aligned.
            const bool keptReleaseRow = keptEntry[entryIndex++] != 0;
            if (!rowsOfValueAreExecuted(plan, entry.value)) {
                continue;
            }
            if (entry.value >= plan.dataIndexByRef.size()) {
                continue;
            }
            const gc_data_idx_t slot = plan.dataIndexByRef[entry.value];
            if (slot == 0) {
                continue; // the value has no slot: a node whose type is void counted nothing
            }
            const bool external =
                entry.value < plan.refExternalAt.size() && plan.refExternalAt[entry.value] != 0;
            const bool incoming = plan.isIncomingRefFormal(entry.value);
            const bool inTopo = entry.value < plan.topoIndexByRef.size() &&
                                plan.topoIndexByRef[entry.value] != ExecPlan::kNotInPlan;
            const bool usesProduced =
                !external && !incoming && inTopo && plan.topoIndexByRef[entry.value] == idx;
            const auto returnsBaseFor = [&](const ExecPlan::RefEntry &row) {
                if (row.kind == ExecPlan::RefEntryKind::Handoff) {
                    return row.returnsBase;
                }
                return row.kind == ExecPlan::RefEntryKind::GiveBack && row.releasesSlot &&
                       (valueIsProduced(entry.value) || incoming);
            };
            const bool fromStatic = external && !inTopo;
            // A static-area value is borrowed from the graph's pool: its row cannot move a
            // reference the frame does not hold. A Handoff (the callee keeps the base it was
            // given) therefore becomes a Retain (the callee gets its own hold).
            const bool staticHandoff = fromStatic && entry.kind == ExecPlan::RefEntryKind::Handoff;
            plan.refActions.push_back(
                ExecPlan::RefAction{
                    .slot         = slot,
                    .count        = entry.count,
                    .kind         = staticHandoff ? ExecPlan::RefEntryKind::Retain : entry.kind,
                    .usesProduced = usesProduced,
                    .releasesSlot = entry.releasesSlot,
                    .returnsBase =
                        staticHandoff ? false : (keptReleaseRow ? false : returnsBaseFor(entry)),
                    .preCall    = entry.preCall,
                    .fromStatic = fromStatic,
                    .value      = entry.value});
        }
        plan.refActionOffsets[idx + 1] = static_cast<uint32_t>(plan.refActions.size());
    }

    // The slots a frame holds a reference in: the value this graph makes, its slot, the reference
    // the plan hands back at its last use, and whether that reference is the value's producing
    // reference (`frameHeldBase`). A frame that leaves before that row runs -- a fault, an
    // abandoned activation -- gives
    // these back together with the copies its count tail still holds; the slots the plan has
    // already released are empty and are skipped. A value the plan keeps for the program is
    // recorded beside its slot: an activation that ends normally leaves one reference for the
    // caller, where a fault or an abandoned one gives all of them back.
    plan.refFrameHeldSlots.clear();
    plan.refFrameHeldKept.clear();
    plan.refFrameHeldBase.clear();
    for (size_t idx = 0; idx < count; ++idx) {
        const gc_node_ref_t value = plan.topo[idx];
        const bool incoming       = value < nodeCount && plan.isIncomingRefFormal(value);
        if (plan.refProducedAt[idx] == 0 && !incoming) {
            continue;
        }
        if (value >= nodeCount || !rowsOfValueAreExecuted(plan, value)) {
            continue;
        }
        if (!valueIsCounted(graph.view(), value) || value >= plan.dataIndexByRef.size()) {
            continue;
        }
        const gc_data_idx_t slot = plan.dataIndexByRef[value];
        if (slot > 0) {
            plan.refFrameHeldSlots.push_back(slot);
            plan.refFrameHeldKept.push_back(plan.refKeptAt[idx] != 0 ? 1 : 0);
            plan.refFrameHeldBase.push_back((valueIsProduced(value) || incoming) ? 1 : 0);
        }
    }
    // A repetition over a stream takes each round's element into its body port with a reference of
    // its own (`ownPulledStreamElement`): the producer keeps its own and the element outlives the
    // round. That port is a loop table slot, not a value the graph makes or a call formal, so the
    // walk above gives it no base row. It is still a base this frame holds, and the frame's own
    // table is where a base comes back when the next round replaces the port and when the frame
    // ends; left out, every round's element keeps one count. Only a pulled element owns such a
    // reference: an array iteration's element is the array's, borrowed by the port, and the
    // counted components of a tuple space are read at the round's number rather than pulled.
    const auto typeAtFrameSlot = [&](gc_data_idx_t slot) -> const camel::core::type::Type * {
        for (size_t ref = 0; ref < plan.dataIndexByRef.size(); ++ref) {
            if (plan.dataIndexByRef[ref] != slot) {
                continue;
            }
            const camel::core::type::Type *type =
                graph.view().typeOf(static_cast<gc_node_ref_t>(ref));
            if (type != nullptr) {
                return type;
            }
        }
        return nullptr;
    };
    for (const ExecLoop &loop : plan.loops) {
        if (!loop.iterates || loop.cursorSlot == UINT32_MAX || loop.slots == nullptr) {
            continue;
        }
        const camel::core::type::Type *space = typeAtFrameSlot(loop.iterableSlot);
        const bool tupleSpace =
            space != nullptr && space->code() == camel::core::type::TypeCode::Tuple;
        // A single stream's element is the body's first port. A tuple space writes the round's
        // number there and one port per stream component after it -- a LOOP has no index port, an
        // EACH has both the number and the index before its components.
        uint32_t first = loop.bodyPortsOffset;
        if (tupleSpace) {
            first += loop.join == camel::runtime::ExecLoop::Join::Loop ? 1u : 2u;
        }
        for (uint32_t component = 0; component < loop.cursorCount; ++component) {
            const gc_data_idx_t port = loop.slots[first + component];
            if (port == 0) {
                continue;
            }
            const camel::core::type::Type *portType = typeAtFrameSlot(port);
            if (portType == nullptr || !camel::runtime::isCountedType(portType)) {
                continue;
            }
            const bool held =
                std::find(plan.refFrameHeldSlots.begin(), plan.refFrameHeldSlots.end(), port) !=
                plan.refFrameHeldSlots.end();
            if (held) {
                continue;
            }
            plan.refFrameHeldSlots.push_back(port);
            plan.refFrameHeldKept.push_back(0);
            plan.refFrameHeldBase.push_back(1);
        }
    }

    // What a branch's unselected arm leaves behind. A value made before the head and used only
    // inside one arm has its rows there; when that arm is not taken those rows never run. A value
    // the program keeps through a tail branch is the arm result the merge hands on: when the chosen
    // arm does not carry it, its kept reference and the rows of the arms not taken are the ones
    // left. Both are answered from the same rows above, at the head, before the chosen arm runs.
    plan.armReleaseOffsets.assign(plan.branchArmEntries.size() + 1, 0);
    plan.armReleaseActions.clear();
    if (!plan.branches.empty()) {
        std::vector<uint8_t> tailKept(nodeCount, 0);
        if (plan.tailValueIsBranch && plan.tailValueRef != kInvalidNodeRef &&
            plan.tailValueRef < nodeCount) {
            markTailKeptValues(
                graph,
                plan.tailValueRef,
                plan.tailValueIsBranch,
                carried,
                incomingCarried,
                tailKept);
        }
        const auto isTailCall = [&](gc_node_ref_t value) {
            return std::find(plan.tailCalls.begin(), plan.tailCalls.end(), value) !=
                   plan.tailCalls.end();
        };
        struct RowInfo {
            uint32_t position = 0;
            uint32_t count    = 0;
        };
        std::unordered_map<gc_node_ref_t, std::vector<RowInfo>> referencesByValue;
        for (size_t position = 0; position < count; ++position) {
            for (const ExecPlan::RefGiveBack &row : plan.refGiveBacksAt(position)) {
                referencesByValue[row.value].push_back(
                    RowInfo{static_cast<uint32_t>(position), row.count});
            }
            for (const HandoffRow &row : handoffRows[position]) {
                referencesByValue[row.value].push_back(RowInfo{static_cast<uint32_t>(position), 1});
            }
        }
        for (const ExecBranch &branch : plan.branches) {
            const auto armEntries = plan.armEntriesOf(branch);
            const auto armTails   = plan.armTailsOf(branch);
            const auto armResults = graph.view().armResultsOf(branch.pick);
            const auto armOfRow   = [&](uint32_t position) -> uint32_t {
                if (position >= branch.merge) {
                    return UINT32_MAX;
                }
                for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                    if (position >= armEntries[arm] && position <= armTails[arm]) {
                        return arm;
                    }
                }
                return UINT32_MAX;
            };
            for (uint32_t chosen = 0; chosen < branch.armCount; ++chosen) {
                std::vector<ExecPlan::RefAction> actions;
                std::vector<gc_node_ref_t> actionValues;
                const auto addAction = [&](gc_node_ref_t value, uint32_t count, bool releasesSlot) {
                    if (count == 0 || value >= plan.dataIndexByRef.size() || value >= nodeCount) {
                        return;
                    }
                    if (std::find(actionValues.begin(), actionValues.end(), value) !=
                        actionValues.end()) {
                        return;
                    }
                    const gc_data_idx_t slot = plan.dataIndexByRef[value];
                    if (slot == 0) {
                        return;
                    }
                    actionValues.push_back(value);
                    actions.push_back(
                        ExecPlan::RefAction{
                            .slot         = slot,
                            .count        = count,
                            .kind         = ExecPlan::RefEntryKind::GiveBack,
                            .usesProduced = false,
                            .releasesSlot = releasesSlot,
                            .value        = value});
                };
                // A value whose rows all lie in one arm that is not the one taken: every use it
                // has is there, so the whole list comes back at the head and the slot is cleared.
                for (const auto &[value, rowInfos] : referencesByValue) {
                    const auto heldIt = heldAtStart.find(value);
                    if (value >= nodeCount || keptByProgram[value] != 0 || isTailCall(value) ||
                        externalValue[value] != 0 || !valueIsCounted(graph.view(), value) ||
                        !rowsOfValueAreExecuted(plan, value) || heldIt == heldAtStart.end()) {
                        continue;
                    }
                    const size_t produced = value < plan.topoIndexByRef.size()
                                                ? plan.topoIndexByRef[value]
                                                : ExecPlan::kNotInPlan;
                    if (produced == ExecPlan::kNotInPlan || produced >= branch.head) {
                        continue;
                    }
                    uint32_t rowArm = UINT32_MAX;
                    bool oneArm     = true;
                    for (const RowInfo &row : rowInfos) {
                        const uint32_t arm = armOfRow(row.position);
                        if (arm == UINT32_MAX || (rowArm != UINT32_MAX && arm != rowArm)) {
                            oneArm = false;
                            break;
                        }
                        rowArm = arm;
                    }
                    if (!oneArm || rowArm == UINT32_MAX || rowArm == chosen) {
                        continue;
                    }
                    addAction(value, heldIt->second, true);
                }
                // Whether the chosen arm answers this value: a carrier answers what it carries.
                // A value the chosen arm answers is kept where it is; every other value of the
                // branch's arms is released at the head.
                const auto chosenAnswers = [&](gc_node_ref_t value) {
                    if (chosen >= armResults.size()) {
                        return false;
                    }
                    const gc_node_ref_t result = armResults[chosen];
                    if (result == value) {
                        return true;
                    }
                    if (result >= nodeCount) {
                        return false;
                    }
                    for (const gc_node_ref_t calledValue : carried[result]) {
                        if (calledValue == value) {
                            return true;
                        }
                    }
                    for (const gc_node_ref_t calledValue : incomingCarried[result]) {
                        if (calledValue == value) {
                            return true;
                        }
                    }
                    for (const gc_node_ref_t calledValue : further[result]) {
                        if (calledValue == value) {
                            return true;
                        }
                    }
                    return false;
                };
                // An arm result can be a parameter port itself: a `with` value is a port of the
                // callee, not a value the graph makes, so it is in no carried set and has no row
                // of its own. Its slot still holds the reference the caller handed over. On the
                // tail branch that reference is the function's answer when the arm is taken; when
                // that arm is not taken, the slot is the kept arm result, and it is given back
                // here once and cleared, provided the chosen path still reads no part of it.
                const bool tailBranch = plan.tailValueIsBranch &&
                                        plan.tailValueRef != kInvalidNodeRef &&
                                        graph.view().branchOf(plan.tailValueRef) == branch.pick;
                if (tailBranch) {
                    for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                        if (arm == chosen || arm >= armResults.size()) {
                            continue;
                        }
                        const gc_node_ref_t result = armResults[arm];
                        if (result >= nodeCount ||
                            graph.view().kindOf(result) != camel::graph::NodeKind::Port) {
                            continue;
                        }
                        if (chosenAnswers(result)) {
                            continue;
                        }
                        bool readOnChosenPath = false;
                        for (size_t position = static_cast<size_t>(branch.head) + 1;
                             position < count && !readOnChosenPath;
                             ++position) {
                            if (position == branch.merge) {
                                const gc_node_ref_t at = plan.topo[position];
                                if (at < nodeCount) {
                                    for (const auto group :
                                         {camel::graph::PortGroup::Context,
                                          camel::graph::PortGroup::Capture}) {
                                        for (const gc_node_ref_t input :
                                             graph.view().inputs(at, group)) {
                                            if (input == result) {
                                                readOnChosenPath = true;
                                                break;
                                            }
                                        }
                                    }
                                }
                                continue;
                            }
                            const uint32_t rowArm = armOfRow(static_cast<uint32_t>(position));
                            const bool relevant   = position > branch.merge ||
                                                    (position < branch.merge &&
                                                     (rowArm == chosen || rowArm == UINT32_MAX));
                            if (!relevant) {
                                continue;
                            }
                            const gc_node_ref_t at = plan.topo[position];
                            if (at >= nodeCount) {
                                continue;
                            }
                            for (const auto group :
                                 {camel::graph::PortGroup::Normal,
                                  camel::graph::PortGroup::Context,
                                  camel::graph::PortGroup::Capture}) {
                                for (const gc_node_ref_t input : graph.view().inputs(at, group)) {
                                    if (input == result) {
                                        readOnChosenPath = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (readOnChosenPath) {
                            continue;
                        }
                        // The whole hold goes back at the head, not just the one base: a
                        // prefetched copy is still held, and a merge row that would have returned
                        // it does not run once the slot is cleared.
                        uint32_t remaining = 0;
                        if (const auto heldIt = heldAtStart.find(result);
                            heldIt != heldAtStart.end()) {
                            remaining = heldIt->second;
                            if (const auto rowsIt = referencesByValue.find(result);
                                rowsIt != referencesByValue.end()) {
                                for (const RowInfo &row : rowsIt->second) {
                                    if (row.position < branch.head) {
                                        remaining =
                                            remaining > row.count ? remaining - row.count : 0;
                                    }
                                }
                            }
                        }
                        addAction(result, remaining, true);
                    }
                }
                // A value the tail branch can hand on to the program: when the chosen arm does
                // not carry it, the kept reference is left with a merge row that no arm will
                // supply. It is released at the head only when no row of it runs after the
                // selection; a value the chosen arm still reads keeps its slot for that read.
                if (!tailKept.empty() && chosen < armResults.size()) {
                    const auto considerTailKept = [&](gc_node_ref_t value) {
                        if (value >= nodeCount || tailKept[value] == 0 ||
                            keptByProgram[value] == 0 || isTailCall(value) ||
                            externalValue[value] != 0 || !valueIsCounted(graph.view(), value) ||
                            !rowsOfValueAreExecuted(plan, value)) {
                            return;
                        }
                        const auto heldIt = heldAtStart.find(value);
                        if (heldIt == heldAtStart.end()) {
                            return;
                        }
                        const size_t produced = value < plan.topoIndexByRef.size()
                                                    ? plan.topoIndexByRef[value]
                                                    : ExecPlan::kNotInPlan;
                        if (produced == ExecPlan::kNotInPlan || produced >= branch.head) {
                            return;
                        }
                        if (chosenAnswers(value)) {
                            return;
                        }
                        bool readAfterSelection = false;
                        // The value is held at the head by its base and every prefetched copy; rows
                        // before the head have already returned what they own. The merge rows are
                        // covered by the full release here, because clearing the slot makes them
                        // no-ops; only a row the chosen path still needs keeps the slot alive.
                        uint32_t remaining = heldIt->second;
                        const auto rowsIt  = referencesByValue.find(value);
                        if (rowsIt != referencesByValue.end()) {
                            for (const RowInfo &row : rowsIt->second) {
                                if (row.position < branch.head) {
                                    remaining = remaining > row.count ? remaining - row.count : 0;
                                    continue;
                                }
                                if (row.position == branch.merge) {
                                    continue;
                                }
                                if (row.position > branch.merge ||
                                    armOfRow(row.position) == chosen) {
                                    readAfterSelection = true;
                                    break;
                                }
                                if (row.position >= branch.head &&
                                    armOfRow(row.position) == UINT32_MAX) {
                                    readAfterSelection = true;
                                    break;
                                }
                            }
                        }
                        if (readAfterSelection) {
                            // The chosen path still reads the value, so its slot stays for those
                            // reads. For an arm's own kept result the last give-back empties the
                            // arm slot and returns any copy its unselected arm would have consumed;
                            // returning the one kept reference here stops it from outliving that
                            // row. A carried value that is not the arm's result has no such row and
                            // keeps its slot for the read as before.
                            if (tailArmResult[value] != 0) {
                                addAction(value, 1, false);
                            }
                            return;
                        }
                        addAction(value, remaining, true);
                    };
                    for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                        if (arm == chosen || arm >= armResults.size()) {
                            continue;
                        }
                        for (const gc_node_ref_t value : carried[armResults[arm]]) {
                            considerTailKept(value);
                        }
                        for (const gc_node_ref_t value : incomingCarried[armResults[arm]]) {
                            considerTailKept(value);
                        }
                    }
                }
                const uint32_t index = branch.armBegin + chosen;
                plan.armReleaseOffsets[index] =
                    static_cast<uint32_t>(plan.armReleaseActions.size());
                for (const ExecPlan::RefAction &action : actions) {
                    plan.armReleaseActions.push_back(action);
                }
                plan.armReleaseOffsets[index + 1] =
                    static_cast<uint32_t>(plan.armReleaseActions.size());
            }
        }
    }
    verifyRefCopyRows(plan, graph, calleeOf);
}

} // namespace

std::span<const ExecPlan::RefEntry> ExecPlan::refEntriesAt(size_t topoIndex) const {
    if (topoIndex + 1 >= refEntryOffsets.size()) {
        return {};
    }
    return {
        refEntries.data() + refEntryOffsets[topoIndex],
        refEntryOffsets[topoIndex + 1] - refEntryOffsets[topoIndex]};
}

std::span<const ExecPlan::RefAction> ExecPlan::refActionsAt(size_t topoIndex) const {
    if (topoIndex + 1 >= refActionOffsets.size()) {
        return {};
    }
    return {
        refActions.data() + refActionOffsets[topoIndex],
        refActionOffsets[topoIndex + 1] - refActionOffsets[topoIndex]};
}

size_t ExecPlan::refEntriesOfKind(RefEntryKind kind) const {
    size_t total = 0;
    for (const RefEntry &entry : refEntries) {
        if (entry.kind == kind) {
            total += entry.count;
        }
    }
    return total;
}

bool ExecPlan::refEntriesBalance() const {
    return refProducedTotal() + refEntriesOfKind(RefEntryKind::Retain) + refIncomingTotal() ==
           refEntriesOfKind(RefEntryKind::GiveBack) + refEntriesOfKind(RefEntryKind::Handoff) +
               refKeptTotal();
}

namespace {

/// Whether the plan says a back end runs the rows of `value`: the value is one the plan counts, so
/// it has rows to run. The kind of node that makes it is not part of the answer: a CALL and a
/// construction make a value as an operator does, and every back end runs their position's rows
/// where it runs the node (camel/execute/operator_call.h, `runNode`; exec_plan.cpp, `planRefRows`).
/// The question this must *not* ask is the producing node's kind -- that was a leak: the rows of a
/// box a call made were in the table, the balance read them, `found` counted the box, and no back
/// end ever applied them.
///
/// One column answers it: `refProducedAt`, a value made with a reference of its own. Every counted
/// value an operator or a call answers is one of these.
bool rowsOfValueAreExecuted(const ExecPlan &plan, gc_node_ref_t value) noexcept {
    if (plan.graph == nullptr) {
        return false;
    }
    // An external value (a constant of the static area, a capture) has no position of its own in
    // the plan; its rows are the call-site retain/handoff rows and it is reached by that flag.
    if (value < plan.refExternalAt.size() && plan.refExternalAt[value] != 0) {
        return true;
    }
    if (plan.isIncomingRefFormal(value)) {
        return true;
    }
    if (value >= plan.topoIndexByRef.size()) {
        return false;
    }
    const size_t position = plan.topoIndexByRef[value];
    if (position == ExecPlan::kNotInPlan || position >= plan.refProducedAt.size()) {
        return false;
    }
    return plan.refProducedAt[position] != 0;
}

/// Whether a fork group's chains share the value: it is handed to more than one of them at once.
bool valueIsForkShared(const ExecPlan &plan, gc_node_ref_t value) noexcept {
    for (const ExecPlan::ForkShared &shared : plan.forkShared) {
        if (shared.value == value) {
            return true;
        }
    }
    return false;
}

/// Whether this frame owns the value's base reference (the producing node made it or it is an
/// incoming formal). A value without a base in this frame still returns a copy and clears the
/// slot.
bool valueOwnsBase(const ExecPlan &plan, gc_node_ref_t value) noexcept {
    if (value >= plan.topoIndexByRef.size()) {
        return false;
    }
    const size_t position = plan.topoIndexByRef[value];
    if (position == ExecPlan::kNotInPlan) {
        return false;
    }
    if (plan.isIncomingRefFormalAt(position)) {
        return true;
    }
    return position < plan.refProducedAt.size() && plan.refProducedAt[position] != 0;
}

/// The rows of one position of `topo`: the holds a value taken at that position and the references
/// that come back there. `applyRefEntriesAtPosition` is the published entry point; this is the
/// work, and it is one function so that a back end holding a slot and a back end holding a position
/// cannot drift apart in what they apply.
///
/// The rows it walks are the plan's action table: which slot, whether that slot or the position's
/// own value, how many holds and which kind. Every question the plan alone could answer was
/// answered when the table was built, so what is left here is about the frame -- its type at that
/// slot, its value there, the object behind it. The type question stays on both sides: the table
/// lays rows only for a value whose type the plan counts (`planRefRows`), and a row the run walks
/// is applied only where the frame's slot type is counted too. A frame's type at a slot comes
/// from the frame's layout, and the plan holds no authoritative copy of that layout, so moving
/// the question into the build would mean reading a type the frame may not use.
///
/// `ParallelChains` is the executor's answer (see `applyRefEntriesAtPosition`): this run is
/// running the fork groups' chains on other threads, so a shared value's reference stays in its
/// slot until the frame ends. The walk is compiled for each answer: a linear back end's rows carry
/// no hold question at all, and a chain scheduler's ask it per row of a value the plan records as
/// shared (`ExecPlan::forkShared`). The fact is the argument, not a reader of plan or thread state.

template <bool ParallelChains>
void applyRefActionsImpl(
    camel::core::context::Frame *frame, std::span<const ExecPlan::RefAction> actions,
    slot_t produced, bool preCallOnly = false, bool postCallOnly = false, bool skipProduced = false,
    const ExecPlan *plan = nullptr, const camel::runtime::ExecLoop *valueLoop = nullptr,
    bool insideLoop = true, gc_node_ref_t useNode = kInvalidNodeRef, bool outsideOnly = false,
    bool copiesOnly = false, const camel::core::rtdata::Object *handedOverBase = nullptr,
    const camel::core::rtdata::Object *transferredProduced = nullptr,
    bool stateFillElided                                   = false) noexcept {
    if (frame == nullptr || actions.empty()) {
        return;
    }
    // Which count a row applies is the frame's own mode: a frame that holds counts counts every
    // traced value, one that does not counts the two kinds it counted before. The plan's rows and
    // the slot question above are one for both, so only the call changes.
    const bool holdsCounts = frame->holdsCounts();
    for (const ExecPlan::RefAction &action : actions) {
        if (stateFillElided && action.elidedStateFill) {
            continue;
        }
        if (preCallOnly && !action.preCall) {
            continue;
        }
        if (postCallOnly && action.preCall) {
            continue;
        }
        // A loop's body gate returns the copies of the round's values. A row that returns the
        // slot's base belongs to the loop or the frame that owns that base;
        // run at the gate as well it gives that base back twice: once at the gate and once
        // where the loop hands the state over or the frame ends.
        if (copiesOnly && action.returnsBase) {
            continue;
        }
        if (valueLoop != nullptr && plan != nullptr) {
            // The LOOP node at `position` makes the loop's own value at the exit, not a value of
            // the round: its rows are the exit's (an unused loop value gives its base back there),
            // and running them at the end of every round releases the state the next round reads.
            // Only positions before the loop node are the round's own values.
            const uint32_t valuePosition = action.value < plan->topoIndexByRef.size()
                                               ? plan->topoIndexByRef[action.value]
                                               : ExecPlan::kNotInPlan;
            if (outsideOnly) {
                // A delivering loop's region runs the values made outside it as captured
                // parameters; the loop node's own value in the region is the state, not the
                // recipe the caller holds, so only positions before the loop are its exit rows.
                if (valuePosition == ExecPlan::kNotInPlan || valuePosition >= valueLoop->begin) {
                    continue;
                }
            } else {
                const bool inLoop = valuePosition != ExecPlan::kNotInPlan &&
                                    valuePosition >= valueLoop->begin &&
                                    valuePosition < valueLoop->position;
                if (inLoop != insideLoop) {
                    continue;
                }
            }
        }
        if (skipProduced && action.usesProduced) {
            continue;
        }
        // A static-area constant has no frame slot: its type is the node's and its object lives in
        // the graph's static area. A capture is a frame slot of a value this graph does not own.
        const bool staticRow                 = action.fromStatic;
        const camel::runtime::GCGraph *graph = frame->graph();
        const camel::core::type::Type *type  = nullptr;
        slot_t value                         = NullSlot;
        if (staticRow) {
            if (graph == nullptr || graph->staticArea() == nullptr || action.slot >= 0) {
                continue;
            }
            const GCNode *node =
                action.value < graph->nodeCount() ? graph->node(action.value) : nullptr;
            if (node == nullptr) {
                continue;
            }
            type = node->dataType();
            if (!isCountedType(type)) {
                continue;
            }
            value = graph->staticArea()->get<slot_t>(static_cast<size_t>(-action.slot));
        } else {
            if (!isCountedType(frame->typeAt<camel::core::type::Type>(action.slot))) {
                continue;
            }
            value = action.usesProduced ? produced : frame->get<slot_t>(action.slot);
        }
        camel::core::rtdata::Object *object =
            camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
        if (object == nullptr) {
            continue;
        }
        // The frame's count of prefetched references that have not come back: a Retain takes its
        // holds, and every give-back or handoff that is not the base returns a prefetched copy.
        // `returnsBase` is the plan's static answer for that one row. A static constant has no
        // frame slot and no copy tail: the retained copy lives in the callee's formal.
        const bool frameSlot = !staticRow;
        // A captured value in a recipe frame and the initial state of a delivering round are
        // borrowed: the frame has no base reference to give back, whatever the static plan says
        // about the parameter. A loop's current state base is owned by the loop until its handover
        // or frame end, so the base rows of the loop's own value are the loop's to answer as well.
        // A base handoff still needs a reference for the callee: the frame takes that one from its
        // own count (the borrowed owner keeps its own), and the callee's normal end gives it back.
        const bool borrowed  = holdsCounts && frameSlot && frame->slotIsBorrowed(action.slot);
        const bool loopOwned = holdsCounts && frame->loopOwnsBase(object);
        // The loop's base is the base of its state value, which is the loop's own value. At the
        // loop's exit a value made outside the loop that names that state (the initial state's
        // other name, while no round replaced it) still has its own base row, and that row returns
        // its own base. A row inside a round of the loop-owned state is the loop's; a delivering
        // loop's rows are its region's and keep the object's answer.
        const bool loopBaseRow = loopOwned && (valueLoop == nullptr || insideLoop ||
                                               valueLoop->delivers || action.value == useNode);
        // The loop's handover returned the old state's base before the round's rows run. The old
        // state is no longer in the loop-owned table (the new state took its entry), so its rows
        // still clear the slots and return the copies they hold, but the base is not given back
        // a second time.
        const bool handedOver = holdsCounts && object == handedOverBase;
        // An in-place update answers the operand it was given: the base this row returns is the
        // answer's own reference. The result's own row at this position (a value nothing reads) is
        // still returned; only a row of another value, the operand, is the transferred base.
        const bool transferred =
            holdsCounts && object == transferredProduced && action.value != useNode;
        // The loop keeps the state in its round slot, and a value without a base in this frame
        // (`returnsBase` false, `releasesSlot` true) returns a copy while the loop still owns the
        // base the state names. Giving that copy back is right; emptying the slot would leave the
        // next round reading a null state, so the slot stays for the loop's own handover.
        const bool loopStateSlot =
            loopOwned && valueLoop != nullptr &&
            action.slot ==
                (valueLoop->roundValueSlot != 0 ? valueLoop->roundValueSlot : valueLoop->stateSlot);
        // A loop whose state is its component slots keeps each component's base in that slot. The
        // body's last use of the value, or an arm value the branch chose, can carry a base row:
        // that base is the loop's, and the state slot still holds it. A row of the state slot
        // itself leaves the slot for the next round; a row of another slot (an arm's candidate)
        // still empties its own slot, so the frame's end does not name the same value twice.
        bool stateComponentHeld = false;
        bool stateComponentSlot = false;
        if (holdsCounts && plan != nullptr && object != nullptr && frameSlot &&
            action.kind == ExecPlan::RefEntryKind::GiveBack) {
            for (const ExecLoop &loop : plan->loops) {
                if (!loop.stateComponents || loop.stateSlots == nullptr) {
                    continue;
                }
                for (uint32_t component = 0; component < loop.stateCount; ++component) {
                    const gc_data_idx_t stateSlot = loop.stateSlots[component];
                    if (stateSlot == 0 ||
                        !isCountedType(frame->typeAt<camel::core::type::Type>(stateSlot))) {
                        continue;
                    }
                    const slot_t held = frame->get<slot_t>(stateSlot);
                    if (held == NullSlot || held == DeadSlot) {
                        continue;
                    }
                    auto *state =
                        camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(held);
                    if (state == object) {
                        stateComponentHeld = true;
                        if (action.slot == stateSlot) {
                            stateComponentSlot = true;
                        }
                    }
                }
            }
        }
        if (stateComponentHeld && stateComponentSlot && action.returnsBase) {
            if (action.kind == ExecPlan::RefEntryKind::Handoff) {
                camel::core::rtdata::retainTracedCount(object);
            }
            continue;
        }
        if ((borrowed || loopBaseRow ||
             (handedOver && action.kind != ExecPlan::RefEntryKind::GiveBack)) &&
            action.returnsBase && action.kind != ExecPlan::RefEntryKind::Retain) {
            if (action.kind == ExecPlan::RefEntryKind::Handoff) {
                camel::core::rtdata::retainTracedCount(object);
            }
            continue;
        }
        const bool sharedByChains = ParallelChains && object->countIsShared();
        if (ParallelChains && plan != nullptr && frameSlot && action.releasesSlot &&
            (action.kind == ExecPlan::RefEntryKind::GiveBack ||
             action.kind == ExecPlan::RefEntryKind::Handoff) &&
            !borrowed && !loopOwned && (valueIsForkShared(*plan, action.value) || sharedByChains)) {
            // A fork group's chains share this value and this run is running them on other threads:
            // keep the frame's reference in the slot until the frame ends, so no chain empties the
            // slot while another of the group can read it. A run whose chains stay on this thread
            // (nvm, fvm, jit) never reaches this: nothing else reads the slot, and its row returns
            // the value at its last use as any other row does.
            // A value shared by a callee's own chains carries the shared count in its header, while
            // the caller's plan names only the caller's fork groups: the header is the record that
            // the value was handed out, so the caller keeps its base until its frame ends too.
            // This holds for a producing value, an incoming formal and a further holder alike; what
            // `releaseHeldCounts` returns at the end is the base or the copy the plan took. A
            // hand-off still gives the callee a reference of its own; the frame's own is the one
            // kept. The plan's rows and counts are unchanged.
            const bool ownsBase = valueOwnsBase(*plan, action.value);
            if (action.kind == ExecPlan::RefEntryKind::Handoff) {
                for (uint32_t taken = 0; taken < action.count; ++taken) {
                    if (holdsCounts) {
                        camel::core::rtdata::retainTracedCount(object);
                    } else {
                        camel::core::rtdata::retainCountNow(object);
                    }
                }
            } else if (ownsBase) {
                for (uint32_t taken = 1; taken < action.count; ++taken) {
                    if (holdsCounts) {
                        camel::core::rtdata::giveBackTracedCount(object);
                    } else {
                        camel::core::rtdata::giveBackCountNow(object);
                    }
                }
            }
            continue;
        }
        // A merge row for a value produced in an arm returns the copy its producer prefetched for
        // that use. A round that did not run that arm took no copy, while the slot still names
        // the loop's state; returning that base would take the state's one reference away from
        // the loop. Only the copies the frame actually holds come back here.
        uint32_t giveCount = action.count;
        if (stateComponentHeld && action.returnsBase) {
            // The base is the loop's, held in its state component slot; only the candidate
            // slot's copies and its emptying are the frame's to answer here.
            giveCount = 0;
        }
        if ((loopOwned || stateComponentHeld) && action.kind == ExecPlan::RefEntryKind::GiveBack &&
            !action.returnsBase && !action.releasesSlot) {
            const uint32_t copies = frame->unreturnedCopiesAt(action.slot);
            if (copies < giveCount) {
                giveCount = copies;
            }
            if (giveCount == 0) {
                continue;
            }
        }
        if (holdsCounts && frameSlot) {
            if (action.kind == ExecPlan::RefEntryKind::Retain) {
                // A value the position just made is not in its slot yet: a bytecode back end
                // publishes it after the rows run, so the slot still holds the value this node's
                // result replaces. Settle that replaced value here, where its copies are the
                // slot's own and the copies this row is about to take are not yet in the tail:
                // put the made value in its slot first, then take the holds (the back end's later
                // store of the same value is then no replacement at all). Without this the
                // replaced value's `Frame::set` settled it with the new value's copies charged to
                // it, and a loop's state component was given back three references too many.
                if (action.usesProduced) {
                    const auto *slotType = frame->typeAt<camel::core::type::Type>(action.slot);
                    // Rows that run with no made value at this position do not replace the old one.
                    if (camel::core::rtdata::slotFitsType(produced, slotType)) {
                        frame->set(action.slot, produced);
                    }
                }
                camel::core::context::retainUnreturnedCopies(*frame, action.slot, action.count);
            } else if (!action.returnsBase) {
                camel::core::context::consumeUnreturnedCopies(*frame, action.slot, giveCount);
            }
        }
        bool skipHandedOverBase = (handedOver || transferred) && action.returnsBase &&
                                  action.kind == ExecPlan::RefEntryKind::GiveBack;
        for (uint32_t taken = 0; taken < giveCount; ++taken) {
            if (skipHandedOverBase) {
                skipHandedOverBase = false;
                continue;
            }
            if (action.kind == ExecPlan::RefEntryKind::Handoff) {
                continue; // moving a reference changes no count
            }
            if (holdsCounts) {
                if (action.kind == ExecPlan::RefEntryKind::Retain) {
                    camel::core::rtdata::retainTracedCount(object);
                } else {
                    camel::core::rtdata::giveBackTracedCount(object);
                }
            } else if (action.kind == ExecPlan::RefEntryKind::Retain) {
                camel::core::rtdata::retainCountNow(object);
            } else {
                camel::core::rtdata::giveBackCountNow(object);
            }
        }
        // A frame that holds counts returns the slot's own reference at the value's last use or
        // hands its base off to the callee: the slot is empty from here on. A frame that does not
        // hold counts (fvm and JIT, and prl outside count mode) keeps the slot as it was; its rows
        // are the pre-counting ones.
        if (holdsCounts && frameSlot && !loopStateSlot && !stateComponentSlot &&
            (action.kind == ExecPlan::RefEntryKind::GiveBack ||
             action.kind == ExecPlan::RefEntryKind::Handoff) &&
            action.releasesSlot) {
            if (camel::execute::ExecutionObserver *observer = camel::execute::executionObserver()) {
                observer->slotReturned(frame, action.slot, useNode);
            }
            // The slot the row empties still holds the frame's copies of the value that is not
            // back yet: once the slot is empty the frame's end has no object to give them to.
            // They are the emptied value's, so they come back here with it.
            uint32_t leftCopies = camel::core::context::takeUnreturnedCopies(*frame, action.slot);
            // A handoff row the plan marks as returning the base moves the slot's own reference to
            // the callee. A value without a base in this frame has no base of its own: the slot's
            // own reference is one of the copies this frame took, and that copy is the one handed
            // off, not an extra copy to give back. The handoff leaves the count where the move
            // leaves it.
            if (action.kind == ExecPlan::RefEntryKind::Handoff && action.returnsBase &&
                plan != nullptr && !valueOwnsBase(*plan, action.value) && leftCopies != 0) {
                --leftCopies;
            }
            for (uint32_t left = 0; left < leftCopies && object != nullptr; ++left) {
                camel::core::rtdata::giveBackTracedCount(object);
            }
            frame->set(action.slot, NullSlot);
        }
    }
}

/// The row walk of the public entries: `parallelChains` comes from the executor that called this
/// run's entry and picks the walk compiled for its answer (the linear one carries no hold branch).
/// `plan` is the one plan the rows, the positions and the hold questions (which value a fork group
/// shares, which value owns its base) are read from; `valueLoop`, when the walk is a loop's,
/// says which of its rows are the round's own.
void applyRefActions(
    camel::core::context::Frame *frame, std::span<const ExecPlan::RefAction> actions,
    slot_t produced, bool preCallOnly, bool postCallOnly, bool skipProduced, const ExecPlan *plan,
    const camel::runtime::ExecLoop *valueLoop, bool insideLoop, gc_node_ref_t useNode,
    bool outsideOnly, bool parallelChains, bool copiesOnly = false,
    const camel::core::rtdata::Object *handedOverBase      = nullptr,
    const camel::core::rtdata::Object *transferredProduced = nullptr,
    bool stateFillElided                                   = false) noexcept {
    if (parallelChains) {
        applyRefActionsImpl<true>(
            frame,
            actions,
            produced,
            preCallOnly,
            postCallOnly,
            skipProduced,
            plan,
            valueLoop,
            insideLoop,
            useNode,
            outsideOnly,
            copiesOnly,
            handedOverBase,
            transferredProduced,
            stateFillElided);
    } else {
        applyRefActionsImpl<false>(
            frame,
            actions,
            produced,
            preCallOnly,
            postCallOnly,
            skipProduced,
            plan,
            valueLoop,
            insideLoop,
            useNode,
            outsideOnly,
            copiesOnly,
            handedOverBase,
            transferredProduced,
            stateFillElided);
    }
}

void applyRefRowsAtPosition(
    const ExecPlan &plan, camel::core::context::Frame *frame, size_t position, slot_t produced,
    bool preCallOnly, bool postCallOnly, bool skipProduced, bool parallelChains,
    const camel::core::rtdata::Object *handedOverBase      = nullptr,
    const camel::core::rtdata::Object *transferredProduced = nullptr) noexcept {
    if (frame == nullptr || plan.graph == nullptr) {
        return;
    }
    applyRefActions(
        frame,
        plan.refActionsAt(position),
        produced,
        preCallOnly,
        postCallOnly,
        skipProduced,
        &plan,
        nullptr,
        true,
        position < plan.topo.size() ? plan.topo[position] : kInvalidNodeRef,
        false,
        parallelChains,
        false,
        handedOverBase,
        transferredProduced);
}

} // namespace

void applyRefEntriesAtPosition(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position, slot_t produced,
    bool parallelChains, const camel::core::rtdata::Object *transferredProduced) noexcept {
    if (position == ExecPlan::kNotInPlan || position >= plan.topo.size()) {
        return;
    }
    // The pre-call rows of this position (a handoff or a call-site retain) are run by the caller
    // before it enters the callee; what runs when the node has run is the post-call part.
    applyRefRowsAtPosition(
        plan,
        frame,
        position,
        produced,
        false,
        true,
        false,
        parallelChains,
        nullptr,
        transferredProduced);
}

void applyRefEntriesBeforeCall(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position,
    bool parallelChains) noexcept {
    if (position == ExecPlan::kNotInPlan || position >= plan.topo.size()) {
        return;
    }
    applyRefRowsAtPosition(plan, frame, position, NullSlot, true, false, false, parallelChains);
}

void applyRefEntriesAtCallForTail(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position,
    bool parallelChains) noexcept {
    if (position == ExecPlan::kNotInPlan || position >= plan.topo.size()) {
        return;
    }
    // Both parts run at the source; only the call's own result is not a value of this frame (the
    // target graph produces and returns it), so its row is skipped.
    applyRefRowsAtPosition(plan, frame, position, NullSlot, false, false, true, parallelChains);
}

void applyRefIncomingFormals(const ExecPlan &plan, camel::core::context::Frame *frame) noexcept {
    if (frame == nullptr || plan.graph == nullptr || frame->graph() != plan.graph) {
        return;
    }
    for (const uint32_t position : plan.refIncomingPositions) {
        if (position >= plan.topo.size()) {
            continue;
        }
        // Only the formal's own port position carries its entry rows (the prefetched copies and a
        // zero-use give-back); its use rows at other positions run where those nodes run. These
        // rows have no use of the value: a zero-use give-back is marked as such, and its release
        // action's node is the port itself, which still gives the location for that last row.
        applyRefActions(
            frame,
            plan.refActionsAt(position),
            NullSlot,
            false,
            false,
            false,
            &plan,
            nullptr,
            true,
            plan.topo[position],
            false,
            false);
    }
    // A formal nothing reads has no port position the walk lists; the entry gives its base back
    // here, after the rows of the ports the walk does list, before the first node of the body. The
    // row is the same zero-use give-back, so a borrowed slot is left to its owner as it is there.
    for (const ExecPlan::RefAction &action : plan.refEntryFormalGiveBacks) {
        applyRefActions(
            frame,
            std::span<const ExecPlan::RefAction>(&action, 1),
            NullSlot,
            false,
            false,
            false,
            &plan,
            nullptr,
            true,
            action.value,
            false,
            false);
    }
}

void applyBorrowedIncomingFormals(
    const ExecPlan &plan, camel::core::context::Frame *frame) noexcept {
    if (frame == nullptr || plan.graph == nullptr || frame->graph() != plan.graph) {
        return;
    }
    // The entry's caller keeps its own references (a native operator's arguments are borrowed,
    // `values-and-memory` 6): the callee takes one reference per counted formal for the base it
    // owns, and the formal's entry rows then find that reference where they expect it -- the
    // prefetched copies of a formal read more than once and the give-back of one never read. The
    // rows count one base per formal whichever entry brought it, so no row changes here.
    for (const uint32_t position : plan.refIncomingPositions) {
        if (position >= plan.topo.size()) {
            continue;
        }
        const gc_node_ref_t port = plan.topo[position];
        if (port >= plan.dataIndexByRef.size()) {
            continue;
        }
        const gc_data_idx_t slot = plan.dataIndexByRef[port];
        if (!isCountedType(frame->typeAt<camel::core::type::Type>(slot))) {
            continue;
        }
        auto *object =
            camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(frame->get<slot_t>(slot));
        if (object == nullptr) {
            continue;
        }
        if (frame->holdsCounts()) {
            camel::core::rtdata::retainTracedCount(object);
        } else {
            camel::core::rtdata::retainCountNow(object);
        }
    }
    // A formal the walk has no position for takes its base the same way: the caller borrowed the
    // argument, so the entry's give-back row needs a reference of the frame's to return.
    for (const ExecPlan::RefAction &action : plan.refEntryFormalGiveBacks) {
        if (!isCountedType(frame->typeAt<camel::core::type::Type>(action.slot))) {
            continue;
        }
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(
            frame->get<slot_t>(action.slot));
        if (object == nullptr) {
            continue;
        }
        if (frame->holdsCounts()) {
            camel::core::rtdata::retainTracedCount(object);
        } else {
            camel::core::rtdata::retainCountNow(object);
        }
    }
    applyRefIncomingFormals(plan, frame);
}

void releaseUnselectedArmRefs(
    const ExecPlan &plan, camel::core::context::Frame *frame, const ExecBranch &branch,
    size_t chosen, bool parallelChains) noexcept {
    if (frame == nullptr || plan.graph == nullptr || chosen >= branch.armCount) {
        return;
    }
    // The release action is at the PICK that chose the arm; an untouched arm's value has no use,
    // so that action's node is the location the debugger can still name.
    applyRefActions(
        frame,
        plan.armReleasesAt(branch, chosen),
        NullSlot,
        false,
        false,
        false,
        &plan,
        nullptr,
        true,
        branch.pick,
        false,
        parallelChains);
}

void applyRefEntriesForLoopExit(
    const ExecPlan &plan, camel::core::context::Frame *frame, size_t position,
    bool parallelChains) noexcept {
    if (frame == nullptr || plan.graph == nullptr || position >= plan.topo.size()) {
        return;
    }
    // The rows the rounds held a value for are laid at the LOOP node's own position, and this is
    // the only moment that position is run: `loop.position` runs every round, so the rows there
    // are not an operator's rows but the loop's own exit (exec_plan.cpp, `loopRepeatingOver`). The
    // LOOP node's value is the loop's state after the last round -- `loopEnd` has just brought it
    // up to date -- so it is read from the frame here, not passed in as a call's result. In a
    // collecting loop the rows for values the round itself made have run at the end of each round
    // (`applyRefEntriesForLoopRound`); what is left here is the value the loop held from outside.
    // A delivering loop's region runs the same exit for the values it captured from outside; its
    // loop-node value in the region is the state, not the caller's recipe, so only positions before
    // the loop are exit rows there.
    const gc_node_ref_t node = plan.topo[position];
    const gc_data_idx_t slot = node < plan.dataIndexByRef.size() ? plan.dataIndexByRef[node] : 0;
    const slot_t own         = slot != 0 ? frame->get<slot_t>(slot) : NullSlot;
    const bool holdsCounts   = frame->holdsCounts();
    const camel::runtime::ExecLoop *loop = nullptr;
    bool outsideOnly                     = false;
    for (const camel::runtime::ExecLoop &candidate : plan.loops) {
        if (candidate.position != position ||
            candidate.join != camel::runtime::ExecLoop::Join::Loop || candidate.stateComponents ||
            candidate.terminalRecord) {
            continue;
        }
        if (candidate.delivers) {
            // A frame that does not hold counts keeps the pre-ownership behaviour: the whole
            // recipe is written from its main frame and the region's exit runs no row here.
            if (!holdsCounts) {
                return;
            }
            loop        = &candidate;
            outsideOnly = true;
            break;
        }
        // Only a frame that holds counts runs the round's rows per round and leaves the values
        // the round made to those rows; a frame that does not keeps the exit running them all.
        if (loop == nullptr && (holdsCounts || candidate.collectionCount != 0)) {
            loop = &candidate;
        }
    }
    applyRefActions(
        frame,
        plan.refActionsAt(position),
        own,
        false,
        false,
        false,
        &plan,
        loop,
        false,
        node,
        outsideOnly,
        parallelChains);
}

void applyRefEntriesForLoopRound(
    const ExecPlan &plan, camel::core::context::Frame *frame, const camel::runtime::ExecLoop &loop,
    bool parallelChains, bool stateFillElided,
    const camel::core::rtdata::Object *handedOverBase) noexcept {
    if (frame == nullptr || plan.graph == nullptr || loop.position >= plan.topo.size()) {
        return;
    }
    // The plan's one answer to who returns the round result (`ExecLoop::RoundReturn`, decided where
    // the plan is built). The rows at the loop position run for a loop that returns the round
    // result itself (`Rows`), for a writing loop whose state the loop-owned table returns
    // (`FrameState`), and for a loop whose state is its components (`StateComponents`): the rows
    // are what returns the other values the round made. For a delivering loop whose rows wait for
    // the run's reader (`Handover`, `Delivered`), for an EACH (`Each`) and for a terminal record
    // (`TerminalRecord`) they do not run here.
    if (!ExecLoop::rowsReturnTheRoundResult(loop.roundReturn)) {
        return;
    }
    // A collecting loop has always run its round's rows here. A non-collecting or delivering loop
    // does so only where the frame holds counts: there the loop owns the state base and gives it
    // back at the handover, and the rows answer the values the round made. A frame that does not
    // hold counts (prl's ordinary frames) keeps the old exit-only rows.
    if ((loop.collectionCount == 0 || loop.delivers) && !frame->holdsCounts()) {
        return;
    }
    // The rows a round applies are the loop position's and the body result's gate's; a loop with
    // neither has its answer in the plan's record, so the round is over here.
    if (!loop.roundRefRows) {
        return;
    }
    // The body result leaves its region through a GATE/PORT node, and no back end runs a row at
    // that node: the body result's give-back there is the round's, not an operator's. The plan
    // build found that node -- it is the first Gate/Port below the loop node in its range that
    // names the body result's slot (ExecLoop::bodyGatePosition) -- so a round applies its rows
    // here, after the handover and before the loop node's own, without walking the range for it.
    // Without this a copy at the gate stayed on the frame until the frame ended, where the held
    // slot and the loop-owned base were both given back and the value was released twice.
    if (frame->holdsCounts() && loop.bodyGatePosition != UINT32_MAX) {
        const uint32_t position = loop.bodyGatePosition;
        const gc_node_ref_t at  = plan.topo[position];
        const gc_data_idx_t nodeSlot =
            at < plan.dataIndexByRef.size() ? plan.dataIndexByRef[at] : 0;
        const slot_t nodeOwn = nodeSlot != 0 ? frame->get<slot_t>(nodeSlot) : NullSlot;
        applyRefActions(
            frame,
            plan.refActionsAt(position),
            nodeOwn,
            false,
            false,
            false,
            &plan,
            &loop,
            true,
            at,
            false,
            parallelChains,
            true,
            handedOverBase,
            nullptr,
            stateFillElided);
    }
    const gc_node_ref_t node = plan.topo[loop.position];
    const gc_data_idx_t slot = node < plan.dataIndexByRef.size() ? plan.dataIndexByRef[node] : 0;
    const slot_t own         = slot != 0 ? frame->get<slot_t>(slot) : NullSlot;
    applyRefActions(
        frame,
        plan.refActionsAt(loop.position),
        own,
        false,
        false,
        false,
        &plan,
        &loop,
        true,
        node,
        false,
        parallelChains,
        false,
        handedOverBase,
        nullptr,
        stateFillElided);
}

void applyRefEntriesForDeliveredValue(
    const ExecPlan &plan, camel::core::context::Frame *frame, size_t position, slot_t produced,
    bool parallelChains) noexcept {
    if (frame == nullptr || plan.graph == nullptr || position >= plan.topo.size()) {
        return;
    }
    const camel::runtime::ExecLoop *loop = nullptr;
    for (const camel::runtime::ExecLoop &candidate : plan.loops) {
        if (candidate.position == position && candidate.delivers) {
            loop = &candidate;
            break;
        }
    }
    if (loop != nullptr && !frame->holdsCounts()) {
        // A frame that does not hold counts writes the recipe and runs every row there, as it did
        // before the round owned the state base.
        applyRefRowsAtPosition(
            plan,
            frame,
            position,
            produced,
            false,
            false,
            false,
            parallelChains);
        return;
    }
    applyRefActions(
        frame,
        plan.refActionsAt(position),
        produced,
        false,
        false,
        false,
        &plan,
        loop,
        false,
        position < plan.topo.size() ? plan.topo[position] : kInvalidNodeRef,
        false,
        parallelChains);
}

void applyRefEntriesOfOpenLoops(camel::core::context::Frame *frame, bool parallelChains) noexcept {
    if (frame == nullptr) {
        return;
    }
    const auto *graph = frame->graph();
    if (graph == nullptr) {
        return;
    }
    const auto heldPlan  = graph->execPlan();
    const ExecPlan &plan = *heldPlan;
    for (const ExecLoop &loop : plan.loops) {
        if (loop.roundSlot == 0) {
            continue;
        }
        // -1 is what the loop's own test writes when it stops: `loopEnd`'s leaving branch has
        // already run this loop's rows, and running them a second time would take a hold the run
        // never took.
        const int64_t round =
            camel::core::rtdata::fromSlot<int64_t>(frame->get<slot_t>(loop.roundSlot));
        if (round < 0) {
            continue;
        }
        applyRefEntriesForLoopExit(plan, frame, loop.position, parallelChains);
        // The loop is not one the run is inside now: the rows above are the ones its exit owed,
        // and a second call on this frame -- one back end's fault path is reached from another's
        // -- must not take them again (a second give-back would release a box the run still holds).
        // The value is the one `loopTest` writes when its test stops the loop, and this frame is on
        // its way back, so nothing reads it afterwards.
        frame->set(loop.roundSlot, camel::core::rtdata::toSlot(int64_t{-1}));
    }
}

size_t ExecPlan::refProducedTotal() const {
    return static_cast<size_t>(std::count(refProducedAt.begin(), refProducedAt.end(), uint8_t{1}));
}

size_t ExecPlan::refCopiesTotal() const {
    // One table of the holds (`refHoldsAt`), read as its total: the number of `Retain` rows is the
    // same number, because a hold and the row that takes it are written together.
    return static_cast<size_t>(std::accumulate(refHoldsAt.begin(), refHoldsAt.end(), uint64_t{0}));
}

size_t ExecPlan::refGiveBacksTotal() const {
    size_t total = 0;
    for (const RefGiveBack &row : refGiveBacks) {
        total += row.count;
    }
    // The give-backs at positions the walk names are the rows above; a formal that has no position
    // gives its base back at the entry, and that row is a give-back of the same count.
    total += refEntryFormalGiveBacks.size();
    return total;
}

size_t ExecPlan::refKeptTotal() const {
    return static_cast<size_t>(std::count(refKeptAt.begin(), refKeptAt.end(), uint8_t{1}));
}

size_t ExecPlan::refHandoffsTotal() const { return refEntriesOfKind(RefEntryKind::Handoff); }

size_t ExecPlan::refIncomingTotal() const {
    // One base arrives per counted formal: the formals the walk names and the ones it has no
    // position for alike.
    return refIncomingPositions.size() + refEntryFormalGiveBacks.size();
}

bool ExecPlan::refBalanceHolds() const {
    return refProducedTotal() + refCopiesTotal() + refIncomingTotal() ==
           refGiveBacksTotal() + refHandoffsTotal() + refKeptTotal();
}

bool ExecPlan::crossesFaultBoundaryAt(size_t topoIndex) const {
    return directCallCrossesFaultBoundary[topoIndex] != 0;
}

bool ExecPlan::resultIsStoredAt(size_t topoIndex) const {
    return directCallResultIsStored[topoIndex] != 0;
}

bool ExecPlan::dropsCallResultAt(size_t topoIndex) const {
    return callResultIsDropped[topoIndex] != 0;
}

const camel::core::type::Type *ExecPlan::exitTypeAt(size_t topoIndex) const {
    return directCallExitTypes[topoIndex];
}

bool ExecPlan::directCallParamIsFallibleAt(size_t topoIndex, size_t argIndex) const {
    if (topoIndex + 1 >= directCallArgOffsets.size()) {
        return false;
    }
    const uint32_t begin = directCallArgOffsets[topoIndex];
    const uint32_t end   = directCallArgOffsets[topoIndex + 1];
    if (argIndex >= static_cast<size_t>(end - begin)) {
        return false;
    }
    const size_t at = static_cast<size_t>(begin) + argIndex;
    return at < directCallParamFallible.size() && directCallParamFallible[at] != 0;
}



namespace {

/// The plan built in one order: the order the execution order gives when `order` is empty, and the
/// order a caller names otherwise (`chainContiguousOrder`). Every column of the plan is filled from
/// the order it is given, so a caller that names an order reads positions, tables and rows that are
/// all the ones that order makes -- there is no second writer of any of them.
std::unique_ptr<ExecPlan> buildPlanInOrder(
    const GCGraph &graph, const CalleeGraphOf &calleeOf, const CalleeSequenceUseOf &sequenceUseOf,
    const std::vector<gc_node_ref_t> &order, bool withSlotTable) {
    // The helpers of graph_runtime_support read the graph through its const interface only.
    auto *mutableGraph = const_cast<GCGraph *>(&graph);
    auto plan          = std::make_unique<ExecPlan>();
    plan->graph        = &graph;
    plan->topo         = order.empty() ? camel::execute::computeExecutionOrder(&graph) : order;

    const size_t count        = plan->topo.size();
    const bool hasValueReturn =
        graph.funcType() != nullptr && graph.funcType()->hasExitType() &&
        graph.funcType()->loweredExitType() != camel::core::type::Type::Void();

    plan->directCallTargetIds.resize(count, kInvalidGraphId);
    plan->directCallTailEligible.resize(count, 0);
    plan->directCallFeedsTailBranch.resize(count, 0);
    plan->directCallArgOffsets.resize(count + 1, 0);
    plan->callResultIsDropped.assign(count, 0);
    plan->step.assign(count, ExecStep::Node);
    plan->branchAt.assign(count, ExecPlan::kNoBranch);
    // A branch is in the order twice, with its arms between: where the arm is chosen (the head)
    // and where the arms meet (the merge). The first position of a PICK is its head, the last its
    // merge.
    {
        // The slot in which a run keeps the arm each branch took: the plan's, found from the
        // branches' order in the frame.
        std::unordered_map<gc_node_ref_t, gc_slot_idx_t> choiceSlots;
        for (const auto &[pick, slot] : graph.branchChoiceSlots()) {
            choiceSlots.emplace(pick, slot);
        }
        std::unordered_map<gc_node_ref_t, uint32_t> branchOfHead;
        for (size_t idx = 0; idx < count; ++idx) {
            const gc_node_ref_t ref = plan->topo[idx];
            const GCNode *node      = graph.node(ref);
            if (node == nullptr || graph.view().kindOf(ref) != camel::graph::NodeKind::Pick) {
                continue;
            }
            const auto at = branchOfHead.find(ref);
            if (at == branchOfHead.end()) {
                branchOfHead.emplace(ref, static_cast<uint32_t>(plan->branches.size()));
                ExecBranch branch;
                branch.pick       = ref;
                branch.value      = ref;
                branch.head       = static_cast<uint32_t>(idx);
                branch.armCount   = graph.armCountOf(ref);
                branch.choiceSlot = choiceSlots.at(ref);
                plan->step[idx]   = ExecStep::BranchHead;
                plan->branchIndexByNode.emplace(ref, static_cast<uint32_t>(plan->branches.size()));
                plan->branches.push_back(branch);
            } else {
                // The last position wins: an arm may hold a nested copy of the same node only if
                // the graph is malformed, and the layout never makes one.
                ExecBranch &branch = plan->branches[at->second];
                branch.merge       = static_cast<uint32_t>(idx);
                plan->step[idx]    = ExecStep::BranchMerge;
            }
        }
        for (uint32_t at = 0; at < plan->branches.size(); ++at) {
            const ExecBranch &branch = plan->branches[at];
            ASSERT(
                plan->step[branch.merge] == ExecStep::BranchMerge && branch.merge > branch.head,
                "A branch in the execution plan must have its head and its merge.");
            plan->branchAt[branch.head]  = at;
            plan->branchAt[branch.merge] = at;
        }
    }
    // Where a path leaves the frame: a node whose value type is `never` gives no value, so the
    // path ends where the node runs and nothing after it on that path runs (slot-ownership.cn.md
    // §7: the rows a fault blocks do not run, and the frame is scanned when it leaves). The step
    // is the plan's from the order it is built in, so the table and the check read the same steps
    // whichever of them is asked for and a plan built without the table says where paths leave
    // too.
    for (size_t position = 0; position < count; ++position) {
        if (plan->step[position] != ExecStep::Node) {
            continue;
        }
        const camel::core::type::Type *type = graph.view().typeOf(plan->topo[position]);
        if (type != nullptr && type->code() == camel::core::type::TypeCode::Never) {
            plan->step[position] = ExecStep::Leave;
        }
    }
    plan->dataIndexByRef.resize(graph.nodeCount(), 0);
    plan->topoIndexByRef.assign(graph.nodeCount(), ExecPlan::kNotInPlan);
    for (size_t idx = 0; idx < count; ++idx) {
        plan->topoIndexByRef[plan->topo[idx]] = static_cast<uint32_t>(idx);
    }
    plan->tailValueRef =
        hasValueReturn ? camel::runtime::resolveRuntimeTailValueRef(mutableGraph) : kInvalidNodeRef;
    const GCNode *tailValueNode =
        plan->tailValueRef != kInvalidNodeRef ? graph.node(plan->tailValueRef) : nullptr;
    if (!tailValueNode || tailValueNode->dataIndex == 0) {
        plan->tailValueRef = kInvalidNodeRef;
        tailValueNode      = nullptr;
    }
    plan->tailValueIsBranch =
        tailValueNode != nullptr && graph.view().isBranchValue(plan->tailValueRef);
    plan->tailValueTopoIndex = count;
    if (plan->tailValueRef != kInvalidNodeRef &&
        plan->topoIndexByRef[plan->tailValueRef] != ExecPlan::kNotInPlan) {
        // The last position of the node: where its value is made.
        plan->tailValueTopoIndex = plan->topoIndexByRef[plan->tailValueRef];
    }
    const bool anchorOk =
        plan->tailValueTopoIndex < count && camel::execute::hasOnlyTrivialRuntimeTailSuffixAfter(
                                                &graph,
                                                plan->topo,
                                                plan->tailValueTopoIndex);

    // A call whose result reaches the tail merge only through forwarding GATEs and nested merges
    // is still in tail position.
    const std::vector<gc_node_ref_t> tailBranchArmValues =
        anchorOk && plan->tailValueIsBranch
            ? camel::execute::collectRuntimeTailBranchArmValues(mutableGraph, plan->tailValueRef)
            : std::vector<gc_node_ref_t>{};

    const camel::execute::BranchArmEntries armEntries(graph, plan->topo);
    for (ExecBranch &branch : plan->branches) {
        branch.armBegin = static_cast<uint32_t>(plan->branchArmEntries.size());
        for (size_t arm = 0; arm < branch.armCount; ++arm) {
            plan->branchArmEntries.push_back(armEntries.entry(branch.pick, arm));
            plan->branchArmTails.push_back(armEntries.tail(branch.pick, arm));
        }
    }
    // A graph whose exit behavior turns faults into errors answers at its own exit, so the
    // activation of that graph is the boundary that decides them. A tail call rewrites the frame it
    // runs in: handing this frame to a call would erase the boundary of a body that keeps one, so a
    // graph that is such a boundary makes no tail call from its own body.
    const bool keepsItsOwnBoundary =
        graph.exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
    for (size_t idx = 0; idx < count; ++idx) {
        const gc_node_ref_t ref = plan->topo[idx];
        const GCNode *node      = graph.node(ref);
        if (node) {
            plan->dataIndexByRef[ref] = node->dataIndex;
        }
        plan->directCallArgOffsets[idx] = static_cast<uint32_t>(plan->directCallArgSlots.size());
        if (!node) {
            continue;
        }
        const camel::graph::NodeKind kind = graph.view().kindOf(ref);
        if (kind != camel::graph::NodeKind::Func && kind != camel::graph::NodeKind::Call) {
            continue;
        }
        const bool isFunc = kind == camel::graph::NodeKind::Func;
        if (isFunc) {
            // What each argument lands on: the callee's parameter at that position. Whether the
            // parameter declares `T!` is the plan's answer to whether the callee sees the failure
            // the argument carries (camel/execute/fault_inputs.h, `inputPositionTakesFailure`);
            // read off the callee once here, as its exit type is, rather than per call. A direct
            // call may name its callee through the program's environment tables.
            const GCGraph *callee = calleeOf ? calleeOf(graph, ref) : nullptr;
            plan->directCallTargetIds[idx] =
                callee != nullptr ? callee->id() : graph.calleeIdOf(ref);
            ASSERT(
                plan->directCallTargetIds[idx] != kInvalidGraphId,
                "A direct FUNC target must be materialized into runtime metadata.");
            const std::span<const gc_node_ref_t> normArgs = graph.normInputsOf(ref);
            const std::span<const gc_node_ref_t> withArgs = graph.withInputsOf(ref);
            // The callee's ports in the order its inputs arrive: the ordinary ports, then the
            // context ports -- declared `with` ports and capture ports (`callPortCount`).
            const size_t normPortCount   = callee != nullptr ? callee->normPorts().size() : 0;
            const size_t calleePortCount = callee != nullptr ? callPortCount(*callee) : 0;
            const auto pushArgument      = [&](gc_node_ref_t argRef, size_t formal) {
                plan->directCallArgSlots.push_back(dataIndexOf(graph, argRef));
                const GCNode *port = callee != nullptr && formal < calleePortCount
                                         ? callee->node(callPortAt(*callee, formal))
                                         : nullptr;
                const bool fallible =
                    port != nullptr &&
                    camel::core::type::asFallible(
                        const_cast<camel::core::type::Type *>(port->dataType())) != nullptr;
                plan->directCallParamFallible.push_back(fallible ? 1 : 0);
            };
            for (size_t at = 0; at < normArgs.size(); ++at) {
                pushArgument(normArgs[at], at);
            }
            for (size_t at = 0; at < withArgs.size(); ++at) {
                pushArgument(withArgs[at], normPortCount + at);
            }
        }
        // A call into a graph whose exit behavior turns faults into errors lands in that graph's
        // own activation, which is where the boundary is read: running the call as a tail call
        // would make the callee continue in this frame instead, and the boundary of the callee
        // would have no activation of its own to answer at. Such a call is an ordinary call, and
        // the result it hands back keeps it in tail position only as a value. A FUNC node names
        // its callee, so the plan settles this here; a CALL node reaches its graph only when it
        // runs, so there the boundary is the back end's to ask after it resolves the target. The
        // caller's own boundary above stays a plan fact for both spellings.
        const GCGraph *callee = isFunc && calleeOf ? calleeOf(graph, ref) : nullptr;
        const bool callsIntoBoundary =
            callee != nullptr &&
            callee->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
        plan->directCallTailEligible[idx] =
            anchorOk && !keepsItsOwnBoundary && !callsIntoBoundary && (ref == plan->tailValueRef);
        plan->directCallFeedsTailBranch[idx] =
            std::find(tailBranchArmValues.begin(), tailBranchArmValues.end(), ref) !=
                tailBranchArmValues.end() &&
            !(kind == camel::graph::NodeKind::Call && keepsItsOwnBoundary);
    }
    plan->tailAnchorOk = anchorOk;
    if (anchorOk) {
        for (size_t idx = 0; idx < count; ++idx) {
            if (plan->isTailCallAt(idx)) {
                plan->tailCalls.push_back(plan->topo[idx]);
            }
        }
        std::ranges::sort(plan->tailCalls);
    }
    // A call whose callee's exit turns faults into errors crosses a fault boundary: what it answers
    // is that exit's value, and the type to box it at is the callee's. Both are read here, once,
    // instead of by every back end at every call. Whether the call's value has somewhere to go is
    // the third fact and it is the graph's -- a reader on a port edge, or the graph's result --
    // because a back end's "no destination" spelling is its own (some have a real slot zero).
    //
    // "Somewhere to go" is what a back end with no destination slot states as slot zero: a value a
    // node reads, or the graph's result, is one that has to exist after the call; a call whose
    // value nothing reads is the one a back end with a destination slot still has a slot for, and
    // with none writes nowhere. The two agree on every call whose value is dropped -- which is the
    // only case this fact decides.
    plan->directCallCrossesFaultBoundary.resize(count, 0);
    plan->directCallResultIsStored.resize(count, 0);
    plan->directCallExitTypes.assign(count, nullptr);
    for (size_t idx = 0; idx < count; ++idx) {
        const gc_node_ref_t ref = plan->topo[idx];
        const GCGraph *callee   = calleeOf ? calleeOf(graph, ref) : nullptr;
        if (callee != nullptr &&
            callee->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
            plan->directCallCrossesFaultBoundary[idx] = 1;
            plan->directCallExitTypes[idx]            = camel::execute::exitValueType(*callee);
        }
        plan->directCallResultIsStored[idx] =
            (!graph.view().users(ref, camel::graph::PortGroup::Normal).empty() ||
             !graph.view().users(ref, camel::graph::PortGroup::Context).empty() ||
             ref == plan->tailValueRef)
                ? 1
                : 0;
        const GCNode *node                = graph.node(ref);
        const camel::graph::NodeKind kind = graph.view().kindOf(ref);
        if (node != nullptr &&
            (kind == camel::graph::NodeKind::Func || kind == camel::graph::NodeKind::Call) &&
            node->dataType() != nullptr &&
            node->dataType()->code() == camel::core::type::TypeCode::Void &&
            plan->directCallResultIsStored[idx] == 0) {
            plan->callResultIsDropped[idx] = 1;
        }
    }
    plan->directCallArgOffsets[count]  = static_cast<uint32_t>(plan->directCallArgSlots.size());
    buildLoopTables(graph, *plan, calleeOf, sequenceUseOf);
    buildJoinTables(graph, *plan);
    // The regions of the graph and the chains inside them: the cut a back end that runs a graph as
    // a task graph reads. Worked out here, once, for every back end, from the columns above --
    // which piece of the graph one activation runs, which of its nodes are the items of that piece
    // and how they are ordered against each other (exec_plan.h, `planRegions`).
    planRegions(graph, *plan, calleeOf);
    // The fork points of the repetitions: a round is a region the plan orders again and again, and
    // the region model above covers one activation, so what a scheduler reads about the rounds --
    // the chains of a body and whether the rounds may be arranged freely -- is worked out here,
    // once (exec_plan.h, `PlanForkPoint`; camel/execute/fork_points.h). The chains are made before
    // storage reuse so the reuse walk can prove a shared value's updates Copy and lay its rows at
    // the group's join.
    planForkPoints(graph, *plan);
    // The storage plan and the references that come back are one walk
    // (the last use is computed by the storage walk, not written twice), so the second
    // table is filled from inside the first and has no call of its own here.
    planStorageReuse(graph, *plan, calleeOf, withSlotTable);
    // The return rule reads this before it resolves the tail through the forwarding nodes and the
    // branches: when no value of the graph is borrowed, or the one tail is not, the answer is no
    // without reading the tail at run time. The borrowed column is filled by the reference walk
    // inside `planStorageReuse` above, so the fact is settled after that walk and not before it.
    plan->tailReturnMayBeBorrowed =
        plan->tailValueRef != kInvalidNodeRef &&
        (plan->tailValueIsBranch ? std::any_of(
                                       plan->refBorrowedAt.begin(),
                                       plan->refBorrowedAt.end(),
                                       [](uint8_t borrowed) { return borrowed != 0; })
                                 : plan->tailValueRef < plan->refBorrowedAt.size() &&
                                       plan->refBorrowedAt[plan->tailValueRef] != 0);
    // The graph's LOOP nodes, as one fact of the plan: the bytecode hand-off asks the plan instead
    // of walking the nodes (handoff.cpp). `loops` is not that fact -- it holds the repetitions the
    // region model covers, and a guard record is a LOOP node it leaves out -- so this asks the
    // node kind.
    plan->bodyHasLoop = false;
    for (const camel::graph::NodeRef ref : graph.view().nodes()) {
        if (graph.view().kindOf(ref) == camel::graph::NodeKind::Loop) {
            plan->bodyHasLoop = true;
            break;
        }
    }

    // The graph's own ports in the order a FUNC node fills them: ordinary, declared `with`, then
    // capture (`callPortCount`).
    for (size_t port = 0; port < callPortCount(graph); ++port) {
        plan->calleePortSlots.push_back(dataIndexOf(graph, callPortAt(graph, port)));
    }
    return plan;
}

} // namespace

namespace {

/// The two hooks a plan asks across a call, read off the access its fact is computed with: which
/// graph a callee node names (`GraphAccess::callee`), and what a callee's result asks of its
/// sequence parameter (`GraphAccess::sequenceUse`).
CalleeGraphOf calleeGraphOf(const facts::GraphAccess &access) {
    return [&access](const GCGraph &graph, gc_node_ref_t call) -> const GCGraph * {
        if (!access.callee) {
            return nullptr;
        }
        return dynamic_cast<const GCGraph *>(access.callee(graph, call));
    };
}

CalleeSequenceUseOf calleeSequenceUseOf(const facts::GraphAccess &access) {
    return [&access](const GCGraph &callee) -> camel::core::SequenceUse {
        return access.sequenceUse ? access.sequenceUse(callee) : camel::core::SequenceUse::None;
    };
}

} // namespace

std::unique_ptr<ExecPlan> buildExecPlan(
    const GCGraph &graph, const CalleeGraphOf &calleeOf, const CalleeSequenceUseOf &sequenceUseOf,
    bool withSlotTable) {
    (void)recordPlanBuilt(graph);
    std::unique_ptr<ExecPlan> plan =
        buildPlanInOrder(graph, calleeOf, sequenceUseOf, {}, withSlotTable);
    // The linear order the cut names: one run per chain (`prl-single-path-spec.cn.md`, P1). A back
    // end that emits the plan as one run reads a chain as a run of positions, so the plan is built
    // again in that order rather than rearranged afterwards: every column a position indexes -- the
    // step of a node, the branch table, the loop tables, the storage-reuse rows and the reference
    // rows -- is then the one its own builder makes for that order, and no column is rewritten by
    // hand. The answer that names an order is asked again of the plan built in that order, until
    // the plan runs in the order its chains name: that answer is also where the plan's chain facts
    // are guarded (`chainContiguousOrder`), so the plan a back end reads is one the guard answered
    // for. A graph whose order already is that one is built once: the reading says so.
    std::vector<gc_node_ref_t> order;
    while (chainContiguousOrder(graph, *plan, order)) {
        plan = buildPlanInOrder(graph, calleeOf, sequenceUseOf, order, withSlotTable);
    }
    return plan;
}

std::shared_ptr<const ExecPlan> execPlanForScan(const GCGraph &graph) {
    // The scan reads the table the plan builder writes for a graph: the same plan its fact is
    // computed to, with the hooks that fact is computed with (the store's answers across calls)
    // and the rows asked for. A release build's plan fact computes no rows -- nothing runs them
    // yet -- so this asks the builder directly, with the store's access; a graph outside any
    // store (none today) builds with no hooks, as `buildExecPlan` answers for a caller that has
    // none.
    if (!graph.executable()) [[unlikely]] {
        throw std::logic_error(
            "Graph '" + graph.name() +
            "' has values with several writings: it has no execution plan until they are "
            "extracted.");
    }
    const facts::GraphAccess none;
    const facts::Store *store               = facts::storeHolding(graph);
    const facts::GraphAccess &all           = store != nullptr ? store->access() : none;
    const CalleeGraphOf calleeOf            = calleeGraphOf(all);
    const CalleeSequenceUseOf sequenceUseOf = calleeSequenceUseOf(all);
    return std::shared_ptr<const ExecPlan>(buildExecPlan(graph, calleeOf, sequenceUseOf, true));
}

namespace {

/// The key of the kind. The store's rule is `owner.name` and the owner before the first dot; the
/// execution plan serves one module, so the module is the owner and the core does not name it
/// (facts.h, "The store belongs to nothing that is dumped"). The kind is `std::exec`'s, not
/// `core.execPlan`'s.
constexpr std::string_view kExecPlanKey = "std.execPlan";

} // namespace

/// The registration, written with the macro every other kind is written with: the table `std`
/// generates declares this accessor and calls it, so the kind is registered when
/// `camel_install_std()` walks that table and not while the library loads. `execPlanFactKind` is
/// named apart from the kernel's `camel::runtime::execPlanKind()` (the store's reader), which keeps
/// the id this registration returns.
///
/// The expression inside is the type-erased registration because this kind needs two things the
/// templated form `Kind<T>` cannot say: `perObject` -- a plan holds pointers into the graph object
/// it was built from, so it goes with the object and does not move to the version that is still
/// there -- and `equal`, which is `samePlanAs` and not an `operator==` on `ExecPlan`.
CAMEL_FACT_KIND(
    camel::runtime, execPlanFactKind,
    ::camel::facts::registerKind(
        ::camel::facts::KindInfo{
            .key        = std::string(kExecPlanKey),
            .owner      = "std",
            .version    = 1,
            .payload    = typeid(ExecPlan),
            .cls        = facts::Class::Derived,
            .scope      = facts::Scope::Graph,
            .dependence = facts::Dependence::Anchors,
            .merges     = false,
            .monotone   = false,
            .perObject  = true,
            .compute = [](std::span<const facts::Anchor> anchors, const facts::GraphAccess &access,
                          facts::ReadLog &log) -> std::shared_ptr<const void> {
                if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                    anchors[0].node != facts::kWholeGraph) {
                    return nullptr;
                }
                // A plan is about a frozen graph version. An editing session's draft has none, and
                // the answer there is that there is no fact -- not a plan built from something
                // else.
                const auto *frozen = dynamic_cast<const GCGraph *>(anchors[0].graph);
                if (frozen == nullptr) {
                    return nullptr;
                }
                if (!frozen->executable()) [[unlikely]] {
                    throw std::logic_error(
                        "Graph '" + frozen->name() +
                        "' has values with several writings: it has no execution plan "
                        "until they are extracted.");
                }
                const camel::profile::PhaseScope timed("exec:plan");
                // A packed call's `var` part is the caller's place, and which part that is comes
                // from the callee's function type. The computation is anchored on this graph and
                // reaches the callee through the store's own resolver (facts.h,
                // GraphAccess::callee): reading it out of a program here would be a second way of
                // answering one question.
                const CalleeGraphOf calleeOf = calleeGraphOf(access);
                // What a callee's result asks of its sequence parameter is the program fact
                // `core.sequenceUse`; the store fills this hook on the access it hands its
                // computations, so the plan reaches it without a second analysis of the callee.
                const CalleeSequenceUseOf sequenceUseOf = calleeSequenceUseOf(access);
                // A plan is resolved for every by-name call the graph makes: the target is read
                // through the environment table, which a commit may replace with a new table
                // without the caller graph moving. Reporting those names lets the store ask the
                // same table again and drop this plan when a binding names another graph version.
                if (access.name) {
                    for (size_t ref = 0; ref < frozen->nodeCount(); ++ref) {
                        const camel::core::SymId name =
                            frozen->calleeNameOf(static_cast<gc_node_ref_t>(ref));
                        if (name == camel::core::kEmptySym) {
                            continue;
                        }
                        const std::string_view text = camel::core::symbolText(name);
                        const auto *holds =
                            dynamic_cast<const GCGraph *>(access.name(*frozen, text));
                        log.name(*frozen, text, holds);
                    }
                }
                // The plan fact: the slot-row table is what every back end runs now, so every plan
                // asks for it; a debug build checks it (slot-ownership.cn.md §9).
                std::unique_ptr<ExecPlan> built =
                    buildExecPlan(*frozen, calleeOf, sequenceUseOf, true);
                return std::shared_ptr<const void>(std::move(built));
            },
            .merge = {},
            .equal =
                [](const void *left, const void *right) {
                    return samePlanAs(
                        *static_cast<const ExecPlan *>(left),
                        *static_cast<const ExecPlan *>(right));
                },
            .print =
                [](const void *value) {
                    const auto &plan = *static_cast<const ExecPlan *>(value);
                    return std::format(
                        "{} step(s), {} loop(s)",
                        plan.topo.size(),
                        plan.loops.size());
                },
        }));

void rebuildLoopTablesForTests(const GCGraph &graph, ExecPlan &plan) {
    // What buildLoopTables appends to, given back first: the tables are a function of the order, so
    // a second call on a reordered plan must not find the first call's rows beside its own.
    plan.loops.clear();
    plan.loopSlots.clear();
    plan.loopEvents.clear();
    plan.loopEventOffsets.clear();
    plan.elidedAt.clear();
    plan.joins.clear();
    buildLoopTables(graph, plan);
    buildJoinTables(graph, plan);
    // The order a test pass hands over is not one the plan builder made, so the body's range is
    // asked again here: a node of the body left outside [condEnd, position) is refused where the
    // plan is made, and this entry is the one path that makes a plan after the fact.
    checkLoopBodyRanges(graph, plan);
}

namespace {

void noteCountedCreationInPlan(const ExecPlan *plan, gc_node_ref_t node, uint64_t boxes) noexcept {
    if (plan == nullptr || boxes == 0) {
        return;
    }
    // A node the plan names no position for is not a producing row either: the same answer an
    // unknown pc gets, and not an excuse to skip the question.
    const size_t position =
        node < plan->topoIndexByRef.size() ? plan->topoIndexByRef[node] : plan->topo.size();
    const bool named = position < plan->refProducedAt.size() && plan->refProducedAt[position] != 0;
    camel::core::rtdata::recordCountedCreation(named, boxes);
}

} // namespace

void noteCountedCreationForNode(const void *graph, gc_node_ref_t node, uint64_t boxes) noexcept {
    if (graph == nullptr || boxes == 0) {
        return;
    }
    const auto *version = static_cast<const GCGraph *>(graph);
    const auto heldPlan = version->execPlan();
    noteCountedCreationInPlan(heldPlan.get(), node, boxes);
}

void noteCountedCreationForNodeInPlan(
    const ExecPlan *plan, gc_node_ref_t node, uint64_t boxes) noexcept {
    noteCountedCreationInPlan(plan, node, boxes);
}

std::span<const ExecPlan::SlotRow> ExecPlan::slotRowSegment(size_t position, uint32_t scope) const {
    // A position whose rows are only scope zero's has one segment with scope zero; the paths
    // that ask for their own scope fall back to it (the rows belong to no structure).
    const SlotRowSegment *common = nullptr;
    for (const SlotRowSegment &segment : slotRowSegments) {
        if (segment.position != position) {
            continue;
        }
        if (segment.scope == scope) {
            return {slotRows.data() + segment.begin, segment.end - segment.begin};
        }
        if (segment.scope == 0) {
            common = &segment;
        }
    }
    if (common != nullptr) {
        return {slotRows.data() + common->begin, common->end - common->begin};
    }
    return {};
}

std::span<const ExecPlan::SlotRowSegment> ExecPlan::slotRowSegmentsAt(size_t position) const {
    size_t first = 0;
    size_t last  = slotRowSegments.size();
    while (first < last) {
        const size_t middle = first + (last - first) / 2;
        if (slotRowSegments[middle].position < position) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }
    size_t after = first;
    while (after < slotRowSegments.size() && slotRowSegments[after].position == position) {
        ++after;
    }
    return {slotRowSegments.data() + first, after - first};
}

uint32_t ExecPlan::scopeAtPosition(uint32_t position) const {
    // The innermost scope wins, and a scope's number follows its place in the tables: the arms
    // first, then the repetitions, so the greatest scope number a path stands on at the position
    // is the innermost one. An arm's rows on a path are the arm's own at the head, at its merge
    // and at every position the arm holds; the range an arm holds is its entry..tail, which is
    // the range its own positions occupy (`branchArmEntries`, `branchArmTails`).
    uint32_t scope = 0;
    for (const ExecBranch &branch : branches) {
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t entry = branchArmEntries[branch.armBegin + arm];
            const uint32_t tail  = branchArmTails[branch.armBegin + arm];
            if (entry == UINT32_MAX || position < entry || position > tail) {
                continue;
            }
            const uint32_t at = 1u + branch.armBegin + arm;
            if (at > scope) {
                scope = at;
            }
        }
    }
    const uint32_t armTotal = static_cast<uint32_t>(branchArmEntries.size());
    for (size_t li = 0; li < loops.size(); ++li) {
        const ExecLoop &loop = loops[li];
        // A repetition's rounds stand at the positions after its start and before the position
        // it ends at; the start itself is its entry moment, which the walk meets at its head.
        if (position <= loop.begin || position >= loop.position) {
            continue;
        }
        const uint32_t at = 1u + armTotal + 3u * static_cast<uint32_t>(li) + 1u;
        if (at > scope) {
            scope = at;
        }
    }
    return scope;
}

// `noteCountedCreationAt` -- the same question for a back end that holds a pc rather than a node --
// is defined by the bytecode engine that keeps the pc table beside the plan
// (fvm/version_state.cpp): the table is the engine's own state, so the reader that finds a node
// through it is there too.

} // namespace camel::runtime

namespace camel::execute {

// The question `runNode` asks before a node runs (camel/execute/fault_inputs.h). It lives here,
// with the plan's other readers, and not in that header: every back end includes the header in its
// hot translation unit, and the answer needs the frozen graph's record layout and the operator
// table -- neither of which a back end's own code reads.
//
// The rule is the position the input arrives at, not the shape of the node's own result: a failed
// value keeps a node from running unless the consumer reads that position as `T!`. A call asks its
// callee's parameter there (the plan's row for a direct call, the function value's graph for a
// call through a value), an operator asks the parameter its chosen signature names, and every
// other node reads the value at its own type. The same rule answers the JIT's blocker scan
// (`collectBlockers`), so which calls machine code may enter and which the gate lets through are
// not two statements of it; which input slots can hold a failure at all is `inputMayHoldFailure`
// below, read by the gate and by that scan alike.
bool inputPositionTakesFailure(
    const camel::runtime::ExecPlan &plan, const camel::core::context::Frame *frame,
    camel::runtime::gc_node_ref_t node, bool with, size_t index) {
    const camel::runtime::GCGraph *graph = plan.graph;
    if (graph == nullptr || node == camel::runtime::kInvalidNodeRef ||
        graph->node(node) == nullptr) {
        return false;
    }
    const camel::graph::NodeKind kind = graph->view().kindOf(node);
    if (kind == camel::graph::NodeKind::Func) {
        const size_t position = node < plan.topoIndexByRef.size()
                                    ? plan.topoIndexByRef[node]
                                    : camel::runtime::ExecPlan::kNotInPlan;
        if (position == camel::runtime::ExecPlan::kNotInPlan) {
            return false;
        }
        const size_t normCount = graph->normInputsOf(node).size();
        return plan.directCallParamIsFallibleAt(position, with ? normCount + index : index);
    }
    if (kind == camel::graph::NodeKind::Call) {
        // The callee is the function value in the call's first `with` input; the other inputs are
        // the arguments, norm first and then with. The callee's graph is the one its function
        // value names, the same version a back end enters when it resolves the call.
        if (with && index == 0) {
            return false;
        }
        const std::span<const camel::runtime::gc_node_ref_t> calleeInputs =
            graph->withInputsOf(node);
        if (frame == nullptr || calleeInputs.empty() ||
            calleeInputs.front() >= plan.dataIndexByRef.size()) {
            return false;
        }
        const camel::runtime::gc_data_idx_t calleeSlot = plan.dataIndexByRef[calleeInputs.front()];
        if (frame->get<slot_t>(calleeSlot) == NullSlot) {
            return false;
        }
        const Function *function              = frame->get<const Function *>(calleeSlot);
        const camel::runtime::GCGraph *callee = function != nullptr ? function->graph() : nullptr;
        if (callee == nullptr) {
            return false;
        }
        const size_t argument = with ? index - 1 : index;
        const std::span<const camel::runtime::gc_node_ref_t> ports =
            with ? callee->withPorts() : callee->normPorts();
        if (argument >= ports.size()) {
            return false;
        }
        const camel::runtime::GCNode *port = callee->node(ports[argument]);
        return port != nullptr &&
               camel::core::type::asFallible(
                   const_cast<camel::core::type::Type *>(port->dataType())) != nullptr;
    }
    if (kind == camel::graph::NodeKind::Oper) {
        const auto *body = graph->nodeBodyAs<camel::runtime::GCOperBody>(node);
        if (body != nullptr) {
            if (const camel::core::type::FunctionType *signature = body->chosenSignature()) {
                // The named parameters of the chosen overload: the rest parameter (whose type in
                // the signature is `void`) and anything past it are not among them.
                const size_t named =
                    with ? signature->withTypesCount() - (signature->hasWithRest() ? 1 : 0)
                         : signature->normTypesCount() - (signature->hasRest() ? 1 : 0);
                if (index < named) {
                    const camel::core::type::Type *param =
                        with ? signature->withTypeAt(index) : signature->normTypeAt(index);
                    return camel::core::type::asFallible(
                               const_cast<camel::core::type::Type *>(param)) != nullptr;
                }
                // A rest argument, or an argument past what the signature names: the value it
                // hands over is a `T!` at its own type, so its position declares `T!`.
                return true;
            }
        }
        // An operator node with no chosen signature (one a rewrite wrote): its input position is
        // the value's own type, so a failed value is at a `T!` position.
        return true;
    }
    // Every other node reads its input at its own type: a failed value reaches it at a `T!`
    // position, and it is the node that reads it (a gate forwards the value, a construct puts it
    // in its element or field, a branch pick selects it).
    return true;
}

bool inputMayHoldFailure(
    const camel::runtime::ExecPlan &plan, camel::runtime::gc_node_ref_t input) {
    const camel::runtime::GCGraph *graph = plan.graph;
    if (graph == nullptr || input == camel::runtime::kInvalidNodeRef ||
        input >= plan.dataIndexByRef.size()) {
        return false;
    }
    // Only a type with a failed form can hold one: the failure is read out of the slot the
    // producer wrote, and a slot of any other type is a value, not a tagged pair.
    const camel::runtime::GCNode *producer = graph->node(input);
    if (producer == nullptr) {
        return false;
    }
    return camel::core::type::asFallible(
               const_cast<camel::core::type::Type *>(producer->dataType())) != nullptr;
}

std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>> faultAmongInputs(
    const camel::runtime::ExecPlan &plan, camel::core::context::Frame &frame,
    camel::runtime::gc_node_ref_t node) {
    const camel::runtime::GCGraph *graph = plan.graph;
    if (graph == nullptr || node == camel::runtime::kInvalidNodeRef ||
        node >= plan.dataIndexByRef.size()) {
        return std::nullopt;
    }
    // A frame that has recorded no fault has no node without a value and no input that carries one:
    // the question is answered here, before any input or position of the node is read.
    if (const auto *state = frame.faultState(); state == nullptr || state->empty()) {
        return std::nullopt;
    }
    if (graph->node(node) == nullptr) {
        return std::nullopt;
    }
    // The first input that carries a failure the node does not see at its position is the one the
    // node hands on. A failure is read out of the slot its producer wrote, under the producer's
    // own declared type -- only a type with a failed form can hold one, and a slot of any other
    // type is a value, not a tagged pair. An input whose position declares `T!` is the consumer's
    // own to read: the callee of a call takes the failure at that parameter, an operator takes it
    // at the parameter its chosen signature names, and any other node reads the value at its own
    // type. Keeping such a node from running would hand the failure on where the program asked the
    // node to deal with it -- and writing the pair into a slot declared for its result would put
    // a `T!` in a slot of another type.
    const auto failedInput =
        [&](std::span<const camel::runtime::gc_node_ref_t> inputs,
            bool with) -> std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>> {
        for (size_t at = 0; at < inputs.size(); ++at) {
            const camel::runtime::gc_node_ref_t input = inputs[at];
            if (!inputMayHoldFailure(plan, input)) {
                continue;
            }
            const camel::runtime::gc_data_idx_t inputSlot = plan.dataIndexByRef[input];
            const slot_t value                            = frame.get<slot_t>(inputSlot);
            if (value == NullSlot || !camel::core::rtdata::isErrorValue(value)) {
                continue;
            }
            // An operator written to see a failed input and decide for it runs: reading which arm
            // a value is belongs to it. The declaration is asked only once a failure was found, so
            // a node whose inputs all hold values pays for no lookup and no lock.
            if (graph->view().kindOf(node) == camel::graph::NodeKind::Oper) {
                const auto *body = graph->nodeBodyAs<camel::runtime::GCOperBody>(node);
                if (body != nullptr &&
                    camel::core::OperatorTable::instance().handlesFaults(body->oper)) {
                    continue;
                }
            }
            if (inputPositionTakesFailure(plan, &frame, node, with, at)) {
                continue;
            }
            return std::make_pair(plan.dataIndexByRef[node], value);
        }
        return std::nullopt;
    };
    std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>> found =
        failedInput(graph->normInputsOf(node), false);
    if (!found) {
        found = failedInput(graph->withInputsOf(node), true);
    }
    return found;
}

} // namespace camel::execute
