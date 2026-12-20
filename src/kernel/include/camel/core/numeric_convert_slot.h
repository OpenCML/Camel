// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The slot-level form of the scalar conversions (design/release/operators/integers, sections 4
 * and 7): the conversion functions `T(x)` and the `as` conversion (`Type::castSlotFrom`) both come
 * here, so the two spellings and every back end fault on the same values with the same words.
 *
 * A pair is one `isScalarConversionPair` accepts: a number or a bool read as a number, a text read
 * as a number, or a number or bool written as text. The rule of each pair is the one
 * `conversionMayFault` states, so the `panic` declarations of the conversion operators and the
 * scheduler's "may this cast fault" question read the same answer:
 *
 *   int -> int      the same sign and a wider target always succeeds; narrowing and a change of
 *                   sign is ConversionOutOfRange when the value does not fit
 *   float -> int    truncates toward zero; NaN, an infinity or a truncation that does not fit is
 *                   ConversionOutOfRange
 *   int -> float    the IEEE nearest value; never faults
 *   float -> float  the IEEE nearest value of the narrower type; an overflow is an infinity, never
 *                   a fault
 *   string -> num   the whole string must be one number: InvalidNumberText when it is not one,
 *                   ConversionOutOfRange when it is one the type cannot hold
 *   bool -> num     0 and 1, once written
 *   num/bool -> text the text the value prints as; never faults
 */

#pragma once

#include "camel/core/mm/gen.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/numeric_convert_half.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/type/base.h"
#include "camel/utils/number_text.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace camel::core {

