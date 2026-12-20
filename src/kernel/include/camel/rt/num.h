// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Numbers in the programs std::cpp writes: the arithmetic of the language and the conversions
 * between numbers (design principles 5.1, "数值").
 *
 * Each function does what the operator of the runtime with the same name does (the URI is
 * given with it; src/kernel/builtin/operators/ops.cpp and cast.cpp), including where that is a
 * fault; the shared arithmetic and conversion rules are the kernel's (camel/utils/int_div.h,
 * camel/utils/number_text.h, camel/core/rtdata/half.h):
 *
 *   - integer +, -, *, unary - wrap around through the unsigned type;
 *   - / and % by zero are faults, for floats too; the smallest integer / -1 wraps around, and
 *     any % -1 is 0;
 *   - a conversion whose value does not fit the target type is a fault, and text that is not
 *     exactly one number is a fault.
 *
 * The functions that can fault take the Site of the operation; its report says what the values
 * passed to fault() are (core.h).
 */

#pragma once

#include "camel/rt/core.h"
#include "camel/rt/half.h"
#include "camel/utils/int_div.h"
#include "camel/utils/number_text.h"

#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace camel::rt {

// ---- Arithmetic (:op/add_l, :op/sub_l, :op/mul_l, :op/neg_l and the _i, _f, _d forms) ----
//
// The int64 and double forms are plain functions and the int32 and float forms are templates
// that only accept exactly that type. So an operand of the generated code next to a bare
// literal (`rt::sub(n, 1)`, the literal being an `int`) selects the form of the operand: the
// template cannot deduce one type from `int64_t` and `int`, and the plain function converts
// the literal.

namespace detail {

/// The integer quotient: a zero divisor is a fault, and the smallest value divided by -1 wraps.
template <std::integral T> T divide(T a, T b, const Site &site) {
    if (b == T{0}) [[unlikely]] {
        fault(site);
    }
    return camel::utils::quotient(a, b);
}

/// The float quotient: a zero divisor gives an infinity or a NaN, as IEEE 754 says, so there is no
/// fault here and no site to report (design principles 7.1).
template <std::floating_point T> constexpr T divide(T a, T b) { return a / b; }

template <typename T> T remainder(T a, T b, const Site &site) {
    if (b == T{0}) [[unlikely]] {
        fault(site);
    }
    return camel::utils::remainder(a, b);
}

} // namespace detail

/// Integer `+`, `-`, `*` and unary `-`: they wrap around (design principles 5.1).
constexpr int64_t add(int64_t a, int64_t b) { return camel::utils::wrapAdd(a, b); }
constexpr int64_t sub(int64_t a, int64_t b) { return camel::utils::wrapSub(a, b); }
constexpr int64_t mul(int64_t a, int64_t b) { return camel::utils::wrapMul(a, b); }
constexpr int64_t neg(int64_t a) { return camel::utils::wrapNeg(a); }
template <std::integral T> constexpr T add(T a, T b) { return camel::utils::wrapAdd(a, b); }
template <std::integral T> constexpr T sub(T a, T b) { return camel::utils::wrapSub(a, b); }
template <std::integral T> constexpr T mul(T a, T b) { return camel::utils::wrapMul(a, b); }
template <std::integral T> constexpr T neg(T a) { return camel::utils::wrapNeg(a); }

/// `~a` on an integer (:op/inv_*): the complement of the operand's width. C++
/// promotes a narrower operand before complementing, so the result is converted back to its width;
/// for `i8` and `i16` the promoted complement already has the value of the narrow one, and for the
/// unsigned widths the conversion is what keeps `~u8(0)` at 255 rather than -1.
template <std::integral T> constexpr T inv(T a) { return static_cast<T>(~a); }

/// `math:abs` of an integer (modules/math/operators.cpp, `__math_abs__`): the positive
/// counterpart, and the smallest integer has none -- the wrap of it is itself, which is the answer
/// the interpreter gives, and what a check written as `abs(a) < 0` reads (stdlib/math.cml's `gcd`
/// refuses the smallest integer that way). `std::abs` of the smallest value is undefined behaviour,
/// so the wrap is the only writing of it.
constexpr int64_t absOf(int64_t a) { return a < 0 ? camel::utils::wrapNeg(a) : a; }
template <std::integral T> constexpr T absOf(T a) {
    if constexpr (std::is_signed_v<T>) {
        return a < T{0} ? camel::utils::wrapNeg(a) : a;
    } else {
        return a;
    }
}

