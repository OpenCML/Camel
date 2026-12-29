// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The table of constants a unit's output can carry (docs/design/modules/units.cn.md, 3.1).
 *
 * A graph's static area holds the constants its nodes read, and the table names the kinds of
 * value such a constant can be: a number, a boolean, a string, a complex number, a tuple, a
 * struct, an enum value, an array and a function value. A map, a set, a stream, a reference, a
 * graph or node handle and an external object are not constants: each is the node that makes it,
 * and the value exists when that node runs. A null is in the table whatever its type -- a null
 * says nothing about the type it is the null of, and any type's null is written the same way.
 *
 * The graph block's writer and reader and the check a unit's handover makes ask this one table,
 * so the three cannot disagree about which kinds the output carries.
 */

#pragma once

#include "camel/core/slot.h"
#include "camel/core/type/base.h"

namespace camel::runtime {

/// Whether a constant of `type` is of a kind the table names. A null is not asked here: a null is
/// in the table whatever type it has, and `staticConstantOutsideTable` is the question that reads
/// the value first.
bool staticConstantTypeInTable(const camel::core::type::Type *type);

/// The type of the first constant in `value` (a value of `type`) that the table does not name, or
/// nullptr when the whole value is in the table. A null is in the table whatever its type; the
/// members of a tuple, a struct, an array and an enum value are asked in turn. `type` must not be
/// null.
const camel::core::type::Type *
staticConstantOutsideTable(slot_t value, const camel::core::type::Type *type);

} // namespace camel::runtime
