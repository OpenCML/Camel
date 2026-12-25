// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "stream.h"

#include <cstdint>
#include <source_location>

#include "camel/core/error/runtime.h"
#include "camel/core/exec/stream_activity.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/utils/assert.h"

using namespace camel::core::rtdata;
using camel::core::type::ArrayType;
using camel::core::type::StreamType;

// A sequence value as a stream value (`stream` in the prelude). The elements are the sequence's own
// and already exist, so this makes the recipe and no run: the stream a consumer reads through is
// the sequence and a position that moves past one element per pull (`Stream::createSequence`;
// `core/exec/stream_activity.h`, `SequenceActivity`). The element type is the one the result type
// states, so an empty sequence states one too.
slot_t __stream__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    (void)with;
    (void)ctx;
    auto *resultType                            = static_cast<StreamType *>(norm.resultType());
    const camel::core::type::Type *sequenceType = norm.type(0);
    if (resultType == nullptr || sequenceType == nullptr) {
        return NullSlot;
    }
    Array *sequence = norm.hostArray(0);
    bool madeSequence = false;
    if (sequence == nullptr) {
        // The sequence the program wrote is empty and was handed on as no array at all: a stream
        // of no element still has a sequence to read no position from, and an array of no element
        // is that sequence.
        sequence = Array::createAt(
            std::source_location::current(),
            camel::rt::detail::valueAllocator(),
            0);
        madeSequence = true;
    }
    const auto *arrayType = static_cast<const ArrayType *>(sequenceType);
    Stream *stream        = Stream::createSequenceAt(
        std::source_location::current(),
        sequence,
        sequenceType,
        arrayType->firstDimensionElement(),
        sequence->size(),
        camel::rt::detail::valueAllocator());
    if (madeSequence) {
        // The stream took its own hold of the empty sequence; this one was only the maker's.
        sequence->releaseCount();
    }
    return toSlot(static_cast<Object *>(stream));
}

slot_t __followed_by__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    (void)with;
    (void)norm;
    (void)ctx;
    // The builder writes a JOIN for every call; the operator kernel exists only so the declaration
    // has a registered operator to name, and there is no program whose graph still holds a call.
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"followed_by is lowered to a JOIN and is not evaluated as an operator"});
}