/// `a / b` on the integers (:op/div_i, :op/div_l): dividing by zero is DivisionByZero at `site`;
/// the smallest integer divided by -1 wraps around.
inline int64_t div(int64_t a, int64_t b, const Site &site) { return detail::divide(a, b, site); }
template <std::integral T> T div(T a, T b, const Site &site) { return detail::divide(a, b, site); }
/// `a / b` on f32 and f64 (:op/div_f, :op/div_d): the IEEE division, so dividing by zero is an
/// infinity or a NaN and cannot fault; there is no site to report.
inline double div(double a, double b) { return detail::divide(a, b); }
template <std::same_as<float> T> T div(T a, T b) { return detail::divide(a, b); }
/// `a / b` on a bf16 or an f16 (:op/div_bf, :op/div_f6): the quotient is computed in f32 and
/// rounded once into the type, and a zero divisor is the IEEE infinity or NaN of that step.
template <HalfValue Half> Half div(Half a, Half b) { return Half(a.toFloat() / b.toFloat()); }

/// `a % b` (:op/mod_*): integers only; by zero is DivisionByZero at `site`; any % -1 is 0.
inline int64_t mod(int64_t a, int64_t b, const Site &site) { return detail::remainder(a, b, site); }
template <std::integral T> T mod(T a, T b, const Site &site) {
    return detail::remainder(a, b, site);
}

/// `a floordiv b` (math:floor_div_* and math:floor_mod_*): the quotient rounded toward negative
/// infinity and its remainder, which has the sign of the divisor. An unsigned width has no
/// negative operand, so both are the plain division and remainder; a signed width moves a
/// remainder whose sign differs from the divisor by one. Dividing by zero is DivisionByZero at
/// `site`, and the smallest integer divided by -1 wraps as it does for `div`.
template <std::integral T> T floorDiv(T a, T b, const Site &site) {
    const T quotient = detail::divide(a, b, site);
    if constexpr (std::is_signed_v<T>) {
        const T remainder = detail::remainder(a, b, site);
        if (remainder != T{0} && ((remainder < T{0}) != (b < T{0}))) {
            return camel::utils::wrapSub(quotient, T{1});
        }
    }
    return quotient;
}
template <std::integral T> T floorMod(T a, T b, const Site &site) {
    const T remainder = detail::remainder(a, b, site);
    if constexpr (std::is_signed_v<T>) {
        if (remainder != T{0} && ((remainder < T{0}) != (b < T{0}))) {
            return camel::utils::wrapAdd(remainder, b);
        }
    }
    return remainder;
}

/// `a ^ b` (:op/pow_*): what the runtime computes. An integer power is repeated multiplication
/// wrapping at the width, and `0 ^ -n` is DivisionByZero at `site` (operators/integers 2); the
/// float forms are std::pow converted back to the type.
inline int64_t pow(int64_t base, int64_t exponent, const Site &site) {
    const std::optional<int64_t> result = camel::utils::intPow(base, exponent);
    if (!result.has_value()) [[unlikely]] {
        fault(site);
    }
    return *result;
}
template <std::integral T> T pow(T base, T exponent, const Site &site) {
    const std::optional<T> result = camel::utils::intPow(base, exponent);
    if (!result.has_value()) [[unlikely]] {
        fault(site);
    }
    return *result;
}
inline double pow(double base, double exponent) { return std::pow(base, exponent); }
template <std::same_as<float> T> T pow(T base, T exponent) {
    return static_cast<T>(std::pow(base, exponent));
}
/// `a ^ b` on a bf16 or an f16 (:op/pow_bf, :op/pow_f6): std::pow of the widened values, rounded
/// once into the type.
template <HalfValue Half> Half pow(Half base, Half exponent) {
    return Half(std::pow(base.toFloat(), exponent.toFloat()));
}

