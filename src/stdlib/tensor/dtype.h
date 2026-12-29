// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Tensor element types.
 *
 * A tensor is an array of one scalar element type: f32, f64, bf16, f16, each of the eight
 * integer widths (i8, i16, i32, i64, u8, u16, u32, u64) or bool. The element type a program
 * writes is the one the tensor stores (design
 * principles 7.1, "no implicit conversions between numeric types";
 * docs/design/values/arrays.cn.md 1, "element type exact"): `f64[..]` holds
 * f64 and `i32[..]` holds i32. There is no storage dtype that a written
 * type is replaced with.
 *
 * bf16 and f16 are stored as two bytes (camel/core/rtdata/half.h) and are written only by a
 * conversion that rounds into them. A conversion the program writes (`cast`) is the precision it
 * asked for and needs no permission: `change_precision` governs a computation the compiler moves
 * to lower precision (design principles 8.2-8.3). Every kernel
 * computes a bf16 or f16 element in f32 and rounds it once when it stores it: the same one
 * arithmetic path for every elementwise operator, stated in `elementwise.cpp` and pinned by the
 * dtype test plan.
 *
 * Kernels never branch on the element type per element: `dispatchDType`
 * selects a typed instantiation once per call. A kernel that supports only
 * some element types says so where it is called and refuses the others with
 * `RuntimeDiag::OperandTypeUnsupported`, which names the operator, the
 * argument's element type and the set the kernel takes; it never converts
 * silently.
 */

#pragma once

#include "camel/core/rtdata/half.h"
#include "camel/core/type/base.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace camel::tensor {

namespace type = camel::core::type;

/// Storage type used for bool tensors: one byte per element, `false` or `true`. `bool` and not
/// `uint8_t`: a bool element and a u8 element are different element types, and a kernel is
/// instantiated per element type by `dispatchDType`, so the two must not be the same C++ type.
using bool_t = bool;
static_assert(sizeof(bool_t) == 1, "a bool tensor element is one byte");

/// Bytes per element of a storage dtype.
size_t elementSize(type::TypeCode dtype);

/// True for scalar type codes that can be used as tensor elements or operands.
bool isSupportedTensorScalar(type::TypeCode code);

/// True for the floating element types (f32, f64, bf16, f16).
bool isFloatingTensorType(type::TypeCode code);

/// True for the reduced-precision floating element types (bf16, f16): two bytes per element,
/// written by a conversion that rounds, computed in f32.
bool isReducedFloatTensorType(type::TypeCode code);

/// The element type as a program writes it in the array spelling: "f32", "f64", "bf16", "f16",
/// "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "bool"; other codes fall back to their
/// source name (`type::typeCodeToString`).
std::string elementTypeSpelling(type::TypeCode code);

/// Who is missing a tensor element type, which is what a refusal has to say: "unsupported" alone
/// reads the same for a language that has no such element, a back end that instantiates no kernel
/// for one it does have, and code nobody has written -- three different debts.
enum class ElementSubject {
    Language, ///< the language has no such element (a tensor's elements are numbers)
    Kernels,  ///< this build instantiates no kernel for an element the tensor store holds
    Gap,      ///< the element type exists and the code that reads it is not written
};

/// The sentence a refusal about a tensor element carries, in the words of `subject`.
///
/// A complex element is none of the three: `is_numeric` admits it (`stdlib/types.cml`) and the
/// tensor store does not hold it, so whether one should join the tensor element types is an
/// open design question.
/// Asking about a complex element therefore answers with what is true today and names nobody,
/// whatever subject the caller asks for.
inline std::string noTensorElement(type::TypeCode code, ElementSubject subject) {
    const std::string spelling = elementTypeSpelling(code);
    if (code == type::TypeCode::Complex64 || code == type::TypeCode::Complex128) {
        return "a tensor holds no element of type '" + spelling +
               "': whether one should join the tensor element types is open";
    }
    switch (subject) {
    case ElementSubject::Language:
        return "the language has no tensor element of type '" + spelling +
               "': a tensor's elements are numbers";
    case ElementSubject::Kernels:
        return "this build has no tensor kernel for element type '" + spelling + "'";
    case ElementSubject::Gap:
        return "tensor code for element type '" + spelling + "' is not written yet";
    }
    return "a tensor has no element of type '" + spelling + "'";
}

/// Human-readable element type name ("float32", "float64", "bfloat16", "float16", "int8",
/// "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64", "bool"): the storage name
/// the tensor print and the intern key use.
std::string_view dtypeName(type::TypeCode dtype);

