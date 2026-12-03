// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Each instruction-set unit inlines the shared ordered f32 GELU gradient in one loop.

#include "vmath.h"

#include <cstdint>

namespace camel::tensor::kernels::detail {

void CAMEL_GELU_GRAD_ENTRY(const float *x, const float *dy, float *out, int64_t count) {
    for (int64_t i = 0; i < count; ++i)
        out[i] = vmath::geluGrad(x[i], dy[i]);
}

} // namespace camel::tensor::kernels::detail
