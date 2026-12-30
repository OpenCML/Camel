// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The rounds of a LOOP node, once for every interpreter (
 * docs/internals/exec-relation.cn.md 5): the order of a round, the layout of the ports a round
 * binds, the state (a value, a k-tuple, or — when the loop collects — a tuple of the state and one
 * array per collection slot), and what ends the loop are the loop's (design principles 4.3,
 * camel/core/loop_kind.h), not an interpreter's. NodeVM, FastVM's native loop and the macro
 * evaluator each supply only the services below, so a change of the rules (more things to iterate
 * over than arrays, how a collected value is kept) is made here.
 *
 * Each round: the condition first (a `while` or a `for … while`), then the next element (a `for`),
 * then the body, whose result is the next state and — when the loop collects — one value per
 * collection slot. Collection appends to an array the loop owns, so it is O(1) amortized per
 * round: arrays grow geometrically, never by copying the whole tape. The arrays live in the
 * loop's value tuple, which the interpreter roots in the node's slot, so the collector traces
 * them like any array of their element type.
 *
 * The header-only template keeps the loop as fast as the three copies were: the services are
 * inlined.
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/array_handoff.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/utils/assert.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace camel::execute {

/// The array a `for` iterates, held to the first dimension it needs: a sequence whose declared
/// type is an array but whose value has no dimension is refused where the loop reads it
/// (docs/internals/exec-relation.cn.md 5a; docs/reference/repetition.cn.md 2.1, "A rank-0 array has
/// no first dimension and is not a sequence").
///
/// Two values have no dimension and both arrive here. A value with no dimension is the element
/// itself, not an array, so
/// the slot of an array-typed position may hold no array at all (`array == nullptr`). And the round
/// an array of open rank hands over is the array of no dimension holding its element
/// (loopRoundValue), which is an array object of rank 0 whose first extent is absent as well.
/// Neither has a first dimension to take elements from, so neither is a sequence: both are refused
/// rather than taken as a loop of no round at all. `origin` is the LOOP node's source position, so
/// the fault is reported at the `for` that reads the sequence and not at the node the interpreter
/// happened to be at (a fault raised between two nodes has no position of its own).
inline void requireFirstDimension(::Array *array, uint64_t origin = 0) {
    if (array != nullptr && array->rank() != 0) {
        return;
    }
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"a value with no dimension has no first dimension to iterate over"},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(origin)});
}

/// What a loop does, as the interpreters need it.
struct LoopShape {
    camel::runtime::GCGraph *cond = nullptr; // while, for … while; nullptr for `for`
    camel::runtime::GCGraph *body = nullptr;
    bool iterates                 = false; // for, for … while: one element a round
    /// k = the state values, s = the typed values the body produces for the loop to collect each
    /// round (0 normally), and where each sits in the value and in the body's result. The plan's
    /// record carries the same layout (camel::runtime::LoopLayout), so no interpreter adds the
    /// offset itself.
    camel::runtime::LoopLayout layout{1, 0};
    /// Whether a round hands out a run rather than one value (`...` where the body's value goes),
    /// as the plan's record answers it: `ExecLoop::handsOutARun` is read once where the plan is
    /// built, from the kind of exit the body region records (`GCRegionExit`), and `takeLoopRound`
    /// reads it here instead of asking the graph again on every round. False for an EACH, which
    /// collects nothing and has no round to join.
    bool handsOutARun = false;
    /// The loop's value tuple when it wraps its state (k > 1 or it collects): the k state values,
    /// then one array per collection slot. nullptr when the value is the state itself (k == 1,
    /// no collection). LoopView::valueType() is the same type.
    const camel::core::type::TupleType *valueType = nullptr;
    /// The source origin of the LOOP node: a memory exhausted while the loop collects is told at
    /// the loop.
    uint64_t origin = 0;
    /// Bit j set when the loop takes the first value of state j over instead of making a second
    /// name of it (`ExecLoop::handedStates`, decided where the plan is built): the value is the one
    /// this graph's own update made, with no other reader, so no share is made at the entry.
    uint32_t handedStates = 0;
    /// Bit j set when the entry copies state j (`ExecLoop::entryCopyStates`): the plan answers the
    /// state in place, the loop does not take its first value over, and the graph does not already
    /// copy that value in front of the loop. A state the plan replaces each round, or one the graph
    /// already copies, starts as a name and makes no entry copy.
    uint32_t entryCopyStates = 0;
    /// Bit j set when state j's round may hand the state's own object back as the round's result
    /// (`ExecLoop::ownStateRounds`, the plan's answer copied here): the plan answers the state in
    /// place, or the round hands the state's value back as its own port, or the plan cannot answer
    /// it. Only such a state keeps its own reference when the round hands it back as the object it
    /// already holds (`takeLoopRound`).
    uint32_t ownStateRounds = 0;
    /// The loop's node value is the terminal record `(terminal, rounds)`, not its state and
    /// collection (ExecLoop::terminalRecord). Its body result's collection components are the
    /// values a round collects, not the arrays of a non-terminal collecting loop's value.
    bool terminalRecord = false;
    /// Who returns the own reference of the round's result (`ExecLoop::roundReturn`, the plan's
    /// one answer, copied here): `Handover` is the only cell where the handover returns the round
    /// result itself; where the plan's rows return it or the loop-owned state table does, the
    /// handover leaves it. A driver with no plan rows (docs' round driver, MIR's) leaves the
    /// default `Each` and keeps the old handover release: it runs no rows at all.
    camel::runtime::ExecLoop::RoundReturn roundReturn = camel::runtime::ExecLoop::RoundReturn::Each;

