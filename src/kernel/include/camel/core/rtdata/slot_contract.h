// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The contract between a slot's word and the type the slot is stored under.
 *
 * A slot is one machine word and has no tag: whether it holds a scalar or a pointer to a value is
 * a fact about the value, not about the word. A store that reads the word through the static type
 * alone reads a scalar as an object (int 7, materialized under a type whose values are objects,
 * reached a count and dereferenced an object header that was never there) or an object of one
 * kind as another (`Frame::set` read a Function's header as `Tuple::size_`). The two entries here
 * say what a word holds without dereferencing it, and whether that is what a type states.
 */

#pragma once

#include "camel/core/rtdata/base.h"
#include "camel/core/type/base.h"

#include <source_location>
#include <string>
#include <string_view>

namespace camel::core::rtdata {

/// What a slot holds. `Null` is the empty slot, `Object` a pointer that a managed space or a view
/// cell holds (its header states `kind`), and every other word a `Scalar`.
struct SlotContent {
    enum class Form : uint8_t { Null, Scalar, Object };
    Form form      = Form::Null;
    ValueKind kind = ValueKind::Unknown; ///< meaningful when `form` is `Object`
};

/// Reads what `slot` holds without following a word that is not an object: a pointer is read as
/// an object only once a managed space or a view cell is known to hold it.
SlotContent contentOfSlot(slot_t slot);

/// The name of `kind`'s value class (`ArraySlots`, `Tuple`, ...): what a reading prints to say
/// which kind of value it is about.
const char *valueKindName(ValueKind kind);

/// Whether `slot` holds what `type` states: an object of the kind the type's code gives it (any
/// object for a type whose values may be of several kinds), nothing for a type that still binds
/// and no value for a type with no runtime value. A scalar type takes any word and the spaces are
/// not asked: a word carries no tag, so a scalar that is equal to a live object's address cannot
/// be told from the object. The empty slot and an unknown type fit.
bool slotFitsType(slot_t slot, const camel::core::type::Type *type);

/// The reading for a slot that does not fit: what the slot holds, what the type states, and the
/// caller's own position (`site`) -- the only position a value passed to an API call has.
std::string slotMismatchReading(
    slot_t slot, const camel::core::type::Type *type, std::string_view where,
    const std::source_location &site);

/// Refuses a slot that does not fit `type` (`slotFitsType` false): Debug fails the assertion with
/// the reading, Release raises a fault with the reading as its detail. `where` names the store and
/// `site` is the caller's position, which the reading carries -- the only position a value passed
/// to a store has. A release fault is raised where the value is stored, so a run reports it there
/// instead of failing later inside a count, a trace or a field read.
[[noreturn]] void refuseSlot(
    slot_t slot, const camel::core::type::Type *type, std::string_view where,
    const std::source_location &site);

/// The contract at a store boundary: refuses a slot that does not fit, returns when it fits.
inline void requireSlotFitsType(
    slot_t slot, const camel::core::type::Type *type, std::string_view where,
    const std::source_location &site) {
    if (!slotFitsType(slot, type)) {
        refuseSlot(slot, type, where, site);
    }
}

} // namespace camel::core::rtdata