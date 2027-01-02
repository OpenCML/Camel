// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A loop whose condition and body are regions of its graph, run in the frame of the graph by an
 * interpreter that walks the execution plan (ExecPlan::loops, docs/internals/exec-relation.cn.md
 * 5). The three events of a loop are loopBegin (the loop starts: its first state), loopTest (the
 * condition, if any, has run: stop the loop or bind the ports of the body) and loopEnd (the body
 * has run: take its result as the state and go back to the start of the round, or leave), with
 * the rules of loop_driver.h. An interpreter that walks the nodes calls stepLoops at each
 * position of the plan before it runs the node there; the bytecode of FastVM has an instruction
 * for each event.
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/context/frame_activities.h"
#include "camel/core/context/unreturned_copies.h"
#include "camel/core/error/runtime.h"
#include "camel/core/exec/stream_activity.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/aggregate.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/fault_propagation.h"
#include "camel/execute/loop_driver.h"
#include "camel/execute/stream_activity_impl.h"
#include "camel/profile/profile.h"
#include "camel/runtime/exec_plan.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <utility>

namespace camel::execute {

namespace detail {

/// The report an EACH makes when the space it was handed is a stream. The value's own kind says it
/// is one, and the path an EACH takes over a stream is not written yet: that gap belongs to this
/// layer, not to the program that asked for a space the language says a stream answers.
[[noreturn]] inline void
throwEachOverStream(const camel::runtime::ExecLoop &loop, const std::string &spaceType) {
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"a repetition iterates a stream, and the value it was given is " + spaceType +
         "; an each over a stream has no execution path yet, and that gap is the executor's, not "
         "the program's"},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(loop.origin)});
}

} // namespace detail

/// The array a repetition iterates, checked to be one before it is read as one.
///
/// The plan says which form the iterable has (`ExecLoop::intervalIterates` false says the slot
/// holds an array), and that is a fact about the plan, not about the value in the slot: a graph a
/// pass built by hand, or a slot whose type is not the one the plan was made for, can hold
/// something else there. `requireFirstDimension` reads `rank()` out of an `::Array` head the value
/// does not have, and a rank that happens to read as non-zero turns the length taken from it into
/// memory the value never had. The slot's value type is therefore checked before the loop
/// reads the value as an array (`valueTypeOf`, so a variable cell is checked for its content),
/// and the check is made once, where the loop starts (`loopBegin`, and the round count the
/// parallel back end takes before it runs the loop): the value in the slot does not change while
/// the loop runs, so the reads the rounds make take the array the plan says it is. A value that is
/// not an array is refused, and the refusal names the type it has against the array the repetition
/// needs. A space that is a stream never reaches this function when the repetition was planned
/// with a cursor (`ExecLoop::cursorSlot`, `openStreamConsumption` opens the consumption instead);
/// one that arrives here anyway is refused by name, because a plan that gave a stream space no
/// cursor is one this executor cannot read, and reading it as an array would take the stream's
/// memory for an array's head.
///
/// The declared type is a fact about the plan, and the plan can disagree with the value: a stream
/// in a slot the plan declared an array is that disagreement, and taking it as an array reads the
/// stream's memory as an array's head. The object is therefore asked what it is before any array is
/// taken from the slot, and a stream answers with the refusal -- it is never reinterpreted.
CAMEL_ALWAYS_INLINE ::Array *
eachIterableArray(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const camel::core::type::Type *iterableType =
        camel::core::type::valueTypeOf(frame.typeAt<camel::core::type::Type>(loop.iterableSlot));
    // The question is put to the object, not to the declared type (the declared type can be the one
    // thing the plan got wrong). The slot is read as a pointer only when the declared type says its
    // values are heap objects, so an EACH over a coded value (`int`, a range) never reads its slot
    // as one.
    const slot_t spaceValue = frame.get<slot_t>(loop.iterableSlot);
    if (iterableType != nullptr && camel::core::type::isGCTraced(iterableType->code()) &&
        spaceValue != NullSlot) {
        const auto *held = dynamic_cast<const ::Stream *>(
            camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(spaceValue));
        if (held != nullptr) {
            detail::throwEachOverStream(
                loop,
                held->elemType() != nullptr ? held->elemType()->toString() + ".."
                                            : iterableType->toString());
        }
    }
    if (iterableType != nullptr && iterableType->code() == camel::core::type::TypeCode::Array) {
        return frame.get<::Array *>(loop.iterableSlot);
    }
    // A space whose declared type is a stream says so even when the slot holds nothing the object
    // question can be put to. The plan's own marker for a stream space (`ExecLoop::cursorSlot`) is
    // written for every repetition over a stream (`exec_plan.cpp`), so a plan that reaches here
    // with a stream type is one that gave the space no cursor: refused by name rather than read as
    // an array.
    if (iterableType != nullptr && iterableType->code() == camel::core::type::TypeCode::Stream) {
        detail::throwEachOverStream(loop, iterableType->toString());
    }
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"a repetition iterates an array, and the value it was given is " +
         (iterableType == nullptr ? std::string("of no type") : iterableType->toString())},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(loop.origin)});
}

namespace detail {

/// The slot in which a running repetition keeps the value of its current round. A repetition that
/// does not deliver its sequence keeps its state in `stateSlot`; one that delivers does not: its
/// node's slot is the stream (the recipe in the frame that holds it, read as a stream by the
/// collector), and the round's value -- the state, or an EACH's element -- lives in the body's
/// result slot, whose type is the round's type (`ExecLoop::roundValueSlot`).
CAMEL_ALWAYS_INLINE camel::runtime::gc_data_idx_t
roundValueSlotOf(const camel::runtime::ExecLoop &loop) {
    if (loop.terminalRecord) {
        return loop.roundValueSlot;
    }
    if (loop.stateComponents) {
        // A loop whose state is its components keeps its one value tuple in the state slot when
        // it does not deliver: that slot is its value. A delivering loop's node slot is the
        // stream recipe in the frame that holds it, so the state tuple lives in the round's value
        // slot, whose type is the state's; keeping it in the stream slot would put a tuple where
        // the slot declares a stream.
        return loop.delivers && loop.roundValueSlot != 0 ? loop.roundValueSlot : loop.stateSlot;
    }
    return loop.delivers && loop.roundValueSlot != 0 ? loop.roundValueSlot : loop.stateSlot;
}

/// A non-collecting loop whose state is one value (or a tuple the plan could not elide) replaces
/// its state object every round. The writing loop's handover is where the state base changes
/// hands: the old state's base comes back, the body result's base becomes the loop's own, and the
/// loop's own base is what survives until the next handover or the exit. A collecting loop keeps
/// its state tuple and tapes in place and never takes this path; a loop whose state is held as
/// components updates one tuple in place and does not change state object per round either.
inline bool loopHandsStateOverByRound(const camel::runtime::ExecLoop &loop) {
    return loop.roundReturn == camel::runtime::ExecLoop::RoundReturn::FrameState;
}

/// The state object a counted slot holds, or null when the slot's type is an immediate value (an
/// integer, a float, a bool): such a slot has no base to own, and its bits are not a pointer.
inline camel::core::rtdata::Object *
loopStateObject(camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t slot) {
    if (!camel::runtime::isCountedType(frame.typeAt<camel::core::type::Type>(slot))) {
        return nullptr;
    }
    return camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(frame.get<slot_t>(slot));
}

/// Takes the state object a frame has when a repetition begins. A one-value writing loop's
/// initial state is the plan's own value: the plan's exit rows give that base back, so the loop
/// does not own it. A multi-value loop's initial state is the tuple `startLoopState` makes: that
/// object has no plan value, and the loop owns its base. A delivering loop's one-value initial
/// state is a recipe capture, borrowed by the region; it is not the loop's base to give back.
inline void
registerLoopInitialState(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (!loopHandsStateOverByRound(loop) || !frame.holdsCounts()) {
        return;
    }
    const camel::runtime::gc_data_idx_t slot = roundValueSlotOf(loop);
    if (loop.delivers && loop.stateCount == 1) {
        frame.markSlotBorrowed(slot);
        return;
    }
    if (loop.stateCount > 1) {
        auto *state = loopStateObject(frame, slot);
        frame.addLoopOwnedBase(state, static_cast<uint32_t>(loop.position));
    }
}

/// The state object the loop is leaving at a handover, read from the loop-owned table without
/// taking the entry out: the state update replaces the slot while the loop still owns the old
/// state's base, so the settle there returns only the slot's copies and the base comes back here
/// once, after the update. A body that returns the state it was given leaves the entry naming the
/// same object, so nothing is given back or registered again. The state is found by the loop's
/// node because a delivering loop's round has already written its result into the slot the state
/// lived in. The initial one-value state of a writing loop and the borrowed initial state of a
/// delivering loop are not registered, so null is answered for them, and null is answered when
/// another loop names the same object (that loop's entry owns the one shared base).
inline camel::core::rtdata::Object *
loopStateOnHandover(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (!loopHandsStateOverByRound(loop) || !frame.holdsCounts()) {
        return nullptr;
    }
    return frame.loopOwnedBaseAt(static_cast<uint32_t>(loop.position));
}

/// Settles the handover after the state update: the new state replaces the old in the loop-owned
/// table. A body that returned the very state it was given still holds the one base, so that base
/// stays registered and is not given back and taken again. Otherwise the old base comes back and
/// the body result's base becomes the loop's state base for the next round. A delivering one-value
/// loop's state slot stops being a borrowed capture at the first handover: the body made this
/// value, and the loop owns its base.
inline void settleLoopStateAfterHandover(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    camel::core::rtdata::Object *oldState) {
    if (!loopHandsStateOverByRound(loop) || !frame.holdsCounts()) {
        return;
    }
    const camel::runtime::gc_data_idx_t slot = roundValueSlotOf(loop);
    if (loop.delivers && loop.stateCount == 1) {
        frame.markSlotBorrowed(slot, false);
    }
    auto *state = loopStateObject(frame, slot);
    if (state != nullptr && state == oldState) {
        // The body handed back the state it was given: the entry still names it and its one base
        // stays the loop's, so nothing comes back and nothing is registered again.
        return;
    }
    if (oldState != nullptr) {
        // The state update replaced the slot while the loop-owned entry still named the old state,
        // so the settle in `Frame::set` gave back the slot's copies of it and not its base: the
        // base is the loop's to return here, once.
        camel::core::rtdata::giveBackTracedCount(oldState);
    }
    if (state == nullptr) {
        // A state that is no longer a counted object leaves nothing to own. The old entry named a
        // state no other loop shares (the peek answered it), so it is dropped with its base.
        if (oldState != nullptr) {
            frame.removeLoopOwnedBase(oldState);
        }
        return;
    }
    frame.addLoopOwnedBase(state, static_cast<uint32_t>(loop.position));
}

/// A loop whose round hands its state over straight from the element a stream pulled adopted that
/// element's value, not a base of its own: the element port owns the reference the plan returns
/// after the round, and the loop's state base has to come from the handover. Take that base for the
/// state a handover installs; a state the round replaces still has a row that returns its slot's
/// copy after the handover, so take that copy's base as the round leaves it too, including a final
/// handover that leaves no counted state. The handover's own give-back is the loop's base for the
/// state it replaces.
inline void ownStreamStateAtHandover(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    camel::core::rtdata::Object *oldState) {
    if (!frame.holdsCounts() || !loop.iterates || loop.cursorSlot == UINT32_MAX ||
        loop.join != camel::runtime::ExecLoop::Join::Loop || loop.stateComponents ||
        loop.stateCount == 0 || loop.terminalRecord) {
        return;
    }
    const size_t first = loop.stateCount + (loop.hasCond ? loop.stateCount : 0);
    auto *state        = loopStateObject(frame, roundValueSlotOf(loop));
    if (state != nullptr) {
        const slot_t elementSlot = frame.get<slot_t>(loop.slots[first]);
        auto *element =
            (elementSlot == NullSlot || elementSlot == DeadSlot)
                ? nullptr
                : camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(elementSlot);
        if (state == element && (oldState == nullptr || oldState != state)) {
            camel::core::rtdata::retainTracedCount(state);
        }
    }
    if (oldState != nullptr && oldState != state) {
        camel::core::rtdata::retainTracedCount(oldState);
    }
}

/// The loop has left its rounds. Its final state base stays registered: a reader after the loop
/// is still using the loop's value, and a delivering loop's consumer is still pulling elements.
/// The frame that ran the rounds gives the base back when it ends (or transfers it when the frame
/// reaches a normal end keeping the loop's value). The plan's exit rows skip the state value's
/// inside-loop base row, so there is one base and one owner for it, wherever the loop is read.
inline void
releaseLoopStateAtExit(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    // A one-value writing loop that ran no round still has its initial state in the loop's slot:
    // that value is the loop's own here, so the exit rows must not give its base back while a
    // reader after the loop is about to use it. Register it now; the frame gives it back at its
    // end like any other loop-owned final state. A loop that ran a round registered its final state
    // at the last handover, and a delivering loop's initial state is a borrowed capture.
    if (!loopHandsStateOverByRound(loop) || loop.delivers || loop.stateCount != 1 ||
        !frame.holdsCounts()) {
        return;
    }
    const camel::runtime::gc_data_idx_t slot = roundValueSlotOf(loop);
    auto *state                              = loopStateObject(frame, slot);
    if (state != nullptr && !frame.loopOwnsBase(state)) {
        frame.addLoopOwnedBase(state, static_cast<uint32_t>(loop.position));
    }
}

/// The services the state of a loop needs from the frame the loop runs in.
struct LoopFrameHost {
    camel::core::context::Frame &frame;
    const camel::runtime::ExecLoop &loop;