    bool valueIsTuple() const { return layout.stateCount > 1 || layout.collectionCount != 0; }
    bool collecting() const { return layout.collectionCount != 0; }
};

/// The j-th value of a running state: the state itself for k = 1 without collection, the tuple's
/// component otherwise. The layout lives here so no interpreter re-derives it.
inline slot_t loopStateComponent(const LoopShape &shape, slot_t value, size_t j) {
    if (!shape.valueIsTuple()) {
        ASSERT(j == 0, "A loop without a value tuple has one state value.");
        return value;
    }
    return camel::core::rtdata::fromSlot<::Tuple *>(value)->get<slot_t>(j);
}

/// Binds the ports of a round of `target` (the condition or the body): the element (when the
/// graph takes one), the k values of the state, then the captures. `stateAt(j)` is the j-th value
/// of the state and `captureAt(c)` the c-th captured value, both read when the round starts.
template <typename StateAt, typename CaptureAt>
inline void bindLoopRound(
    camel::core::context::Frame *frame, camel::runtime::GCGraph *target, size_t stateCount,
    const slot_t *element, size_t captureCount, StateAt &&stateAt, CaptureAt &&captureAt) {
    const auto norm = target->normPorts();
    size_t port     = 0;
    if (element != nullptr) {
        frame->set(target->node(norm[port++])->dataIndex, *element);
    }
    for (size_t j = 0; j < stateCount; ++j) {
        frame->set(target->node(norm[port + j])->dataIndex, stateAt(j));
    }
    const auto with = target->withPorts();
    for (size_t c = 0; c < captureCount; ++c) {
        frame->set(target->node(with[c])->dataIndex, captureAt(c));
    }
}

/**
 * The value one round of a `for` hands over, in the form the round's declared type says: what a
 * value is at run time follows the type it is declared with, and a round's port is declared with
 * what the first dimension gives.
 *
 * `Array::firstDimensionElement` is that declaration (design principles 7.4): the element itself
 * for a rank-1 array, the row one dimension fewer above it, and — a rank nobody fixed leaving one
 * dimension fewer an open rank too — the same open-rank array when the rank is open
 * (ArrayType::firstDimensionElement). The declaration cannot depend on the runtime rank, so the
 * readings differ for exactly one shape, deliberately:
 *
 *  - a rank-1 array (`f32[]`) declares the element, `f32`: "one dimension fewer" reaches the
 *    element while the program is compiled, and a scalar is not a rank-0 array;
 *  - an array whose rank is open (`f32[..]`, the spelling a tensor parameter uses) declares that
 *    array, so `for v in x` declares `v: f32[..]`; a round of a value whose rank turns out to be 1
 *    is the array of no dimension holding the element — the sub-tensor one dimension fewer,
 *    sharing the element's data as a row does (Array::view).
 *
 * A value with no dimension stays an array for a reader whose declared type says an array, as it
 * does for a result read by one (the tensor module's wrap), and a reader of an array-typed slot
 * takes a pointer there (tensorArg); handing the element itself over would leave the slot holding
 * the element's bits where its declared type promises a pointer.
 *
 * The rounds are the same on every back end, so this rule lives here with the rest of the round's
 * rules, and every executor asks it (loop_frame.h's loopTest, driveLoopRounds).
 */
