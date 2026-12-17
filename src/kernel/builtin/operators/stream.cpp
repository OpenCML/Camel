// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "stream.h"

#include "camel/core/error/runtime.h"
#include "camel/core/exec/stream_activity.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"

using namespace camel::core::rtdata;
using camel::core::type::ArrayType;
using camel::core::type::StreamType;

// A sequence value as a stream value (`stream` of `lib/std/stream.cml`). The elements are the
// sequence's own and already exist, so this makes the recipe and no run: the stream a consumer
// reads through is the sequence and a position that moves past one element per pull
// (`Stream::createSequence`; `core/exec/stream_activity.h`, `SequenceActivity`). The element type
// is the one the result type states, so an empty sequence states one too.
slot_t __stream__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    (void)with;
    (void)ctx;
    auto *resultType                            = static_cast<StreamType *>(norm.resultType());
    const camel::core::type::Type *sequenceType = norm.type(0);
    if (resultType == nullptr || sequenceType == nullptr) {
        return NullSlot;
    }
    Array *sequence = norm.hostArray(0);
    if (sequence == nullptr) {
        // The sequence the program wrote is empty and was handed on as no array at all: a stream
        // of no element still has a sequence to read no position from, and an array of no element
        // is that sequence.
        sequence = Array::create(camel::core::mm::autoSpace(), 0);
    }
    const auto *arrayType = static_cast<const ArrayType *>(sequenceType);
    Stream *stream        = Stream::createSequence(
        sequence,
        sequenceType,
        arrayType->firstDimensionElement(),
        sequence->size(),
        camel::core::mm::autoSpace());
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
    Tuple *tuple = Tuple::create(0, camel::core::mm::autoSpace());
    tuple->setType(camel::core::type::TupleType::create());
    return toSlot(tuple);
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
    if (recipe->isSequence()) {
        return emptyEnding();
    }
    const camel::core::exec::RegionOpener opener = camel::core::exec::regionOpener();
    if (opener == nullptr) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"ending has no stream producer in this run"});
    }
    std::unique_ptr<camel::core::exec::StreamActivity> activity = opener(*recipe);
    if (activity == nullptr) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"ending opened no stream consumption"});
    }
    for (;;) {
        activity->resume();
        if (std::unique_ptr<camel::core::exec::StreamActivity> handover = activity->handover()) {
            activity = std::move(handover);
            continue;
        }
        slot_t element = NullSlot;
        if (activity->delivered(element)) {
            continue;
        }
        if (activity->done()) {
            break;
        }
    }
    slot_t terminal = NullSlot;
    if (activity->endedWith(terminal)) {
        return terminal;
    }
    const camel::core::type::Type *resultType = norm.resultType();
    if (resultType != nullptr && resultType->code() == camel::core::type::TypeCode::Tuple &&
        static_cast<const camel::core::type::TupleType *>(resultType)->size() == 0) {
        return emptyEnding();
    }
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"the stream ended without the terminal its type states"});
}