    slot_t initialState(size_t j) { return frame.get<slot_t>(loop.slots[j]); }
    /// The declared type of the j-th value of the state: read from the slot the state's first value
    /// comes from. `LoopShape::valueType` is the tuple the state is wrapped in and is null when the
    /// value is the state itself (k = 1, no collection), which is why the entry asks the host for
    /// the type of a bare state's name.
    const camel::core::type::Type *stateType(size_t j) {
        return frame.typeAt<camel::core::type::Type>(loop.slots[j]);
    }
    slot_t stateValue() { return frame.get<slot_t>(roundValueSlotOf(loop)); }
    /// The declared type of the round's element port: the body's first port when the loop iterates
    /// (ExecLoop::bodyPortsOffset says where the body's ports begin in ExecLoop::slots), which the
    /// builder gave the type of the round (ArrayType's firstDimensionElement of the iterable, or an
    /// interval's integer). A round hands over a value of this type: what a value is at run time
    /// follows the type it is declared with (loopRoundValue).
    const camel::core::type::Type *elementType() {
        return frame.typeAt<camel::core::type::Type>(loop.slots[loop.bodyPortsOffset]);
    }
    void setStateValue(slot_t value) {
        // The next round reads this value: it is a value, not a view of the element of this
        // round.
        const camel::runtime::gc_data_idx_t slot = roundValueSlotOf(loop);
        frame.set(
            slot,
            camel::core::rtdata::materializeCallResult(
                value,
                frame.typeAt<camel::core::type::Type>(slot)));
    }
};

inline LoopShape loopShapeOf(const camel::runtime::ExecLoop &loop) {
    return LoopShape{
        .iterates        = loop.iterates,
        .layout          = loop.layout,
        .handsOutARun    = loop.handsOutARun,
        .valueType       = loop.valueType,
        .origin          = loop.origin,
        .handedStates    = loop.handedStates,
        .entryCopyStates = loop.entryCopyStates,
        .ownStateRounds  = loop.ownStateRounds,
        .terminalRecord  = loop.terminalRecord,
        // Who returns the round result's own reference is the plan's answer, read here so that the
        // handover and the plan's round rows cannot disagree (`ExecLoop::roundReturn`).
        .roundReturn = loop.roundReturn,
    };
}

/// The scalar slots a loop reads and writes itself -- the round count, an interval's bounds: a
/// dynamic slot holds its integer where it is, without the routing a general accessor does for a
/// slot that could hold a value of any shape (the bytecode back ends read their scalar slots the
/// same way, `fastFrameGetSlot`), and a static slot keeps the general accessor. The round slot is
/// the loop's own: its port holds an integer (exec_plan.cpp), so a store replaces one word by
/// another and there is no counted value to settle.
CAMEL_ALWAYS_INLINE slot_t
loopScalarSlotGet(camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t slot) {
    if (LIKELY(slot > 0)) {
        return frame.slotBase()[static_cast<size_t>(slot)];
    }
    return frame.get<slot_t>(slot);
}

CAMEL_ALWAYS_INLINE void loopScalarSlotSet(
    camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t slot, slot_t value) {
    if (LIKELY(slot > 0)) {
        frame.slotBase()[static_cast<size_t>(slot)] = value;
        return;
    }
    frame.set(slot, value);
}

/// Writes `value` into `loop.slots[tableIndex]`, a port of the loop's table. The plan build
/// marks the slots whose declared type holds no counted value (`ExecLoop::scalarPorts`): a round
/// writes one of those as a plain word -- there is no counted value in the slot it replaces, so
/// nothing is settled -- and every other slot takes the frame's accessor. The question of what a
/// slot holds is answered at the plan's build, where the graph's types are in hand, and not in
/// the round.
CAMEL_ALWAYS_INLINE void loopPortSet(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t tableIndex,
    slot_t value) {
    const camel::runtime::gc_data_idx_t slot = loop.slots[tableIndex];
    if (LIKELY(
            tableIndex < 64 &&
            (loop.scalarPorts & (uint64_t{1} << static_cast<uint32_t>(tableIndex))) != 0 &&
            slot > 0)) {
        frame.slotBase()[static_cast<size_t>(slot)] = value;
        return;
    }
    frame.set(slot, value);
}


/// The integer one bound of an interval iterable has: the constant the plan holds, or the value
/// the graph computed, read from its slot (ExecLoop::IntervalBound).
CAMEL_ALWAYS_INLINE int64_t intervalBoundValue(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop::IntervalBound &bound) {
    if (bound.isConstant) {
        return bound.value;
    }
    return camel::core::rtdata::fromSlot<int64_t>(loopScalarSlotGet(frame, bound.slot));
}

/// The j-th value of the running state: the loop's tuple, or — when the plan keeps the state as
/// its components — the body slot the component is computed in (ExecLoop::stateComponents).
CAMEL_ALWAYS_INLINE slot_t loopStateComponent(
    const camel::runtime::ExecLoop &loop, camel::core::context::Frame &frame, size_t j) {
    if (loop.stateComponents) {
        return frame.get<slot_t>(loop.stateSlots[j]);
    }
    return loopStateComponent(loopShapeOf(loop), frame.get<slot_t>(roundValueSlotOf(loop)), j);
}

/// The terminal state a LOOP hands out from the state storage `state`: the state itself when the
/// loop has one value of state, and the tuple of its states when it has several. A loop of no
/// state has no state terminal; its terminal is the last value it delivered, handled with an EACH's
/// (`noteTerminalDelivery`). The tuple's type is the one the terminal record's first member names,
/// so a lifted loop can make its terminal a pair or a tuple of pairs without the frame guessing.
inline slot_t loopTerminalState(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, slot_t state) {
    const size_t k = loop.stateCount;
    if (k == 0) {
        return NullSlot;
    }
    const LoopShape shape = loopShapeOf(loop);
    if (k == 1) {
        return loopStateComponent(shape, state, 0);
    }
    const auto *recordType = frame.typeAt<camel::core::type::TupleType>(loop.stateSlot);
    const camel::core::type::Type *terminalType =
        recordType != nullptr ? recordType->typeAt(0) : nullptr;
    GUARD(
        terminalType != nullptr && terminalType->code() == camel::core::type::TypeCode::Tuple &&
            static_cast<const camel::core::type::TupleType *>(terminalType)->size() == k,
        "A terminal record of a multi-state loop names a tuple of its states.");
    auto *terminal = ::Tuple::create(k, camel::core::mm::autoSpace());
    terminal->setType(static_cast<const camel::core::type::TupleType *>(terminalType));
    for (size_t j = 0; j < k; ++j) {
        terminal->set(j, loopStateComponent(shape, state, j));
    }
    return camel::core::rtdata::toSlot(terminal);
}

/// The record a terminal-mode loop keeps in its node slot (`ExecLoop::terminalRecord`): its
/// terminal value and the number of elements it has delivered so far. The record is the node's
/// value from the start of the loop to its end, so the slot is traced as the record throughout.
inline ::Tuple *
terminalRecordOf(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    auto *record = camel::core::rtdata::fromSlot<::Tuple *>(frame.get<slot_t>(loop.stateSlot));
    GUARD(
        record != nullptr && record->size() == 2,
        "A terminal-record loop keeps its (terminal, delivered rounds) record in its node slot.");
    return record;
}

inline int64_t
terminalRoundsOf(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    return terminalRecordOf(frame, loop)->get<int64_t>(1);
}

inline void setTerminalRecord(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, slot_t terminal,
    int64_t rounds) {
    auto *record = terminalRecordOf(frame, loop);
    record->set(0, terminal);
    record->set(1, rounds);
}

/// Gives a terminal-mode loop its record at the start: a LOOP's terminal is its first state (or
/// empty when it has no state), an EACH's is the null slot, and both have delivered nothing yet.
inline void
startTerminalRecord(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const auto *recordType = frame.typeAt<camel::core::type::TupleType>(loop.stateSlot);
    GUARD(
        recordType != nullptr && recordType->size() == 2,
        "A terminal-record loop's node type is the (terminal, delivered rounds) record.");
    auto *record = ::Tuple::create(2, camel::core::mm::autoSpace());
    record->setType(recordType);
    frame.set(loop.stateSlot, camel::core::rtdata::toSlot(record));
    slot_t terminal = NullSlot;
    if (loop.join == camel::runtime::ExecLoop::Join::Loop && loop.stateCount > 0) {
        // The state terminal may build a tuple of several states; the record is already in the
        // node's slot, so it stays rooted across that allocation.
        terminal = loopTerminalState(frame, loop, frame.get<slot_t>(roundValueSlotOf(loop)));
    }
    record = terminalRecordOf(frame, loop);
    record->set(0, terminal);
    record->set(1, int64_t{0});
}

/// One round delivered `count` elements whose last is `last`: adds them to the record's rounds and
/// makes `last` its terminal. A round that delivered nothing does not call this.
inline void noteTerminalDelivery(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, slot_t last,
    int64_t count) {
    if (count == 0) {
        return;
    }
    setTerminalRecord(frame, loop, last, terminalRoundsOf(frame, loop) + count);
}

/// A LOOP's body round is done: its terminal becomes the state the round left, and the state
/// positions it delivered are counted. A loop with no state delivered its body's value (or the
/// run's elements) instead. The state was already moved to the round's result slot; nothing here
/// writes that slot.
inline void
noteLoopTerminalRound(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (loop.stateCount > 0) {
        noteTerminalDelivery(
            frame,
            loop,
            loopTerminalState(frame, loop, frame.get<slot_t>(roundValueSlotOf(loop))),
            1);
        return;
    }
    const auto *bodyType = frame.typeAt<camel::core::type::Type>(loop.bodyResultSlot);
    if (bodyType != nullptr && bodyType->code() == camel::core::type::TypeCode::Void) {
        return;
    }
    if (loop.handsOutARun) {
        ::Array *run = frame.get<::Array *>(loop.bodyResultSlot);
        GUARD(run != nullptr, "A spread round's run is an array, and this round gave none.");
        const size_t count = run->size();
        if (count == 0) {
            return;
        }
        const auto *recordType = frame.typeAt<camel::core::type::TupleType>(loop.stateSlot);
        const slot_t last      = loopRoundValue(run, count - 1, recordType->typeAt(0));
        noteTerminalDelivery(frame, loop, last, static_cast<int64_t>(count));
        return;
    }
    noteTerminalDelivery(frame, loop, frame.get<slot_t>(loop.bodyResultSlot), 1);
}

/// An EACH's kept body round delivered its body's result (or, for a spread body, the run's
/// elements). A `void` body delivers nothing and does not change the record.
inline void
noteEachTerminalRound(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const auto *bodyType = frame.typeAt<camel::core::type::Type>(loop.bodyResultSlot);
    if (bodyType != nullptr && bodyType->code() == camel::core::type::TypeCode::Void) {
        return;
    }
    if (loop.handsOutARun) {
        ::Array *run = frame.get<::Array *>(loop.bodyResultSlot);
        GUARD(run != nullptr, "A spread round's run is an array, and this round gave none.");
        const size_t count = run->size();
        if (count == 0) {
            return;
        }
        const auto *recordType = frame.typeAt<camel::core::type::TupleType>(loop.stateSlot);
        const slot_t last      = loopRoundValue(run, count - 1, recordType->typeAt(0));
        noteTerminalDelivery(frame, loop, last, static_cast<int64_t>(count));
        return;
    }
    const slot_t result = frame.get<slot_t>(loop.bodyResultSlot);
    noteTerminalDelivery(frame, loop, result, 1);
}

/// Gives the ports at `loop.slots[first ..< first + count]` the values of one round of an EACH: the
/// element the round stands for, then — when the part declares it — the round's number.
///
/// An EACH has no state to hand over, so its condition's ports cannot be bound the way a LOOP's are
/// (`bindLoopState`): they are the round's own values, and which round is the one they name is the
/// caller's answer. The condition's ports are bound at the start of a round -- when the loop
/// starts, and again where a round ends, because a round after the first resumes at the condition
/// and `loopBegin` is not run again. The body's ports are bound by `loopTest`, after the `if` said
/// the round's result is kept.
/// Whether the space of an EACH has a round numbered `round`: an array has as many as its first
/// dimension, a range as its two bounds say (the same reading `bindEachRound` and `loopTest` take).
CAMEL_ALWAYS_INLINE bool eachRoundExists(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t round) {
    if (loop.intervalIterates) {
        const int64_t from = intervalBoundValue(frame, loop.intervalFrom);
        const int64_t to   = intervalBoundValue(frame, loop.intervalTo);
        const uint64_t elements =
            to > from ? static_cast<uint64_t>(to) - static_cast<uint64_t>(from) : uint64_t{0};
        return static_cast<uint64_t>(round) < elements;
    }
    // The value was checked when the loop started (loopBegin, eachIterableArray).
    return round < frame.get<::Array *>(loop.iterableSlot)->size();
}

CAMEL_ALWAYS_INLINE void bindEachRound(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t round,
    uint32_t first, uint32_t count) {
    if (count == 0) {
        return;
    }
    const auto bindElement = [&](uint32_t port, slot_t value) {
        loopPortSet(frame, loop, port, value);
    };
    // The element of the round: an array's element, or -- for a space that is a range -- the
    // integer its two bounds and the round's number give, with no array of the range ever built
    // (design principles 6.2). The two forms are read here the way the round loop reads them, so a
    // condition and a body are given the same element.
    if (loop.cursorSlot != UINT32_MAX) {
        // A space that is a stream: the element of the round was pulled when the round started
        // (`loopBegin` for the first round, `loopEnd` for every later one), and it sits in the
        // port the body reads. The condition's port is given the same value, so the condition and
        // the body are about one element and the space is pulled once a round.
        bindElement(first, frame.get<slot_t>(loop.slots[loop.bodyPortsOffset]));
    } else if (loop.intervalIterates) {
        const int64_t from = intervalBoundValue(frame, loop.intervalFrom);
        const int64_t to   = intervalBoundValue(frame, loop.intervalTo);
        const uint64_t elements =
            to > from ? static_cast<uint64_t>(to) - static_cast<uint64_t>(from) : uint64_t{0};
        if (static_cast<uint64_t>(round) >= elements) {
            return;
        }
        bindElement(first, camel::core::rtdata::toSlot(from + static_cast<int64_t>(round)));
    } else {
        // Checked at the loop's start (eachIterableArray).
        ::Array *array = frame.get<::Array *>(loop.iterableSlot);
        requireFirstDimension(array, loop.origin);
        if (round >= array->size()) {
            // The rounds are over: the test that follows reports it, and there is no element to
            // bind.
            return;
        }
        bindElement(
            first,
            loopRoundValue(array, round, frame.typeAt<camel::core::type::Type>(loop.slots[first])));
    }
    if (count > 1) {
        bindElement(first + 1, camel::core::rtdata::toSlot(static_cast<int64_t>(round)));
    }
    if (count > 2) {
        // A space of several sequences one of which is a stream: the ports after the round's number
        // and its index are the stream components' elements, and the condition is given the ones
        // this round pulled -- they are copied from the body's ports, where the pull wrote them. A
        // condition on such a space reads a component of this round and not the round before.
        for (uint32_t port = 2; port < count; ++port) {
            loopPortSet(
                frame,
                loop,
                first + port,
                frame.get<slot_t>(loop.slots[loop.bodyPortsOffset + port]));
        }
    }
}

/// Opens one consumption of a space that is a stream, in this frame's dense table of activities at
/// the place `activation` names. Which consumption it opens is
/// the recipe's own answer -- a sequence holds its elements already and a region computes them by
/// running -- and a recipe with no consumption in this build is refused here, so a repetition that
/// cannot read its space says so instead of running no round at all. A LOOP and an EACH over a
/// stream open the same way: the space is a stream whichever repetition walks it.
CAMEL_ALWAYS_INLINE void openOneStreamConsumption(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, uint32_t activation,
    slot_t spaceValue) {
    // A space that is a stream holds a recipe: a sequence (the elements already exist), a region
    // or join (a producer makes them by running), or the recipe a fault boundary hands on over a
    // body's stream (`Try`) or for a fault that happened before the stream began (`Failed`). The
    // reader asks the value which it is, and the plan has said only that the space is a stream.
    auto *stream = dynamic_cast<::Stream *>(
        camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(spaceValue));
    const auto origin = static_cast<camel::source::origin_id_t>(loop.origin);
    if (stream == nullptr || (!stream->isSequence() && !stream->isRegion() && !stream->isJoin() &&
                              !stream->isTry() && !stream->isFailed() && !stream->isQueue())) {
        // No stream value at all. A construction whose own value is a stream was planned to
        // hand one over, so this value is one the plan did not make for this space -- and either
        // way the loop has nothing to read, which is said here rather than run as a loop of no
        // round.
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {loop.delivers
                 ? "a construction that delivers a stream holds a value that is not a recipe"
                 : "a stream loop needs a recipe from its space"},
            "",
            nullptr,
            camel::core::error::ExecutionSiteHint{.cachedOrigin = origin});
    }
    // A region's or join's elements are made by running the graph the recipe names, and running
    // a graph is a back end's work: the back end that runs this loop installs the opener that
    // starts one (`camel/core/exec/stream_activity.h`, `RegionOpener`). A run whose back end
    // opened none cannot read this space, and says so with the place the loop is written instead
    // of pulling nothing (a loop of no round reads exactly like a stream that ended).
    std::unique_ptr<camel::core::exec::StreamActivity> opened =
        camel::execute::openStreamActivity(*stream);
    if (opened == nullptr) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a stream loop over a producer recipe has no producer in this run: its elements "
             "are made by running the graph the recipe names, and this back end opened no "
             "consumption of it"},
            "",
            nullptr,
            camel::core::error::ExecutionSiteHint{.cachedOrigin = origin});
    }
    camel::core::context::FrameActivities::open(&frame, activation, std::move(opened));
}

/// Opens the consumptions of the space: one for a space that is one stream, at the place the plan
/// gave the repetition, and one per stream component for a space written as several sequences
/// (`for (x, y) in (a, b)`), at the places `ExecLoop::cursorSlot` ..< `cursorSlot +
/// cursorCount`. A component that is not a stream is a counted space -- its element is read by the
/// round's own region on the graph, at the round number -- and has no consumption to open here.
///
/// Which shape the space is, its **type** says: one stream holds a stream, several sequences hold a
/// tuple. `cursorCount` is not the answer -- it is how many consumptions there are, and a tuple
/// with one stream field answers 1 exactly as a space of one stream does.
CAMEL_ALWAYS_INLINE void
openStreamConsumption(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    slot_t space = frame.get<slot_t>(loop.iterableSlot);
    const camel::core::type::Type *spaceType =
        frame.typeAt<camel::core::type::Type>(loop.iterableSlot);
    const auto *spaceTuple = spaceType != nullptr
                                 ? dynamic_cast<const camel::core::type::TupleType *>(spaceType)
                                 : nullptr;
    if (spaceTuple == nullptr) {
        // One stream: the space is the stream itself. A space of any other type reaches this line
        // with a value that is no stream, and `openOneStreamConsumption` refuses it there -- a
        // repetition that cannot read its space says so rather than running no round at all.
        openOneStreamConsumption(frame, loop, loop.cursorSlot, space);
        return;
    }
    // The space is the tuple of the written sequences, and one of its fields is the state of a
    // consumption rather than the state of the repetition: it is materialised once here, so the
    // openings below read fields of a value the frame holds, and it is written back where it was
    // read from so it stays reachable while they run.
    space = camel::core::rtdata::materializeCallResult(space, spaceType);
    frame.set(loop.iterableSlot, space);
    if (spaceTuple->isTagged()) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a repetition planned over several sequences has a space that is not a tuple of " +
             (spaceType == nullptr ? std::string("any type") : spaceType->toString())},
            "",
            nullptr,
            camel::core::error::ExecutionSiteHint{
                .cachedOrigin = static_cast<camel::source::origin_id_t>(loop.origin)});
    }
    const slot_t *components = camel::core::rtdata::aggregateSlots(space);
    uint32_t activation      = loop.cursorSlot;
    for (size_t field = 0; field < spaceTuple->size(); ++field) {
        const camel::core::type::Type *fieldType = spaceTuple->typeAt(field);
        if (fieldType != nullptr && fieldType->code() == camel::core::type::TypeCode::Stream) {
            openOneStreamConsumption(frame, loop, activation++, components[field]);
        }
    }
}

/// Whether the round's value read from `array` is a name of its own (an array of references gives
/// a box or a view the round made) or borrowed from the array's storage.
inline bool roundElementIsOwned(const ::Array *array, const camel::core::type::Type *elementType) {
    return elementType != nullptr && elementType->code() == camel::core::type::TypeCode::Array &&
           array->rank() <= 1 &&
           !(array->elemType() != nullptr &&
             array->elemType()->code() == camel::core::type::TypeCode::Array);
}

/// One pull from the consumption at `activation`: the element this round stands for, converted to
/// `target` when the caller names the type the value is read as (a port's declared type, or the
/// element type of one component of a space written as several sequences). False when the
/// consumption has no element left: that is the end of that component, and of the round that asked
/// for it.
CAMEL_ALWAYS_INLINE bool pullOneStreamElement(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, uint32_t activation,
    const camel::core::type::Type *target, slot_t &out, bool *pending = nullptr,
    bool *borrowed = nullptr) {
    auto *activity = camel::core::context::FrameActivities::at(&frame, activation);
    auto *sequence = dynamic_cast<camel::core::exec::SequenceActivity *>(activity);
    if (sequence != nullptr) {
        // A sequence's element is read where the index says, by the same reader an array's round
        // uses, so a round of a stream and a round of an array hand over the same value.
        std::size_t at = 0;
        if (!sequence->nextIndex(at)) {
            return false;
        }
        ::Array *array = reinterpret_cast<::Array *>(sequence->recipe()->sequence());
        requireFirstDimension(array, loop.origin);
        out = loopRoundValue(array, at, target);
        if (borrowed != nullptr) {
            *borrowed = !detail::roundElementIsOwned(array, target);
        }
        return true;
    }
    if (borrowed != nullptr) {
        *borrowed = false;
    }
    if (activity == nullptr) {
        // A pull asks the consumption the loop opened whether there is another element. A
        // repetition whose activity is not there -- or is neither the sequence the space opened nor
        // a consumption that makes its elements -- has no reading to give and is refused here: the
        // alternative is a round that silently does not happen, which is a wrong answer
        // indistinguishable from a stream that ended.
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a stream loop's activity is neither the sequence the space opened nor a "
             "consumption that makes its elements"},
            "",
            nullptr,
            camel::core::error::ExecutionSiteHint{
                .cachedOrigin = static_cast<camel::source::origin_id_t>(loop.origin)});
    }
    // A region's element is the value its producer handed out, because the elements were made and
    // there is no position to read them at.
    for (;;) {
        activity = camel::core::context::FrameActivities::at(&frame, activation);
        if (activity == nullptr || activity->done()) {
            return false;
        }
        const camel::core::exec::StreamAnswer answer = activity->resume();
        if (answer == camel::core::exec::StreamAnswer::Fault) {
            // The producer faulted inside a fault boundary. The consumer round does not run:
            // the diagnosed fault leaves through the current activation, and a try block around
            // it turns it into the error value of the boundary. A try stream has already turned
            // its child's fault into an element, so a Fault here always names this consumer's
            // own activation.
            camel::core::error::Diagnostic fault;
            const bool hasFault = activity->fault(fault);
            GUARD(
                hasFault,
                "A stream consumption answered Fault without the diagnostic it was carrying.");
            throw fault;
        }
        if (answer == camel::core::exec::StreamAnswer::Pending) {
            if (pending != nullptr) {
                *pending = true;
            }
            return false;
        }
        if (std::unique_ptr<camel::core::exec::StreamActivity> child = activity->handover()) {
            // The consumption reached the stream it ends with and gave its remaining work to the
            // child: the place holds the child from here on, so a chain of joins costs one
            // activity, not one per join.
            camel::core::context::FrameActivities::replace(&frame, activation, std::move(child));
            continue;
        }
        slot_t pulled = NullSlot;
        if (activity->delivered(pulled)) {
            out = target != nullptr ? camel::core::rtdata::materializeCallResult(pulled, target)
                                    : pulled;
            return true;
        }
    }
}

/// The run one delivering round hands out, and how far the delivery has read it. A run is an array
/// read at the round's index, or a stream whose consumption lives in the producer frame's
/// activation table (its `activation`); both are read out of the frame on every pull, so a
/// collection that moves what a slot holds does not leave the activity naming an old value.
struct DeliveringRun {
    enum class Kind : uint8_t { None, Array, Stream };
    Kind kind                                  = Kind::None;
    std::size_t index                          = 0;
    const camel::core::type::Type *elementType = nullptr;
    /// The activation table place holding this run's stream consumption; `UINT32_MAX` for an array
    /// run and for a run that holds none.
    uint32_t activation = UINT32_MAX;
};