/// `math::min` and `math::max` of two f32 or f64 values (math:min_f, math:min_d and their max
/// forms): the IEEE 754-2019 minimum and maximum that halfMin and halfMax of half.h state on the
/// sixteen-bit pattern -- a NaN on either side gives the canonical quiet NaN, `-0` is below `+0`,
/// and otherwise the answer is one of the two operands. std::fmin and std::fmax are not this
/// comparison: they answer the other operand when one of theirs is a NaN.
template <std::floating_point T> T ieeeMin(T a, T b) {
    if (a != a || b != b) {
        return std::numeric_limits<T>::quiet_NaN();
    }
    if (a != b) {
        return b < a ? b : a;
    }
    return std::signbit(a) ? a : b;
}

/// `math::max` of two f32 or f64 values: see ieeeMin.
template <std::floating_point T> T ieeeMax(T a, T b) {
    if (a != a || b != b) {
        return std::numeric_limits<T>::quiet_NaN();
    }
    if (a != b) {
        return a < b ? b : a;
    }
    return std::signbit(a) ? b : a;
}

/// `math::min` and `math::max` of two integer values (math:min_i, math:min_l and the other widths'
/// forms): the smaller and the larger of the two. These are the plain comparison and not the IEEE
/// one above, because no integer type has a NaN to answer nor a signed zero to order -- the library
/// says the same thing of them (camel/core/math/minmax.h: the IEEE branch is for the floats, and
/// the rest is `a < b ? b : a`).
template <std::integral T> T intMin(T a, T b) { return b < a ? b : a; }

template <std::integral T> T intMax(T a, T b) { return a < b ? b : a; }

/// `math::abs` of an integer value (math:abs_i, math:abs_l and their other widths' forms), the
/// same function as the runtime's (camel/utils/int_div.h): the value with its sign cleared in
/// two's complement, so the smallest integer comes back as itself -- which is what the interpreter
/// answers, and what `stdlib/math.cml` reads to find that integer (`abs(a) < 0` in `gcd`).
using camel::utils::intAbs;

/// `math::bit_and`, `math::bit_or` and `math::bit_xor` of two integers (math:bit_and_i,
/// math:bit_or_l, ...): the two's complement of the same width, which is what the interpreter
/// answers (modules/math/numeric.cpp, CAMEL_MATH_INTEGER). Written as the C++ operator on the two
/// operands by the rule table, so no function is needed here.

/// `math::shl` and `math::shr` of an integer (math:shl_i, math:shr_l, ...): the count is the
/// operator's one `with` argument, an integer, and a count outside 0..width-1 is a fault --
/// the interpreter's refusal, `RuntimeDiag::InvalidArgument` naming the operator and the count
/// (modules/math/numeric.cpp, shiftByWith). The shift itself is done on the unsigned value for the
/// left one, so a bit shifted out is dropped rather than undefined behaviour, and on the signed
/// value for the right one, which is the arithmetic shift the interpreter does.
template <std::integral T> T intShl(T x, int64_t count, const Site &site) {
    constexpr int bits = static_cast<int>(sizeof(T) * 8);
    if (count < 0 || count >= bits) [[unlikely]] {
        fault(site, {std::to_string(count)});
    }
    using U = std::make_unsigned_t<T>;
    return static_cast<T>(static_cast<U>(x) << count);
}

template <std::integral T> T intShr(T x, int64_t count, const Site &site) {
    constexpr int bits = static_cast<int>(sizeof(T) * 8);
    if (count < 0 || count >= bits) [[unlikely]] {
        fault(site, {std::to_string(count)});
    }
    if constexpr (std::signed_integral<T>) {
        return static_cast<T>(x >> count);
    } else {
        return static_cast<T>(static_cast<std::make_unsigned_t<T>>(x) >> count);
    }
}

// ---- Number to number (std:op/ltoi, std:op/dtol, ...) ----

namespace detail {

template <std::integral T> std::string rangeText(const char *target) {
    return std::string("the value is outside the range of ") + target + " (" +
           std::to_string(std::numeric_limits<T>::min()) + " to " +
           std::to_string(std::numeric_limits<T>::max()) + ")";
}

} // namespace detail

