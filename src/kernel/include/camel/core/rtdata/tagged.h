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
#include <source_location>
#include <string_view>

namespace camel::core::rtdata {

/// Whether a word is the null slot: the representation a `T?` holds when it is null.
///
/// This reads the word alone, so it answers a question about the representation and not about a
/// value: the null slot is the zero slot, so an `int` holding 0 is that same word. "This position
/// holds no value" is a question about a position, and the type answers it first and the word
/// second -- `isAbsent` is that judgement, and a reader that has the type asks there.
inline bool isNullWord(slot_t nullable) { return nullable == NullSlot; }

/// Whether a position holds no value: a position with no type at all, a `void` position (the null
/// of no type), or a `T?` holding the null slot. A position of another type holds a value,
/// whatever the word is -- the null slot is the zero slot, so the type decides first and the word
/// second, and an `int` holding 0 is a value that happens to be zero.
///
/// This is the one judgement of absence: a slice bound the program left out, a struct field an
/// optional never carried, and a value a program asks about with `??` all ask it here. Callers that
/// already know the position is a `T?` may read the word with `isNullWord` instead, which is a
/// question about the representation rather than about a value.
bool isAbsent(const type::Type *type, slot_t word);

/// The value of a `T?`; the zero slot when it is null.
slot_t nullablePayload(slot_t nullable);
/// A `T?` holding `value`.
slot_t makeSome(
    slot_t value, const type::TupleType *nullableType,
    const std::source_location &site = std::source_location::current());
/// The same with the caller's site for the tagged tuple.
slot_t
makeSomeAt(const std::source_location &site, slot_t value, const type::TupleType *nullableType);

/// Tag of a `T!`.
bool isErrorValue(slot_t fallible);
/// The value of a `T!`; the zero slot when it has failed.
slot_t falliblePayload(slot_t fallible);
/// The Error structure of a `T!`; the null slot when it has not failed.
slot_t fallibleError(slot_t fallible);
/// A `T!` holding `value`.
slot_t makeOk(
    slot_t value, const type::TupleType *fallibleType,
    const std::source_location &site = std::source_location::current());
/// The same with the caller's site for the fallible tuple.
slot_t
makeOkAt(const std::source_location &site, slot_t value, const type::TupleType *fallibleType);
/// A failed `T!` carrying the Error structure `error` (type::errorType()).
slot_t makeFailed(slot_t error, const std::source_location &site = std::source_location::current());
/// The same with the caller's site for the failed tuple.
slot_t makeFailedAt(const std::source_location &site, slot_t error);
/// A new Error structure.
slot_t makeErrorInfo(
    std::string_view kind, std::string_view message, std::string_view location,
    const std::source_location &site = std::source_location::current());
/// The same with the caller's site for the Error structure and its strings.
slot_t makeErrorInfoAt(
    const std::source_location &site, std::string_view kind, std::string_view message,
    std::string_view location);
/// A failed `T!` with a new Error structure.
slot_t makeError(
    std::string_view kind, std::string_view message, std::string_view location,
    const std::source_location &site = std::source_location::current());
/// The same with the caller's site for the failed tuple and its Error structure.
slot_t makeErrorAt(
    const std::source_location &site, std::string_view kind, std::string_view message,
    std::string_view location);

/// Prints a tagged value: `null`, the value, or `error <kind>: <message>`.
void printTaggedSlots(std::ostream &os, const slot_t *slots, const type::TupleType *type);

} // namespace camel::core::rtdata