/// Starts the run of the round that just ended, when the construct delivers one, and opens a
/// stream run's consumption at `activation`. An array run is read at its places directly. None
/// when the round hands no run, or when it hands a value the delivery does not read (a stream run
/// this plan has no activation for is the caller's defect and is refused).
CAMEL_ALWAYS_INLINE DeliveringRun beginDeliveringRunAt(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, uint32_t activation) {
    DeliveringRun run;
    if (!(loop.delivers && loop.handsOutARun)) {
        return run;
    }
    const camel::runtime::gc_data_idx_t slot = roundValueSlotOf(loop);
    slot_t value                             = frame.get<slot_t>(slot);
    const camel::core::type::Type *runType   = nullptr;
    if (loop.join == camel::runtime::ExecLoop::Join::Loop) {
        auto *tuple = camel::core::rtdata::fromSlot<::Tuple *>(value);
        if (tuple == nullptr) {
            return run;
        }
        const std::size_t at  = loop.layout.bodyCollectionResultIndex(0);
        value                 = tuple->get<slot_t>(at);
        const auto *tupleType = dynamic_cast<const camel::core::type::TupleType *>(
            frame.typeAt<camel::core::type::Type>(slot));
        runType = tupleType != nullptr ? tupleType->typeAt(at) : nullptr;
    } else {
        runType = frame.typeAt<camel::core::type::Type>(slot);
    }
    if (runType == nullptr) {
        return run;
    }
    if (runType->code() == camel::core::type::TypeCode::Array) {
        run.kind = DeliveringRun::Kind::Array;
        run.elementType =
            static_cast<const camel::core::type::ArrayType *>(runType)->firstDimensionElement();
        return run;
    }
    if (runType->code() == camel::core::type::TypeCode::Stream) {
        run.kind        = DeliveringRun::Kind::Stream;
        run.elementType = static_cast<const camel::core::type::StreamType *>(runType)->elemType();
        run.activation  = activation;
        GUARD(
            activation != UINT32_MAX,
            "A stream run's consumption has a place in the frame's activity table.");
        openOneStreamConsumption(frame, loop, activation, value);
    }
    return run;
}

/// Starts the one run a round hands out, at the place the plan gave the loop's run.
CAMEL_ALWAYS_INLINE DeliveringRun
beginDeliveringRun(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    return beginDeliveringRunAt(frame, loop, loop.runCursorSlot);
}

/// The next element of the round's run. False when the run has no element left; the run is then
/// cleared, and the caller goes on to the next round. An array run whose last element was handed
/// out still reports the run as its kind until this is asked again, exactly as a stream's consumer
/// reports its end only on the pull after its last element.
CAMEL_ALWAYS_INLINE bool nextDeliveringRunElement(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, DeliveringRun &run,
    slot_t &element) {
    if (run.kind == DeliveringRun::Kind::None) {
        return false;
    }
    if (run.kind == DeliveringRun::Kind::Stream) {
        if (run.activation == UINT32_MAX ||
            !pullOneStreamElement(frame, loop, run.activation, run.elementType, element)) {
            run.kind = DeliveringRun::Kind::None;
            return false;
        }
        return true;
    }
    const camel::runtime::gc_data_idx_t slot = roundValueSlotOf(loop);
    slot_t value                             = frame.get<slot_t>(slot);
    if (loop.join == camel::runtime::ExecLoop::Join::Loop) {
        auto *tuple = camel::core::rtdata::fromSlot<::Tuple *>(value);
        if (tuple == nullptr) {
            run.kind = DeliveringRun::Kind::None;
            return false;
        }
        value = tuple->get<slot_t>(loop.layout.bodyCollectionResultIndex(0));
    }
    auto *array = camel::core::rtdata::fromSlot<::Array *>(value);
    if (array == nullptr || run.index >= array->size()) {
        run.kind = DeliveringRun::Kind::None;
        return false;
    }
    element = loopRoundValue(array, run.index, run.elementType);
    ++run.index;
    return true;
}

/// The live stream runs of a windowed EACH: at most `kEachRunWindow` runs, one per round that has
/// begun and not ended, read round-robin. A slot is the run's place in the window, and the first
/// activation of the loop's run is `runCursorSlot + slot`; the slot lives as long as that round's
/// run does and is filled again by the next round once the run ends.
struct EachRunWindow {
    std::array<DeliveringRun, camel::runtime::kEachRunWindow> runs{};
    uint32_t activeMask = 0;
    /// The slot the next element is read from: each element returned rotates that run to the back.
    uint32_t cursor = 0;
    uint32_t active = 0;

    uint32_t freeSlot() const {
        for (uint32_t slot = 0; slot < camel::runtime::kEachRunWindow; ++slot) {
            if ((activeMask & (uint32_t{1} << slot)) == 0) {
                return slot;
            }
        }
        return UINT32_MAX;
    }
    void open(uint32_t slot, const DeliveringRun &run) {
        runs[slot] = run;
        activeMask |= uint32_t{1} << slot;
        ++active;
    }
    /// The slot of the next run to read, or `UINT32_MAX` when none is live. The cursor moves past
    /// the slot chosen, so a run that returned an element is the last one considered next time.
    uint32_t nextActive() {
        for (uint32_t step = 0; step < camel::runtime::kEachRunWindow; ++step) {
            const uint32_t slot =
                (cursor + step) % static_cast<uint32_t>(camel::runtime::kEachRunWindow);
            if ((activeMask & (uint32_t{1} << slot)) != 0) {
                cursor = (slot + 1) % static_cast<uint32_t>(camel::runtime::kEachRunWindow);
                return slot;
            }
        }
        return UINT32_MAX;
    }
    void drop(uint32_t slot) {
        if ((activeMask & (uint32_t{1} << slot)) != 0) {
            activeMask &= ~(uint32_t{1} << slot);
            runs[slot] = {};
            --active;
        }
    }
};

/// Whether the driver runs this repetition through the slot table's rows: a LOOP of every shape the
/// table lays out, a delivering one included -- its round rows run where its rounds run and its
/// exit rows run where its recipe is written -- and an EACH whose values the rounds fill. The whole
/// graph's table is one table: a graph the rows do not answer has no segment at all and every
/// repetition keeps the driver of its own shape.
inline bool
loopRunsByRows(const camel::runtime::ExecPlan &plan, const camel::runtime::ExecLoop &loop) {
    if (!plan.slotRowRefusal.empty() || loop.terminalRecord || loop.keyed) {
        return false;
    }
    return true;
}

/// One more name for a value a frame slot holds: the count of a frame that keeps counts is the
/// traced one, a frame that does not is the plain one.
CAMEL_ALWAYS_INLINE void retainCountedValue(
    camel::core::context::Frame &frame, const camel::core::type::Type *type, slot_t value) {
    if (type == nullptr || !camel::runtime::isCountedType(type) || value == NullSlot ||
        value == DeadSlot) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object == nullptr) {
        return;
    }
    if (frame.holdsCounts()) {
        camel::core::rtdata::retainTracedCount(object);
    } else {
        camel::core::rtdata::retainCountNow(object);
    }
}

/// The port a pulled stream element is written into owns the element: the producer's state keeps
/// its own reference, and a round's element outlives the round that pulled it. Take the port's
/// reference where the element arrives, so the slot the plan reads and returns has the base the
/// plan counts; a store without it would leave the element held only by the producer and the
/// plan's give-back at the port's last use would release a reference no holder took.
CAMEL_ALWAYS_INLINE void ownPulledStreamElement(
    camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t port, slot_t value) {
    if (!frame.holdsCounts() || value == NullSlot || value == DeadSlot) {
        return;
    }
    const auto *type = frame.typeAt<camel::core::type::Type>(port);
    if (type == nullptr || !camel::runtime::isCountedType(type)) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object != nullptr) {
        // A delivering loop whose state is its components hands the same state tuple out every
        // round. The port then already holds that object with the reference this frame took when
        // it arrived; taking another would leave an extra count behind when the loop ends, because
        // replacing the slot with the same value settles nothing. The port keeps the one base it
        // took, and a genuinely different element replaces it and settles the old one as before.
        if (frame.get<slot_t>(port) == value) {
            return;
        }
        camel::core::rtdata::retainTracedCount(object);
    }
}

/// One pull of a space that is one stream: the element this round stands for, written into the port
/// the round's body reads it from (`ExecLoop::bodyPortsOffset`), so a round pulls once and the
/// condition and the body see one element. False when the consumption has no element left: that is
/// the repetition's end, and a round is not run for it.
CAMEL_ALWAYS_INLINE bool pullEachElement(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    bool *pending = nullptr, bool byRows = false) {
    const camel::runtime::gc_data_idx_t port = loop.slots[loop.bodyPortsOffset];
    slot_t picked                            = NullSlot;
    bool borrowed                            = false;
    if (!pullOneStreamElement(
            frame,
            loop,
            loop.cursorSlot,
            frame.typeAt<camel::core::type::Type>(port),
            picked,
            pending,
            &borrowed)) {
        return false;
    }
    if (byRows) {
        // The rows of the port's uses answer for its reference: a value read out of a sequence is
        // borrowed from it, a value a producer handed out arrives with a name of its own.
        if (borrowed) {
            retainCountedValue(frame, frame.typeAt<camel::core::type::Type>(port), picked);
        }
    } else {
        ownPulledStreamElement(frame, port, picked);
    }
    frame.set(port, picked);
    return true;
}

/// One round of a space written as several sequences, one of them a stream: the round's number is
/// written into the body's first port -- the region reads every counted component at it, on the
/// graph -- and every stream component is pulled through the consumption the plan gave it and
/// written into a port of its own, in the order the space states them.
///
/// Only the stream's element is bound here, because only it is the run's: it does not exist until
/// it is asked for. A counted component's element is the region's own read at the round's number,
/// so this function hands over no element of its own and builds no tuple: the executor reads no
/// sequence but a stream, and the "k-th element" of an array, a range or a string is one node in
/// the round's region (design repetition, the row of several sequences).
///
/// A round does not exist in two cases, and they are the two the repetition reference gives: the
/// plan's upper bound is reached (`ExecLoop::spaceCap`, the shortest counted component), or a
/// stream has nothing left. `hasSpaceCap` says whether there is a bound at all -- a space of
/// streams only has none, and its rounds end when one of them does ("任一边结束就结束").
CAMEL_ALWAYS_INLINE bool pullTupleRound(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t round,
    uint32_t streamPortBase, bool *pending = nullptr, bool byRows = false) {
    const auto origin = static_cast<camel::source::origin_id_t>(loop.origin);
    // The bound first: no stream is pulled for a round a counted component has already ended.
    if (loop.hasSpaceCap) {
        const int64_t cap = intervalBoundValue(frame, loop.spaceCap);
        if (cap <= 0 || static_cast<int64_t>(round) >= cap) {
            return false;
        }
    }
    // The body's ports: the round's number, then the stream components' -- one per stream, in the
    // order the space states them -- and, for an EACH, the round's index between them. Their count
    // is the plan's (`ExecLoop::bodyPortCount`), and a port past the segment is a slot of another
    // one, so the count is checked before a port is read.
    if (streamPortBase + loop.cursorCount > loop.bodyPortCount) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a repetition planned over several sequences has " + std::to_string(loop.cursorCount) +
             " stream components and a body of " + std::to_string(loop.bodyPortCount) +
             " ports: the round's number and one per stream component are what it binds"},
            "",
            nullptr,
            camel::core::error::ExecutionSiteHint{.cachedOrigin = origin});
    }
    const slot_t roundValue = camel::core::rtdata::toSlot(static_cast<int64_t>(round));
    loopPortSet(frame, loop, loop.bodyPortsOffset, roundValue);
    if (loop.indexPortSlot != 0) {
        loopPortSet(frame, loop, loop.bodyPortsOffset + 1, roundValue);
    }
    // A round asked for again after a component answered Pending: the components before that one
    // were pulled on the earlier ask, and their elements are held in their ports. A consumption
    // that delivered this round's element has delivered one element more than the round's number,
    // and pulling it again would take the element after this round's and drop the one the port
    // holds; so only the components whose element of the round is still to come are pulled.
    for (uint32_t component = 0; component < loop.cursorCount; ++component) {
        const camel::runtime::gc_data_idx_t port =
            loop.slots[loop.bodyPortsOffset + streamPortBase + component];
        const auto *activity =
            camel::core::context::FrameActivities::at(&frame, loop.cursorSlot + component);
        if (activity != nullptr && activity->deliveredRounds() > static_cast<std::int64_t>(round)) {
            continue;
        }
        slot_t value = NullSlot;
        bool borrowed = false;
        if (!pullOneStreamElement(
                frame,
                loop,
                loop.cursorSlot + component,
                frame.typeAt<camel::core::type::Type>(port),
                value,
                pending,
                &borrowed)) {
            return false;
        }
        if (byRows) {
            // The port takes a name of its own for the element: a reference read out of a sequence
            // is borrowed from it, and a value a producer handed out arrives with its own.
            if (borrowed) {
                detail::retainCountedValue(
                    frame,
                    frame.typeAt<camel::core::type::Type>(port),
                    value);
            }
            frame.set(port, value);
        } else {
            ownPulledStreamElement(frame, port, value);
            frame.set(port, value);
        }
    }
    return true;
}

/// The same round, walked by an EACH: its body's ports are the round's number, the round's index
/// and then one per stream component, so its streams begin at the second port after the number
/// (`pullTupleRound`).
CAMEL_ALWAYS_INLINE bool pullEveryComponent(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t round,
    bool *pending = nullptr, bool byRows = false) {
    return pullTupleRound(frame, loop, round, 2, pending, byRows);
}

/// One element of the space, however the space is written: the pull of the one stream it is, or the
/// round of the components it is written as -- and the space's **type** says which. `cursorCount`
/// is not the answer: it is how many consumptions there are, and a tuple with one stream field
/// answers 1 exactly as a space of one stream does.
CAMEL_ALWAYS_INLINE bool pullEachRound(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t round,
    bool *pending = nullptr, bool byRows = false) {
    const camel::core::type::Type *spaceType =
        frame.typeAt<camel::core::type::Type>(loop.iterableSlot);
    const auto *spaceTuple = spaceType != nullptr
                                 ? dynamic_cast<const camel::core::type::TupleType *>(spaceType)
                                 : nullptr;
    if (spaceTuple == nullptr) {
        return pullEachElement(frame, loop, pending, byRows);
    }
    return pullEveryComponent(frame, loop, round, pending, byRows);
}

/// The scope of a loop's rows of one moment in the slot table: `1 + arms + 3 * loop + moment`, the
/// entry moment 0, the round moment 1 and the exit moment 2.
inline uint32_t
loopRowScope(const camel::runtime::ExecPlan &plan, size_t loopIndex, uint32_t moment) {
    return 1u + static_cast<uint32_t>(plan.branchArmEntries.size()) +
           3u * static_cast<uint32_t>(loopIndex) + moment;
}

/// Whether the j-th value of a loop's state is a value the slot table's rows own. A value the
/// count does not own is a plain word: no row names it, the runtime carries it.
inline bool loopStateCounted(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t j) {
    const auto *type = frame.typeAt<camel::core::type::Type>(loop.slots[j]);
    return type != nullptr && camel::runtime::isCountedType(type);
}

/// Whether a loop is a collecting one of several plain state values and no filter (`stateWords`):
/// its state's words live in its ports -- the condition's when it has a condition, the body's
/// otherwise -- and no state tuple stands in its own slot between rounds. The round's result is
/// still the tuple the round made (the value the round hands out); the value the loop leaves with
/// is made where it leaves, from the words its ports hold. A state value the count owns takes a
/// state tuple and is not this shape; a filter keeps the state it reads apart and is not this shape
/// either.
inline bool
loopStateWordsInPorts(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (loop.delivers || loop.stateComponents || loop.collectionCount == 0 ||
        loop.stateCount <= 1 || loop.hasFilter || loop.terminalRecord || loop.handsOutARun) {
        return false;
    }
    for (size_t j = 0; j < loop.stateCount; ++j) {
        if (loopStateCounted(frame, loop, j)) {
            return false;
        }
    }
    return true;
}

/// The type of a loop's state tuple: the first k members of the loop's value type. A loop whose
/// state is its value itself has no state tuple, and one whose value type does not name the state
/// members has none either.
inline const camel::core::type::TupleType *
loopStateTupleType(const camel::runtime::ExecLoop &loop) {
    const auto *valueType = loop.valueType;
    if (valueType == nullptr || loop.stateCount == 0 || valueType->size() < loop.stateCount) {
        return nullptr;
    }
    std::vector<camel::core::type::Type *> members;
    members.reserve(loop.stateCount);
    for (size_t j = 0; j < loop.stateCount; ++j) {
        members.push_back(valueType->typeAt(j));
    }
    return camel::core::type::TupleType::create(members);
}

/// Makes the loop's state tuple at its home slot: k members, the uncounted ones filled from the
/// first values the table names. The counted members are left for the rows of the entry -- a Copy
/// or Move into the member -- and the tuple stands there for the rounds to read.
inline void
createLoopStateTuple(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const size_t k = loop.stateCount;
    if (k < 2) {
        return;
    }
    ::Tuple *state = ::Tuple::create(k, camel::core::mm::autoSpace());
    if (const auto *type = loopStateTupleType(loop); type != nullptr) {
        state->setType(type);
    }
    for (size_t j = 0; j < k; ++j) {
        if (loopStateCounted(frame, loop, j)) {
            continue;
        }
        state->template set<slot_t>(j, frame.get<slot_t>(loop.slots[j]));
    }
    frame.set(roundValueSlotOf(loop), state);
}

/// Makes the loop's value tuple at its own slot: the k state members and the s collection members,
/// typed by the loop's value type. The uncounted state values are written by the caller from the
/// ports the exit rows leave them in; the counted ones are moved into their members by the rows
/// that follow this shell, and the collection arrays are moved there by the same rows.
inline ::Tuple *
createLoopValueTuple(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    ::Tuple *value =
        ::Tuple::create(loop.layout.valueComponentCount(), camel::core::mm::autoSpace());
    if (loop.valueType != nullptr) {
        value->setType(loop.valueType);
    }
    frame.set(loop.stateSlot, value);
    return value;
}

/// Where the uncounted values of the state are read from: the loop's own slot (the state tuple or
/// the bare state value), the condition's state ports (a round's head gives them the state before
/// the condition runs, and they keep it while the round's rows move the counted members on), the
/// body's own state ports (a collecting loop keeps its state there: its own slot is the loop's
/// value, which is the state and the arrays together), or the body's own component slots (a loop
/// whose state is its body's components).
enum class LoopStateSource : uint8_t { Home, CondPorts, StatePorts, Components };

/// The table index of the body's first state port (defined below with the port reading).
inline size_t
loopBodyStatePortIndex(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop);

/// Where a round's head hands the state on from: the condition's ports when the loop has a
/// condition, the body's own component slots when the state is its body's components, the body's
/// state ports when a collecting loop keeps its state there, and the loop's own slot otherwise.
inline LoopStateSource loopHandedStateSource(const camel::runtime::ExecLoop &loop) {
    if (loop.hasCond) {
        return LoopStateSource::CondPorts;
    }
    if (loop.stateComponents) {
        return LoopStateSource::Components;
    }
    if (loop.collectionCount != 0) {
        return LoopStateSource::StatePorts;
    }
    return LoopStateSource::Home;
}

