// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Submission-owned cuBLAS GEMM with FP32 graph boundaries.

#pragma once
#ifdef CAMEL_TILES_CUDA
#include "tiles/internal/cuda_backend.h"
#include "tiles/program.h"
#include <memory>
#include <stdexcept>
#include <vector>

namespace camel::tiles::cuda_detail {
enum class GemmPrecision { F32, BF16 };

// A missing library, symbol, or device capability before any GEMM is enqueued.
class GemmUnavailable : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

class MixedGemm {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    MixedGemm(std::shared_ptr<Backend> backend, CUstream stream);
    ~MixedGemm();
    MixedGemm(const MixedGemm &) = delete;
    bool supports(GemmPrecision precision) const noexcept;
    void
    run(const Program &program, const Node &node, const std::vector<CUdeviceptr> &pointers,
        GemmPrecision precision = GemmPrecision::BF16);
};
} // namespace camel::tiles::cuda_detail
#endif
