// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/slot.h"
#include "camel/core/type/base.h"

#include <source_location>

namespace camel::core::rtdata {

/// The value an array takes when a second name is given to it. A declaration that is not an array
/// keeps its word; an array gets the value `shareForSecondName` gives it, so the names that can
/// still see a write are counted (`Array::writableInPlace`).
inline slot_t shareArrayForSecondNameAt(
    const std::source_location &site, camel::core::type::TypeCode declared, slot_t value,
    camel::core::mm::IAllocator &allocator) {
    if (declared != camel::core::type::TypeCode::Array || value == NullSlot || value == DeadSlot) {
        return value;
    }
    Array *array = fromSlot<Array *>(value);
    if (array == nullptr) {
        return value;
    }
    return toSlot(array->shareForSecondNameAt(site, allocator));
}

inline slot_t shareArrayForSecondName(
    camel::core::type::TypeCode declared, slot_t value, camel::core::mm::IAllocator &allocator) {
    return shareArrayForSecondNameAt(std::source_location{}, declared, value, allocator);
}

} // namespace camel::core::rtdata