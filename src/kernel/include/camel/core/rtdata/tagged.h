// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Run-time side of the two tagged forms `T?` and `T!` (design principles 3.8; layout in
 * docs/technical/29_nullable_and_fallible_values.md).
 *
 * A value of either form is an ordinary Tuple object (or the null slot); which form a slot
 * holds is known from its static type only. These helpers are the one place that knows the
 * layout:
 *
 *   T?   null slot                       null
 *        Tuple(1) { value }              a value
 *   T!   Tuple(2) { value, null }        a value
 *        Tuple(2) { zero, Error* }       failed
 *
 * An operator written in C++ that can fail declares its result `TupleType::fallible(T)` and
 * returns makeOk(...) or makeError(...).
 */

#pragma once

#include "camel/core/rtdata/base.h"
#include "camel/core/type/composite/tuple.h"

#include <ostream>
#include <string_view>

namespace camel::core::rtdata {

/// Whether a word is the null slot: the representation a `T?` holds when it is null.
///
/// This reads the word alone, so it answers a question about the representation and not about a
/// value: the null slot is the zero slot, so an `int` holding 0 is that same word. "This position
/// holds no value" is a question about a position, and the type answers it first and the word
/// second -- `boundIsLeftOut` is that judgement, and a reader that has the type asks there.
inline bool isNullWord(slot_t nullable) { return nullable == NullSlot; }

/// Whether a slice bound's word is the one a lowering writes where the program left the bound out:
/// a `void` word (the null of no type) or a `T?` holding the null slot. A word of another type is a
/// bound the program wrote, whatever it holds -- the null slot is the zero slot, so the type
/// decides first and the word second. The run-time reader, the compiler's constant reader, the ONNX
/// lowering and the tensor kernels' argument reader all answer that one question here.
bool boundIsLeftOut(const type::Type *type, slot_t word);

/// The value of a `T?`; the zero slot when it is null.
slot_t nullablePayload(slot_t nullable);
/// A `T?` holding `value`.
slot_t makeSome(slot_t value, const type::TupleType *nullableType);

/// Tag of a `T!`.
bool isErrorValue(slot_t fallible);
/// The value of a `T!`; the zero slot when it has failed.
slot_t falliblePayload(slot_t fallible);
/// The Error structure of a `T!`; the null slot when it has not failed.
slot_t fallibleError(slot_t fallible);
/// A `T!` holding `value`.
slot_t makeOk(slot_t value, const type::TupleType *fallibleType);
/// A failed `T!` carrying the Error structure `error` (type::errorType()).
slot_t makeFailed(slot_t error);
/// A new Error structure.
slot_t
makeErrorInfo(std::string_view kind, std::string_view message, std::string_view location);
/// A failed `T!` with a new Error structure.
slot_t makeError(std::string_view kind, std::string_view message, std::string_view location);

/// Prints a tagged value: `null`, the value, or `error <kind>: <message>`.
void printTaggedSlots(std::ostream &os, const slot_t *slots, const type::TupleType *type);

} // namespace camel::core::rtdata
