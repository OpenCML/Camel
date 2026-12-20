// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Writing the operands of a construction into the object it built: the k-th value into the
 * component the fill table names, by the target's own type. The write is a store into a value, so
 * it sits with the containers it writes rather than with the execution plan the table was read
 * from.
 */

#pragma once

#include "camel/core/rtdata/base.h"
#include "camel/core/type/base.h"

#include <cstdint>
#include <source_location>
#include <span>

namespace camel::core::rtdata {

/**
 * Writes `values` into `target`, the k-th value into the component `slots[k]`. `target` is a Tuple,
 * an Array, a Struct or a Function -- what a construction builds -- and each value must be a stored
 * value, not a view: a view names the bytes of the read that produced it, and the target outlives
 * that read. A target of any other type is a caller error and throws.
 *
 * The component index is spelled `int32_t`, which is what `camel::runtime::gc_slot_idx_t` is: the
 * fill table is built in the runtime's layer, and this one does not reach up into its headers for
 * a name.
 */
void writeRuntimeFillSlots(
    Object *target, type::Type *targetType, std::span<const int32_t> slots,
    std::span<const slot_t> values, const std::source_location &site);

} // namespace camel::core::rtdata