inline slot_t loopRoundValue(
    ::Array *array, uint64_t round, const camel::core::type::Type *elementType) {
    // A rank-1 array of slots (or of one-slot scalars) gives its element by one load; the other
    // shapes of array take the general reading.
    const slot_t element =
        array->rank() == 1 && array->elementRead() == ::Array::ElementRead::Direct
            ? array->readElement<::Array::ElementRead::Direct>(round)
            : array->firstDimensionElement(round);
    // An array whose elements are arrays (`f32[][]`, `f32[][..]`): what the first dimension gives
    // is the inner array, which is already the array the round's declared type says.
    const camel::core::type::Type *elementOfElement = array->elemType();
    const bool elementIsAnArray =
        elementOfElement != nullptr &&
        elementOfElement->code() == camel::core::type::TypeCode::Array;
    if (elementType == nullptr || elementType->code() != camel::core::type::TypeCode::Array ||
        array->rank() > 1 || elementIsAnArray) {
        // The declared type is the element itself (a rank-1 array's `f32`, an interval's integer),
        // the first dimension gave the row of a higher-rank array (already an array), or the
        // element is an array: the value the first dimension gives is the round's value.
        return element;
    }
    if (array->isCompact()) {
        // The sub-tensor one dimension fewer of a rank-1 array holds the same element, so it
        // shares the data as a row does (arrays are immutable values, and a view is how a reader
        // of the type reads one).
        return camel::core::rtdata::toSlot(Array::view(array, std::span<const int64_t>(), round));
    }
    // An array of references: the round is a copy of the one element, as a row of such an array is
    // a copy of its run of slots.
    const camel::core::type::ArrayType *boxType =
        elementOfElement != nullptr
            ? camel::core::type::ArrayType::create(
                  const_cast<camel::core::type::Type *>(elementOfElement))
            : static_cast<const camel::core::type::ArrayType *>(elementType);
    ::Array *box = ::Array::create(camel::core::mm::autoSpace(), boxType, std::span<const int64_t>());
    box->setSlot(0, element, static_cast<const camel::core::type::ArrayType *>(elementType));
    return camel::core::rtdata::toSlot(box);
}

