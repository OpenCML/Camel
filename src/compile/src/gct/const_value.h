// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The closed set of compile-time values (design principles 5.6: a type function's angle brackets
 * hold only types and compile-time values; a `constas` parameter and a rule's `with` argument take
 * only the same set). The set is the scalars -- `bool`, the integers and the floats of every
 * width, `string` -- and the tuples, structs, enums and fixed-length arrays built from them, and
 * the functions the compiler knows (a named function, an instance, a lambda that captures no
 * runtime value). A handle, a `Ref` or a resource, a stream, a device, a map and a set are not
 * members, and neither is anything only the program run can hold.
 *
 * This header is the one place the set is written down. A caller that accepts a compile-time value
 * asks `isConstValue` and refuses everything else with `notConstValueReason`, which names what it
 * has: "not a constant" leaves the writer to guess between a stream, a map and a runtime value,
 * and each of those is fixed in a different way.
 *
 * A composite is a member when its members are: `(int, int)` is a value and `(int, int..)` is not.
 * A fixed-length array states every dimension (`f32[3]`); `f32[]` states one only when the program
 * runs, so it is not a compile-time value.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"

#include <cstdint>
#include <string>

namespace camel::compile::gct {

namespace ctype = camel::core::type;

/// Which member of the closed set a type is, or `None` when it is not one at all.
enum class ConstValueKind : uint8_t {
    None = 0,
    Bool,
    Integer,
    Float,
    String,
    Tuple,
    Struct,
    Enum,
    FixedArray,
    Function,
};

/// What a type outside the set is called in a report: the words a writer reads, so that a stream, a
/// map and a value the run produces can be told apart.
inline const char *nonConstValueWords(const ctype::Type *type) {
    if (type == nullptr) {
        return "nothing";
    }
    if (ctype::asMapType(type) != nullptr) {
        return "a map";
    }
    if (ctype::asSetType(type) != nullptr) {
        return "a set";
    }
    switch (type->code()) {
    case ctype::TypeCode::Stream:
        return "a stream";
    case ctype::TypeCode::Ref:
        return "a handle to a resource";
    case ctype::TypeCode::Void:
    case ctype::TypeCode::Never:
        return "no value at all";
    case ctype::TypeCode::Array: {
        // The one member of the array family that is not a constant: a shape written without a
        // length says how many elements only when the program runs.
        const auto *array = ctype::asArrayType(type);
        return array != nullptr && array->anyRank() ? "an array whose rank is open"
                                                    : "an array whose length is not known";
    }
    default:
        break;
    }
    return "a value the program computes";
}

inline ConstValueKind constValueKindOf(const ctype::Type *type);

inline ConstValueKind constValueKindOf(const ctype::Type *type) {
    if (type == nullptr) {
        return ConstValueKind::None;
    }
    switch (type->code()) {
    case ctype::TypeCode::Bool:
        return ConstValueKind::Bool;
    case ctype::TypeCode::Int8:
    case ctype::TypeCode::Int16:
    case ctype::TypeCode::Int32:
    case ctype::TypeCode::Int64:
    case ctype::TypeCode::UInt8:
    case ctype::TypeCode::UInt16:
    case ctype::TypeCode::UInt32:
    case ctype::TypeCode::UInt64:
        return ConstValueKind::Integer;
    case ctype::TypeCode::Float32:
    case ctype::TypeCode::Float64:
    case ctype::TypeCode::BFloat16:
    case ctype::TypeCode::Float16:
        return ConstValueKind::Float;
    case ctype::TypeCode::String:
        return ConstValueKind::String;
    case ctype::TypeCode::Function:
        // Whether the value is one the compiler knows is a question about the value, not about its
        // type; a place that needs the answer asks for the constant as well.
        return ConstValueKind::Function;
    case ctype::TypeCode::Tuple: {
        const auto *tuple = static_cast<const ctype::TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (constValueKindOf(tuple->typeAt(i)) == ConstValueKind::None) {
                return ConstValueKind::None;
            }
        }
        return ConstValueKind::Tuple;
    }
    case ctype::TypeCode::Struct: {
        const auto *structure = static_cast<const ctype::StructType *>(type);
        for (Type *const member : structure->types()) {
            if (constValueKindOf(member) == ConstValueKind::None) {
                return ConstValueKind::None;
            }
        }
        return ConstValueKind::Struct;
    }
    case ctype::TypeCode::Array: {
        const auto *array = ctype::asArrayType(type);
        if (array == nullptr || array->anyRank() ||
            constValueKindOf(array->elemType()) == ConstValueKind::None) {
            return ConstValueKind::None;
        }
        for (const ctype::ExtentForm &extent : array->extents()) {
            if (!extent.isConstant()) {
                return ConstValueKind::None;
            }
        }
        return ConstValueKind::FixedArray;
    }
    case ctype::TypeCode::Other:
        if (ctype::asEnumType(type) != nullptr) {
            return ConstValueKind::Enum;
        }
        return ConstValueKind::None;
    default:
        return ConstValueKind::None;
    }
}

inline bool isConstValue(const ctype::Type *type) {
    return constValueKindOf(type) != ConstValueKind::None;
}

/// Why a type is not a compile-time value, in the words a report reads: what it is, and what the
/// set holds. A place that refuses a value adds this to its own report.
inline std::string notConstValueReason(const ctype::Type *type) {
    return std::string(nonConstValueWords(type)) +
           " is not a compile-time value: a compile-time value is a bool, an integer, a float or "
           "a string, a tuple, struct, enum or fixed-length array built from those, or a function "
           "the compiler knows (design principles 5.6)";
}

} // namespace camel::compile::gct