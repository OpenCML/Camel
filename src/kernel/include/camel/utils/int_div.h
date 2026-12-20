// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <concepts>
#include <optional>
#include <type_traits>

namespace camel::utils {

/// Integer `+`, `-`, `*` and unary `-` as the language's integer arithmetic does them: wrap
/// around in two's complement, so the result is the same whether or not the compiler was told
/// signed overflow is undefined (design principles 5.1). The generated program and the builtin
/// operators both write their arithmetic through these four; unsigned types wrap by modulus 2^n.
template <std::integral T> constexpr T wrapAdd(T a, T b) {
    using U = std::make_unsigned_t<T>;
    return static_cast<T>(static_cast<U>(a) + static_cast<U>(b));
}
template <std::integral T> constexpr T wrapSub(T a, T b) {
    using U = std::make_unsigned_t<T>;
    return static_cast<T>(static_cast<U>(a) - static_cast<U>(b));
}
template <std::integral T> constexpr T wrapMul(T a, T b) {
    using U = std::make_unsigned_t<T>;
    return static_cast<T>(static_cast<U>(a) * static_cast<U>(b));
}
template <std::integral T> constexpr T wrapNeg(T a) {
    using U = std::make_unsigned_t<T>;
    return static_cast<T>(static_cast<U>(0) - static_cast<U>(a));
}

/// The quotient `lhs / rhs` of the language, `rhs` not zero (the caller raises DivisionByZero).
/// One integer quotient does not fit its type: the smallest value divided by -1. The C++ `/` is
/// undefined there and traps on x86 (SIGFPE). Here it wraps around to the smallest value, as
/// the sums and products of the language wrap.
template <std::integral T> constexpr T quotient(T lhs, T rhs) {
    if constexpr (std::signed_integral<T>) {
        if (rhs == static_cast<T>(-1)) {
            using U = std::make_unsigned_t<T>;
            return static_cast<T>(static_cast<U>(0) - static_cast<U>(lhs));
        }
    }
    return static_cast<T>(lhs / rhs);
}

template <std::floating_point T> constexpr T quotient(T lhs, T rhs) { return lhs / rhs; }

/// The remainder `lhs % rhs` of the language, `rhs` not zero. Every remainder by -1 is 0; the
/// C++ `%` of the smallest value by -1 is undefined and traps like the quotient.
template <std::integral T> constexpr T remainder(T lhs, T rhs) {
    if constexpr (std::signed_integral<T>) {
        if (rhs == static_cast<T>(-1)) {
            return static_cast<T>(0);
        }
    }
    return static_cast<T>(lhs % rhs);
}

/// Integer `base ^ exponent` as the language defines it: repeated multiplication wrapping at the
/// width, and for a negative exponent the truncated quotient of 1 by the positive power -- 0 when
/// |base| > 1 and +/-1 when base is +/-1 (operators/integers 2). `nullopt` is the one fault,
/// `0 ^ -n`; the caller raises DivisionByZero. The magnitude is taken in the unsigned type, so the
/// smallest signed exponent negates without overflow.
template <std::integral T> constexpr std::optional<T> intPow(T base, T exponent) {
    using U = std::make_unsigned_t<T>;
    if constexpr (std::signed_integral<T>) {
        if (exponent < static_cast<T>(0)) {
            if (base == static_cast<T>(0)) {
                return std::nullopt;
            }
            if (base == static_cast<T>(1)) {
                return static_cast<T>(1);
            }
            if (base == static_cast<T>(-1)) {
                const U magnitude = static_cast<U>(0) - static_cast<U>(exponent);
                return (magnitude & U{1}) != U{0} ? static_cast<T>(-1) : static_cast<T>(1);
            }
            return static_cast<T>(0);
        }
    }
    U power  = static_cast<U>(exponent);
    T result = static_cast<T>(1);
    T factor = base;
    while (power != U{0}) {
        if ((power & U{1}) != U{0}) {
            result = wrapMul(result, factor);
        }
        power >>= 1;
        if (power != U{0}) {
            factor = wrapMul(factor, factor);
        }
    }
    return result;
}

/// `math::abs` of an int32 or int64 value (math:abs_i, math:abs_l): the value with its sign cleared
/// in two's complement, so the smallest integer comes back as itself -- which is what the
/// interpreter answers, and what `stdlib/math.cml` reads to find that integer (`abs(a) < 0` in
/// `gcd`). `std::abs` is undefined on it: the value a build happened to return was not even the
/// negative number, and a compiler may delete the test that depends on it
/// (fault_gcd_overflow.cml measured both).
template <std::signed_integral T> constexpr T intAbs(T a) {
    using U = std::make_unsigned_t<T>;
    return a < 0 ? static_cast<T>(U(0) - static_cast<U>(a)) : a;
}
/// An unsigned value is its own absolute value.
template <std::unsigned_integral T> constexpr T intAbs(T a) { return a; }

} // namespace camel::utils