/// Gives the ports at loop.slots[first ..< first + k] the uncounted values of the state. A counted
/// value is moved by the rows of the segment that hands it on; this binds only the words the rows
/// do not name.
CAMEL_ALWAYS_INLINE void bindLoopState(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t first,
    LoopStateSource source = LoopStateSource::Home, bool bindCounted = false) {
    const uint32_t count = loop.stateCount;
    if (count == 0) {
        return;
    }
    if (bindCounted) {
        // A plan the table refused (the old road): no row moves a counted state value between the
        // ports, so every value of the state is bound into its port here.
        for (size_t j = 0; j < count; ++j) {
            detail::loopPortSet(frame, loop, first + j, loopStateComponent(loop, frame, j));
        }
        return;
    }
    if (loop.stateComponents || source == LoopStateSource::Components) {
        for (size_t j = 0; j < count; ++j) {
            if (loopStateCounted(frame, loop, j)) {
                continue;
            }
            detail::loopPortSet(frame, loop, first + j, frame.get<slot_t>(loop.stateSlots[j]));
        }
        return;
    }
    if (source == LoopStateSource::CondPorts) {
        for (size_t j = 0; j < count; ++j) {
            if (loopStateCounted(frame, loop, j)) {
                continue;
            }
            detail::loopPortSet(frame, loop, first + j, frame.get<slot_t>(loop.slots[count + j]));
        }
        return;
    }
    if (source == LoopStateSource::StatePorts) {
        const size_t ports = loopBodyStatePortIndex(frame, loop);
        for (size_t j = 0; j < count; ++j) {
            if (loopStateCounted(frame, loop, j)) {
                continue;
            }
            detail::loopPortSet(frame, loop, first + j, frame.get<slot_t>(loop.slots[ports + j]));
        }
        return;
    }
    const camel::runtime::gc_data_idx_t home = roundValueSlotOf(loop);
    if (count == 1) {
        if (!loopStateCounted(frame, loop, 0)) {
            // A collecting loop's one state is the value tuple's first member: the port takes the
            // component, not the tuple around it.
            detail::loopPortSet(frame, loop, first, loopStateComponent(loop, frame, 0));
        }
        return;
    }
    auto *state = camel::core::rtdata::fromSlot<::Tuple *>(frame.get<slot_t>(home));
    for (size_t j = 0; j < count; ++j) {
        if (loopStateCounted(frame, loop, j)) {
            continue;
        }
        detail::loopPortSet(frame, loop, first + j, state->template get<slot_t>(j));
    }
}

/// Makes the fresh arrays a collecting repetition's collection slots hold, one per array, at the
/// moment the repetition is entered. The arrays live in the frame tail's collection slots
/// (`ExecLoop::collectionSlotList`); the repetition's value tuple takes them as its collection
/// members at the exit. The entry rows install the states, each round appends to these arrays by
/// the rows at the repetition's own position, and the exit moves them to the tuple's members. A
/// last-only tape keeps its one cell in the array's inline storage: made at size one and emptied,
/// so the first round's write allocates no block.
inline void
initCollectionTapes(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    for (size_t c = 0; c < loop.collectionSlotList.size(); ++c) {
        const auto slot       = loop.collectionSlotList[c];
        const auto *arrayType = frame.typeAt<camel::core::type::ArrayType>(slot);
        const bool lastOnly   = c < camel::runtime::LoopLayout::kMarkedCollections &&
                                ((loop.layout.lastOnlyCollections >> c) & 1u) != 0;
        ::Array *array = ::Array::create(camel::core::mm::autoSpace(), arrayType, lastOnly ? 1 : 0);
        if (lastOnly) {
            array->resize(0, arrayType);
        }
        frame.set(slot, array);
    }
}

/// Whether the repetition's value is `void`: an EACH whose body gives no value keeps nothing, so
/// no round writes anything into the value's slot. The graph says so once -- the type of the EACH
/// node is the type of its value, and the plan puts that type on the slot -- so every reader of the
/// value asks here rather than reading the join again. `false` for a LOOP.
inline bool
eachGivesNothing(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const auto *valueType = frame.typeAt<camel::core::type::Type>(loop.stateSlot);
    return valueType != nullptr && valueType->code() == camel::core::type::TypeCode::Void;
}

/// Whether an EACH's condition holds for this round: one answer for the whole repetition, read
/// once a round from the condition region's result. A condition that varies with the row is refused
/// where the repetition is lifted over a batch, not read here.
inline bool
eachCondHolds(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (!loop.hasCond) {
        return true;
    }
    return camel::core::rtdata::fromSlot<bool>(frame.get<slot_t>(loop.condResultSlot));
}

/// Whether the round that just ended hands its element out. A filter that refused it hands nothing
/// out. For an EACH the condition's verdict is part of this check: a round whose condition did not
/// hold still reaches the end of its round and joins nothing. A LOOP's condition-false round is
/// stopped by `loopTest` before its body runs and never reaches this check; its end-of-round
/// binding has already written the next state into the condition's port, so reading that port here
/// would ask the next round's condition instead of the one the finished round was kept by.
inline bool roundKept(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (loop.hasFilter &&
        !camel::core::rtdata::fromSlot<bool>(frame.get<slot_t>(loop.filterResultSlot))) {
        return false;
    }
    if (loop.join != camel::runtime::ExecLoop::Join::Loop) {
        return eachCondHolds(frame, loop);
    }
    return true;
}

/// A value a delivering round hands out, with the reference this round took for the one that keeps
/// it. The round's value is the receiver's (`take`); a value the round does not hand on -- the
/// round handed out a run instead (`beginDeliveringRunAt`) and the walk went on to the run's
/// elements, or the walk ended before the consumer asked for the value -- gives that reference back
/// when its name is let go, with the pair its frame counts with. So the place the value is dropped
/// needs no release line of its own: the name carries the count.
class DeliveredValue {
  public:
    DeliveredValue() noexcept = default;
    /// A value with no reference of this name: a walk's `Done` value, and the element of the run a
    /// repetition hands out, whose keepers are the rows the run's consumer has.
    DeliveredValue(slot_t value) noexcept : value_(value) {}
    DeliveredValue(slot_t value, camel::core::rtdata::Object *object, bool traced) noexcept
        : value_(value), object_(object), traced_(traced) {}
    DeliveredValue(const DeliveredValue &)            = delete;
    DeliveredValue &operator=(const DeliveredValue &) = delete;
    DeliveredValue(DeliveredValue &&other) noexcept { moveFrom(other); }
    DeliveredValue &operator=(DeliveredValue &&other) noexcept {
        if (this != &other) {
            giveBack();
            moveFrom(other);
        }
        return *this;
    }
    ~DeliveredValue() { giveBack(); }

    /// The value with the reference this name holds, for the one that keeps it; the name is empty
    /// after the take.
    slot_t take() noexcept {
        const slot_t value = value_;
        value_             = NullSlot;
        object_            = nullptr;
        traced_            = false;
        return value;
    }
    /// The value without taking the reference.
    slot_t get() const noexcept { return value_; }

  private:
    void moveFrom(DeliveredValue &other) noexcept {
        value_        = other.value_;
        object_       = other.object_;
        traced_       = other.traced_;
        other.value_  = NullSlot;
        other.object_ = nullptr;
        other.traced_ = false;
    }
    void giveBack() noexcept {
        if (object_ != nullptr) {
            if (traced_) {
                camel::core::rtdata::giveBackTracedCount(object_);
            } else {
                camel::core::rtdata::giveBackCountNow(object_);
            }
        }
        object_ = nullptr;
    }
    slot_t value_                        = NullSlot;
    camel::core::rtdata::Object *object_ = nullptr;
    bool traced_                         = false;
};

/// One name for the value a frame slot holds, owned by the one that takes it: the reference is the
/// one `retainCountedValue` takes for the frame's pair. A type the plan counts nothing of, or a
/// slot holding no object, is the value alone.
CAMEL_ALWAYS_INLINE DeliveredValue ownedDeliveredValue(
    camel::core::context::Frame &frame, const camel::core::type::Type *type, slot_t value) {
    retainCountedValue(frame, type, value);
    if (type == nullptr || !camel::runtime::isCountedType(type) || value == NullSlot ||
        value == DeadSlot) {
        return DeliveredValue{value};
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object == nullptr) {
        return DeliveredValue{value};
    }
    return DeliveredValue{value, object, frame.holdsCounts()};
}

/// A value the round made for the receiver (a projected tuple): its own first count is the
/// receiver's, with the pair its frame counts with.
CAMEL_ALWAYS_INLINE DeliveredValue
freshDeliveredValue(camel::core::context::Frame &frame, slot_t value) {
    return DeliveredValue{
        value,
        camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value),
        frame.holdsCounts()};
}

/// The element a delivering LOOP hands out after a round. The stream's positions are the states
/// the head declares; the loop's state also carries the `var`s its body writes so their final
/// values reach the names after the loop, and the body result (the round's slot) holds the whole
/// state. `ExecLoop::positionCount` names how many leading state components a position takes: none
/// when they are the whole state, and otherwise a projection out of the tuple the round left.
///
/// A repetition the slot table answers has run its round through the rows: the round's head took
/// the state out of the round's value slot into the ports the round binds from it, and the state
/// the round leaves is read from there -- the condition's ports when the repetition has a
/// condition, the body's ports otherwise; without a condition a state the count owns is still in
/// the tuple the body's result made in the round's value slot. The element the stream hands out is
/// a name of its own, a `DeliveredValue` that carries the reference the round took: a consumer
/// keeps the element it pulls, the ports keep the references the next round binds, and a name
/// dropped without being taken gives its reference back.
inline DeliveredValue deliveredRoundValue(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    const camel::runtime::ExecPlan &plan) {
    using camel::core::rtdata::fromSlot;
    using camel::core::rtdata::toSlot;
    const uint32_t k   = loop.stateCount;
    const bool whole   = loop.positionCount == 0 || loop.positionCount >= k;
    const auto *stream = dynamic_cast<const camel::core::type::StreamType *>(
        frame.typeAt<camel::core::type::Type>(loop.stateSlot));
    const auto *positionType =
        stream != nullptr ? dynamic_cast<const camel::core::type::TupleType *>(stream->elemType())
                          : nullptr;
    const auto projectedTuple = [&](const auto &member, uint32_t count) -> slot_t {
        GUARD(
            positionType != nullptr && positionType->size() == count,
            "A delivering loop's stream type states the tuple its projected positions take.");
        ::Tuple *projected = ::Tuple::create(count, camel::core::mm::autoSpace());
        projected->setType(positionType);
        for (uint32_t j = 0; j < count; ++j) {
            projected->set(j, member(j), positionType);
        }
        return toSlot(projected);
    };
    if (loopRunsByRows(plan, loop)) {
        const bool stateLoop = loop.join == camel::runtime::ExecLoop::Join::Loop && k > 0;
        if (!stateLoop) {
            // A stream of the rounds' body results (or an EACH): the round's value is the slot its
            // result stands in, still full at the round's end.
            const camel::runtime::gc_data_idx_t home = roundValueSlotOf(loop);
            const slot_t value                       = frame.get<slot_t>(home);
            if (whole) {
                return ownedDeliveredValue(
                    frame,
                    frame.typeAt<camel::core::type::Type>(home),
                    value);
            }
            ::Tuple *tuple = fromSlot<::Tuple *>(value);
            GUARD(
                tuple != nullptr && tuple->size() >= k,
                "A delivering loop's round value is the state tuple its positions are taken from.");
            if (loop.positionCount == 1) {
                return ownedDeliveredValue(
                    frame,
                    stream != nullptr ? stream->elemType() : nullptr,
                    tuple->slotAt(0));
            }
            return freshDeliveredValue(
                frame,
                projectedTuple([&](uint32_t j) { return tuple->slotAt(j); }, loop.positionCount));
        }
        const camel::runtime::gc_data_idx_t home = roundValueSlotOf(loop);
        const auto portSlot                      = [&](size_t j) -> camel::runtime::gc_data_idx_t {
            return loop.hasCond ? loop.slots[k + j]
                                : loop.slots[loopBodyStatePortIndex(frame, loop) + j];
        };
        const auto portType = [&](size_t j) -> camel::core::type::Type * {
            return const_cast<camel::core::type::Type *>(
                frame.typeAt<camel::core::type::Type>(portSlot(j)));
        };
        const auto memberValue = [&](size_t j) -> slot_t {
            if (loop.hasCond) {
                return frame.get<slot_t>(portSlot(j));
            }
            if (k == 1) {
                return frame.get<slot_t>(home);
            }
            auto *state = fromSlot<::Tuple *>(frame.get<slot_t>(home));
            GUARD(
                state != nullptr && state->size() >= k,
                "A delivering loop's round value is the state tuple its positions are taken from.");
            return state->slotAt(j);
        };
        if (whole) {
            if (k == 1) {
                return ownedDeliveredValue(frame, portType(0), memberValue(0));
            }
            std::vector<camel::core::type::Type *> members;
            members.reserve(k);
            for (size_t j = 0; j < k; ++j) {
                members.push_back(portType(j));
            }
            const auto *tupleType = camel::core::type::TupleType::create(members);
            ::Tuple *state        = ::Tuple::create(k, camel::core::mm::autoSpace());
            state->setType(tupleType);
            for (size_t j = 0; j < k; ++j) {
                state->set(j, memberValue(j), tupleType);
            }
            return freshDeliveredValue(frame, toSlot(state));
        }
        if (loop.positionCount == 1) {
            return ownedDeliveredValue(frame, portType(0), memberValue(0));
        }
        return freshDeliveredValue(frame, projectedTuple(memberValue, loop.positionCount));
    }
    // A driver of its own: the round's value slot holds the state (or the EACH's element) and the
    // consumer takes its own name of what it pulls. The value leaves here with no reference of this
    // name: the driver kept none for the round to hand on, so its name carries none.
    const slot_t value = frame.get<slot_t>(roundValueSlotOf(loop));
    if (whole) {
        return DeliveredValue{value};
    }
    ::Tuple *tuple = fromSlot<::Tuple *>(value);
    GUARD(
        tuple != nullptr && tuple->size() >= k,
        "A delivering loop's round value is the state tuple its positions are taken from.");
    if (loop.positionCount == 1) {
        return DeliveredValue{tuple->slotAt(0)};
    }
    return DeliveredValue{
        projectedTuple([&](uint32_t j) { return tuple->slotAt(j); }, loop.positionCount)};
}

/// The value of an EACH starts as the array its rounds fill: `Position` gives it the rounds' count
/// (the iteration space decides how many there are) and each round writes its own position; `Keep`
/// starts it empty and appends the elements the rounds keep. `Arrived` also starts empty and
/// appends the kept elements, in the order the rounds finish.
inline void
startEachValue(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (loop.terminalRecord) {
        // The value is the record `(last delivered result, delivered rounds)`: it starts as
        // `(null, 0)` and is the node's slot throughout, not an array the rounds fill.
        startTerminalRecord(frame, loop);
        return;
    }
    if (eachGivesNothing(frame, loop)) [[unlikely]] {
        // A walk whose body gives no value keeps nothing: the rounds run for their effects and the
        // value is `void`, so there is no array to start and no count to give one. A `void` value
        // is the null slot: the repetition's own start writes it, so the value is there for the
        // assert, for the end of the repetition, and for any later reader, whether or not anything
        // else wrote the slot before.
        frame.set(loop.stateSlot, NullSlot);
        ASSERT(
            frame.get<slot_t>(loop.stateSlot) == NullSlot,
            "An EACH whose value is `void` starts with the null slot and nothing writes it.");
        return;
    }
    if (loop.delivers) {
        // A construct that delivers its sequence as a stream keeps no value of its own: the node's
        // slot holds one round's element at a time (joinEachRound), and a consumer reads the
        // elements as the rounds make them, so there is no array to start and no count to give it.
        // This comes before `handsOutARun`: a delivering EACH whose round hands out a run still
        // holds the stream's element type in `stateSlot`, not an array, and `joinEachRound`
        // already handles the delivering run (it appends the delivered elements).
        return;
    }
    if (loop.handsOutARun) {
        // A round hands out a run instead of one element, so the value is built by appending the
        // runs' elements as the rounds end (`joinEachRound`): it has no count to preallocate, as a
        // `Keep` has none.
        frame.set(
            loop.stateSlot,
            ::Array::create(
                camel::core::mm::autoSpace(),
                frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot),
                0));
        return;
    }
    const auto *arrayType = frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot);
    // The number of rounds is the number of elements of the space: the array's length, or -- for a
    // range -- the difference of its two bounds, taken the way the round loop takes it, so no
    // array of the range is ever built (design principles 6.2).
    // `rounds` is the number the value's positions need, and only `Position` has such a number: it
    // is the count of rounds, and a round writes its result at its own position. `Keep` starts the
    // value empty and appends, so it needs no count here -- and that is exactly why a `Keep` that
    // arrives marked `Position` looks right for a while: the count it is given is the count it
    // would have had anyway, the value comes back the right length, and only the positions of the
    // rounds a condition skipped are wrong (they hold the default, because nothing appended). Read
    // the join from the plan, never infer it from a length: this line was green for a whole step
    // while every comprehension was arriving marked `Position`.
    size_t rounds = 0;
    if (loop.join == camel::runtime::ExecLoop::Join::Position && loop.cursorSlot == UINT32_MAX) {
        // A space that is a stream has no count before it is pulled: its value starts empty and
        // every kept round appends, the way a `Keep` grows -- the pull order is the position.
        if (loop.intervalIterates) {
            const int64_t from = intervalBoundValue(frame, loop.intervalFrom);
            const int64_t to   = intervalBoundValue(frame, loop.intervalTo);
            rounds =
                to > from
                    ? static_cast<size_t>(static_cast<uint64_t>(to) - static_cast<uint64_t>(from))
                    : size_t{0};
        } else {
            // Checked before the loop started (eachIterableArray, called from loopBegin).
            ::Array *iterated = frame.get<::Array *>(loop.iterableSlot);
            requireFirstDimension(iterated, loop.origin);
            rounds = iterated->size();
        }
    }
    frame.set(loop.stateSlot, ::Array::create(camel::core::mm::autoSpace(), arrayType, rounds));
}

/// One round of an EACH ended: what the round's result does to the node's value. `Position` writes
/// it at the round's own position; `Keep` appends it when the round's condition held, so the kept
/// results keep the order of the rounds they came from; `Arrived` appends it when the round's
/// condition held, in the order the rounds finish (both are rules about the result, and neither
/// orders the rounds against each other). What `Keep` and `Arrived` append is the round's *result*,
/// not the element the round stood for: `[e for x in xs if c]` keeps `e`, and only for a `filter`
/// (`[x for x in xs if p(x)]`) are the two the same value
/// (docs/design/structures/repetition.cn.md,
/// "按位置保留：留下条件为真的那几轮的结果，保持原来的顺序，对应带 `if` 的推导式").

