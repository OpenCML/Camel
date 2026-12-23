// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A type name applied to an array: the elementwise conversion of a numeric array to another
 * element type (`f32(xs)`, `int(xs)`, design principles 5.1). It is part of what a type name
 * means, so it lives with the core's conversions and needs no module; the `tensor` module's
 * `cast_like` converts through the same function.
 *
 * Each element converts as the scalar conversion of its type does, except that nothing faults: a
 * float is cut towards zero by the C++ conversion, a bool is "not zero", and a conversion into
 * bf16 or f16 rounds to nearest, ties to even, once (from the other reduced type it widens to f32
 * first).
 */

#pragma once

#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/type/base.h"

#include <cstdint>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <type_traits>

namespace camel::core {

/// Invokes `fn.template operator()<T>()` with T the storage type of a numeric element type code.
template <typename Fn> decltype(auto) dispatchElementType(type::TypeCode code, Fn &&fn) {
    switch (code) {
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
        return fn.template operator()<uint8_t>();
    case type::TypeCode::BFloat16:
        return fn.template operator()<rtdata::BFloat16>();
    case type::TypeCode::Float16:
        return fn.template operator()<rtdata::Float16>();
    default:
        throw std::invalid_argument(
            "the language has no array conversion to '" + type::typeCodeToString(code) +
            "': a type name converts a numeric array");
    }
}

/// `count` elements of type From converted into type To. A `u8` target converts as a number
/// (`u8(xs)` truncates toward zero); only a bool target reads a value as "not zero".
template <typename To, typename From>
void convertElements(const From *in, To *out, uint64_t count, bool boolTarget = false) {
    for (uint64_t i = 0; i < count; ++i) {
        if constexpr (std::is_same_v<To, uint8_t>) {
            if (boolTarget) {
                out[i] = in[i] != From{} ? 1 : 0;
                continue;
            }
        }
        if constexpr (rtdata::is_reduced_float_v<To> && rtdata::is_reduced_float_v<From>) {
            out[i] = To(in[i].toFloat());
        } else {
            out[i] = static_cast<To>(in[i]);
        }
    }
}

/// A new compact array of `target` elements with the input's extents and converted elements.
/// `site` is the call site recorded on the new array.
inline Array *convertArrayElements(
    const Array *input, type::TypeCode target, camel::core::mm::IAllocator &allocator,
    const std::source_location &site) {
    const type::ArrayType *arrayType = type::ArrayType::create(type::Type::create(target));
    Array *out = Array::createAt(site, allocator, arrayType, input->shapeSpan(), false);
    if (target == input->dtype()) {
        if (input->byteSize() > 0) {
            std::memcpy(out->rawData(), input->rawData(), input->byteSize());
        }
        return out;
    }
    const uint64_t count = input->numel();
    dispatchElementType(target, [&]<typename To>() {
        dispatchElementType(input->dtype(), [&]<typename From>() {
            convertElements<To, From>(
                input->dataAs<From>(),
                out->dataAs<To>(),
                count,
                target == type::TypeCode::Bool);
        });
    });
    return out;
}

} // namespace camel::core