namespace detail {

/// A fresh empty array for a collection slot. Its element type is in the loop's value type,
/// through which the collector traces it; the typed factory keeps a numeric tape compact.
inline ::Array *newCollectionArray(const camel::core::type::ArrayType *arrayType) {
    return ::Array::create(camel::core::mm::autoSpace(), arrayType, 0);
}

/// The value one round's tape entry holds. A round's array is the array the next round grows, and
/// the round's value is a prefix of it: the tape keeps a view over the same block, sized to the
/// array as this round left it, so an entry costs a view and not a copy of every element the array
/// has grown so far. The view reads its bytes through the block (`Array::dataAt`), so it keeps
/// reading the round's elements when a later round grows the array past them. An array of
/// references is not pure data and cannot be viewed (`Array::view`); such a round's entry is the
/// value, and its append copies as before.
///
/// `ownsEntry` says whether the entry is a view this call made: the view's own reference (the one
/// `Array::view` creates) is the caller's to give back once the tape holds its own, since the tape
/// retains what it stores and the round's tuple field gives back only the round's value. Without
/// that give-back every round left one reference on its view, and a tape that rewrites its one
/// cell (lastOnly) freed none of the views it replaced.
inline slot_t tapeEntryOf(slot_t value, const camel::core::type::Type *valueType, bool &ownsEntry) {
    ownsEntry = false;
    // A slot carries no type of its own (`slot_t` is the same width for a number and a pointer), so
    // the type is what says whether the value is an array: a number read as a pointer is not one.
    if (valueType == nullptr || valueType->code() != camel::core::type::TypeCode::Array) {
        return value;
    }
    ::Array *array = camel::core::rtdata::fromSlot<::Array *>(value);
    if (array == nullptr || !array->isCompact()) {
        return value;
    }
    const std::span<const int64_t> extents(array->shape(), array->rank());
    ownsEntry = true;
    return camel::core::rtdata::toSlot(::Array::view(array, extents));
}

/// The first value of a bare state slot (k = 1, no collection), handed over as the loop's own
/// name for it: the slot holds the value itself, so a value another name already holds gets one
/// more holder (`retainArrayForSecondName`). A state that goes into a tuple does not take a name
/// here: the tuple's field holds it, and the field's `set` adds the one count for that name. A
/// value in the static area always has another reader -- the program reads it again the next time
/// it evaluates the loop's site -- so the first in-place writer over it copies it first, and after
/// that every round asks the array itself whether it can write in place
/// (`Array::writableInPlace`, design: docs/design/values/semantics.cn.md 2).
inline slot_t sharedStateValue(slot_t value, const camel::core::type::Type *valueType) {
    if (valueType == nullptr || valueType->code() != camel::core::type::TypeCode::Array) {
        return value;
    }
    return camel::core::rtdata::retainArrayForSecondName(valueType->code(), value);
}

/// The value a bare state slot starts from, as the loop's own: an array the loop takes over is
/// handed on as it is (no second name, so the first round that writes it in place writes the
/// array it was given), and any other value is a name of the value its other name holds.
inline slot_t startStateValue(
    const LoopShape &shape, size_t j, slot_t value, const camel::core::type::Type *valueType) {
    if (j < 32 && (shape.handedStates & (static_cast<uint32_t>(1u) << j)) != 0) {
        return value;
    }
    return sharedStateValue(value, valueType);
}

} // namespace detail

