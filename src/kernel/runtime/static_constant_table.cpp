// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/static_constant_table.h"

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"

#include <cstddef>
#include <cstdint>

namespace camel::runtime {

using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Variant;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

bool staticConstantTypeInTable(const Type *type) {
    if (type == nullptr) {
        return false;
    }
    // A primitive the collector does not trace is a number or a boolean: its value is the word.
    if (type->isPrimitive() && !type->isGCTraced()) {
        return true;
    }
    switch (type->code()) {
    case TypeCode::String:
    case TypeCode::Complex64:
    case TypeCode::Complex128:
    case TypeCode::Array:
    case TypeCode::Tuple:
    case TypeCode::Struct:
    case TypeCode::Function:
        return true;
    default:
        return camel::core::type::asEnumType(type) != nullptr;
    }
}

namespace {

// The first member that is not in the table. A null member says nothing about the type it is the
// null of, so it is skipped before the type is read; everything else is asked for its own type,
// then for the members of its own kind.
const Type *outsideTable(slot_t value, const Type *type) {
    if (value == NullSlot) {
        return nullptr;
    }
    if (!staticConstantTypeInTable(type)) {
        return type;
    }
    switch (type->code()) {
    case TypeCode::Array: {
        const auto *array     = fromSlot<::Array *>(value);
        const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(type);
        if (array == nullptr) {
            return type;
        }
        const bool compact = camel::core::type::arrayStorageFor(arrayType->elemType()) ==
                             camel::core::type::ArrayStorage::Compact;
        if (compact != array->isCompact()) {
            return type;
        }
        if (compact) {
            // Every element of a compact array is a scalar: the storage class already said so.
            return nullptr;
        }
        for (std::uint64_t i = 0; i < array->numel(); ++i) {
            if (const Type *bad = outsideTable(array->get<slot_t>(i), arrayType->elemType());
                bad != nullptr) {
                return bad;
            }
        }
        return nullptr;
    }
    case TypeCode::Tuple: {
        const auto *tuple     = fromSlot<::Tuple *>(value);
        const auto *tupleType = static_cast<const TupleType *>(type);
        if (tuple == nullptr || tuple->size() != tupleType->size()) {
            return type;
        }
        for (std::size_t i = 0; i < tupleType->size(); ++i) {
            if (const Type *bad = outsideTable(tuple->get<slot_t>(i), tupleType->typeAt(i));
                bad != nullptr) {
                return bad;
            }
        }
        return nullptr;
    }
    case TypeCode::Struct: {
        const auto *structure     = fromSlot<::Struct *>(value);
        const auto *structureType = static_cast<const StructType *>(type);
        if (structure == nullptr || structure->size() != structureType->size()) {
            return type;
        }
        for (std::size_t i = 0; i < structureType->size(); ++i) {
            if (const Type *bad = outsideTable(structure->get<slot_t>(i), structureType->typeAt(i));
                bad != nullptr) {
                return bad;
            }
        }
        return nullptr;
    }
    default: {
        const auto *enumType = camel::core::type::asEnumType(type);
        if (enumType == nullptr) {
            // A string, a complex number, a function value or a scalar: its own writer checks that
            // the value matches its type, and the table names the kind.
            return nullptr;
        }
        const auto *variant = fromSlot<Variant *>(value);
        if (variant == nullptr || !enumType->complete() || enumType->pending() ||
            variant->tag() >= enumType->variantCount()) {
            return type;
        }
        const camel::core::type::EnumVariant &decl = enumType->variant(variant->tag());
        if (variant->fieldCount() != decl.fieldTypes.size()) {
            return type;
        }
        for (std::size_t i = 0; i < decl.fieldTypes.size(); ++i) {
            if (const Type *bad = outsideTable(variant->get(i), decl.fieldTypes[i]);
                bad != nullptr) {
                return bad;
            }
        }
        return nullptr;
    }
    }
}

} // namespace

const Type *staticConstantOutsideTable(slot_t value, const Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    return outsideTable(value, type);
}

} // namespace camel::runtime
