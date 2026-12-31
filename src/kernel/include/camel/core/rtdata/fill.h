// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Writing the operands of a construction into the object it built: the k-th value into the
 * component the construction names, by the target's own type. The write is a store into a value,
 * so it sits with the containers it writes rather than with the execution plan the table was read
 * from. A construction reads its values as it writes them, so there is no table of values to
 * gather before the object is filled.
 */

#pragma once

#include "camel/core/rtdata/base.h"
#include "camel/core/type/base.h"

#include <cstdint>
#include <source_location>
#include <span>

namespace camel::core::rtdata {

/**
 * Writes one `value` into the component `slot` of `target`. `target` is a Tuple, an Array, a Struct
 * or a Function -- what a construction builds -- and the value must be a stored value, not a view:
 * a view names the bytes of the read that produced it, and the target outlives that read. A target
 * of any other type is a caller error and throws.
 *
 * The component index is spelled `int32_t`, which is what `camel::runtime::gc_slot_idx_t` is: the
 * fill table is built in the runtime's layer, and this one does not reach up into its headers for
 * a name.
 */
void writeRuntimeFillSlot(Object *target, const type::Type *targetType, int32_t slot, slot_t value);

/**
 * Writes into `target` the values `valueAt(k)` for k in [0, count), the k-th into the component
 * `slotAt(k)`. The two getters are called once per component, in order, so a caller that reads its
 * values from a frame writes them straight into the object: a construction gathers no array of its
 * own. Each value must be a stored value, not a view, and a component index must name a component
 * the target has.
 */
template <typename SlotAt, typename ValueAt>
inline void writeRuntimeFillSlots(
    Object *target, const type::Type *targetType, size_t count, SlotAt &&slotAt,
    ValueAt &&valueAt) {
    for (size_t k = 0; k < count; ++k) {
        writeRuntimeFillSlot(target, targetType, static_cast<int32_t>(slotAt(k)), valueAt(k));
    }
}

} // namespace camel::core::rtdata