inline void joinEachRound(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, int64_t round) {
    if (loop.terminalRecord) {
        // The value is the record, not an array: the round's delivered value becomes its terminal
        // and its elements are counted. Nothing is written at a position or appended.
        noteEachTerminalRound(frame, loop);
        return;
    }
    if (eachGivesNothing(frame, loop)) [[unlikely]] {
        // A walk whose body gives no value joins nothing: the round's result is dropped where it
        // was made and the value is `void`, so no position is written and nothing is appended. The
        // slot is still the null slot `startEachValue` left, which is what makes the drop visible
        // to a later reader of the value.
        ASSERT(
            frame.get<slot_t>(loop.stateSlot) == NullSlot,
            "An EACH whose value is `void` keeps nothing, and its slot is the null slot.");
        return;
    }
    if (loop.delivers) {
        // A construct that delivers its sequence as a stream hands one round out at a time: the
        // producer that runs the rounds reads this round's element after the round ends (the back
        // end's walk, the slot `ExecLoop::roundValueSlot` names). That is the body's result slot
        // and already holds the element; the node's own slot is the stream value in the frame the
        // stream is made in and stays untouched here. Nothing is collected, so no position is
        // written and nothing is appended.
        frame.set(roundValueSlotOf(loop), frame.get<slot_t>(loop.bodyResultSlot));
        return;
    }
    if (loop.handsOutARun) {
        // The round handed out a run: its elements join the value where the round stands, in round
        // order. They are appended one at a time, the way a `Keep` grows, because the number of
        // runs -- and so of elements -- is not known before the rounds end.
        ::Array *run = frame.get<::Array *>(loop.bodyResultSlot);
        GUARD(run != nullptr, "A spread round's run is an array, and this round gave none.");
        requireFirstDimension(run, loop.origin);
        const auto *arrayType = frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot);
        ::Array *value        = frame.get<::Array *>(loop.stateSlot);
        if (!value->appendableInPlace()) {
            ::Array *copy = static_cast<::Array *>(
                value->clone(camel::core::mm::autoSpace(), arrayType, /* copyContents= */ true));
            value = copy;
            frame.set(loop.stateSlot, camel::core::rtdata::toSlot(copy));
        }
        const size_t count = run->size();
        for (size_t i = 0; i < count; ++i) {
            value->appendSlot(
                loopRoundValue(run, i, arrayType->firstDimensionElement()),
                arrayType);
        }
        return;
    }
    const auto *arrayType = frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot);
    ::Array *value        = frame.get<::Array *>(loop.stateSlot);

    const slot_t result = frame.get<slot_t>(loop.bodyResultSlot);
    // `setSlot` and `appendSlot`, not the templated `set`/`append`: the element's storage class is
    // the array's (a compact `i32[]` keeps four bytes an element), and only those two decide it
    // from the array type the way every other write of a value does.

    const bool byPosition =
        loop.join == camel::runtime::ExecLoop::Join::Position && loop.cursorSlot == UINT32_MAX;
    // The value another name or another task can reach keeps its own storage when this round adds
    // to it: appending changes the value's length, and the slot is given the copy, so the object
    // the other reader holds is not rewritten under it. Writing an element at a position the value
    // already has is not such a change -- the length stays, and the positions are the ones the plan
    // gave on the value the parent started -- so a by-position round writes in place.
    if (byPosition) {
        GUARD(
            static_cast<uint64_t>(round) < value->numel(),
            std::format(
                "A by-position round writes at position {} of a loop value of length {}: the "
                "positions are planned within the length the value has",
                round,
                value->numel()));
    } else if (!value->appendableInPlace()) {
        ::Array *copy = static_cast<::Array *>(
            value->clone(camel::core::mm::autoSpace(), arrayType, /* copyContents= */ true));
        value = copy;
        frame.set(loop.stateSlot, camel::core::rtdata::toSlot(copy));
    }

    if (byPosition) {
        value->setSlot(static_cast<uint64_t>(round), result, arrayType);
    } else {
        // `Keep` and `Arrived`, and every space that is a stream: the elements arrive in the
        // order the rounds were pulled, which is the order the value keeps, and no round number is
        // written. A parallel `Arrived` appends each result as its round finishes (the back end's
        // walk); a sequential one finishes the rounds in their order.
        value->appendSlot(result, arrayType);
    }
}

/// The loop whose round scope `scope` is, or null when the scope belongs to the graph or to an arm.
inline const camel::runtime::ExecLoop *
loopOfRoundScope(const camel::runtime::ExecPlan &plan, uint32_t scope) {
    const uint32_t arms = static_cast<uint32_t>(plan.branchArmEntries.size());
    if (scope <= 1u + arms) {
        return nullptr;
    }
    const uint32_t offset = scope - 1u - arms;
    if (offset % 3u != 1u) {
        return nullptr;
    }
    const size_t index = offset / 3u;
    return index < plan.loops.size() ? &plan.loops[index] : nullptr;
}

/// The table index of the body's first state port: the body's ports are the round's element (the
/// round's number and the stream components for a space written as several sequences), then the
/// state's k. A `while` head hands the rounds the state values alone.
inline size_t
loopBodyStatePortIndex(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const bool tupleSpace =
        loop.iterates && loop.cursorSlot != UINT32_MAX &&
        dynamic_cast<const camel::core::type::TupleType *>(
            frame.typeAt<camel::core::type::Type>(loop.iterableSlot)) != nullptr;
    return loop.bodyPortsOffset + (tupleSpace ? 1u + loop.cursorCount : (loop.iterates ? 1u : 0u));
}

/// Whether the port at `loop.slots[tableIndex]` is declared to hold a value the count owns.
inline bool loopPortCounted(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t tableIndex) {
    const auto *type = frame.typeAt<camel::core::type::Type>(loop.slots[tableIndex]);
    return type != nullptr && camel::runtime::isCountedType(type);
}

/// Makes the state tuple's shell at the loop's home slot, typed by the loop's state members: the
/// caller writes the plain members and the round's rows move the counted ones into it.
inline ::Tuple *
makeLoopStateShell(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const size_t k = loop.stateCount;
    ::Tuple *state = ::Tuple::create(k, camel::core::mm::autoSpace());
    if (const auto *type = loopStateTupleType(loop); type != nullptr) {
        state->setType(type);
    }
    frame.set(roundValueSlotOf(loop), state);
    return state;
}

/// Saves the state values the count does not own into the body's state ports, where the exit rows
/// leave the ones it owns: the rows that unpack the state take the tuple out of its slot, so the
/// plain words are read while the state still holds them.
inline void
keepLoopPlainState(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    const size_t k = loop.stateCount;
    if (k == 0 || loop.stateComponents) {
        return;
    }
    const size_t ports = loopBodyStatePortIndex(frame, loop);
    for (size_t j = 0; j < k; ++j) {
        if (loopStateCounted(frame, loop, j)) {
            continue;
        }
        slot_t word = NullSlot;
        if (loop.hasCond) {
            word = frame.get<slot_t>(loop.slots[k + j]);
        } else if (loop.collectionCount != 0) {
            // A collecting loop keeps each state value in its body state port.
            word = frame.get<slot_t>(loop.slots[ports + j]);
        } else if (k == 1) {
            word = frame.get<slot_t>(roundValueSlotOf(loop));
        } else {
            auto *state =
                camel::core::rtdata::fromSlot<::Tuple *>(frame.get<slot_t>(roundValueSlotOf(loop)));
            if (state != nullptr) {
                word = state->template get<slot_t>(j);
            }
        }
        frame.set(loop.slots[ports + j], word);
    }
}

/// The state values the count does not own, read from the round's result tuple before the rows
/// that unpack it take it apart: the body's result is the tuple of the next states and the values
/// the round collects.
inline void readLoopNextPlain(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    std::vector<slot_t> &words) {
    const size_t k = loop.stateCount;
    words.assign(k, NullSlot);
    if (k == 0 || loop.stateComponents || loop.collectionCount == 0 || loop.bodyResultSlot <= 0) {
        return;
    }
    auto *result = camel::core::rtdata::fromSlot<::Tuple *>(frame.get<slot_t>(loop.bodyResultSlot));
    if (result == nullptr) {
        return;
    }
    for (size_t j = 0; j < k; ++j) {
        if (!loopStateCounted(frame, loop, j)) {
            words[j] = result->template get<slot_t>(j);
        }
    }
}

} // namespace detail

/// The loop starts: the round count is 0, the state is the first one, the ports of the condition
/// have it. An EACH starts with its value array instead: no state to hand over, and the array its
/// rounds fill. `plan` is the plan of the graph version the frame runs under, the one the caller
/// of the loop holds: the loop events never ask the fact store for it.
inline void loopBegin(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    const camel::runtime::ExecPlan &plan) {
    if (loop.join != camel::runtime::ExecLoop::Join::Loop) {
        detail::loopScalarSlotSet(frame, loop.roundSlot, camel::core::rtdata::toSlot(int64_t{0}));
        if (loop.cursorSlot != UINT32_MAX) {
            // The space is a stream: open the consumption this construct will read through. The
            // element itself is pulled where the round starts -- `loopTest` for an EACH without a
            // condition, and for an EACH with one the guard before the condition, which pulls the
            // round's element and binds the condition's ports (loopTest) -- so nothing is read
            // here: a pull here as well would take two elements for one round and drop the first.
            detail::openStreamConsumption(frame, loop);
        } else if (!loop.intervalIterates) {
            auto *array = eachIterableArray(frame, loop);
            requireFirstDimension(array, loop.origin);
            array->requireHostElements("each");
        }
        if (detail::loopRunsByRows(plan, loop)) {
            // The rows fill the value. A by-position EACH writes each round's result at that
            // round's own place of the array, which therefore starts with the rounds' count (a
            // parallel back end hands that array to the ranges of rounds, each writing the places
            // of its own rounds). A join that collects by appending starts empty. A value that is
            // `void` keeps the null slot the rows leave it.
            if (loop.join == camel::runtime::ExecLoop::Join::Position &&
                loop.cursorSlot == UINT32_MAX && !loop.handsOutARun && !loop.delivers) {
                detail::startEachValue(frame, loop);
            } else if (detail::eachGivesNothing(frame, loop)) {
                frame.set(loop.stateSlot, NullSlot);
            } else {
                frame.set(
                    loop.stateSlot,
                    ::Array::create(
                        camel::core::mm::autoSpace(),
                        frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot),
                        0));
            }
        } else {
            detail::startEachValue(frame, loop);
        }
        // A counted space binds the condition's ports here: the round's element and its number are
        // available before the first test. A space that is a stream has no element yet -- the
        // guard's test pulls it and binds the condition's ports after the pull (`loopTest`), so
        // binding here would read the body's element port before anything wrote it.
        if (loop.cursorSlot == UINT32_MAX) {
            detail::bindEachRound(frame, loop, 0, 0, loop.condPortCount);
        }
        if (detail::loopRunsByRows(plan, loop)) {
            // The rows at the repetition's start: the value's array is the driver's to make, and
            // what the rows of this moment hold is nothing more than that.
            camel::runtime::applySlotRowsAtPosition(
                plan,
                &frame,
                loop.begin,
                detail::loopRowScope(plan, static_cast<size_t>(&loop - plan.loops.data()), 0));
        }
        return;
    }
    detail::loopScalarSlotSet(frame, loop.roundSlot, camel::core::rtdata::toSlot(int64_t{0}));
    if (loop.cursorSlot != UINT32_MAX) {
        // The space is a stream: its elements do not exist until they are asked for, so this loop
        // opens the consumption it will read through.
        detail::openStreamConsumption(frame, loop);
    }
    if (!detail::loopRunsByRows(plan, loop)) {
        detail::LoopFrameHost host{frame, loop};
        startLoopState(detail::loopShapeOf(loop), host);
        if (loop.terminalRecord) {
            // The node's slot becomes the record `(initial state, 0)`, while the state itself
            // stays in the round's value slot and is moved there by `startLoopState`.
            detail::startTerminalRecord(frame, loop);
        }
        if (loop.stateComponents) {
            // The loop's value tuple was made from the first state, as a loop of one value makes
            // its value; the rounds then work on the components in the body's own slots. The tuple
            // stays in the state slot — it is the loop's value, and what the collector traces —
            // and is brought up to date from the components: at the end of every round of a loop
            // that delivers its state as the round's position, and when the loop ends (loopEnd).
            const slot_t state = frame.get<slot_t>(detail::roundValueSlotOf(loop));
            const camel::runtime::ExecPlan *heldPlan = frame.holdsCounts() ? &plan : nullptr;
            for (size_t j = 0; j < loop.stateCount; ++j) {
                const camel::runtime::gc_data_idx_t slot = loop.stateSlots[j];
                const slot_t component = camel::core::rtdata::materializeCallResult(
                    loopStateComponent(detail::loopShapeOf(loop), state, j),
                    frame.typeAt<camel::core::type::Type>(slot));
                frame.set(slot, component);
                // The state slot holds a name of its own for the first round's component: the
                // first round replaces it with a component the body produced, and the frame
                // answers for the name it replaced. A slot whose values the plan holds a base for
                // (`frameHeldBase`) answers for it as the base; a slot the plan holds only copies
                // for answers as a copy.
                if (heldPlan != nullptr && component != ::NullSlot && component != ::DeadSlot &&
                    camel::runtime::isCountedType(frame.typeAt<camel::core::type::Type>(slot))) {
                    auto *object =
                        camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(component);
                    if (object != nullptr) {
                        camel::core::rtdata::retainTracedCount(object);
                        bool holdsBase       = false;
                        const auto heldSlots = heldPlan->frameHeldSlots();
                        const auto heldBase  = heldPlan->frameHeldBase();
                        for (size_t held = 0; held < heldSlots.size() && held < heldBase.size();
                             ++held) {
                            if (heldSlots[held] == slot) {
                                holdsBase = heldBase[held] != 0 && !frame.slotIsBorrowed(slot) &&
                                            !frame.loopOwnsBase(object);
                                break;
                            }
                        }
                        if (!holdsBase) {
                            camel::core::context::retainUnreturnedCopies(
                                frame,
                                static_cast<::data_idx_t>(slot),
                                1);
                        }
                    }
                }
            }
        }
        if (loop.hasCond) {
            detail::bindLoopState(
                frame,
                loop,
                loop.stateCount,
                detail::LoopStateSource::Home,
                true);
        }
        detail::registerLoopInitialState(frame, loop);
        return;
    }
    const size_t loopIndex    = static_cast<size_t>(&loop - plan.loops.data());
    const uint32_t entryScope = detail::loopRowScope(plan, loopIndex, 0);
    // The shells the entry's rows install into come first: the state tuple the rounds read and
    // the arrays the collection slots hold. The values the count does not own are written by the
    // entry rows (a Word from the first value's slip or constant to the component's own slot);
    // the ones it owns are installed by the entry rows and, between rounds, by the
    // round's rows.
    if (loop.stateComponents) {
        if (loop.delivers) {
            // A delivering loop whose state is its components hands one value tuple out a round:
            // the tuple the loop keeps (the state the head declares is its k members) is made
            // here from the first state, and brought up to date from the components at each
            // round's end (`loopEnd`).
            detail::LoopFrameHost host{frame, loop};
            startLoopState(detail::loopShapeOf(loop), host);
        }
    } else if (
        loop.stateCount > 1 && loop.collectionCount == 0 &&
        !detail::loopStateWordsInPorts(frame, loop)) {
        detail::createLoopStateTuple(frame, loop);
    }
    // One plain state value has no shell to make here: the entry rows write its word into its
    // port when the repetition collects, and the walk that keeps it in its own slot writes it
    // where a repetition that collects nothing ran.
    if (loop.collectionCount != 0) {
        if (loop.collectionSlotList.size() == loop.collectionCount) {
            detail::initCollectionTapes(frame, loop);
        } else if (loop.collectionSlotList.empty()) {
            // The repetition's value is the one array the rounds fill: it lives in the value's
            // slot, and the rounds append to it through the rows at the repetition's position.
            const auto *arrayType = frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot);
            GUARD(
                arrayType != nullptr,
                "A repetition that collects with no state keeps its array in its own slot.");
            frame.set(
                loop.stateSlot,
                ::Array::create(
                    camel::core::mm::autoSpace(),
                    const_cast<camel::core::type::ArrayType *>(arrayType),
                    0));
        }
    }
    camel::runtime::applySlotRowsAtPosition(plan, &frame, loop.begin, entryScope);
    if (loop.hasCond) {
        // A collecting loop keeps its state in its ports: the condition's ports hold the words
        // it does not own already, and the round's test hands the state to the body's ports.
        const bool heldInPort = loop.collectionCount != 0 && !loop.stateComponents;
        if (!heldInPort) {
            detail::bindLoopState(
                frame,
                loop,
                loop.stateCount,
                loop.stateComponents ? detail::LoopStateSource::Components
                                     : detail::LoopStateSource::Home);
        }
        // The first round's condition starts after this: its rows unpack the state out of the
        // tuple the entry rows just filled.
        camel::runtime::applySlotRowsAtPosition(
            plan,
            &frame,
            loop.begin,
            detail::loopRowScope(plan, loopIndex, 1));
    }
}

/// True when the condition has no value, asking the fault state the caller already holds. The
/// plan's condition result answers in the common case; when a node of the condition's region
/// faulted without that result having been marked (a short-circuit arm or an inlined call can
/// leave its merge behind), any recorded fault whose node lies in the condition's topo range is
/// still a fault of the condition, and the repetition must stop there rather than take another
/// round from a condition that has no value.
inline bool loopConditionFaultedFrom(
    const camel::core::error::FaultState *state, const camel::runtime::ExecLoop &loop,
    const camel::runtime::ExecPlan *plan) {
    if (state == nullptr || state->empty()) {
        return false;
    }
    if (loop.condResultNode != camel::runtime::kInvalidNodeRef &&
        state->marked(loop.condResultNode)) {
        return true;
    }
    if (plan == nullptr) {
        return false;
    }
    const uint32_t end = std::min<uint32_t>(loop.condEnd, static_cast<uint32_t>(plan->topo.size()));
    for (uint32_t pos = loop.begin; pos < end; ++pos) {
        if (state->marked(plan->topo[pos])) {
            return true;
        }
    }
    return false;
}

/// `loopConditionFaultedFrom` with the frame's fault state read here. This costs nothing on a
/// frame that never faulted: the fault state is null until the first fault. A loop with no
/// condition and an empty condition range (a `for` over a range, no filter) has no node the
/// condition could fault at: it answers before the state is read, so a round of such a loop
/// reads the state once, in `loopEnd`, and not here.
inline bool loopConditionFaulted(
    const camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    const camel::runtime::ExecPlan *plan) {
    if (loop.condResultNode == camel::runtime::kInvalidNodeRef && loop.condEnd <= loop.begin) {
        return false;
    }
    return loopConditionFaultedFrom(frame.faultState(), loop, plan);
}

