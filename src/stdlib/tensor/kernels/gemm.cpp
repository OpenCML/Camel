// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * GEMM backend selection and the matmul/linear operators built on it.
 *
 * The builtin backend is compiled from gemm_blocked.inl once per ISA: a
 * portable unit, an AVX2+FMA unit, and an AVX-512F unit (x86-64 builds). The
 * widest unit the CPU and OS support is selected at first use, so default
 * builds stay portable while still using wide vectors where available. Every
 * operator uses it (matmul's canonical algorithm, design principles 7.1).
 * `sgemmLibrary` calls an OpenBLAS the process opened at run time
 * (openblas_library.h) when there is one; the tensor:matmul kernel takes that
 * path when the node's `tensor.kernel` attribute says "library", which
 * tensor::fuse writes for a matmul the 7.3 rule permits (the operator stays
 * `matmul`, design principles 9.6). The library path keeps the canonical kernel
 * below a measured size (libraryPays), so a batched attention product does not
 * pay a per-call library overhead it cannot repay, and it is the canonical
 * kernel whenever no library was opened -- the reading says which, and why.
 *
 * The thread count is the run's own number: `-t`, through `setGemmBudget`. A product
 * that is the whole work is one library call whose own pool takes the budget; a
 * batched product gives the tensor pool the budget and the library one thread per
 * call (`OneLibraryThread`), because its calls run beside each other; the
 * canonical kernel splits its output tiles over the tensor pool. The two counts
 * are never multiplied in any of the three, so `-t 8` puts eight threads on the
 * product, not sixty-four. Rows only, never K, in the canonical split:
 * every output element's accumulation stays inside one call. The curve that
 * decided the split (docs/technical/25_tensor_stack_and_onnx_export.md, "The
 * library GEMM's thread budget") was measured against a library whose pool could
 * not be given the budget; `gemmThreadsUsed()` and `gemmLibraryThreadsUsed()` are
 * what a program can observe.
 *
 * The budget reaches the library's pool when a product the library runs starts, not
 * when the run is configured (`sgemmLibrary` applies it). Sizing the pool while the
 * module loaded gave every program that imported the module a pool it never used,
 * and those workers spin before they sleep, so the CPU charge rose with the thread
 * count while the wall time stayed where it was.
 */

#include "gemm.h"

#include "cpu.h"
#include "elementwise.h"
#include "minmax.h"
#include "openblas_library.h"
#include "parallel.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <vector>

namespace camel::tensor::kernels {

namespace detail {
using SgemmFn = void (*)(
    bool, bool, int64_t, int64_t, int64_t, float, const float *, int64_t, const float *, int64_t,
    float, float *, int64_t);
void sgemmGeneric(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc);
#if defined(CAMEL_TENSOR_HAS_AVX2_UNIT)
void sgemmAvx2(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc);
void sgemmAvx512(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc);
#endif
} // namespace detail

using type::TypeCode;

namespace {

struct BuiltinBackend {
    detail::SgemmFn fn;
    std::string_view name;
};

const BuiltinBackend &builtinBackend() {
    static const BuiltinBackend backend = [] {
#if defined(CAMEL_TENSOR_HAS_AVX2_UNIT)
        const CpuFeatures &cpu = cpuFeatures();
        if (cpu.avx512f) {
            return BuiltinBackend{&detail::sgemmAvx512, "builtin-avx512"};
        }
        if (cpu.avx2Fma) {
            return BuiltinBackend{&detail::sgemmAvx2, "builtin-avx2"};
        }
#endif
        return BuiltinBackend{&detail::sgemmGeneric, "builtin"};
    }();
    return backend;
}

/// Integer matmul for int32 and int64 (and promoted bool) operands; not performance critical.
/// The accumulator is the element type, so int32 products and sums wrap the way int32
/// arithmetic does (design principles 5.1, 7.7).
template <typename T>
void integerGemm(int64_t M, int64_t N, int64_t K, const T *A, const T *B, T *C) {
    for (int64_t i = 0; i < M; ++i) {
        for (int64_t j = 0; j < N; ++j) {
            T acc = 0;
            for (int64_t k = 0; k < K; ++k) {
                acc = static_cast<T>(acc + static_cast<T>(A[i * K + k] * B[k * N + j]));
            }
            C[i * N + j] = acc;
        }
    }
}

struct MatmulPlan {
    Shape outShape;
    Shape batchShape;
    int64_t M = 1, N = 1, K = 1;
    Shape lhsBatch, rhsBatch; // batch extents right-aligned to batchShape
};

MatmulPlan planMatmul(std::span<const int64_t> lhs, std::span<const int64_t> rhs) {
    if (lhs.empty() || rhs.empty()) {
        throw std::invalid_argument("matmul does not accept rank-0 tensors");
    }
    MatmulPlan plan;
    const bool lhsVector = lhs.size() == 1;
    const bool rhsVector = rhs.size() == 1;
    plan.M               = lhsVector ? 1 : lhs[lhs.size() - 2];
    plan.K               = lhs.back();
    const int64_t rhsK   = rhsVector ? rhs[0] : rhs[rhs.size() - 2];
    plan.N               = rhsVector ? 1 : rhs.back();
    if (plan.K != rhsK) {
        throw ShapeError(
            "matmul inner dimensions differ: " + std::to_string(plan.K) + " vs " +
            std::to_string(rhsK));
    }
    const auto lhsBatch = lhs.subspan(0, lhs.size() - (lhsVector ? 1 : 2));
    const auto rhsBatch = rhs.subspan(0, rhs.size() - (rhsVector ? 1 : 2));
    plan.batchShape     = broadcastShapes(lhsBatch, rhsBatch);
    plan.lhsBatch.assign(plan.batchShape.size() - lhsBatch.size(), 1);
    plan.lhsBatch.insert(plan.lhsBatch.end(), lhsBatch.begin(), lhsBatch.end());
    plan.rhsBatch.assign(plan.batchShape.size() - rhsBatch.size(), 1);
    plan.rhsBatch.insert(plan.rhsBatch.end(), rhsBatch.begin(), rhsBatch.end());
    plan.outShape = plan.batchShape;
    if (!lhsVector) {
        plan.outShape.push_back(plan.M);
    }
    if (!rhsVector) {
        plan.outShape.push_back(plan.N);
    }
    return plan;
}

/// Offset (in matrices) of batch index `b` within an operand whose batch extents are `extents`.
int64_t batchOffset(const Shape &batchShape, const Shape &extents, int64_t b) {
    int64_t offset = 0, stride = 1;
    for (size_t d = batchShape.size(); d-- > 0;) {
        const int64_t idx = b % batchShape[d];
        b /= batchShape[d];
        if (extents[d] != 1) {
            offset += idx * stride;
        }
        stride *= extents[d];
    }
    return offset;
}

} // namespace

namespace {

/// Sets the library's own pool. Clamped to at least one; a run that opened no library has no pool
/// to size, and the canonical kernel uses the tensor pool instead (openblas_library.h).
void applyLibraryThreads(int threads) { blas::setLibraryThreads(std::max(threads, 1)); }

/// The thread count the GEMM path had for its most recent call (gemm.h, `gemmThreadsUsed`).
std::atomic<int> gGemmThreadsUsed{1};

void noteGemmThreads(int threads) { gGemmThreadsUsed.store(std::max(threads, 1)); }

/// The library's own thread count for the most recent call (gemm.h, `gemmLibraryThreadsUsed`):
/// the count the library answered with, or 0 when the canonical kernel ran.
std::atomic<int> gGemmLibraryThreadsUsed{1};

/// The run's own number, as `setGemmBudget` last recorded it: what the library's pool is sized to
/// when a product it runs starts (`sgemmLibrary`), and what a scope that held it at one thread goes
/// back to when it ends (`OneLibraryThread`).
std::atomic<int> gLibraryBudget{1};

void noteGemmLibraryThreads(int threads) {
    gGemmLibraryThreadsUsed.store(std::max(threads, 0));
}

} // namespace

void sgemm(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc) {
    // The canonical kernel splits its output tiles over the tensor pool, and runs serially inside
    // a region. It reports the width of that split, not the library's one thread per call: the
    // canonical path is the one that spends the pool.
    noteGemmThreads(insideParallelRegion() ? 1 : numThreads());
    noteGemmLibraryThreads(0);
    builtinBackend().fn(transA, transB, M, N, K, alpha, A, lda, B, ldb, beta, C, ldc);
}

void dgemm(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, double alpha, const double *A,
    int64_t lda, const double *B, int64_t ldb, double beta, double *C, int64_t ldc) {
    // The canonical algorithm in double: one output element at a time, a chain of multiply-adds in
    // ascending k from +0, alpha and beta applied after the chain. Serial on purpose -- the f32
    // kernel's packed, register-tiled, tile-parallel path is what makes f32 the fast one; this is
    // the reference loop, and a product that needs it can read it. `beta == 0` does not read C
    // (sgemm's rule): C is then an output, not an accumulator.
    for (int64_t i = 0; i < M; ++i) {
        for (int64_t j = 0; j < N; ++j) {
            double acc = 0.0;
            for (int64_t k = 0; k < K; ++k) {
                const double a = transA ? A[k * lda + i] : A[i * lda + k];
                const double b = transB ? B[j * ldb + k] : B[k * ldb + j];
                acc += a * b;
            }
            double *c = C + i * ldc + j;
            *c        = beta == 0.0 ? alpha * acc : alpha * acc + beta * (*c);
        }
    }
}

namespace {

/// Whether one GEMM call has enough work for the library to repay its call and
/// packing overhead. Paired macrobenchmarks, one thread, same process, OpenBLAS 0.3.20 against
/// the canonical kernel (median of 10, `sum` forcing the result; raw library before this guard),
/// library vs canonical:
///   1024^3                    20.2 vs 24.0 ms  -> library
///   2048x1024x1024            39.8 vs 46.7 ms  -> library
///   2048x1024x2048            79.3 vs 93.1 ms  -> library
///   2048x2048x1024            76.8 vs 89.2 ms  -> library
///   1024x2048x1024            38.8 vs 44.5 ms  -> library
///   32x64x64x16 (134M)        15.7 vs 12.1 ms  -> canonical
///   256x64x128 (2.1M)          0.081 vs 0.075 ms -> canonical
/// The crossover lies between 1.3e8 and 1.1e9 multiply-adds per call; 2^30 is the measured
/// large side and the natural "one large GEMM" boundary. A batched matmul is decided per call,
/// so many small attention products stay on the canonical kernel. After the guard the small
/// cells run the same kernel both ways and their difference is measurement noise.
constexpr int64_t kLibraryMinProducts = int64_t(1) << 30;

bool libraryPays(int64_t M, int64_t N, int64_t K) {
    if (M <= 0 || N <= 0 || K <= 0) {
        return false;
    }
    // Long double keeps the product from wrapping on a shape no real tensor has, and the
    // comparison is exact for the integers in range.
    return static_cast<long double>(M) * N * K >=
           static_cast<long double>(kLibraryMinProducts);
}

/// True on the thread that has a `OneLibraryThread` alive. A batch too small for the pool runs its
/// calls one after another on the caller, with no region to mark them, so this is what tells such a
/// call that the library is held at one thread and the budget must not be applied on top of it.
thread_local bool tHeldAtOne = false;

/**
 * The library's own pool at one thread for the duration of one batched product, and back to the
 * run's budget after it.
 *
 * A batched product is not one call: the tensor pool splits the batch, so each call runs beside the
 * others, and a call that also took the whole budget would put `batches x budget` threads on
 * `budget` cores. The batch is where the pool spends the budget, so the library takes one thread
 * there; a product that is the whole work (one call, nothing else running) takes the budget
 * instead. The two arrangements are alternatives, and which one a call is in is decided by its
 * caller.
 */
class OneLibraryThread {
  public:
    OneLibraryThread() {
        tHeldAtOne = true;
        applyLibraryThreads(1);
    }
    ~OneLibraryThread() {
        tHeldAtOne = false;
        applyLibraryThreads(gLibraryBudget.load());
    }
    OneLibraryThread(const OneLibraryThread &)            = delete;
    OneLibraryThread &operator=(const OneLibraryThread &) = delete;
};

/**
 * One library call: the whole product, with the library's own pool at the thread count it holds --
 * the run's budget outside a batch, one thread inside one (`OneLibraryThread`). `gemm_threads()`
 * reports the pool that split the product: 1 here, because the library's pool is the one that
 * spends the budget. `gemm_library_threads()` reports the count the library says it has.
 */
void sgemmLibraryCall(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc) {
    const blas::Library &opened = blas::library();
    if (opened.opened && opened.sgemm != nullptr) {
        opened.sgemm(
            blas::kRowMajor,
            transA ? blas::kTranspose : blas::kNoTranspose,
            transB ? blas::kTranspose : blas::kNoTranspose,
            static_cast<int>(M),
            static_cast<int>(N),
            static_cast<int>(K),
            alpha,
            A,
            static_cast<int>(lda),
            B,
            static_cast<int>(ldb),
            beta,
            C,
            static_cast<int>(ldc));
        noteGemmLibraryThreads(opened.getThreads != nullptr ? std::max(opened.getThreads(), 1) : 1);
        return;
    }
    // No library, or one that opened without a cblas_sgemm: the canonical kernel, which reports
    // itself as 0 library threads (openblas_library.h#statusLine says which and why).
    noteGemmLibraryThreads(0);
    builtinBackend().fn(transA, transB, M, N, K, alpha, A, lda, B, ldb, beta, C, ldc);
}

} // namespace

void sgemmLibrary(
    bool transA, bool transB, int64_t M, int64_t N, int64_t K, float alpha, const float *A,
    int64_t lda, const float *B, int64_t ldb, float beta, float *C, int64_t ldc) {
    const blas::Library &opened = blas::library();
    if (!opened.opened || opened.sgemm == nullptr || !libraryPays(M, N, K)) {
        // (the threshold is a whole-work decision: a product this small is not a place where the
        // library's pool earns its start-up, and the pool below splits rows instead)
        // No library open, or a product below the library's threshold: the canonical kernel,
        // through `sgemm` so that `gemm_threads()` reports the pool it actually split over.
        sgemm(transA, transB, M, N, K, alpha, A, lda, B, ldb, beta, C, ldc);
        return;
    }
    // One whole call, and the library's own pool takes the run's budget (`setGemmBudget`). The
    // rows are not split over the tensor pool as well: with the library's pool spending the
    // budget there is one pool and not two, and two pools at `-t 8` would be sixty-four threads
    // over eight cores. The two-thread arrangement this replaces (rows split over the pool, one
    // library thread per chunk) was for a library whose own pool could not be given the budget;
    // the fallback kernel still spends the pool that way.
    //
    // The budget is applied here, once, rather than when the run was configured: the library
    // creates its workers when it is first asked for more than one, they spin before they sleep,
    // and a program that never starts a product the library runs should start none of them. A call
    // inside a region is a batch chunk, where `OneLibraryThread` holds the library at one thread
    // and the pool splits the batch, so the budget is not applied on top of it; neither is it on a
    // batch that ran on the caller without a region (`tHeldAtOne`).
    if (!insideParallelRegion() && !tHeldAtOne) {
        applyLibraryThreads(gLibraryBudget.load());
    }
    noteGemmThreads(1);
    sgemmLibraryCall(transA, transB, M, N, K, alpha, A, lda, B, ldb, beta, C, ldc);
}

std::string_view gemmBackendName() { return builtinBackend().name; }

std::string_view libraryGemmName() {
    // `openblas@bin/openblas.dll` when the run opened one, the builtin kernel's name when it did
    // not. `gemmLibraryStatus()` is the same line with the version and the digest.
    if (blas::library().opened) {
        return blas::statusLine();
    }
    return builtinBackend().name;
}

std::string_view gemmLibraryStatus() { return blas::statusLine(); }

void setGemmBudget(int threads) {
    // The run's number, recorded and not applied: a product that is the whole work is one library
    // call whose pool takes it, a batched product gives the tensor pool the budget and the library
    // one thread (`OneLibraryThread`), and a run with no library opened splits over the tensor
    // pool. The two counts are never multiplied in any of the three. The library's pool is sized
    // when such a product starts (`sgemmLibrary`), so a run that never multiplies starts no
    // library worker and a run that does starts exactly as many as it was given.
    gLibraryBudget.store(std::max(threads, 1));
}

int gemmThreadsUsed() { return gGemmThreadsUsed.load(); }

int gemmLibraryThreadsUsed() { return gGemmLibraryThreadsUsed.load(); }

bool libraryGemmRuns(int64_t M, int64_t N, int64_t K) { return libraryPays(M, N, K); }

Shape matmulShape(std::span<const int64_t> lhs, std::span<const int64_t> rhs) {
    return planMatmul(lhs, rhs).outShape;
}

Tensor matmul(const Array *lhs, const Array *rhs, mm::IAllocator &allocator, bool library) {
    const auto gemm = library ? &sgemmLibrary : &sgemm;
    const MatmulPlan plan  = planMatmul(lhs->shapeSpan(), rhs->shapeSpan());
    // The product of two arrays is computed in the one element type they state: matmul refuses a
    // pair of different element types before it answers a type (ops/linalg_ops.cpp,
    // refuseMixedElementTypes), so a graph reaching this kernel with such a pair was built
    // without the operator's inference. The kernel reports that rather than converting silently.
    if (lhs->dtype() != rhs->dtype()) {
        throw std::invalid_argument(
            "the two operands have different element types ('" +
            elementTypeSpelling(lhs->dtype()) + "' and '" + elementTypeSpelling(rhs->dtype()) +
            "'): a tensor operator computes in one element type, and there is no implicit "
            "conversion between numeric types");
    }
    const TypeCode outType = lhs->dtype();
    // A bf16 or f16 matmul is the f32 multiplication of the exactly widened operands, rounded
    // once into the element type when the result is stored: the same one arithmetic path as
    // the elementwise operators (dtype.h), with f32 as the accumulator the declaration states.
    // The result type stays the element type the program wrote.
    if (outType == TypeCode::BFloat16 || outType == TypeCode::Float16) {
        // A widened operand is a private copy owned here; an operand already at f32 is borrowed.
        Tensor wideLhsOwner =
            lhs->dtype() == TypeCode::Float32 ? Tensor() : cast(lhs, TypeCode::Float32, allocator);
        Tensor wideRhsOwner =
            rhs->dtype() == TypeCode::Float32 ? Tensor() : cast(rhs, TypeCode::Float32, allocator);
        const Array *wideLhs = wideLhsOwner.get() != nullptr ? wideLhsOwner.get() : lhs;
        const Array *wideRhs = wideRhsOwner.get() != nullptr ? wideRhsOwner.get() : rhs;
        Tensor product       = matmul(wideLhs, wideRhs, allocator, library);
        return cast(product.get(), outType, allocator);
    }
    const TypeCode compute = outType == TypeCode::Bool ? TypeCode::Int64 : outType;
    Tensor aOwner          = lhs->dtype() == compute ? Tensor() : cast(lhs, compute, allocator);
    Tensor bOwner          = rhs->dtype() == compute ? Tensor() : cast(rhs, compute, allocator);
    const Array *a         = aOwner.get() != nullptr ? aOwner.get() : lhs;
    const Array *b         = bOwner.get() != nullptr ? bOwner.get() : rhs;
    Tensor outOwner(createTensor(compute, plan.outShape, allocator));
    Array *out = outOwner.get();

    const int64_t batches = static_cast<int64_t>(numelOf(plan.batchShape));
    const int64_t aSize = plan.M * plan.K, bSize = plan.K * plan.N, cSize = plan.M * plan.N;
    // A batched product's calls run beside each other, one per batch chunk of the tensor pool, so
    // the library keeps one thread here and the pool spends the budget. The library takes the whole
    // budget only for a product that is the whole work (`sgemmLibrary`, one call and nothing else
    // running): `batches x budget` threads on `budget` cores would be the second pool.
    // (a 2-D product is one batch of one, and it is the whole work: it goes through
    // `sgemmLibrary` below, where the library takes the budget)
    std::optional<OneLibraryThread> oneLibraryThread;
    if (batches > 1 && compute == TypeCode::Float32 && library) {
        oneLibraryThread.emplace();
    }
    // Many small matrices: parallelize over the batch (inner GEMMs then run serially).
    parallelFor(batches, 1, [&](int64_t begin, int64_t end) {
        for (int64_t batch = begin; batch < end; ++batch) {
            const int64_t aOff = batchOffset(plan.batchShape, plan.lhsBatch, batch) * aSize;
            const int64_t bOff = batchOffset(plan.batchShape, plan.rhsBatch, batch) * bSize;
            if (compute == TypeCode::Float32) {
                gemm(
                    false,
                    false,
                    plan.M,
                    plan.N,
                    plan.K,
                    1.0f,
                    a->dataAs<float>() + aOff,
                    plan.K,
                    b->dataAs<float>() + bOff,
                    plan.N,
                    0.0f,
                    out->dataAs<float>() + batch * cSize,
                    plan.N);
            } else if (compute == TypeCode::Float64) {
                dgemm(
                    false,
                    false,
                    plan.M,
                    plan.N,
                    plan.K,
                    1.0,
                    a->dataAs<double>() + aOff,
                    plan.K,
                    b->dataAs<double>() + bOff,
                    plan.N,
                    0.0,
                    out->dataAs<double>() + batch * cSize,
                    plan.N);
            } else if (compute == TypeCode::Int32) {
                integerGemm<int32_t>(
                    plan.M,
                    plan.N,
                    plan.K,
                    a->dataAs<int32_t>() + aOff,
                    b->dataAs<int32_t>() + bOff,
                    out->dataAs<int32_t>() + batch * cSize);
            } else {
                integerGemm<int64_t>(
                    plan.M,
                    plan.N,
                    plan.K,
                    a->dataAs<int64_t>() + aOff,
                    b->dataAs<int64_t>() + bOff,
                    out->dataAs<int64_t>() + batch * cSize);
            }
        }
    });
    if (compute != outType) {
        return cast(out, outType, allocator);
    }
    return outOwner;
}

Tensor linear(const Array *x, const Array *weight, const Array *bias, mm::IAllocator &allocator) {
    if (weight->rank() != 2) {
        throw std::invalid_argument("linear expects a rank-2 weight [in, out]");
    }
    if (x->rank() == 0 || x->dim(x->rank() - 1) != weight->dim(0)) {
        throw ShapeError("linear: input feature dimension does not match weight rows");
    }
    const int64_t out = weight->dim(1);
    if (bias && !(bias->rank() == 1 && bias->dim(0) == out)) {
        throw ShapeError("linear expects a rank-1 bias [out]");
    }
    const bool allFloat = x->dtype() == TypeCode::Float32 && weight->dtype() == TypeCode::Float32 &&
                          (!bias || bias->dtype() == TypeCode::Float32);
    if (!allFloat) {
        Tensor product = matmul(x, weight, allocator);
        if (!bias) {
            return product;
        }
        return binary(BinaryOp::Add, Operand::of(product.get()), Operand::of(bias), allocator);
    }
    const int64_t in = weight->dim(0);
    const int64_t M  = static_cast<int64_t>(x->numel()) / std::max<int64_t>(in, 1);
    Shape outShape   = x->shapeVector();
    outShape.back()  = out;
    Array *y  = createTensor(TypeCode::Float32, outShape, allocator);
    float *dst       = y->dataAs<float>();
    float beta       = 0.0f;
    if (bias) {
        const float *pb = bias->dataAs<float>();
        for (int64_t i = 0; i < M; ++i) {
            std::memcpy(dst + i * out, pb, static_cast<size_t>(out) * sizeof(float));
        }
        beta = 1.0f;
    }
    sgemm(
        false,
        false,
        M,
        out,
        in,
        1.0f,
        x->dataAs<float>(),
        in,
        weight->dataAs<float>(),
        out,
        beta,
        dst,
        out);
    return Tensor(y);
}

} // namespace camel::tensor::kernels