/// The element types a kernel takes, written for `RuntimeDiag::OperandTypeUnsupported`:
/// "f32 and i64", "f32, i64 and bool".
std::string supportedElementTypes(std::initializer_list<type::TypeCode> codes);

/// Maps a storage dtype to the matching C++ element type.
template <type::TypeCode Code> struct StorageOf;
template <> struct StorageOf<type::TypeCode::Float32> {
    using type = float;
};
template <> struct StorageOf<type::TypeCode::Float64> {
    using type = double;
};
template <> struct StorageOf<type::TypeCode::Int8> {
    using type = int8_t;
};
template <> struct StorageOf<type::TypeCode::Int16> {
    using type = int16_t;
};
template <> struct StorageOf<type::TypeCode::Int32> {
    using type = int32_t;
};
template <> struct StorageOf<type::TypeCode::Int64> {
    using type = int64_t;
};
template <> struct StorageOf<type::TypeCode::UInt8> {
    using type = uint8_t;
};
template <> struct StorageOf<type::TypeCode::UInt16> {
    using type = uint16_t;
};
template <> struct StorageOf<type::TypeCode::UInt32> {
    using type = uint32_t;
};
template <> struct StorageOf<type::TypeCode::UInt64> {
    using type = uint64_t;
};
template <> struct StorageOf<type::TypeCode::Bool> {
    using type = bool_t;
};
template <> struct StorageOf<type::TypeCode::BFloat16> {
    using type = camel::core::rtdata::BFloat16;
};
template <> struct StorageOf<type::TypeCode::Float16> {
    using type = camel::core::rtdata::Float16;
};

/**
 * Invokes `fn.template operator()<T>()` with T the storage type of `dtype`.
 * All typed kernels are instantiated through this single switch.
 */
template <typename Fn> decltype(auto) dispatchDType(type::TypeCode dtype, Fn &&fn) {
    switch (dtype) {
    case type::TypeCode::Float32:
        return fn.template operator()<float>();
    case type::TypeCode::Float64:
        return fn.template operator()<double>();
    case type::TypeCode::Int8:
        return fn.template operator()<int8_t>();
    case type::TypeCode::Int16:
        return fn.template operator()<int16_t>();
    case type::TypeCode::Int32:
        return fn.template operator()<int32_t>();
    case type::TypeCode::Int64:
        return fn.template operator()<int64_t>();
    case type::TypeCode::UInt8:
        return fn.template operator()<uint8_t>();
    case type::TypeCode::UInt16:
        return fn.template operator()<uint16_t>();
    case type::TypeCode::UInt32:
        return fn.template operator()<uint32_t>();
    case type::TypeCode::UInt64:
        return fn.template operator()<uint64_t>();
    case type::TypeCode::Bool:
        return fn.template operator()<bool_t>();
    case type::TypeCode::BFloat16:
        return fn.template operator()<camel::core::rtdata::BFloat16>();
    case type::TypeCode::Float16:
        return fn.template operator()<camel::core::rtdata::Float16>();
    default:
        throw std::invalid_argument(noTensorElement(dtype, ElementSubject::Kernels));
    }
}

/// Storage dtype code of a C++ element type.
template <typename T> constexpr type::TypeCode dtypeOf() {
    if constexpr (std::is_same_v<T, float>) {
        return type::TypeCode::Float32;
    } else if constexpr (std::is_same_v<T, double>) {
        return type::TypeCode::Float64;
    } else if constexpr (std::is_same_v<T, int8_t>) {
        return type::TypeCode::Int8;
    } else if constexpr (std::is_same_v<T, int16_t>) {
        return type::TypeCode::Int16;
    } else if constexpr (std::is_same_v<T, int32_t>) {
        return type::TypeCode::Int32;
    } else if constexpr (std::is_same_v<T, int64_t>) {
        return type::TypeCode::Int64;
    } else if constexpr (std::is_same_v<T, uint8_t>) {
        return type::TypeCode::UInt8;
    } else if constexpr (std::is_same_v<T, uint16_t>) {
        return type::TypeCode::UInt16;
    } else if constexpr (std::is_same_v<T, uint32_t>) {
        return type::TypeCode::UInt32;
    } else if constexpr (std::is_same_v<T, uint64_t>) {
        return type::TypeCode::UInt64;
    } else if constexpr (std::is_same_v<T, camel::core::rtdata::BFloat16>) {
        return type::TypeCode::BFloat16;
    } else if constexpr (std::is_same_v<T, camel::core::rtdata::Float16>) {
        return type::TypeCode::Float16;
    } else {
        static_assert(std::is_same_v<T, bool_t>, "Unsupported tensor element type");
        return type::TypeCode::Bool;
    }
}

} // namespace camel::tensor