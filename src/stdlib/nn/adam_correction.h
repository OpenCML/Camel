// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <bit>
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdint>

#include "adam_correction_steps.h"

namespace camel::nn::correction {

inline double add(double a, double b) {
    volatile double value = a + b;
    return value;
}
inline double subtract(double a, double b) {
    volatile double value = a - b;
    return value;
}
inline double multiply(double a, double b) {
    volatile double value = a * b;
    return value;
}

CAMEL_ADAM_CORRECTION(inline, add, subtract, multiply, std::fma)

inline bool matchesPair(double beta1, double beta2, int64_t step, double first, double second) {
    const auto inDomain = [](double beta) {
        const auto bits = std::bit_cast<uint64_t>(beta);
        return bits <= std::bit_cast<uint64_t>(1.0) || bits == std::bit_cast<uint64_t>(-0.0);
    };
    if (step <= 0 || step > (int64_t{1} << 53) || std::fegetround() != FE_TONEAREST ||
        !inDomain(beta1) || !inDomain(beta2))
        return false;
    const int savedErrno = errno;
    std::fenv_t environment;
    if (std::feholdexcept(&environment) != 0) {
        errno = savedErrno;
        return false;
    }
    const auto matches = [&](double beta, double reference) {
        return std::bit_cast<uint64_t>(tiles_adam_correction(beta, step)) ==
               std::bit_cast<uint64_t>(reference);
    };
    // CUDA's binary64 RN operations retain subnormals. Check input and output
    // treatment in the host environment used for the candidate as well.
    const volatile double minNormal    = 0x1p-1022;
    const volatile double minSubnormal = 0x1p-1074;
    const bool gradualUnderflow =
        std::bit_cast<uint64_t>(add(minNormal, minSubnormal)) == 0x0010000000000001ULL &&
        std::bit_cast<uint64_t>(multiply(minNormal, 0.5)) == 0x0008000000000000ULL;
    const bool accepted = gradualUnderflow && matches(beta1, first) && matches(beta2, second);
    const bool restored = std::fesetenv(&environment) == 0;
    errno               = savedErrno;
    return accepted && restored;
}

} // namespace camel::nn::correction

#undef CAMEL_ADAM_CORRECTION