namespace numeric_convert_detail {

using camel::core::type::TypeCode;

/// The text a broken-down value writes as, for `string(x)` and `x as string`: the same text
/// `printSlot` writes for the value.
inline std::string valueText(TypeCode code, slot_t value) {
    switch (code) {
    case TypeCode::Int8:
        return std::to_string(static_cast<int>(camel::core::rtdata::fromSlot<int8_t>(value)));
    case TypeCode::Int16:
        return std::to_string(static_cast<int>(camel::core::rtdata::fromSlot<int16_t>(value)));
    case TypeCode::Int32:
        return std::to_string(camel::core::rtdata::fromSlot<int32_t>(value));
    case TypeCode::Int64:
        return std::to_string(camel::core::rtdata::fromSlot<int64_t>(value));
    case TypeCode::UInt8:
        return std::to_string(static_cast<unsigned>(camel::core::rtdata::fromSlot<uint8_t>(value)));
    case TypeCode::UInt16:
        return std::to_string(
            static_cast<unsigned>(camel::core::rtdata::fromSlot<uint16_t>(value)));
    case TypeCode::UInt32:
        return std::to_string(camel::core::rtdata::fromSlot<uint32_t>(value));
    case TypeCode::UInt64:
        return std::to_string(camel::core::rtdata::fromSlot<uint64_t>(value));
    case TypeCode::Float32:
        return camel::utils::floatText(camel::core::rtdata::fromSlot<float>(value));
    case TypeCode::Float64:
        return camel::utils::floatText(camel::core::rtdata::fromSlot<double>(value));
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        return camel::core::rtdata::halfValueText(value, code);
    case TypeCode::Bool:
        return camel::core::rtdata::fromSlot<bool>(value) ? "true" : "false";
    default:
        return {};
    }
}

/// The integer value of a source slot read as the signed type S, with the source's own width and
/// sign applied before the check (`int8_t(-1)` is -1, not 255).
template <typename To, typename From>
slot_t narrowFrom(TypeCode source, slot_t value, const std::string &target) {
    (void)source;
    return camel::core::rtdata::toSlot(
        camel::core::checkedNarrow<To>(camel::core::rtdata::fromSlot<From>(value), target.c_str()));
}

/// A half source as the f32 it widens to, exactly, then truncated toward zero into To.
template <typename To>
slot_t narrowFromHalf(TypeCode source, slot_t value, const std::string &target) {
    const float asFloat =
        source == TypeCode::BFloat16
            ? camel::core::rtdata::halfToFloat<camel::core::rtdata::BFloat16>(value)
            : camel::core::rtdata::halfToFloat<camel::core::rtdata::Float16>(value);
    return camel::core::rtdata::toSlot(camel::core::checkedTruncate<To>(asFloat, target.c_str()));
}

/// An integer, bool or floating source truncated toward zero into the integer type To.
template <typename To> slot_t integerTarget(TypeCode target, TypeCode source, slot_t value) {
    const std::string name = typeCodeToString(target);
    switch (source) {
    case TypeCode::Int8:
        return narrowFrom<To, int8_t>(source, value, name);
    case TypeCode::Int16:
        return narrowFrom<To, int16_t>(source, value, name);
    case TypeCode::Int32:
        return narrowFrom<To, int32_t>(source, value, name);
    case TypeCode::Int64:
        return narrowFrom<To, int64_t>(source, value, name);
    case TypeCode::UInt8:
        return narrowFrom<To, uint8_t>(source, value, name);
    case TypeCode::UInt16:
        return narrowFrom<To, uint16_t>(source, value, name);
    case TypeCode::UInt32:
        return narrowFrom<To, uint32_t>(source, value, name);
    case TypeCode::UInt64:
        return narrowFrom<To, uint64_t>(source, value, name);
    case TypeCode::Bool:
        return camel::core::rtdata::toSlot(
            camel::core::checkedNarrow<To>(
                static_cast<int>(camel::core::rtdata::fromSlot<bool>(value) ? 1 : 0),
                name.c_str()));
    case TypeCode::Float32:
        return camel::core::rtdata::toSlot(
            camel::core::checkedTruncate<To>(
                camel::core::rtdata::fromSlot<float>(value),
                name.c_str()));
    case TypeCode::Float64:
        return camel::core::rtdata::toSlot(
            camel::core::checkedTruncate<To>(
                camel::core::rtdata::fromSlot<double>(value),
                name.c_str()));
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        return narrowFromHalf<To>(source, value, name);
    case TypeCode::String: {
        const auto *text = camel::core::rtdata::fromSlot<const String *>(value);
        return camel::core::rtdata::toSlot(
            camel::core::integerFromText<To>(
                text != nullptr ? text->view() : std::string_view{},
                name.c_str()));
    }
    default:
        return value;
    }
}

/// A source slot as the f32 the narrower float types are computed at.
inline float sourceFloat(TypeCode source, slot_t value) {
    switch (source) {
    case TypeCode::Int8:
        return static_cast<float>(camel::core::rtdata::fromSlot<int8_t>(value));
    case TypeCode::Int16:
        return static_cast<float>(camel::core::rtdata::fromSlot<int16_t>(value));
    case TypeCode::Int32:
        return static_cast<float>(camel::core::rtdata::fromSlot<int32_t>(value));
    case TypeCode::Int64:
        return static_cast<float>(camel::core::rtdata::fromSlot<int64_t>(value));
    case TypeCode::UInt8:
        return static_cast<float>(camel::core::rtdata::fromSlot<uint8_t>(value));
    case TypeCode::UInt16:
        return static_cast<float>(camel::core::rtdata::fromSlot<uint16_t>(value));
    case TypeCode::UInt32:
        return static_cast<float>(camel::core::rtdata::fromSlot<uint32_t>(value));
    case TypeCode::UInt64:
        return static_cast<float>(camel::core::rtdata::fromSlot<uint64_t>(value));
    case TypeCode::Bool:
        return camel::core::rtdata::fromSlot<bool>(value) ? 1.0f : 0.0f;
    case TypeCode::Float32:
        return camel::core::rtdata::fromSlot<float>(value);
    case TypeCode::Float64:
        return static_cast<float>(camel::core::rtdata::fromSlot<double>(value));
    case TypeCode::BFloat16:
        return camel::core::rtdata::halfToFloat<camel::core::rtdata::BFloat16>(value);
    case TypeCode::Float16:
        return camel::core::rtdata::halfToFloat<camel::core::rtdata::Float16>(value);
    default:
        return 0.0f;
    }
}

template <typename To> slot_t floatingTarget(TypeCode target, TypeCode source, slot_t value) {
    const std::string name = typeCodeToString(target);
    if constexpr (std::is_same_v<To, float>) {
        if (source == TypeCode::String) {
            const auto *text = camel::core::rtdata::fromSlot<const String *>(value);
            return camel::core::rtdata::toSlot(
                camel::core::floatFromText<float>(
                    text != nullptr ? text->view() : std::string_view{},
                    name.c_str()));
        }
        return camel::core::rtdata::toSlot(sourceFloat(source, value));
    } else {
        if (source == TypeCode::String) {
            const auto *text = camel::core::rtdata::fromSlot<const String *>(value);
            return camel::core::rtdata::toSlot(
                camel::core::floatFromText<double>(
                    text != nullptr ? text->view() : std::string_view{},
                    name.c_str()));
        }
        switch (source) {
        case TypeCode::Int8:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<int8_t>(value)));
        case TypeCode::Int16:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<int16_t>(value)));
        case TypeCode::Int32:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<int32_t>(value)));
        case TypeCode::Int64:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<int64_t>(value)));
        case TypeCode::UInt8:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<uint8_t>(value)));
        case TypeCode::UInt16:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<uint16_t>(value)));
        case TypeCode::UInt32:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<uint32_t>(value)));
        case TypeCode::UInt64:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<uint64_t>(value)));
        case TypeCode::Bool:
            return camel::core::rtdata::toSlot(
                camel::core::rtdata::fromSlot<bool>(value) ? 1.0 : 0.0);
        case TypeCode::Float32:
            return camel::core::rtdata::toSlot(
                static_cast<double>(camel::core::rtdata::fromSlot<float>(value)));
        case TypeCode::BFloat16:
            return camel::core::rtdata::toSlot(
                static_cast<double>(
                    camel::core::rtdata::halfToFloat<camel::core::rtdata::BFloat16>(value)));
        case TypeCode::Float16:
            return camel::core::rtdata::toSlot(
                static_cast<double>(
                    camel::core::rtdata::halfToFloat<camel::core::rtdata::Float16>(value)));
        default:
            return value;
        }
    }
}

