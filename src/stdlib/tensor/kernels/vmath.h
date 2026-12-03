// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Vectorizable f32 exponentials and the GELU arithmetic that uses them. The range reduction,
// polynomial and exponent assembly can all be inlined into SIMD loops.

#pragma once

#include <bit>
#include <cstdint>

namespace camel::tensor::kernels::vmath {

inline float floatFromBits(uint32_t bits) { return std::bit_cast<float>(bits); }

#define CAMEL_VMATH_FUNCTION inline
#define CAMEL_VMATH_SOURCE(...) __VA_ARGS__
#include "vmath_f32.inl"
#undef CAMEL_VMATH_SOURCE
#undef CAMEL_VMATH_FUNCTION

} // namespace camel::tensor::kernels::vmath
