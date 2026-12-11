// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "stream.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"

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