/// Makes the first state of a loop, through `host` (initialState, stateType, setStateValue): the
/// value when k = 1 without collection, a k-tuple if not, and, when the loop collects, the tuple of
/// the state and one empty array per collection slot.
template <typename Host> inline void startLoopState(const LoopShape &shape, Host &host) {
    const size_t k = shape.layout.stateCount;
    if (!shape.collecting()) {
        // A loop without state has no initial state to write. The value of a loop that hands out
        // `()` is the loop's own value and is written where the loop's value is set at its exit;
        // writing an empty tuple here would put it into the body result slot, whose declared type
        // is what the body returns.
        if (k == 0) {
            return;
        }
        if (k == 1) {
            // A bare state value has no value tuple (`shape.valueType` is null), so the host names
            // the type of the slot the first value comes from: without it `sharedStateValue` cannot
            // tell that the value is an array and the state's name would take no holder.
            host.setStateValue(
                detail::startStateValue(shape, 0, host.initialState(0), host.stateType(0)));
        } else {
            ::Tuple *state = ::Tuple::create(k, camel::core::mm::autoSpace());
            for (size_t j = 0; j < k; ++j) {
                // The tuple's field is the state's name for the value: `set` adds that one count,
                // so the value is not counted again here.
                state->set(j, host.initialState(j), shape.valueType);
            }
            host.setStateValue(camel::core::rtdata::toSlot(state));
        }
        return;
    }
    // A collecting loop's state is (state_0 ... state_{k-1}, tape_0 ... tape_{s-1}) and stays in
    // that one tuple: the tapes are appended to, never copied.
    ASSERT(
        shape.valueType != nullptr && shape.valueType->size() == shape.layout.valueComponentCount(),
        "A collecting loop's value type does not have its k + s components.");
    ::Tuple *work =
        ::Tuple::create(shape.layout.valueComponentCount(), camel::core::mm::autoSpace());
    for (size_t j = 0; j < k; ++j) {
        const camel::core::type::Type *stateType =
            shape.valueType == nullptr ? nullptr : shape.valueType->typeAt(j);
        const bool copiesAtEntry =
            j < 32 && (shape.entryCopyStates & (static_cast<uint32_t>(1u) << j)) != 0;
        if (copiesAtEntry && stateType != nullptr &&
            stateType->code() == camel::core::type::TypeCode::Array) {
            // An array state the plan writes in place, whose first value is neither the loop's own
            // nor a copy the graph already made (a literal, or another name's array): the entry
            // copies it once, so the rounds write the loop's own array and the literal or the other
            // name keeps its value. A state the plan replaces each round, or one the graph already
            // copies in front of the loop, is not copied here: its entry only records the field's
            // holder (`set`), and the array's own count or the graph's copy decides at that round's
            // write. That is what the plan's row says, not "every array state".
            auto *array = camel::core::rtdata::fromSlot<::Array *>(host.initialState(j));
            if (array != nullptr) {
                ::Array *own = static_cast<::Array *>(array->clone(
                    camel::core::mm::autoSpace(),
                    static_cast<const camel::core::type::ArrayType *>(stateType),
                    /* copyContents= */ true));
                work->set(j, camel::core::rtdata::toSlot(own), shape.valueType);
                own->releaseCount();
                continue;
            }
        }
        // The tuple's field is the state's name for the value: `set` adds that one count, so the
        // value is not counted again here.
        work->set(j, host.initialState(j), shape.valueType);
    }
    for (size_t c = 0; c < shape.layout.collectionCount; ++c) {
        const size_t index                 = shape.layout.collectionValueIndex(c);
        camel::core::type::Type *component = shape.valueType->typeAt(index);
        // In a terminal-record loop the body result's collection component is the value a round
        // collects, not an array (ExecLoop::terminalRecord); the initial tape is an empty array of
        // that element type. A collecting loop's own value still names the array itself.
        const auto *arrayType = shape.terminalRecord
                                    ? camel::core::type::ArrayType::create(component)
                                    : static_cast<const camel::core::type::ArrayType *>(component);
        if (shape.terminalRecord) {
            // The body result's component type is the collected element, not an array; store the
            // empty initial tape as its own value rather than materialising it through that type.
            work->set(index, detail::newCollectionArray(arrayType));
        } else {
            const bool lastOnly = c < camel::runtime::LoopLayout::kMarkedCollections &&
                                  ((shape.layout.lastOnlyCollections >> c) & 1u) != 0;
            // A last-only tape keeps one cell (`lastOnlyCollections`), and the tape is empty until
            // the first round. An array made at size 0 has no inline capacity, so its first append
            // would allocate a block for that one cell; making it at size 1 and then emptying it
            // puts the cell in the array's inline storage, where the last-only round writes it with
            // no block at all. The size is zero here as every empty tape's is, so a loop that runs
            // no round still hands out an empty array.
            ::Array *collection = lastOnly
                                      ? ::Array::create(camel::core::mm::autoSpace(), arrayType, 1)
                                      : detail::newCollectionArray(arrayType);
            if (lastOnly) {
                collection->resize(0, arrayType);
            }
            // The tuple retains the reference it holds; the creator hands its own one back, so the
            // tape has one holder (the tuple) instead of a creator count nothing ever returns.
            work->set(index, collection, shape.valueType);
            collection->releaseCount();
        }
    }
    host.setStateValue(camel::core::rtdata::toSlot(work));
}