namespace {

slot_t emptyEnding() {
    Tuple *tuple =
        Tuple::createAt(std::source_location::current(), 0, camel::rt::detail::valueAllocator());
    tuple->setType(camel::core::type::TupleType::create());
    return toSlot(tuple);
}

/// What draining a recipe has answered so far: the elements it delivered (a fault turned into an
/// error element at a boundary counts as one), and the terminal when it ended normally.
struct EndingDrain {
    std::int64_t rounds = 0;
    slot_t terminal     = NullSlot;
    bool hasTerminal    = false;
    // The frame a terminal is read from belongs to the activity the drain lets go before
    // `ending` builds its record. The terminal takes a reference of its own while that frame is
    // still alive; `endingRecord` then retains its own and this one is dropped when the drain
    // leaves the operator. Without that reference the terminal's state is released with the
    // frame, and the record would build from a freed value.
    bool ownsTerminal = false;
    EndingDrain()     = default;
    ~EndingDrain() {
        if (ownsTerminal) {
            releaseReturnedValue(terminal);
        }
    }
    EndingDrain(const EndingDrain &)            = delete;
    EndingDrain &operator=(const EndingDrain &) = delete;
};

/// Drains one opened consumption. A fault answered under a boundary is thrown as its diagnostic:
/// the `Try` recipe that opened the boundary turns it into the error element, and a plain stream
/// inside an outer boundary lets the consumer's boundary do the same.
void drainActivity(camel::core::exec::StreamActivity *activity, EndingDrain &drained) {
    std::unique_ptr<camel::core::exec::StreamActivity> held;
    for (;;) {
        if (activity == nullptr || activity->done()) {
            break;
        }
        const camel::core::exec::StreamAnswer answer = activity->resume();
        if (answer == camel::core::exec::StreamAnswer::Fault) {
            camel::core::error::Diagnostic fault;
            const bool hasFault = activity->fault(fault);
            GUARD(
                hasFault,
                "A stream consumption answered Fault without the diagnostic it was carrying.");
            throw fault;
        }
        if (std::unique_ptr<camel::core::exec::StreamActivity> handed = activity->handover()) {
            held     = std::move(handed);
            activity = held.get();
            continue;
        }
        slot_t element = NullSlot;
        if (activity->delivered(element)) {
            ++drained.rounds;
        }
    }
    slot_t terminal = NullSlot;
    if (activity->endedWith(terminal)) {
        if (drained.ownsTerminal) {
            releaseReturnedValue(drained.terminal);
        }
        drained.terminal     = terminal;
        drained.hasTerminal  = true;
        drained.ownsTerminal = retainReturnedValue(terminal);
    }
}

void drainRecipe(const ::Stream &recipe, EndingDrain &drained) {
    switch (recipe.form()) {
    case ::Stream::Form::Sequence:
        drained.rounds += static_cast<std::int64_t>(recipe.count());
        return;
    case ::Stream::Form::Failed:
        ++drained.rounds;
        return;
    case ::Stream::Form::Try: {
        camel::core::error::FaultIsolationScope boundary;
        try {
            if (recipe.child() != nullptr) {
                drainRecipe(*recipe.child(), drained);
            }
        } catch (const camel::core::error::Diagnostic &fault) {
            if (!camel::core::error::isIsolatedFault(fault)) {
                throw;
            }
            // The fault is one element of the boundary's stream, at the position it reached.
            ++drained.rounds;
            if (drained.ownsTerminal) {
                releaseReturnedValue(drained.terminal);
                drained.ownsTerminal = false;
            }
            drained.hasTerminal = false;
            drained.terminal    = NullSlot;
        }
        return;
    }
    case ::Stream::Form::Region:
    case ::Stream::Form::Join: {
        const camel::core::exec::RegionOpener opener = camel::core::exec::regionOpener();
        if (opener == nullptr) {
            throw camel::core::error::RuntimeFault(
                camel::core::error::RuntimeDiag::RuntimeError,
                {"ending has no stream producer in this run"});
        }
        std::unique_ptr<camel::core::exec::StreamActivity> activity = opener(recipe);
        if (activity == nullptr) {
            throw camel::core::error::RuntimeFault(
                camel::core::error::RuntimeDiag::RuntimeError,
                {"ending opened no stream consumption"});
        }
        drainActivity(activity.get(), drained);
        return;
    }
    case ::Stream::Form::Queue:
        // A group substream is read by its body, not drained by `ending`; it has no value-level
        // drain to report.
        return;
    }
}

/// One terminal read: the terminal value and the number of elements this consumption delivered.
/// The record is the operator's result type `(terminal, int)`, built by the compiler.
slot_t
endingRecord(slot_t terminal, std::int64_t rounds, const camel::core::type::TupleType *recordType) {
    if (recordType == nullptr || recordType->size() != 2 || recordType->typeAt(0) == nullptr ||
        recordType->typeAt(1) == nullptr ||
        recordType->typeAt(1)->code() != camel::core::type::TypeCode::Int64) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"ending did not receive its (terminal, rounds) result type"});
    }
    Tuple *record =
        Tuple::createAt(std::source_location::current(), 2, camel::rt::detail::valueAllocator());
    record->setType(recordType);
    record->set<slot_t>(0, terminal);
    record->set<std::int64_t>(1, rounds);
    return toSlot(record);
}

} // namespace

slot_t __ending__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    (void)with;
    (void)ctx;
    Stream *recipe = fromSlot<Stream *>(norm.slot(0));
    if (recipe == nullptr) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"ending read a stream that holds no recipe"});
    }
    const camel::core::type::Type *resultType = norm.resultType();
    const auto *recordType =
        resultType != nullptr && resultType->code() == camel::core::type::TypeCode::Tuple
            ? static_cast<const camel::core::type::TupleType *>(resultType)
            : nullptr;
    if (recordType == nullptr || recordType->size() != 2) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"ending did not receive its (terminal, rounds) result type"});
    }
    const camel::core::type::Type *terminalType = recordType->typeAt(0);
    const bool emptyTerminal =
        terminalType != nullptr && terminalType->code() == camel::core::type::TypeCode::Tuple &&
        static_cast<const camel::core::type::TupleType *>(terminalType)->size() == 0;
    EndingDrain drained;
    drainRecipe(*recipe, drained);
    if (drained.hasTerminal) {
        return endingRecord(drained.terminal, drained.rounds, recordType);
    }
    if (emptyTerminal) {
        return endingRecord(emptyEnding(), drained.rounds, recordType);
    }
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"the stream ended without the terminal its type states"});
}