/// The condition (if any) has run: true when the loop stops (the round count becomes -1),
/// else the ports of the body have the element and the state.
///
/// An EACH answers one question more: its condition decides whether *this round* produces a
/// result, not whether the repetition goes on. A round whose `if` did not hold is skipped -- true
/// is returned, so the interpreter jumps to the node that ends the round, and the round number is
/// left as it is for `loopEnd` to move on by one -- and the body does not run, so an element
/// expression that would fault is not evaluated for an element the value drops
/// ([e for x in xs if c] evaluates `e` only where `c` holds).
inline bool loopTest(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    const camel::runtime::ExecPlan &plan, bool *pending = nullptr) {
    using camel::core::rtdata::fromSlot;
    using camel::core::rtdata::toSlot;
    const int64_t round = fromSlot<int64_t>(detail::loopScalarSlotGet(frame, loop.roundSlot));
    if (round < 0) {
        // A round the space ended before it began: the pull at its start found nothing and wrote
        // the stop, so there is no element to test and nothing to bind. The guard an EACH with a
        // condition starts with reads this, and an EACH without one reads it at its own test.
        return true;
    }
    // The condition has no value because a node it depends on faulted: this repetition has no
    // further round and its body does not run. The fault itself is recorded on the frame. The round
    // count is left as it is -- the loop stays open -- so the give-back that unwinds the frame
    // (`applyRefEntriesOfOpenLoops`, reached before the frame goes back to the pool) runs the
    // loop's exit rows once; writing the stop here would hide them.
    if (loopConditionFaulted(frame, loop, &plan)) {
        if (loop.position < plan.topo.size()) {
            markNodeFaulted(frame, plan.topo[loop.position]);
        }
        return true;
    }
    bool stop           = false;
    slot_t element      = NullSlot;
    // Whether a stream space's element is borrowed from the sequence it was read out of: a stream
    // port the count owns takes a name of its own for it.
    bool streamBorrowed = false;
    // The body's ports: the element first (when the loop iterates), then the k of the state. An
    // EACH's ports begin after its condition's -- the condition's are the round's element and
    // number, bound before the condition ran (bindEachRound).
    const size_t k     = loop.stateCount;
    const bool each    = loop.join != camel::runtime::ExecLoop::Join::Loop;
    const size_t first = each ? loop.condPortCount : k + (loop.hasCond ? k : 0);
    // A space written as several sequences, one of them a stream, walked by a LOOP: the round's
    // ports are the round's number and one per stream component (`pullTupleRound`), because those
    // are the parts of the space only the run can make -- the counted components are read by the
    // body's region at that number (design repetition 2.1). A LOOP has no index port, so its
    // streams begin at the second port of the body's segment, and its state begins after them.
    const bool tupleSpace =
        !each && loop.iterates && loop.cursorSlot != UINT32_MAX &&
        dynamic_cast<const camel::core::type::TupleType *>(
            frame.typeAt<camel::core::type::Type>(loop.iterableSlot)) != nullptr;
    // The graph's rows answer this repetition: the ports' ownership comes from the rows at the
    // test and the round's value from the rows at the end of the round.
    const bool byRows = detail::loopRunsByRows(plan, loop);
    if (loop.hasCond && !each) {
        stop = !fromSlot<bool>(frame.get<slot_t>(loop.condResultSlot));
    }
    if (!stop && loop.iterates) {
        if (loop.cursorSlot != UINT32_MAX) {
            if (each) {
                // A space that is a stream, walked by an EACH: the round starts at this test --
                // or, for an EACH with a condition, at the guard's test, which runs before the
                // condition does. One pull is the element of the round, written into the port the
                // body reads it from; the test after the condition finds it there and pulls
                // nothing, so a round is one element and the condition and the body are about the
                // same one.
                if (!loop.hasCond) {
                    bool eachPending = false;
                    if (!detail::pullEachRound(
                            frame,
                            loop,
                            static_cast<size_t>(round),
                            &eachPending,
                            byRows)) {
                        if (eachPending) {
                            // The space is still open but has no element yet: the round keeps its
                            // number and this test is asked again after more elements arrive.
                            if (pending != nullptr) {
                                *pending = true;
                            }
                            return true;
                        }
                        // The space is over: the same stop an array's test writes when it runs out,
                        // and the round the pull found nothing for is not run.
                        stop = true;
                    }
                }
                // A pull that found the space over leaves the body's element port unwritten:
                // the round stops here and reads no element.
                if (!stop) {
                    element = frame.get<slot_t>(loop.slots[loop.bodyPortsOffset]);
                }
            } else if (tupleSpace) {
                // The space is several sequences, one of them a stream: the round's number goes
                // into the body's first port and every stream component is pulled into a port of
                // its own, so the region reads the counted components at the number and the body
                // reads the pulled ones where this wrote them. The round ends when the bound is
                // reached or when a stream has nothing left.
                bool tuplePending = false;
                if (!detail::pullTupleRound(
                        frame,
                        loop,
                        static_cast<size_t>(round),
                        1,
                        &tuplePending,
                        byRows)) {
                    if (tuplePending) {
                        if (pending != nullptr) {
                            *pending = true;
                        }
                        return true;
                    }
                    stop = true;
                }
            } else {
                // The space is a stream: one pull through the activity this loop opened, and one
                // pull is one element or the end. A sequence's element is read where the index
                // says, by the same reader an array's round uses, so a round of a stream and a
                // round of an array hand over the same value; a region's element is the value its
                // producer handed out, because the elements were made and there is no position to
                // read them at.
                auto *activity = camel::core::context::FrameActivities::at(&frame, loop.cursorSlot);
                auto *sequence = dynamic_cast<camel::core::exec::SequenceActivity *>(activity);
                if (sequence != nullptr) {
                    std::size_t at = 0;
                    if (!sequence->nextIndex(at)) {
                        stop = true;
                    } else {
                        ::Array *array =
                            reinterpret_cast<::Array *>(sequence->recipe()->sequence());
                        requireFirstDimension(array, loop.origin);
                        element = loopRoundValue(
                            array,
                            at,
                            frame.typeAt<camel::core::type::Type>(loop.slots[first]));
                        streamBorrowed = !detail::roundElementIsOwned(
                            array,
                            frame.typeAt<camel::core::type::Type>(loop.slots[first]));
                    }
                } else if (activity != nullptr) {
                    slot_t pulled = NullSlot;
                    bool handed   = false;
                    for (;;) {
                        activity =
                            camel::core::context::FrameActivities::at(&frame, loop.cursorSlot);
                        if (activity == nullptr || activity->done()) {
                            break;
                        }
                        const camel::core::exec::StreamAnswer answer = activity->resume();
                        if (answer == camel::core::exec::StreamAnswer::Fault) {
                            camel::core::error::Diagnostic fault;
                            const bool hasFault = activity->fault(fault);
                            GUARD(
                                hasFault,
                                "A stream consumption answered Fault without the diagnostic it "
                                "was carrying.");
                            throw fault;
                        }
                        if (answer == camel::core::exec::StreamAnswer::Pending) {
                            if (pending != nullptr) {
                                *pending = true;
                            }
                            return true;
                        }
                        if (std::unique_ptr<camel::core::exec::StreamActivity> child =
                                activity->handover()) {
                            camel::core::context::FrameActivities::replace(
                                &frame,
                                loop.cursorSlot,
                                std::move(child));
                            continue;
                        }
                        if (activity->delivered(pulled)) {
                            handed = true;
                            break;
                        }
                    }
                    if (handed) {
                        element = pulled;
                    } else {
                        stop = true;
                    }
                } else {
                    // A pull asks the consumption the loop opened whether there is another
                    // element. A loop whose activity is not there -- or is neither the sequence the
                    // space opened nor a consumption that makes its elements -- has no reading to
                    // give and is refused here: the alternative is a round that silently does not
                    // happen, which is a wrong answer indistinguishable from a stream that ended.
                    throw camel::core::error::RuntimeFault(
                        camel::core::error::RuntimeDiag::RuntimeError,
                        {"a stream loop's activity is neither the sequence the space opened nor a "
                         "consumption that makes its elements"},
                        "",
                        nullptr,
                        camel::core::error::ExecutionSiteHint{
                            .cachedOrigin = static_cast<camel::source::origin_id_t>(loop.origin)});
                }
            }
        } else if (loop.intervalIterates) {
            // The sequence is the interval [from, to) and no array of it exists: the round takes
            // `from + round` while the round number is below the number of elements
            // (`for i in a..b`: the compiler fuses the interval, design principles 6.2). The
            // count is the difference of two 64-bit integers taken unsigned, so an interval of
            // any two integers has a well-defined number of elements; the element itself cannot
            // overflow, because it is below `to` when the round is below that count.
            const int64_t from = detail::intervalBoundValue(frame, loop.intervalFrom);
            const int64_t to   = detail::intervalBoundValue(frame, loop.intervalTo);
            const uint64_t elements =
                to > from ? static_cast<uint64_t>(to) - static_cast<uint64_t>(from) : uint64_t{0};
            if (static_cast<uint64_t>(round) >= elements) {
                stop = true;
            } else {
                element = toSlot(from + static_cast<int64_t>(round));
            }
        } else {
            // Checked at the loop's start (eachIterableArray).
            ::Array *array = frame.get<::Array *>(loop.iterableSlot);
            // The sequence is an array, or it is not. The slot's declared type says `Array` for a
            // `Tensor` whose rank is not fixed, and such a value may turn out to have no
            // dimension: a value with no dimension is the element itself, stored as the scalar it
            // is rather than as an array, and the round an array of open rank hands over is the
            // array of no dimension holding the element (loopRoundValue). Neither has a first
            // dimension to take elements from, so neither is a sequence: refused here, where the
            // loop reads its sequence, rather than taken as a loop of no round at all
            // (requireFirstDimension).
            requireFirstDimension(array, loop.origin);
            if (static_cast<size_t>(round) >= array->size()) {
                stop = true;
            } else {
                // The round's value: what a round hands over follows the type its port declares,
                // and that port is the element port (loopRoundValue).
                if (!each && round == 0)
                    array->requireHostElements("for");
                element = loopRoundValue(
                    array,
                    static_cast<size_t>(round),
                    const_cast<camel::core::type::Type *>(
                        frame.typeAt<camel::core::type::Type>(loop.slots[first])));
                streamBorrowed = !detail::roundElementIsOwned(
                    array,
                    frame.typeAt<camel::core::type::Type>(loop.slots[first]));
            }
        }
    }
    if (stop) {
        if (detail::loopRunsByRows(plan, loop)) {
            const uint32_t exitScope =
                detail::loopRowScope(plan, static_cast<size_t>(&loop - plan.loops.data()), 2);
            // The rows the path that leaves owns stand at the positions before the test
            // (slot-ownership.cn.md, the path that leaves); they run here, where the test fails.
            // The rows every path through a position runs -- the state's move to the condition's
            // ports -- the round has already run before this test, so only the rows whose own
            // scope is the exit scope run, out of the segment of the exit scope itself: a
            // position with no such segment has nothing the leave path owns.
            for (uint32_t at = loop.begin; at < loop.testAt; ++at) {
                camel::runtime::applySlotRowsOwnedAtPosition(plan, &frame, at, exitScope);
            }
            // The round's rows read the state out of its slot: the words the count does not own
            // go to the body's state ports while the state still holds them, and the exit rows
            // move the ones it owns there from the condition's ports.
            detail::keepLoopPlainState(frame, loop);
            camel::runtime::applySlotRowsAtPosition(plan, &frame, loop.testAt, exitScope);
        }
        detail::loopScalarSlotSet(frame, loop.roundSlot, toSlot(int64_t{-1}));
        return true;
    }
    if (each && loop.hasCond && !detail::eachCondHolds(frame, loop)) {
        // The round's `if` did not hold: the round produces no result and its body does not run, so
        // the interpreter jumps to the node that ends the round, which moves on to the next one.
        // The round number stays as it is -- this is a round skipped, not the repetition stopped.
        return true;
    }
    if (loop.iterates) {
        if (each && loop.cursorSlot != UINT32_MAX) {
            // The element of a round over a stream was pulled into the body's port (the guard's
            // test, or the test that pulled it for an EACH without a condition). The ports the
            // condition reads are bound from it here, as a counted space binds them, so a condition
            // about the round's number -- or about a component of a space written as several
            // sequences -- reads this round and not the one before it.
            detail::bindEachRound(frame, loop, static_cast<size_t>(round), 0, loop.condPortCount);
        } else if (!tupleSpace) {
            // A space of several sequences pulled its components into the round's ports already
            // (`pullTupleRound`), so the round's element port is not written a second time.
            if (loop.cursorSlot != UINT32_MAX) {
                element = camel::core::rtdata::materializeCallResult(
                    element,
                    frame.typeAt<camel::core::type::Type>(loop.slots[first]));
                if (!byRows) {
                    detail::ownPulledStreamElement(frame, loop.slots[first], element);
                }
                // With rows the port's own reference is taken once below: a borrowed element is
                // retained there, and an element a producer handed out arrives with a name of its
                // own.
            }
            if (byRows && streamBorrowed) {
                detail::retainCountedValue(
                    frame,
                    frame.typeAt<camel::core::type::Type>(loop.slots[first]),
                    element);
            }
            detail::loopPortSet(frame, loop, first, element);
        }
        if (loop.indexPortSlot != 0) {
            // The body's second port is the round's index (an EACH; a LOOP's body has no such
            // port): the round number itself, which is what `map` and `filter` hand their element
            // functions when they want to know where the round is.
            detail::loopPortSet(
                frame,
                loop,
                loop.bodyPortsOffset + 1,
                toSlot(static_cast<int64_t>(round)));
        }
    }
    if (byRows && each && !loop.guard) {
        // An EACH's round begins at the test: its condition, when it has one, has already run, and
        // its ports hold this round's element and number. The rows of the round's head run here;
        // the guard record of an EACH with a condition pulls the element before the condition runs
        // and has no rows of its own (`ExecLoop::guard`).
        camel::runtime::applySlotRowsAtPosition(
            plan,
            &frame,
            loop.testAt,
            detail::loopRowScope(plan, static_cast<size_t>(&loop - plan.loops.data()), 1));
        return false;
    }
    if (byRows && !each) {
        // The round's rows run here at the test: the tests's own rows of the round's scope read
        // the element and the state out of the ports the condition handed them, and they run
        // before the body does. The words the count does not own are bound here; the ones it owns
        // are moved by the rows.
        const size_t loopIndex               = static_cast<size_t>(&loop - plan.loops.data());
        const uint32_t roundScope            = detail::loopRowScope(plan, loopIndex, 1);
        const detail::LoopStateSource handed = detail::loopHandedStateSource(loop);
        if (loop.hasFilter) {
            // The filter's ports follow the body's in the table and have the same element shape:
            // the element (or the round number and stream components of a paired space), then the
            // state. The element ports are given the body's values; a value the count owns takes a
            // name of its own for the filter's port.
            const size_t elementPorts = tupleSpace ? 1 + loop.cursorCount : (loop.iterates ? 1 : 0);
            for (size_t i = 0; i < elementPorts; ++i) {
                const slot_t copied = frame.get<slot_t>(loop.slots[first + i]);
                if (detail::loopPortCounted(frame, loop, loop.filterPortsOffset + i)) {
                    detail::retainCountedValue(
                        frame,
                        frame.typeAt<camel::core::type::Type>(
                            loop.slots[loop.filterPortsOffset + i]),
                        copied);
                }
                detail::loopPortSet(frame, loop, loop.filterPortsOffset + i, copied);
            }
            detail::bindLoopState(frame, loop, loop.filterPortsOffset + elementPorts, handed);
        } else if (loop.hasCond || !detail::loopStateWordsInPorts(frame, loop)) {
            detail::bindLoopState(frame, loop, detail::loopBodyStatePortIndex(frame, loop), handed);
        }
        camel::runtime::applySlotRowsAtPosition(plan, &frame, loop.testAt, roundScope);
        return false;
    }
    // A space of several sequences has already given the round its ports -- the number and the
    // pulled components -- and the state begins after them.
    detail::bindLoopState(
        frame,
        loop,
        tupleSpace ? first + 1 + loop.cursorCount : first + (loop.iterates ? 1 : 0),
        detail::LoopStateSource::Home,
        true);
    if (loop.hasFilter) {
        // The filter's ports follow the body's in the table and have the same element shape: the
        // element (or the round number and stream components of a paired space), then the state.
        // Copy the element ports the body just bound instead of binding them again; for a space
        // that is a stream that would pull a second element.
        const size_t elementPorts = tupleSpace ? 1 + loop.cursorCount : (loop.iterates ? 1 : 0);
        for (size_t i = 0; i < elementPorts; ++i) {
            detail::loopPortSet(
                frame,
                loop,
                loop.filterPortsOffset + i,
                frame.get<slot_t>(loop.slots[first + i]));
        }
        detail::bindLoopState(
            frame,
            loop,
            loop.filterPortsOffset + elementPorts,
            detail::LoopStateSource::Home,
            true);
    }
    return false;
}

/// A filter whose result is a fault leaves the repetition: the loop node the round was in is marked
/// faulted, and the round's own state is left for the give-back that unwinds the frame. Defined
/// out of line (loop_frame.cpp): a round never takes this path, and the plan it reads would
/// otherwise be a local in the native frame of every interpreter that inlines `loopFilter`
/// (`NodeVMSchedPass::run` among them, whose frame is held once per recursion level).
void markFilterFaulted(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop);

/// The filter has run: true when the round's filter refused it, so the interpreter jumps to the
/// event that ends the round. A refused round runs no body, keeps the state and hands out nothing;
/// `loopEnd` reads the same result and advances the round without changing any of them.
inline bool loopFilter(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    const camel::runtime::ExecPlan &plan) {
    // A filter with no value because a node it depends on faulted refuses the round and stops the
    // repetition: the filter is part of the round's condition, so there is no state to carry into
    // another round. The round count is left as it is -- the loop stays open -- so the give-back
    // that unwinds the frame runs the loop's exit rows once (see `loopTest`).
    if (loop.filterResultNode != camel::runtime::kInvalidNodeRef &&
        nodeIsFaulted(frame, loop.filterResultNode)) {
        markFilterFaulted(frame, loop);
        return true;
    }
    const bool refused =
        !camel::core::rtdata::fromSlot<bool>(frame.get<slot_t>(loop.filterResultSlot));
    if (!detail::loopRunsByRows(plan, loop)) {
        return refused;
    }
    const size_t loopIndex = static_cast<size_t>(&loop - plan.loops.data());
    if (!refused) {
        // The body starts here: the words of its state the count does not own come from the
        // condition's ports when the condition handed them on, and the body's own rows run next,
        // taking the ones it owns out of the ports the filter left them in.
        const detail::LoopStateSource handed = detail::loopHandedStateSource(loop);
        detail::bindLoopState(frame, loop, detail::loopBodyStatePortIndex(frame, loop), handed);
        camel::runtime::applySlotRowsAtPosition(
            plan,
            &frame,
            loop.condEnd,
            detail::loopRowScope(plan, loopIndex, 1));
        return false;
    }
    // The round is refused: the state the condition's ports hold goes back to the loop's own slot,
    // which the refused round left empty. A state of more than one value needs its tuple shell
    // first, and its plain words are the condition's.
    if (loop.hasCond && loop.stateCount > 1 && !loop.stateComponents) {
        ::Tuple *state = detail::makeLoopStateShell(frame, loop);
        for (size_t j = 0; j < loop.stateCount; ++j) {
            if (!detail::loopStateCounted(frame, loop, j)) {
                state->set(j, frame.get<slot_t>(loop.slots[loop.stateCount + j]));
            }
        }
    }
    camel::runtime::applySlotRowsAtPosition(
        plan,
        &frame,
        loop.condEnd,
        detail::loopRowScope(plan, loopIndex, 2));
    return true;
}

