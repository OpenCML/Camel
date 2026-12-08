// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * General matrix multiply and the tensor-level operators built on it.
 *
 * `sgemm` computes C = alpha * op(A) * op(B) + beta * C for row-major float
 * matrices, where op(X) is X or X^T. Each element of op(A) * op(B) is matmul's
 * canonical algorithm (design principles 7.1): a chain of fused multiply-adds
 * in ascending k from +0; alpha and beta are applied after the chain
 * (gemm_blocked.inl). It is the builtin backend: cache-blocked, packed,
 * register-tiled, parallel over tiles; the same bits on every processor.
 * `gemmBackendName()` reports which ISA unit runs it.
 *
 * `sgemmLibrary` forwards to cblas_sgemm when the build has a CBLAS (CMake
 * option CAMEL_TENSOR_BLAS, on by default; without one it forwards to `sgemm`).
 * A BLAS library chooses its own order and grouping of the accumulation (and
 * may not fuse the multiply-adds), so it does not follow the canonical
 * algorithm: it runs behind `tensor:matmul` and `matmul_grad_lhs/rhs` when the
 * node's `tensor.kernel` attribute says "library", which `tensor::fuse` writes
 * for a product the 7.3 rule lets use it (default mode; safe mode withholds it).
 * Below 2^30 multiply-adds per call, sgemmLibrary uses the canonical kernel:
 * paired measurements put the library's advantage only above that size, and a
 * batched attention product must not pay a per-call overhead it cannot repay.
 * The operator stays `matmul` (design principles 9.6). `libraryGemmName()`
 * reports what sgemmLibrary calls. The library runs one thread per call: a
 * product that is the whole work splits its output rows over the tensor pool
 * (rows only, so every output element's sum stays inside one call), and each
 * chunk's library call is one thread. Its own worker pool is the second pool
 * the tensor pool would compete with.
 *
 * `matmul` follows NumPy semantics: rank-1 operands are promoted to a row or
 * column vector and the promoted dimension is removed from the result; leading
 * (batch) dimensions broadcast.
 */

#pragma once

#include "../tensor.h"
#include "elementwise.h"

#include <string_view>

namespace camel::tensor::kernels {

void sgemm(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc);

void sgemmLibrary(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc);

/// The f64 counterpart of `sgemm`: the same signature, the same canonical algorithm (a chain of
/// multiply-adds in ascending k from +0, then alpha and beta), one plain loop instead of the f32
/// kernel's packed register-tiled path. It exists because an f64 tensor is computed in f64 and
/// never narrowed to f32 (dtype.h): the f32 kernel is the fast one, this one is the reference one,
/// which is what an f64 product gets. There is no library arm: `sgemmLibrary` is f32.
void dgemm(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, double alpha, const double *A,
    int64_t lda, const double *B, int64_t ldb, double beta, double *C, int64_t ldc);

std::string_view gemmBackendName();

/// The kernel a `tensor.kernel = "library"` product calls: `openblas@<path>` when the run opened
/// OpenBLAS (`openblas_library.h`), the builtin kernel's name when it did not (`sgemmLibrary`
/// still answers, on the canonical kernel, so a program never has to ask before a product).
std::string_view libraryGemmName();

/// The whole account a reading writes: `openblas@<path> version=<v> sha256=<h>` or
/// `builtin (openblas not opened: <every candidate, with the loader's error>)`.
std::string_view gemmLibraryStatus();

/// Records the run's own thread number (`-t`) as the GEMM path's budget: the library's own pool
/// when one was opened, because a whole-work product is then one library call and the library
/// spends the budget; the canonical kernel's tensor pool otherwise. The two are never multiplied
/// -- see `sgemmLibrary`. Nothing is applied to the library here: its pool is sized when a product
/// it runs starts, so a run that never multiplies starts no library worker.
void setGemmBudget(int threads);

/// The thread count the GEMM path had for its most recent call: the tensor-pool chunks that split
/// a whole-work library product (the pool's width for a canonical call, or 1 inside a region), and
/// 1 for a library call inside a batch chunk. What a program sees as the tensor module's
/// `gemm_threads()`.
int gemmThreadsUsed();

/// The library's own thread count for the most recent call, as the library reports it
/// (`openblas_get_num_threads`): the run's budget for a product that is the whole work, one thread
/// for a call inside a batched product (`OneLibraryThread`), 0 when the canonical kernel ran. What
/// a program sees as the tensor module's `gemm_library_threads()`.
int gemmLibraryThreadsUsed();

/// Whether `sgemmLibrary` would run the library GEMM, or the canonical kernel, for a product of
/// these extents: `kernels/gemm.cpp#libraryPays`, asked by whoever has to know which bits a
/// `tensor.kernel = "library"` product will have. A consumer that must reproduce those bits can
/// only promise them when this answers false, because then the product is the canonical kernel's.
bool libraryGemmRuns(int64_t M, int64_t N, int64_t K);

/// Result shape of matmul(lhs, rhs). Throws std::invalid_argument when inner extents differ.
Shape matmulShape(std::span<const int64_t> lhs, std::span<const int64_t> rhs);

/// lhs @ rhs; f32 products by sgemm (canonical), or by sgemmLibrary when `library` is set.
Array *matmul(
    const Array *lhs, const Array *rhs, mm::IAllocator &allocator,
    bool library = false);

/// y = x @ weight (+ bias). `weight` is [in, out]; `bias` is [out] or null.
Array *linear(
    const Array *x, const Array *weight, const Array *bias,
    mm::IAllocator &allocator);

} // namespace camel::tensor::kernels