/// An integer as the integer type To (`i32(x)`); a value outside it is
/// ConversionOutOfRange at `site`, with the value, the target's name and why (values 0, 1, 2).
template <std::integral To, std::integral From>
To narrow(From value, const char *target, const Site &site) {
    if (!std::in_range<To>(value)) [[unlikely]] {
        fault(site, {std::to_string(value), target, detail::rangeText<To>(target)});
    }
    return static_cast<To>(value);
}

/// A float truncated toward zero as the integer type To (`int(x)`); NaN, an infinity or a
/// value outside To is ConversionOutOfRange at `site` (values as for narrow()).
template <std::integral To, std::floating_point From>
To truncate(From value, const char *target, const Site &site) {
    if (!camel::utils::truncatesInto<To, From>(value)) [[unlikely]] {
        fault(
            site,
            {camel::utils::floatText(value),
             target,
             value != value ? std::string("NaN is not a number an integer can hold")
                            : detail::rangeText<To>(target)});
    }
    return static_cast<To>(value);
}

/// A bf16 or an f16 truncated toward zero as the integer type To (`int(x)` of one): the value is
/// the f32 it widens to, so the rule and the report are the f32 one (`std:op/bftoi`,
/// `std:op/f6toi`).
template <std::integral To, HalfValue Half>
To truncate(Half value, const char *target, const Site &site) {
    return truncate<To>(value.toFloat(), target, site);
}

/// The integer written in `text`, which must be that integer and nothing else (`int(s)`). The
/// two refusals are the two causes (camel/core/numeric_convert.h, the same rule): `invalid`
/// reports a text that is not a number, `outOfRange` a number the type cannot hold (the range is
/// in its message). The text is the only value either report draws at run time (all others are
/// in the rendered message).
template <std::integral To>
To integerFromText(std::string_view text, const Site &invalid, const Site &outOfRange) {
    To value{};
    switch (camel::utils::parseWholeInteger<To>(text, value)) {
    case camel::utils::NumberTextStatus::Ok:
        return value;
    case camel::utils::NumberTextStatus::OutOfRange:
        fault(outOfRange, {std::string(text)});
    default:
        fault(invalid, {std::string(text)});
    }
}

/// The number written in `text` (`float(s)`), under the same rule and with the same two refusals.
template <std::floating_point To>
To floatFromText(std::string_view text, const Site &invalid, const Site &outOfRange) {
    To value{};
    switch (camel::utils::parseWholeFloat<To>(text, value)) {
    case camel::utils::NumberTextStatus::Ok:
        return value;
    case camel::utils::NumberTextStatus::OutOfRange:
        fault(outOfRange, {std::string(text)});
    default:
        fault(invalid, {std::string(text)});
    }
}

/// The number written in `text` as a bf16 or an f16 (`bf16(s)`): the whole text must be one
/// number, and one beyond the range of the element type is ConversionOutOfRange. The text is
/// read first as f32 (`floatFromText` above, the runtime's own path in
/// camel/core/numeric_convert_half.h), which is where "not a number" and "beyond f32" are
/// refused, and then rounded once into the element type; a value whose nearest element is an
/// infinity is the overflow of this type.
///
/// One site carries both ranges, with the range in it as a value: the two refusals are the same
/// diagnostic at the same place, and only the range they name differs -- f32's when the text is
/// beyond f32 at all, the element type's when f32 holds it and the type does not. A program
/// therefore reports whichever range it met, at one sentence.
template <HalfValue Half>
Half halfFromText(std::string_view text, const Site &invalid, const Site &outOfRange) {
    float asFloat = 0.0f;
    switch (camel::utils::parseWholeFloat<float>(text, asFloat)) {
    case camel::utils::NumberTextStatus::Ok:
        break;
    case camel::utils::NumberTextStatus::OutOfRange:
        fault(outOfRange, {std::string(text), std::string(camel::utils::floatRangeText<float>())});
    default:
        fault(invalid, {std::string(text)});
    }
    if (camel::core::rtdata::halfOverflows<Half>(asFloat)) [[unlikely]] {
        fault(
            outOfRange,
            {std::string(text),
             std::string(camel::utils::halfRangeText(std::is_same_v<Half, BF16>))});
    }
    return Half(asFloat);
}

} // namespace camel::rt