/// A run that is unwinding abandons the loops it was still inside of. The frames it unwinds are
/// those at and above `first` -- the frame it started at: its root frame when the pool holds one
/// that is its own, or the position `FramePool::mark` gave when it entered (a borrowed root is the
/// lender's, a root a store keeps is the store's; what it opened is above that position). The
/// frames below `first` belong to activations that go on running, and their loops with them.
/// Each such frame gives back what its open loops held: the values those slots name and the
/// references they own, because the run will not reach the loops' leaving branch, where `loopEnd`
/// returns the same things on the normal path (camel/runtime/exec_plan.h,
/// `applyRefEntriesOfOpenLoops`). A fault departure leaves its loop open (its round count is not
/// set to -1), so this give-back is the one place the exit rows run, once.
void giveBackOpenLoopsOfEveryFrame(
    camel::core::context::FramePool &pool, camel::core::context::Frame *first, bool parallelChains);

/// The root frame of an activation a store keeps outside the pool, which the pool's walk cannot
/// reach: the loops it still has open give back what they held, and what the frame itself still
/// holds comes back with it. The store lets the frame go later and finds nothing left to give
/// back, so a second call takes nothing.
void giveBackStoredRoot(camel::core::context::Frame &root, bool parallelChains);

/// The frame a fault abandons: give back what it held, then hand it back to the pool. One call,
/// because the two cannot come apart -- after the release the slots the give-back reads are gone.
void releaseWithOpenLoops(
    camel::core::context::FramePool &pool, camel::core::context::Frame *frame, bool parallelChains);

/// The body has run: true when another round starts (`roundDone(loop, rounds)` is called first,
/// the interpreter's safepoint and limits), false when the test had stopped the loop; its state
/// is its value.
/// The value a repetition that has ended normally hands over to the consumer that read it to
/// the end. A LOOP's terminal is the state the last round left, or the empty tuple when it has no
/// state. An EACH has no state of its own: its terminal is its space's, a stream's own terminal,
/// the tuple of its components' terminals, or the empty tuple for a counted space. The consumption
/// of a stream space is kept alive until this is asked, so the value can be read before the frame
/// goes back to the pool; nothing here resumes or changes the value.
inline bool endedWithRepetition(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    const camel::runtime::ExecPlan &plan, slot_t &value) {
    using camel::core::rtdata::fromSlot;
    using camel::core::rtdata::toSlot;
    const auto emptyTuple = []() -> slot_t {
        ::Tuple *tuple = ::Tuple::create(0, camel::core::mm::autoSpace());
        tuple->setType(camel::core::type::TupleType::create());
        return toSlot(tuple);
    };
    if (loop.terminalRecord) {
        // The terminal record already holds the terminal of what was delivered, and the rounds it
        // took: a terminal-mode repetition has no source terminal of its own to hand over.
        value = detail::terminalRecordOf(frame, loop)->get<slot_t>(0);
        return true;
    }
    if (loop.join == camel::runtime::ExecLoop::Join::Loop) {
        if (loop.stateCount == 0) {
            value = emptyTuple();
            return true;
        }
        if (detail::loopRunsByRows(plan, loop) && loop.hasCond) {
            // A repetition the rows answer: the round's head moved the last state out of the
            // round's value slot into the condition's state ports, where it stays when the test
            // ends the loop. The terminal is that state: the single value itself, or the tuple of
            // the states the condition's ports hold.
            const size_t k     = loop.stateCount;
            const size_t first = loop.stateCount;
            if (k == 1) {
                value = frame.get<slot_t>(loop.slots[first]);
                return true;
            }
            std::vector<camel::core::type::Type *> members;
            members.reserve(k);
            for (size_t j = 0; j < k; ++j) {
                members.push_back(frame.typeAt<camel::core::type::Type>(loop.slots[first + j]));
            }
            const auto *tupleType = camel::core::type::TupleType::create(members);
            ::Tuple *state        = ::Tuple::create(k, camel::core::mm::autoSpace());
            state->setType(tupleType);
            for (size_t j = 0; j < k; ++j) {
                state->set(j, frame.get<slot_t>(loop.slots[first + j]), tupleType);
            }
            value = toSlot(state);
            return true;
        }
        const camel::runtime::gc_data_idx_t slot =
            loop.roundValueSlot != 0 ? loop.roundValueSlot : loop.stateSlot;
        value = frame.get<slot_t>(slot);
        // A state whose value is `null` is still the state the loop ended with: the terminal of a
        // stateful loop is that state, not whether it has a value.
        return true;
    }
    const camel::core::type::Type *spaceType =
        frame.typeAt<camel::core::type::Type>(loop.iterableSlot);
    uint32_t activation = loop.cursorSlot;
    if (spaceType != nullptr && spaceType->code() == camel::core::type::TypeCode::Tuple) {
        const auto *tupleType = static_cast<const camel::core::type::TupleType *>(spaceType);
        ::Tuple *terminal     = ::Tuple::create(tupleType->size(), camel::core::mm::autoSpace());
        terminal->setType(tupleType);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            const camel::core::type::Type *field = tupleType->typeAt(i);
            slot_t part                          = emptyTuple();
            if (field != nullptr && field->code() == camel::core::type::TypeCode::Stream) {
                const auto *stream = static_cast<const camel::core::type::StreamType *>(field);
                auto *activity =
                    activation != UINT32_MAX
                        ? camel::core::context::FrameActivities::at(&frame, activation++)
                        : nullptr;
                if (activity == nullptr || !activity->endedWith(part)) {
                    const camel::core::type::Type *terminalType = stream->terminalType();
                    if (terminalType == nullptr ||
                        terminalType->code() != camel::core::type::TypeCode::Tuple ||
                        static_cast<const camel::core::type::TupleType *>(terminalType)->size() !=
                            0) {
                        return false;
                    }
                    part = emptyTuple();
                }
            }
            terminal->set(i, part, tupleType);
        }
        value = toSlot(terminal);
        return true;
    }
    if (spaceType != nullptr && spaceType->code() == camel::core::type::TypeCode::Stream) {
        auto *activity = activation != UINT32_MAX
                             ? camel::core::context::FrameActivities::at(&frame, activation)
                             : nullptr;
        if (activity != nullptr && activity->endedWith(value)) {
            return true;
        }
        const auto *stream = static_cast<const camel::core::type::StreamType *>(spaceType);
        const camel::core::type::Type *terminalType = stream->terminalType();
        if (terminalType != nullptr && terminalType->code() == camel::core::type::TypeCode::Tuple &&
            static_cast<const camel::core::type::TupleType *>(terminalType)->size() == 0) {
            value = emptyTuple();
            return true;
        }
        return false;
    }
    value = emptyTuple();
    return true;
}

/// The tape a collecting loop keeps in the collection slot `c` of its value tuple (the loop's
/// value, in `stateSlot`).
CAMEL_ALWAYS_INLINE ::Array *
lastOnlyTapeOf(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t c) {
    auto *value = camel::core::rtdata::fromSlot<::Tuple *>(frame.get<slot_t>(loop.stateSlot));
    ASSERT(value != nullptr, "A collecting loop keeps its value tuple.");
    return camel::core::rtdata::fromSlot<::Array *>(
        value->get<slot_t>(loop.layout.collectionValueIndex(c)));
}

/// The entry the tape of collection slot `c` holds after the last round, made from the state the
/// loop keeps when it leaves: the state component `lastOnlyEntryField[c]` itself when the round's
/// collected value is that component (kind 1), or the tuple of the first `lastOnlyEntryField[c]`
/// components when it is the state tuple the head declares (kind 2). A tuple is made here with the
/// reference the tape's entry needs; the state component's own reference is the state slot's.
CAMEL_ALWAYS_INLINE slot_t lastOnlyEntryOf(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, size_t c,
    bool fromValue = false) {
    const uint8_t kind   = loop.lastOnlyEntryKind[c];
    const uint8_t fields = loop.lastOnlyEntryField[c];
    ::Tuple *value       = nullptr;
    const auto component = [&](size_t f) -> slot_t {
        if (!fromValue) {
            return frame.get<slot_t>(loop.stateSlots[f]);
        }
        if (value == nullptr) {
            value = camel::core::rtdata::fromSlot<::Tuple *>(frame.get<slot_t>(loop.stateSlot));
        }
        return value != nullptr && f < value->size() ? value->template get<slot_t>(f) : NullSlot;
    };
    if (kind == 1) {
        return component(fields);
    }
    ASSERT(loop.valueType != nullptr, "A collecting loop's value names the tape's array type.");
    const auto *arrayType =
        loop.valueType == nullptr || loop.stateCount + c >= loop.valueType->size()
            ? nullptr
            : static_cast<const camel::core::type::ArrayType *>(
                  loop.valueType->typeAt(loop.stateCount + c));
    ASSERT(arrayType != nullptr, "A collecting loop's value holds an array for each collection.");
    if (arrayType == nullptr) {
        return NullSlot;
    }
    const auto *entryType =
        static_cast<const camel::core::type::TupleType *>(arrayType->elemType());
    ::Tuple *entry = ::Tuple::create(fields, camel::core::mm::autoSpace());
    entry->setType(entryType);
    for (size_t f = 0; f < fields && f < loop.stateCount; ++f) {
        entry->set(f, component(f));
    }
    return camel::core::rtdata::toSlot(entry);
}

/// A round of a collecting loop whose state is its components (`stateComponents`) takes no round
/// result: the state is already in its slots. The tape's one cell of a last-only collection is
/// filled here, with the state this round left, and made again when the loop leaves
/// (`lastOnlyEntryOf`); the first round appends it, and a loop that runs no round hands out an
/// empty tape, as every last-only tape is until a round fills its cell.
CAMEL_ALWAYS_INLINE void seedLastOnlyEntries(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    bool tapesInCollectionSlots = false) {
    for (size_t c = 0;
         c < loop.collectionCount && c < camel::runtime::LoopLayout::kMarkedCollections;
         ++c) {
        const uint8_t kind = loop.lastOnlyEntryKind[c];
        if (kind == 0) {
            continue;
        }
        // The rows of a collecting loop whose state is its components keep the tapes in the
        // collection slots until the loop leaves: no value tuple stands between the rounds
        // (`initCollectionTapes`). A loop whose state is one tuple keeps them in the tuple.
        ::Array *tape = tapesInCollectionSlots
                            ? (c < loop.collectionSlotList.size()
                                   ? camel::core::rtdata::fromSlot<::Array *>(
                                         frame.get<slot_t>(loop.collectionSlotList[c]))
                                   : nullptr)
                            : lastOnlyTapeOf(frame, loop, c);
        if (tape == nullptr || tape->size() != 0) {
            continue;
        }
        const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(
            loop.valueType->typeAt(loop.stateCount + c));
        const slot_t entry = lastOnlyEntryOf(frame, loop, c);
        if (entry == NullSlot) {
            continue;
        }
        tape->append(entry, arrayType);
        // The tape holds its own reference to the entry; the tuple's own one is this round's and
        // goes back here. A state component's tape reference is the tape's, not a copy it owns.
        if (kind != 1) {
            camel::core::rtdata::giveBackTracedCount(
                camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(entry));
        }
    }
}

/// The loop has left its rounds: the last round's entry of each deferred last-only collection is
/// made again from the state the exit wrote into the loop's value tuple, and the cell's previous
/// value goes back. A tape nothing filled (a loop with no round) keeps its empty cell and stays
/// empty: the state the loop leaves is its initial state, which no round collected.
CAMEL_ALWAYS_INLINE void writeLastOnlyEntries(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop,
    bool fromValue = false) {
    for (size_t c = 0;
         c < loop.collectionCount && c < camel::runtime::LoopLayout::kMarkedCollections;
         ++c) {
        const uint8_t kind = loop.lastOnlyEntryKind[c];
        if (kind == 0) {
            continue;
        }
        ::Array *tape = lastOnlyTapeOf(frame, loop, c);
        if (tape == nullptr || tape->size() == 0) {
            continue;
        }
        const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(
            loop.valueType->typeAt(loop.stateCount + c));
        const slot_t entry = lastOnlyEntryOf(frame, loop, c, fromValue);
        if (entry == NullSlot) {
            continue;
        }
        tape->set(0, entry, arrayType);
        if (kind != 1) {
            camel::core::rtdata::giveBackTracedCount(
                camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(entry));
        }
    }
}