template <typename Half> slot_t halfTarget(TypeCode target, TypeCode source, slot_t value) {
    (void)target;
    if (source == TypeCode::String) {
        const std::string name = typeCodeToString(
            std::is_same_v<Half, camel::core::rtdata::BFloat16> ? TypeCode::BFloat16
                                                                : TypeCode::Float16);
        const auto *text = camel::core::rtdata::fromSlot<const String *>(value);
        return camel::core::halfFromText<Half>(
            text != nullptr ? text->view() : std::string_view{},
            name.c_str());
    }
    // Every source is brought to f32, the compute precision of the element type, and rounded
    // once into the half type -- the same rounding the written conversions have always done.
    return camel::core::rtdata::halfFromFloat<Half>(sourceFloat(source, value));
}

} // namespace numeric_convert_detail

/// The `as` conversion and the conversion functions' kernel in one place: `value` of type `source`
/// as the type `target`, by the rule of `conversionMayFault` (a pair it does not accept is a
/// caller defect, not a value).
inline slot_t convertScalarSlot(type::TypeCode target, type::TypeCode source, slot_t value) {
    using type::TypeCode;
    if (target == source) {
        return value;
    }
    switch (target) {
    case TypeCode::Int8:
        return numeric_convert_detail::integerTarget<int8_t>(target, source, value);
    case TypeCode::Int16:
        return numeric_convert_detail::integerTarget<int16_t>(target, source, value);
    case TypeCode::Int32:
        return numeric_convert_detail::integerTarget<int32_t>(target, source, value);
    case TypeCode::Int64:
        return numeric_convert_detail::integerTarget<int64_t>(target, source, value);
    case TypeCode::UInt8:
        return numeric_convert_detail::integerTarget<uint8_t>(target, source, value);
    case TypeCode::UInt16:
        return numeric_convert_detail::integerTarget<uint16_t>(target, source, value);
    case TypeCode::UInt32:
        return numeric_convert_detail::integerTarget<uint32_t>(target, source, value);
    case TypeCode::UInt64:
        return numeric_convert_detail::integerTarget<uint64_t>(target, source, value);
    case TypeCode::Float32:
        return numeric_convert_detail::floatingTarget<float>(target, source, value);
    case TypeCode::Float64:
        return numeric_convert_detail::floatingTarget<double>(target, source, value);
    case TypeCode::BFloat16:
        return numeric_convert_detail::halfTarget<camel::core::rtdata::BFloat16>(
            target,
            source,
            value);
    case TypeCode::Float16:
        return numeric_convert_detail::halfTarget<camel::core::rtdata::Float16>(
            target,
            source,
            value);
    case TypeCode::String:
        return camel::core::rtdata::toSlot(
            String::from(
                numeric_convert_detail::valueText(source, value),
                camel::core::mm::autoSpace()));
    default:
        return value;
    }
}

} // namespace camel::core