/// Takes `result`, what the body returned for a round, as the next state (and appends the values
/// it collected to the tapes).
template <typename Host>
inline void takeLoopRound(const LoopShape &shape, Host &host, slot_t result) {
    if (!shape.collecting()) {
        host.setStateValue(result);
        return;
    }
    const size_t k = shape.layout.stateCount;
    // Whether a round hands out a run (`...` where the body's value goes) is the plan's answer,
    // read once where the plan was built (the kind of exit the body region records, `GCRegionExit`)
    // and kept in the record this shape was made from: a round is the hot path, and the fact does
    // not change from one round to the next.
    const bool handsOutARun = shape.handsOutARun;
    // Growing a tape is the loop's allocation. A memory exhaustion anywhere in the rounds is
    // reported at the loop rather than as a bare pass failure: the tapes are the only values a
    // collecting loop keeps across rounds, so the loop is what outgrew the limit (the GC may
    // notice it at a safepoint between rounds, not at the append that made it grow).
    try {
        auto *produced       = camel::core::rtdata::fromSlot<::Tuple *>(result);
        auto *state          = camel::core::rtdata::fromSlot<::Tuple *>(host.stateValue());
        for (size_t j = 0; j < k; ++j) {
            const size_t index = shape.layout.stateValueIndex(j);
            const slot_t next =
                produced->template get<slot_t>(shape.layout.bodyStateResultIndex(j));
            const slot_t was = state->template get<slot_t>(index);
            state->set(index, next, shape.valueType);
            // A round that hands the state back as the object the state already holds may have
            // given the value's reference to its result: the plan's `ownStateRounds` says which
            // states those are (an array state the plan answers in place, or one the round hands
            // back as its own port, or one the plan cannot read). The state's old slot was not
            // replaced then, so the state keeps its own reference here; the result tuple is
            // returned after this, and without the state's reference that return would drop the
            // last hold on the value the next round reads. A state whose value the round copies,
            // or one that is not an array, gets the result's reference from the round itself: a
            // second reference kept here would outlive the round.
            if (was == next && j < 32 && ((shape.ownStateRounds >> j) & 1u) != 0) {
                const auto *fieldType = shape.valueType->typeAt(index);
                auto *value = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(next);
                if (value != nullptr && fieldType != nullptr &&
                    camel::core::type::isGCTraced(fieldType->code())) {
                    state->retainChild(value, fieldType);
                }
            }
        }
        for (size_t c = 0; c < shape.layout.collectionCount; ++c) {
            // The masks speak about the first `kMarkedCollections` slots and nothing else: a loop
            // with more of them is not marked at all, so a slot at or above that number has no bit.
            if (c < camel::runtime::LoopLayout::kMarkedCollections &&
                ((shape.layout.unreadCollections >> c) & 1u) != 0) {
                // Nothing reads this slot's value, so the rounds are not stored: the loop hands out
                // the empty array it started the slot with and pays no growth for it
                // (`LoopLayout::unreadCollections`, `ExecPlan`).
                continue;
            }
            const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(
                shape.valueType->typeAt(shape.layout.collectionValueIndex(c)));
            auto *array = state->template get<::Array *>(shape.layout.collectionValueIndex(c));
            const slot_t roundValue =
                produced->get<slot_t>(shape.layout.bodyCollectionResultIndex(c));
            if (c < camel::runtime::LoopLayout::kMarkedCollections &&
                ((shape.layout.lastOnlyCollections >> c) & 1u) != 0) {
                // Every reader of this slot can be answered by one cell -- it asks whether the slot
                // is empty, or reads its last element -- so one cell answers for the rounds: the
                // slot holds the last round's entry and keeps nothing before it. The first round
                // appends, and every round after it writes that one place
                // (`LoopLayout::lastOnlyCollections`, `ExecPlan`). The entry is the one the rounds'
                // tape holds for that round (`tapeEntryOf`): a compact array's entry is a view of
                // the array, so the round's value does not get a second name here and the next
                // round's append still finds the state's value alone (`Array::appendableInPlace`).
                // A round that hands out a run is not marked: one cell would have to be the run's
                // last element, which this path does not compute.
                bool ownsEntry = false;
                const slot_t entry =
                    detail::tapeEntryOf(roundValue, arrayType->elemType(), ownsEntry);
                if (array->size() == 0) {
                    array->append(entry, arrayType);
                } else {
                    array->set(0, entry, arrayType);
                }
                // The tape holds its own reference to the entry; the view's own one is this
                // round's and goes back here (a view the tape replaced had none to keep it).
                if (ownsEntry) {
                    camel::core::rtdata::giveBackTracedCount(
                        camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(entry));
                }
                continue;
            }
            if (handsOutARun) {
                // A round that hands out a run (`...` where the body's value goes) adds the whole
                // run to the collection: each element of it is appended, so the copy a round costs
                // is the elements it handed out and the cost stays O(1) an element. A run that is
                // not an array is the stream side's, which this path does not take: the plan says
                // the exit hands out a run only for the array path it was built for.
                auto *run = camel::core::rtdata::fromSlot<::Array *>(roundValue);
                for (size_t i = 0; i < run->size(); ++i) {
                    array->append(run->get<slot_t>(i), arrayType);
                }
            } else {
                // The round's value is the array as this round left it -- the array the next round
                // grows -- so the entry is a prefix view of it (`tapeEntryOf`), not the value: the
                // tape holds the rounds' prefixes of one storage instead of one copy per round.
                bool ownsEntry = false;
                const slot_t entry =
                    detail::tapeEntryOf(roundValue, arrayType->elemType(), ownsEntry);
                array->append(entry, arrayType);
                if (ownsEntry) {
                    camel::core::rtdata::giveBackTracedCount(
                        camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(entry));
                }
            }
        }
        // The round's result tuple is the loop's own value for the round: its components are now
        // held by the state and the collection tapes, so the base the body handed the loop comes
        // back once per round (design `values-and-memory` 3, the loop's state is handed over round
        // by round). A terminal record keeps its result as its storage and does not come through
        // here. Who returns that base is the plan's answer (`LoopShape::roundReturn`,
        // `ExecLoop::roundReturn`): where the plan's rows return it (or the loop-owned state table
        // does), the give-back row at the LOOP node's position is that reference's one return and
        // this handover leaves it; for the `Handover` cell and for a driver with no plan rows
        // (`Each`, its default), which runs no rows at all, the handover returns the base.
        if (produced != nullptr) {
            // Give the fields back where their values are stored now, before releasing the tuple:
            // the state holds the state components and the collection tapes hold the collected
            // ones, so a field that still counts its value is a holder this round no longer has.
            // A collector that releases at zero drops those references with the tuple below;
            // mark-sweep keeps a dead tuple's fields counted until the sweep, and a round's result
            // left behind would keep the state it handed over counted -- the next round's write
            // would find the state with a second holder and copy instead of writing in place.
            // Emptying the fields first means the release (or the sweep) has nothing left to drop,
            // and both collectors leave the state alone after the round.
            for (size_t f = 0; f < produced->size(); ++f) {
                produced->set<slot_t>(f, NullSlot);
            }
            const bool returnBaseByRow =
                camel::runtime::ExecLoop::rowsReturnTheRoundResult(shape.roundReturn);
            if (!returnBaseByRow) {
                produced->releaseCount();
            }
        }
    } catch (const camel::core::mm::MemoryExhausted &e) {
        throw e.during("collecting the values a loop produces each round", shape.origin);
    }
}

