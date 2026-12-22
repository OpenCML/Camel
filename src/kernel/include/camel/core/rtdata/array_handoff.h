// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/slot.h"
#include "camel/core/type/base.h"

namespace camel::core::rtdata {

/// The value a bare slot gives its second name: the same array, with one more holder. A name a
/// container field or a plan row already holds takes its count there (`Tuple::set` retains for the
/// field, a call's retain or hand-off is the plan's), so this is for a name that has neither: the
/// loop's one state value, which sits in the state slot itself and not in a field. The value's own
/// count is then the number of names that can still see a write, and a write through one name
/// copies before it writes (`Array::writableInPlace`, design principles 10.5). A declaration that
/// is not an array keeps its word; a value stored without a count (a static value) takes no count,
/// and a write through it still finds a count that is not one.
inline slot_t retainArrayForSecondName(camel::core::type::TypeCode declared, slot_t value) {
    if (declared != camel::core::type::TypeCode::Array || value == NullSlot || value == DeadSlot) {
        return value;
    }
    Array *array = fromSlot<Array *>(value);
    if (array != nullptr) {
        array->retainCount();
    }
    return value;
}

} // namespace camel::core::rtdata