/// `parallelChains` is the executor's answer to the fork-shared question
/// (`applyRefEntriesAtPosition`): the rows this runs at the loop's leave and at a round's end hold
/// a fork-shared value only when this run's chains are on other threads. The back ends whose chains
/// stay on one thread pass false; the prl chain schedulers pass their answer. `plan` is the plan of
/// the frame's graph version, the one the caller runs the loop under: it borrows the plan from the
/// version's own record (operator_call.h, `planOf`), so a concurrent worker that replaces the
/// graph's plan fact cannot leave this call holding a freed plan, and a round never asks the fact
/// store for the plan. `stateFillElided` is the back end's answer to the state tuple FILL
/// (`ExecPlan::elidedAt`): a back end that skips the FILL passes true and a round skips the row
/// that would give that tuple back (`applyRefEntriesForLoopRound`); one that runs the FILL passes
/// false.
template <typename RoundDone>
inline bool loopEnd(
    camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop, RoundDone &&roundDone,
    const camel::runtime::ExecPlan &plan, bool parallelChains, bool stateFillElided = false) {
    using camel::core::rtdata::fromSlot;
    using camel::core::rtdata::toSlot;
    // A round whose condition, filter or body has no value leaves the activation with the fault:
    // the loop stops at once and its value is a fault, so its readers do not run. The round's
    // results reach the loop node through the gates that hold them (`valueBehindGates` names the
    // node behind a gate), and a fault that took a statement a gate waits on leaves the value
    // behind the gate unfaulted while the loop node that reads the gate has no value. So the
    // loop node is asked the same question a bytecode backend asks of the node before its
    // instruction (fault_propagation.h, `faultGateSkipsNode`): a blocked loop node stops the
    // repetition here as the skipped LEND instruction stops it there. The node that ends the
    // loop is marked here and by its caller (the node gate or the LEND instruction). The loop is
    // left open -- the round count stays what it was -- so the give-back that unwinds the frame
    // (`applyRefEntriesOfOpenLoops`) runs the loop's exit rows once, before the frame goes back
    // to the pool or before the store that keeps it lets it go.
    // The state is read once a round and asked the four questions below: a frame that never
    // faulted has a null state and answers all of them from the one load.
    const auto *graph          = frame.graph();
    auto *faults               = frame.faultState();
    const bool hasFaults       = faults != nullptr && !faults->empty();
    const bool loopNodeBlocked =
        hasFaults && graph != nullptr && loop.position < plan.topo.size() &&
        nodeBlockedByFaultFrom(*graph, &plan, plan.topo[loop.position], faults);
    if (loopNodeBlocked || loopConditionFaultedFrom(faults, loop, &plan) ||
        nodeIsFaultedFrom(faults, loop.filterResultNode) ||
        nodeIsFaultedFrom(faults, loop.bodyResultNode)) {
        if (loop.position < plan.topo.size()) {
            markNodeFaulted(frame, plan.topo[loop.position]);
        }
        // The round count is not written: the loop stays open for the give-back above to run
        // the exit rows of. The normal stop trims the state array and closes stream consumptions;
        // a fault has no state to trim: the frame is giving the activation up, and its release
        // returns all of it. Reading the state array here would read one the aborted round never
        // filled.
        return false;
    }
    const int64_t round = fromSlot<int64_t>(detail::loopScalarSlotGet(frame, loop.roundSlot));
    if (round < 0) {
        // An EACH's space terminal is the terminal of the stream the space consumed, and the
        // consumer of the EACH asks for it after this point (`endedWithRepetition`): the
        // consumption the space opened stays in the frame's table until the EACH's own frame is
        // released, so the value it read is still there. A LOOP's terminal is its state, not its
        // space's, so its input consumption ends with it.
        if (loop.cursorSlot != UINT32_MAX && loop.join == camel::runtime::ExecLoop::Join::Loop) {
            // The consumption this loop opened ends with the loop: what it kept is the frame's no
            // more. A loop a fault abandons never reaches here; its frame gives the whole table
            // back when it goes to the pool. A space written as several sequences opened one per
            // stream component, and every one of them ends here.
            for (uint32_t component = 0; component < loop.cursorCount; ++component) {
                camel::core::context::FrameActivities::close(&frame, loop.cursorSlot + component);
            }
        }
        if (detail::loopRunsByRows(plan, loop) && loop.delivers) {
            // A delivering repetition's value is the recipe its reader pulls, written where the
            // walk meets the repetition: the rows at its own position are the exit rows of that
            // write (`writeRegionRecipe`), so nothing is built or given back here.
            return false;
        }
        if (detail::loopRunsByRows(plan, loop) &&
            loop.join == camel::runtime::ExecLoop::Join::Loop) {
            // The loop is leaving with the state the test stopped it at: the rows of the exit
            // scope build the value. The value tuple is the shell the rows move the counted state
            // and the collection arrays into; its plain members are the words the test saved in
            // the body's state ports (a loop whose state is its components reads them there), or
            // the components themselves. A repetition whose value is its one array has it already.
            const uint32_t exitScope =
                detail::loopRowScope(plan, static_cast<size_t>(&loop - plan.loops.data()), 2);
            const bool collects  = loop.collectionCount != 0;
            const bool arrayOnly = collects && !loop.stateComponents && loop.stateCount == 0 &&
                                   loop.collectionSlotList.empty();
            if (loop.stateComponents) {
                ::Tuple *value = detail::createLoopValueTuple(frame, loop);
                for (size_t j = 0; j < loop.stateCount; ++j) {
                    if (!detail::loopStateCounted(frame, loop, j)) {
                        value->set(j, frame.get<slot_t>(loop.stateSlots[j]));
                    }
                }
            } else if (collects && !arrayOnly) {
                ::Tuple *value          = detail::createLoopValueTuple(frame, loop);
                const size_t statePorts = detail::loopBodyStatePortIndex(frame, loop);
                for (size_t j = 0; j < loop.stateCount; ++j) {
                    if (!detail::loopStateCounted(frame, loop, j)) {
                        value->set(j, frame.get<slot_t>(loop.slots[statePorts + j]));
                    }
                }
            }
            camel::runtime::applySlotRowsAtPosition(plan, &frame, loop.position, exitScope);
            if (loop.stateComponents) {
                // The tape's one cell of a last-only collection is the last round's entry made from
                // this state: the last round's own value the loop leaves with (the entry tuple the
                // round would have made is elided with the round result, exec_plan.cpp
                // `planStateComponents`). A tape no round filled stays empty. The components the
                // count owns were already moved out of their slots by the exit rows above, so the
                // entry is read off the value tuple's state members, where the rows put them.
                writeLastOnlyEntries(frame, loop, /*fromValue=*/true);
            }
            return false;
        }
        if ((loop.join == camel::runtime::ExecLoop::Join::Keep ||
             loop.join == camel::runtime::ExecLoop::Join::Arrived) &&
            !loop.delivers && !loop.terminalRecord && !detail::eachGivesNothing(frame, loop)) {
            // The kept elements were appended a round at a time, so the value's last array has the
            // room the rounds that kept nothing did not use: the same call `filter`'s kernel makes
            // when its rounds are over. An EACH whose value is `void` kept nothing and has no array
            // to trim -- its rounds wrote no value at all -- and one that delivers its rounds as a
            // stream has no array either: its slot holds one round's element at a time, and the
            // consumer's pulls are what read them.
            frame.get<::Array *>(loop.stateSlot)
                ->shrinkToFit(frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot));
        }
        if (loop.join != camel::runtime::ExecLoop::Join::Loop &&
            detail::loopRunsByRows(plan, loop)) {
            // An EACH's value is the array the rows appended the kept rounds to (trimmed above when
            // it kept its room): it has no state to release and no old table to give back.
            return false;
        }
        if (loop.stateComponents) {
            // The body's tuple was not made (the plan elides it): the loop's value is the tuple
            // made when the loop started, brought up to date from the components the last round
            // left (a loop that delivers brought it up to date at that round's end). It is the
            // loop's own value, so it is written where it is.
            const auto shape = detail::loopShapeOf(loop);
            auto *value = fromSlot<::Tuple *>(frame.get<slot_t>(detail::roundValueSlotOf(loop)));
            ASSERT(value != nullptr, "A loop of components has its value tuple.");
            for (size_t j = 0; j < loop.stateCount; ++j) {
                value->set(j, frame.get<slot_t>(loop.stateSlots[j]), shape.valueType);
            }
            // The tape's one cell of a last-only collection is the last round's entry made from
            // this state: the last round's own value the loop leaves with (the entry tuple the
            // round would have made is elided with the round result, exec_plan.cpp
            // `planStateComponents`). A tape no round filled stays empty. The entry is read off
            // the value tuple the loop just brought up to date from the components, the same
            // place the rows path's exit reads it (one reading, not two).
            writeLastOnlyEntries(frame, loop, /*fromValue=*/true);
        }
        // The plan's count is applied at the position of the node that ran; the LOOP node's own
        // position is the one position that runs every round and that no operator covers, and this
        // is the moment it means: the loop is leaving, so what the rounds held a value for comes
        // back (camel/runtime/exec_plan.h, `applyRefEntriesForLoopExit`, the give-back at the loop's exit). The loop's value is final here, which is why
        // this runs after the tuple above was brought up to date.
        detail::releaseLoopStateAtExit(frame, loop);
        camel::runtime::applyRefEntriesForLoopExit(plan, &frame, loop.position, parallelChains);
        return false;
    }
    if (loop.join != camel::runtime::ExecLoop::Join::Loop) {
        // An EACH's round: what the round's result does to the node's value, then the next round.
        // There is no state to hand over. A round whose condition did not hold was jumped over by
        // `loopTest` and the body never ran, so there is no result to join: the condition's verdict
        // is what says which of the two this round was.
        if (detail::loopRunsByRows(plan, loop)) {
            if (detail::eachCondHolds(frame, loop)) {
                // The round's result is what the rows at the round's end install into the value's
                // array: the round's result itself, or the elements of the run it hands out. A
                // round whose condition did not hold installs nothing.
                camel::runtime::applySlotRowsAtPosition(
                    plan,
                    &frame,
                    loop.position,
                    detail::loopRowScope(plan, static_cast<size_t>(&loop - plan.loops.data()), 1));
            }
        } else if (detail::eachCondHolds(frame, loop)) {
            detail::joinEachRound(frame, loop, round);
        }
        detail::loopScalarSlotSet(frame, loop.roundSlot, toSlot(round + 1));
        roundDone(loop, static_cast<size_t>(round + 1));
        if (camel::profile::enabledInline()) [[unlikely]] {
            camel::profile::loopRound(loop.origin);
        }
        // An EACH with a condition would run the condition once more for a round that does not
        // exist: it ends here, as the stop the test writes does (the guard of the first round is
        // ExecLoop::guard).
        if (loop.cursorSlot != UINT32_MAX) {
            // The space is a stream: nothing about the next round is decided here. Its element is
            // one pull, taken where that round starts -- its test, or the guard before its
            // condition -- and the pull that finds nothing is what ends the repetition there.
            // Asking here whether a round is left would end the repetition on this event, and a
            // walk hands a round's value out only when this event says the loop goes on: the last
            // round would be dropped.
            return true;
        }
        if (loop.hasCond && !detail::eachRoundExists(frame, loop, static_cast<size_t>(round + 1))) {
            detail::loopScalarSlotSet(frame, loop.roundSlot, toSlot(int64_t{-1}));
            return loopEnd(frame, loop, roundDone, plan, parallelChains, stateFillElided);
        }
        // The condition's ports name the next round: this is where a round after the first gets
        // them, because it resumes at the condition without running `loopBegin` again.
        detail::bindEachRound(frame, loop, static_cast<size_t>(round + 1), 0, loop.condPortCount);
        return true;
    }
    if (loop.hasFilter &&
        (!loop.hasCond || fromSlot<bool>(frame.get<slot_t>(loop.condResultSlot))) &&
        !fromSlot<bool>(frame.get<slot_t>(loop.filterResultSlot))) {
        // The filter refused this round: no body, no state hand-over, no collected or delivered
        // value, and no position is left for it. The round still advances, and the next one starts
        // at `begin` (the while condition reads the state the round before left).
        detail::loopScalarSlotSet(frame, loop.roundSlot, toSlot(round + 1));
        roundDone(loop, static_cast<size_t>(round + 1));
        if (camel::profile::enabledInline()) [[unlikely]] {
            camel::profile::loopRound(loop.origin);
        }
        if (loop.hasCond) {
            if (detail::loopRunsByRows(plan, loop)) {
                // The refused round left the state in the ports the filter read it in: the words
                // the count does not own are bound for the next round's condition, and the round's
                // head rows take the ones it owns out of their ports.
                detail::bindLoopState(
                    frame,
                    loop,
                    loop.stateCount,
                    loop.stateComponents
                        ? detail::LoopStateSource::Components
                        : (loop.collectionCount != 0 ? detail::LoopStateSource::CondPorts
                                                     : detail::LoopStateSource::Home));
                camel::runtime::applySlotRowsAtPosition(
                    plan,
                    &frame,
                    loop.begin,
                    detail::loopRowScope(plan, static_cast<size_t>(&loop - plan.loops.data()), 1));
            } else {
                detail::bindLoopState(
                    frame,
                    loop,
                    loop.stateCount,
                    detail::LoopStateSource::Home,
                    true);
            }
        }
        return true;
    }
    if (detail::loopRunsByRows(plan, loop)) {
        const size_t loopIndex    = static_cast<size_t>(&loop - plan.loops.data());
        const uint32_t roundScope = detail::loopRowScope(plan, loopIndex, 1);
        const size_t k            = loop.stateCount;
        const bool collects       = loop.collectionCount != 0;
        // A collecting loop's next state is the round's result: its plain words are read from the
        // result tuple before the rows unpack it, and written into the state the rows leave; the
        // ones the count owns are moved by the rows. Every state value of a collecting loop stays
        // in its own body state port between rounds; the loop's own slot is its value.
        std::vector<slot_t> nextPlain;
        if (collects && !loop.stateComponents && k > 0) {
            detail::readLoopNextPlain(frame, loop, nextPlain);
        }
        camel::runtime::applySlotRowsAtPosition(plan, &frame, loop.position, roundScope);
        if (loop.stateComponents) {
            if (loop.delivers) {
                // A delivering loop of components hands its value tuple out as the round's
                // position: the tuple is brought up to date from the components the round left
                // (its members keep their own reference to the counted ones), so the tuple a
                // round hands out is the state that round left.
                const auto shape = detail::loopShapeOf(loop);
                auto *value =
                    fromSlot<::Tuple *>(frame.get<slot_t>(detail::roundValueSlotOf(loop)));
                ASSERT(value != nullptr, "A loop of components has its value tuple.");
                for (size_t j = 0; j < loop.stateCount; ++j) {
                    value->set(j, frame.get<slot_t>(loop.stateSlots[j]), shape.valueType);
                }
            }
            // The state is where the round left it, in the body's component slots: only the tape's
            // one cell of a last-only collection is filled, with that state, and the tape is the
            // array the entry made in its collection slot (the value tuple is the exit's).
            seedLastOnlyEntries(frame, loop, true);
        } else if (collects && k > 0) {
            // The home of a plain word is its port (the condition's when the loop has one, the
            // body's otherwise). The loop's own slot is its value, which is the state and the
            // arrays together, so no plain word goes there.
            const size_t home =
                loop.hasCond ? loop.stateCount : detail::loopBodyStatePortIndex(frame, loop);
            for (size_t j = 0; j < k; ++j) {
                if (!detail::loopStateCounted(frame, loop, j)) {
                    detail::loopPortSet(frame, loop, home + j, nextPlain[j]);
                }
            }
        } else if (
            !collects && k == 1 && loop.bodyResultSlot > 0 &&
            loop.bodyResultSlot != loop.stateSlot && !detail::loopStateCounted(frame, loop, 0)) {
            // One plain state value and no collection: the body's result is the next state.
            frame.set(detail::roundValueSlotOf(loop), frame.get<slot_t>(loop.bodyResultSlot));
        }
        detail::loopScalarSlotSet(frame, loop.roundSlot, toSlot(round + 1));
        roundDone(loop, static_cast<size_t>(round + 1));
        // One round of this loop ended: the step boundary and the per-step numbers of
        // `std::profile` (camel/profile/profile.h). A flag read and an unlikely branch when
        // profiling is off, once a round (enabledInline: a call out of the interpreter here is
        // measurable).
        if (camel::profile::enabledInline()) [[unlikely]] {
            camel::profile::loopRound(loop.origin);
        }
        if (loop.hasCond) {
            // The next round's condition starts at `begin`, where the round's head rows take the
            // state out of its home again: the plain words are bound from the port the round's
            // end put them in, the owned ones are moved by the rows. A collecting loop keeps its
            // state in its ports, where the round just put them.
            detail::bindLoopState(
                frame,
                loop,
                loop.stateCount,
                loop.stateComponents
                    ? detail::LoopStateSource::Components
                    : (loop.collectionCount != 0 ? detail::LoopStateSource::CondPorts
                                                 : detail::LoopStateSource::Home));
            camel::runtime::applySlotRowsAtPosition(plan, &frame, loop.begin, roundScope);
        }
        return true;
    }
    // The state object the round is about to replace stays in the loop-owned table while the
    // state update replaces the slot: the loop still owns its base there, so the settle in
    // `Frame::set` returns the slot's copies only. The handover below replaces the entry with the
    // state the body returned and gives the old base back, unless the body handed the same state
    // back. This is after the filter's refusal: a refused round leaves the state, and its base,
    // alone.
    auto *oldState = detail::loopStateOnHandover(frame, loop);
    const bool streamStateHandover =
        loop.iterates && loop.cursorSlot != UINT32_MAX &&
        loop.join == camel::runtime::ExecLoop::Join::Loop && !loop.stateComponents &&
        loop.stateCount > 0 && !loop.terminalRecord &&
        loop.bodyResultSlot == loop.slots[loop.stateCount + (loop.hasCond ? loop.stateCount : 0)];
    if (loop.terminalRecord) {
        // The body's result slot is already the state storage (`roundValueSlot`): the next round
        // reads its state from there. Nothing is collected -- a terminal record has no delivery
        // sequence -- so the round only updates the record with the state it left and the position
        // it delivered.
        detail::noteLoopTerminalRound(frame, loop);
    } else if (!loop.stateComponents) {
        detail::LoopFrameHost host{frame, loop};
        if (loop.collectionCount == 0) [[likely]] {
            // A loop that collects nothing: the next state is what the body returned, and
            // takeLoopRound would only have done this (loop_driver.h). Spelled out here because
            // the call is measurable a round in the shapes that do not keep the state as its
            // components (one value of state, or a tuple the plan could not elide).
            host.setStateValue(frame.get<slot_t>(loop.bodyResultSlot));
        } else if (loop.delivers && loop.handsOutARun) {
            // A loop that delivers a stream and whose round hands out a run does not collect the
            // run: its body result (the states and the run after them) is the round's value, and
            // the producer hands the run's elements out before the next round. The state values
            // are read back out of the same tuple by the next round's binding.
            host.setStateValue(frame.get<slot_t>(loop.bodyResultSlot));
        } else {
            takeLoopRound(detail::loopShapeOf(loop), host, frame.get<slot_t>(loop.bodyResultSlot));
        }
    } else {
        // A loop whose state is its components: the state is where the round left it. A loop that
        // delivers its rounds as a stream hands that state out as the round's position: the one
        // value tuple the loop keeps is brought up to date from the components, so the tuple a
        // round hands out is the state that round left and no tuple is made a round. A collecting
        // loop's tape fills its one cell of a last-only collection only; the cell is made again
        // when the loop leaves (`writeLastOnlyEntries`), from the state the exit writes into the
        // loop's value tuple.
        if (loop.delivers) {
            const auto shape = detail::loopShapeOf(loop);
            auto *value = fromSlot<::Tuple *>(frame.get<slot_t>(detail::roundValueSlotOf(loop)));
            ASSERT(value != nullptr, "A loop of components has its value tuple.");
            for (size_t j = 0; j < loop.stateCount; ++j) {
                value->set(j, frame.get<slot_t>(loop.stateSlots[j]), shape.valueType);
            }
        }
        seedLastOnlyEntries(frame, loop);
    }
    if (streamStateHandover) {
        detail::ownStreamStateAtHandover(frame, loop, oldState);
    }
    detail::settleLoopStateAfterHandover(frame, loop, oldState);
    // A loop whose state is its components replaced the state the round was given: the component
    // a round's producer puts into a state slot settles the one that slot held where it replaces
    // it (Frame::set, `settleReplacedCountedValue`), so the next round's Retain row finds the tail
    // empty and adds only its own copy.
    camel::runtime::applyRefEntriesForLoopRound(
        plan,
        &frame,
        loop,
        parallelChains,
        stateFillElided,
        streamStateHandover ? nullptr : oldState);
    detail::loopScalarSlotSet(frame, loop.roundSlot, toSlot(round + 1));
    roundDone(loop, static_cast<size_t>(round + 1));
    // One round of this loop ended: the step boundary and the per-step numbers of `std::profile`
    // (camel/profile/profile.h). A flag read and an unlikely branch when profiling is off, once
    // a round (enabledInline: a call out of the interpreter here is measurable).
    if (camel::profile::enabledInline()) [[unlikely]] {
        camel::profile::loopRound(loop.origin);
    }
    if (loop.hasCond) {
        detail::bindLoopState(frame, loop, loop.stateCount, detail::LoopStateSource::Home, true);
    }
    return true;
}

/// The `roundDone` of an interpreter whose rounds end in `safepoint()`: a memory limit hit there by
/// a loop that collects is reported at the loop (loop_driver.h, takeLoopRound).
template <typename Safepoint> inline auto loopRoundSafepoint(Safepoint &&safepoint) {
    return [safepoint =
                std::forward<Safepoint>(safepoint)](const camel::runtime::ExecLoop &loop, size_t) {
        try {
            safepoint();
        } catch (const camel::core::mm::MemoryExhausted &e) {
            if (loop.collectionCount == 0) {
                throw;
            }
            throw e.during("collecting the values a loop produces each round", loop.origin);
        }
    };
}

/// What stepLoops asks the interpreter to do.
inline constexpr size_t kNoLoopJump = SIZE_MAX;
/// The loop whose round the interpreter resumes at the start of: its `Begin` is not run again.
inline constexpr uint32_t kNoLoop = UINT32_MAX;

/**
 * Runs the events of the loops of `plan` at topo index `at`, in `frame`. Returns the topo index
 * the interpreter goes on at, or kNoLoopJump to run the node at `at`. When a loop ends a round
 * and the interpreter goes back to the start of it, `resumed` is that loop and the interpreter
 * passes it back for the first position it runs: the loop is not started again.
 * `roundDone(loop, rounds)` is called when a round ended and the next starts (the interpreter's
 * safepoint and limits). `stateFillElided` is the interpreter's answer to the state tuple FILL
 * (`loopEnd`): an interpreter that skips the FILL passes true.
 */
template <typename RoundDone>
inline size_t stepLoops(
    const camel::runtime::ExecPlan &plan, size_t at, camel::core::context::Frame &frame,
    uint32_t &resumed, RoundDone &&roundDone, bool *pending, bool parallelChains,
    bool stateFillElided = false) {
    using camel::runtime::ExecLoopEvent;
    const uint32_t resumedHere = resumed;
    resumed                    = kNoLoop;
    for (const uint32_t code : plan.loopEventsAt(at)) {
        const uint32_t index                 = camel::runtime::execLoopIndexOf(code);
        const camel::runtime::ExecLoop &loop = plan.loops[index];
        const auto event                     = camel::runtime::execLoopEventOf(code);
        // The guard of an EACH with a condition (ExecLoop::guard) tests the round the repetition
        // resumes at: a round after the first is found missing where the one before it ends
        // (loopEnd) when the space is counted, and the ports a condition reads are bound there. A
        // space that is pulled has neither: its element exists only when the round asks for one,
        // and the guard's test is what asks -- so the guard is not passed over for such a
        // repetition, or the round would run on the element of the round before it.
        if (loop.guard && resumedHere != kNoLoop && plan.loops[resumedHere].guardIndex == index &&
            plan.loops[resumedHere].cursorSlot == UINT32_MAX) {
            continue;
        }
        // Going back to the start of a round of a loop is not starting or testing the loops
        // around it, which are in the middle of a round; those inside it start again.
        if (resumedHere != kNoLoop && event != ExecLoopEvent::End &&
            loop.position > plan.loops[resumedHere].position) {
            continue;
        }
        switch (event) {
        case ExecLoopEvent::Begin:
            if (index != resumedHere) {
                // A guard test that answered Pending is asked again at the same node with the
                // guard as the resumed record: the repetition itself was already started before
                // the guard's first pull, so its Begin is not run a second time.
                const bool guardRetry = resumedHere != kNoLoop && plan.loops[resumedHere].guard &&
                                        plan.loops[index].guardIndex == resumedHere;
                // The loop's own inputs (the iterable and the state) have no value: no round of
                // this loop can run. Mark the whole construct and go on after it; its value is a
                // fault, and its readers are gated. Skipping the End as well leaves nothing open
                // to close, because the loop never started.
                if (const auto *graph = frame.graph(); graph != nullptr) {
                    const camel::runtime::gc_node_ref_t loopNode = plan.topo[loop.position];
                    if (nodeBlockedByFault(frame, *graph, &plan, loopNode)) {
                        for (uint32_t pos = loop.begin; pos <= loop.position; ++pos) {
                            markNodeFaulted(frame, plan.topo[pos]);
                        }
                        return static_cast<size_t>(loop.position) + 1;
                    }
                }
                if (!guardRetry) {
                    loopBegin(frame, loop, plan);
                }
            }
            break;
        case ExecLoopEvent::Test: {
            bool testPending = false;
            if (loopTest(frame, loop, plan, &testPending) && loop.position != at) {
                if (testPending) {
                    // The test is still at the same node and the loop is already started: the
                    // interpreter answers Blocked and asks this same test again.
                    if (pending != nullptr) {
                        *pending = true;
                    }
                    resumed = index;
                    return kNoLoopJump;
                }
                return loop.position;
            }
            break;
        }
        case ExecLoopEvent::Filter:
            if (loopFilter(frame, loop, plan) && loop.position != at) {
                return loop.position;
            }
            break;
        case ExecLoopEvent::End:
            if (loopEnd(frame, loop, roundDone, plan, parallelChains, stateFillElided)) {
                resumed = index;
                return loop.begin;
            }
            break;
        }
    }
    return kNoLoopJump;
}

} // namespace camel::execute
