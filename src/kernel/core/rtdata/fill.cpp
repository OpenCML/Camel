// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/fill.h"

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/array_handoff.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/view.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/utils/assert.h"
#include "camel/utils/type.h"

#include <stdexcept>

namespace camel::core::rtdata {

void writeRuntimeFillSlots(
    Object *target, type::Type *targetType, std::span<const int32_t> slots,
    std::span<const slot_t> values, const std::source_location &site) {
    GUARD(target != nullptr, "Runtime construction target object is null.");
    GUARD(targetType != nullptr, "Runtime construction target type is null.");

    GUARD(
        slots.size() == values.size(),
        "Runtime construction slot mapping must match the number of with-input values.");

    switch (targetType->code()) {
    case type::TypeCode::Tuple: {
        auto *tuple     = tt::as_ptr<Tuple>(target);
        auto *tupleType = tt::as_ptr<type::TupleType>(targetType);
        for (size_t i = 0; i < values.size(); ++i) {
            CAMEL_ASSERT_NOT_VIEW(
                values[i],
                tupleType->typeAt(slots[i]),
                "a construction into a tuple");
            tuple->set<slot_t>(slots[i], values[i], tupleType);
        }
    } break;
    case type::TypeCode::Array: {
        auto *array     = tt::as_ptr<Array>(target);
        auto *arrayType = tt::as_ptr<type::ArrayType>(targetType);
        for (size_t i = 0; i < values.size(); ++i) {
            CAMEL_ASSERT_NOT_VIEW(values[i], arrayType->elemType(), "a construction into an array");
            array->set<slot_t>(slots[i], values[i], arrayType);
        }
    } break;
    case type::TypeCode::Struct: {
        auto *str        = tt::as_ptr<Struct>(target);
        auto *structType = tt::as_ptr<type::StructType>(targetType);
        for (size_t i = 0; i < values.size(); ++i) {
            CAMEL_ASSERT_NOT_VIEW(
                values[i],
                structType->typeAt(slots[i]),
                "a construction into a struct");
            str->set<slot_t>(slots[i], values[i], structType);
        }
    } break;
    case type::TypeCode::Function: {
        auto *func         = tt::as_ptr<Function>(target);
        Tuple *closureData = func->tuple();
        GUARD(closureData != nullptr, "Runtime construction function closure storage is null.");
        const auto *tupleType = func->tupleType();
        for (size_t i = 0; i < values.size(); ++i) {
            // A closure capture is a stored value: a view must have been
            // materialised before it is captured.
            const type::Type *captureType = tupleType->typeAt(slots[i]);
            CAMEL_ASSERT_NOT_VIEW(values[i], captureType, "a closure capture");
            slot_t capture = values[i];
            if (captureType->code() == type::TypeCode::Array) {
                capture = shareArrayForSecondNameAt(
                    site,
                    captureType->code(),
                    capture,
                    camel::rt::detail::valueAllocator());
            }
            closureData->set<slot_t>(slots[i], capture, tupleType);
        }
    } break;
    default:
        throw std::runtime_error(
            "Runtime construction target type is not a supported GC container.");
    }
}

} // namespace camel::core::rtdata