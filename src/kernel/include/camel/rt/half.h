// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The two reduced-precision floating types of the language as the generated program names them.
 * The values and their arithmetic are the kernel's (camel/core/rtdata/half.h); this header only
 * gives them the language's names and the min/max/abs operations the generated code reads.
 */

#pragma once

#include "camel/core/rtdata/half.h"

#include <concepts>
#include <cstdint>
#include <limits>

namespace camel::rt {

using BF16 = camel::core::rtdata::BFloat16;
using F16  = camel::core::rtdata::Float16;

/// One of the two reduced-precision floating types.
template <typename T>
concept HalfValue = std::same_as<T, BF16> || std::same_as<T, F16>;

/// One comparison of two values of the same type, IEEE 754-2019 (camel/core/math/minmax.h, the
/// one statement of it the runtime has): a NaN on either side gives the canonical quiet NaN of
/// the type, `-0` is below `+0`, and otherwise the answer is one of the two operands.
template <HalfValue Half, bool maximum> Half halfCompareOf(Half a, Half b) {
    const float x = a.toFloat();
    const float y = b.toFloat();
    if (x != x || y != y) {
        return Half(std::numeric_limits<float>::quiet_NaN());
    }
    if (x != y) {
        return (maximum ? x < y : y < x) ? b : a;
    }
    return Half::fromBits(maximum ? uint16_t(a.bits & b.bits) : uint16_t(a.bits | b.bits));
}

/// `math::min` of two values (:op/math:min_bf, math:min_f6; modules/math/operators.cpp).
template <HalfValue Half> Half halfMin(const Half &a, const Half &b) {
    return halfCompareOf<Half, false>(a, b);
}

/// `math::max` of two values (math:max_bf, math:max_f6).
template <HalfValue Half> Half halfMax(const Half &a, const Half &b) {
    return halfCompareOf<Half, true>(a, b);
}

/// `math::abs` of a value (math:abs_bf, math:abs_f6): the sign bit cleared, which is exact and
/// the only one of the three whose answer differs from an operand's own pattern (`-0` becomes
/// `+0`).
template <HalfValue Half> Half halfAbs(const Half &value) {
    return Half::fromBits(uint16_t(value.bits & 0x7FFFu));
}

} // namespace camel::rt