/**
 * Runs the rounds of a loop whose state `host` does not hold yet. The host provides:
 *
 *   void beforeRound(size_t round)            a round is about to start (a limit, a safepoint)
 *   slot_t initialState(size_t j)             the j-th first value of the state, read from the
 *                                             graph before the loop starts
 *   const type::Type *stateType(size_t j)     the declared type of the j-th value of the state
 *                                             (what its slot holds, so a bare state's name can
 *                                             take its holder)
 *   slot_t stateValue()                       the state (the tuple when valueIsTuple())
 *   void setStateValue(slot_t value)          makes `value` the state, rooted
 *   slot_t callRound(const LoopShape &shape, GCGraph *target, const slot_t *element)
 *                                             one call of the condition or of the body for this
 *                                             round: the interpreter's own frame, recursion check
 *                                             and call, with the ports bound (bindLoopRound, the
 *                                             state read through loopStateComponent from
 *                                             stateValue()); returns the graph's result
 *   Array *iterable()                         the array a `for` iterates, read at each round
 *   const type::Type *elementType()           the declared type of the round's element port (what
 *                                             the round hand over must have, loopRoundValue)
 */
template <typename Host> inline void driveLoopRounds(const LoopShape &shape, Host &host) {
    startLoopState(shape, host);
    try {
        for (size_t round = 0;; ++round) {
            host.beforeRound(round);
            if (shape.cond != nullptr &&
                !camel::core::rtdata::fromSlot<bool>(
                    host.callRound(shape, shape.cond, nullptr))) {
                break;
            }
            slot_t element = NullSlot;
            if (shape.iterates) {
                ::Array *array = host.iterable();
                requireFirstDimension(array, shape.origin);
                if (round >= array->size()) {
                    break;
                }
                // The round's value, along the first dimension and in the form its declared type
                // says (loopRoundValue).
                if (round == 0)
                    array->requireHostElements("for");
                element = loopRoundValue(array, round, host.elementType());
            }
            takeLoopRound(
                shape,
                host,
                host.callRound(shape, shape.body, shape.iterates ? &element : nullptr));
        }
    } catch (const camel::core::mm::MemoryExhausted &e) {
        if (!shape.collecting()) {
            throw;
        }
        throw e.during("collecting the values a loop produces each round", shape.origin);
    }
}

} // namespace camel::execute