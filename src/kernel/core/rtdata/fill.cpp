// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/fill.h"

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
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

void writeRuntimeFillSlot(
    Object *target, const type::Type *targetType, int32_t slot, slot_t value,
    bool countedByRows) {
    GUARD(target != nullptr, "Runtime construction target object is null.");
    GUARD(targetType != nullptr, "Runtime construction target type is null.");

    switch (targetType->code()) {
    case type::TypeCode::Tuple: {
        auto *tuple           = tt::as_ptr<Tuple>(target);
        const auto *tupleType = tt::as_ptr<const type::TupleType>(targetType);
        const type::Type *fieldType = tupleType->typeAt(slot);
        // A member the count owns is installed by the row that carries it there when the caller
        // runs the rows; with none (a folded constant, a plan the table refused) the member is
        // written here.
        if (countedByRows && type::isGCTraced(fieldType->code())) {
            break;
        }
        CAMEL_ASSERT_NOT_VIEW(value, fieldType, "a construction into a tuple");
        tuple->set<slot_t>(slot, value, tupleType);
    } break;
    case type::TypeCode::Array: {
        auto *array                = tt::as_ptr<Array>(target);
        const auto *arrayType      = tt::as_ptr<const type::ArrayType>(targetType);
        const type::Type *elemType = arrayType->elemType();
        if (countedByRows && type::isGCTraced(elemType->code())) {
            break; // the array's counted elements are installed by their rows
        }
        CAMEL_ASSERT_NOT_VIEW(value, elemType, "a construction into an array");
        array->set<slot_t>(slot, value, arrayType);
    } break;
    case type::TypeCode::Struct: {
        auto *str                  = tt::as_ptr<Struct>(target);
        const auto *structType     = tt::as_ptr<const type::StructType>(targetType);
        const type::Type *fieldType = structType->typeAt(slot);
        if (countedByRows && type::isGCTraced(fieldType->code())) {
            break; // a counted member is installed by its row
        }
        CAMEL_ASSERT_NOT_VIEW(value, fieldType, "a construction into a struct");
        str->set<slot_t>(slot, value, structType);
    } break;
    case type::TypeCode::Function: {
        auto *func         = tt::as_ptr<Function>(target);
        Tuple *closureData = func->tuple();
        GUARD(closureData != nullptr, "Runtime construction function closure storage is null.");
        const auto *tupleType    = func->tupleType();
        const type::Type *member = tupleType->typeAt(slot);
        // A closure capture is a stored value: a view must have been materialised before it is
        // captured. A counted capture is installed by the row that hands it over; a plain word is
        // written here. The capture is a second name of the value the outer one keeps, and the
        // field is what holds it: the field's `set` adds the one count for that name (a container
        // holds its fields), so nothing more is counted here.
        if (countedByRows && type::isGCTraced(member->code())) {
            break;
        }
        CAMEL_ASSERT_NOT_VIEW(value, member, "a closure capture");
        closureData->set<slot_t>(slot, value, tupleType);
    } break;
    default:
        throw std::runtime_error(
            "Runtime construction target type is not a supported GC container.");
    }
}

} // namespace camel::core::rtdata