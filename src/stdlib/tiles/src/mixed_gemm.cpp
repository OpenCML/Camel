// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Dynamically loaded cuBLAS GEMM for native f32 and permitted BF16 computation.

#include "tiles/internal/mixed_gemm.h"
#include "tiles/internal/capability.h"

#include <memory>
#include <vector>
#ifdef CAMEL_TILES_CUDA
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cublas_v2.h>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>

namespace camel::tiles::cuda_detail {
namespace {
namespace fs = std::filesystem;

struct GemmLibraries {
    // cuBLAS imports cuBLAS Lt on Windows. Release the importer first.
    std::unique_ptr<Library> dependency;
    std::unique_ptr<Library> gemm;
};

GemmLibraries openLibraries() {
    const auto nvrtcDirectory = fs::path(CAMEL_TILES_CUDA_NVRTC).parent_path();
#ifdef _WIN32
    std::vector<fs::path> dirs = {nvrtcDirectory};
    if (const auto *root = std::getenv("CUDA_PATH")) {
        dirs.emplace_back(fs::path(root) / "bin" / "x64");
        dirs.emplace_back(fs::path(root) / "bin");
    }
    for (const auto &dir : dirs) {
        for (const char *version : {"13", "12"}) {
            const auto library    = dir / (std::string("cublas64_") + version + ".dll");
            const auto dependency = dir / (std::string("cublasLt64_") + version + ".dll");
            try {
                // Resolve the paired dependency from the toolkit without changing DLL search
                // paths for the process. A loader-path installation can still work below.
                auto lt   = std::make_unique<Library>(std::vector{dependency.string()});
                auto gemm = std::make_unique<Library>(std::vector{library.string()});
                return {std::move(lt), std::move(gemm)};
            } catch (const BackendUnavailable &) {
                continue;
            }
        }
    }
    const std::vector<std::string> paths = {"cublas64_13.dll", "cublas64_12.dll"};
#else
    std::vector<std::string> paths;
    for (const char *name : {"libcublas.so.13", "libcublas.so.12", "libcublas.so"})
        paths.push_back((nvrtcDirectory / name).string());
    paths.insert(paths.end(), {"libcublas.so.13", "libcublas.so.12", "libcublas.so"});
#endif
    try {
        return {nullptr, std::make_unique<Library>(paths)};
    } catch (const BackendUnavailable &) {
        throw GemmUnavailable("cuBLAS shared library could not be loaded");
    }
}

template <class T> T gemmSymbol(Library &library, const char *name) {
    try {
        return library.symbol<T>(name);
    } catch (const std::runtime_error &) {
        throw GemmUnavailable(std::string("missing cuBLAS runtime symbol ") + name);
    }
}

void check(cublasStatus_t status, const char *where) {
    if (status != CUBLAS_STATUS_SUCCESS)
        throw std::runtime_error(
            std::string("cuBLAS ") + where + " failed: " + std::to_string(status));
}
int dimension(size_t size) {
    if (!size || size > INT_MAX)
        throw std::runtime_error("cuBLAS dimension must be positive and fit in int32");
    return static_cast<int>(size);
}
// Map an output batch ordinal to the broadcast operand's matrix ordinal.
size_t batchOffset(size_t ordinal, const Shape &out, const Shape &operand) {
    size_t offset = 0, stride = 1;
    for (size_t d = out.size() - 2; d-- > 0;) {
        const auto coordinate = ordinal % out[d];
        ordinal /= out[d];
        const auto shift = out.size() - operand.size();
        if (d >= shift) {
            if (operand[d - shift] != 1)
                offset += coordinate * stride;
            stride *= operand[d - shift];
        }
    }
    return offset * elements(Shape(operand.end() - 2, operand.end()));
}
} // namespace

struct MixedGemm::Impl {
    std::shared_ptr<Backend> backend;
    GemmLibraries libraries;
    int major             = 0;
    cublasHandle_t handle = nullptr;
    decltype(&::cublasCreate_v2) create;
    decltype(&::cublasDestroy_v2) destroy;
    decltype(&::cublasSetStream_v2) setStream;
    decltype(&::cublasSetMathMode) setMath;
    decltype(&::cublasSetAtomicsMode) setAtomics;
    // The SDK also defines C++ overloads for legacy cudaDataType_t compute. Resolve the C ABI.
    using Gemm = cublasStatus_t(CUBLASWINAPI *)(
        cublasHandle_t, cublasOperation_t, cublasOperation_t, int, int, int, const void *,
        const void *, cudaDataType_t, int, const void *, cudaDataType_t, int, const void *, void *,
        cudaDataType_t, int, cublasComputeType_t, cublasGemmAlgo_t);
    using Batched = cublasStatus_t(CUBLASWINAPI *)(
        cublasHandle_t, cublasOperation_t, cublasOperation_t, int, int, int, const void *,
        const void *, cudaDataType_t, int, long long, const void *, cudaDataType_t, int, long long,
        const void *, void *, cudaDataType_t, int, long long, int, cublasComputeType_t,
        cublasGemmAlgo_t);
    Gemm gemm;
    Batched batched;
    explicit Impl(std::shared_ptr<Backend> value, CUstream stream)
        : backend(std::move(value)), libraries(openLibraries()) {
        auto &library = *libraries.gemm;
        create        = gemmSymbol<decltype(create)>(library, "cublasCreate_v2");
        destroy       = gemmSymbol<decltype(destroy)>(library, "cublasDestroy_v2");
        setStream     = gemmSymbol<decltype(setStream)>(library, "cublasSetStream_v2");
        setMath       = gemmSymbol<decltype(setMath)>(library, "cublasSetMathMode");
        setAtomics    = gemmSymbol<decltype(setAtomics)>(library, "cublasSetAtomicsMode");
        gemm          = gemmSymbol<decltype(gemm)>(library, "cublasGemmEx");
        batched       = gemmSymbol<decltype(batched)>(library, "cublasGemmStridedBatchedEx");
        Current current(backend->api, backend->context);
        backend->api.check(
            backend->api.cuDeviceGetAttribute(
                &major,
                CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR,
                backend->device),
            "query cuBLAS device capability");
        check(create(&handle), "create");
        try {
            check(setStream(handle, reinterpret_cast<cudaStream_t>(stream)), "set stream");
            check(
                setMath(handle, CUBLAS_MATH_DISALLOW_REDUCED_PRECISION_REDUCTION),
                "set FP32 reduction");
            check(setAtomics(handle, CUBLAS_ATOMICS_NOT_ALLOWED), "disable atomics");
        } catch (...) {
            destroy(handle);
            handle = nullptr;
            throw;
        }
    }
    ~Impl() {
        if (handle && backend->api.cuCtxPushCurrent(backend->context) == CUDA_SUCCESS) {
            destroy(handle);
            CUcontext popped;
            backend->api.cuCtxPopCurrent(&popped);
        }
    }
};
MixedGemm::MixedGemm(std::shared_ptr<Backend> backend, CUstream stream)
    : impl(std::make_unique<Impl>(std::move(backend), stream)) {}
MixedGemm::~MixedGemm() = default;

bool MixedGemm::supports(GemmPrecision precision) const noexcept {
    return precision == GemmPrecision::F32 ||
           (precision == GemmPrecision::BF16 && impl->major >= 8);
}

void MixedGemm::run(
    const Program &p, const Node &node, const std::vector<CUdeviceptr> &pointers,
    GemmPrecision precision) {
    if (!supports(precision))
        throw GemmUnavailable("cuBLAS BF16 computation requires an Ampere or newer GPU");
    const auto compute = precision == GemmPrecision::F32 ? CUBLAS_COMPUTE_32F_PEDANTIC
                                                         : CUBLAS_COMPUTE_32F_FAST_16BF;
    Current current(impl->backend->api, impl->backend->context);
    const auto &a = p.nodes[node.inputs[0]].shape, &b = p.nodes[node.inputs[1]].shape;
    size_t m = a[a.size() - 2], k = a.back(), n = b.back();
    const int columns = dimension(n), inner = dimension(k);
    auto *left        = reinterpret_cast<const float *>(pointers[node.inputs[0]]);
    auto *right       = reinterpret_cast<const float *>(pointers[node.inputs[1]]);
    const auto id     = static_cast<size_t>(&node - p.nodes.data());
    auto *output      = reinterpret_cast<float *>(pointers[id]);
    const float alpha = 1, beta = 0;
    const auto invoke = [&](size_t rows, const float *x, const float *y, float *z) {
        // Row-major C=A*B is column-major C^T=B^T*A^T.
        check(
            impl->gemm(
                impl->handle,
                CUBLAS_OP_N,
                CUBLAS_OP_N,
                columns,
                dimension(rows),
                inner,
                &alpha,
                y,
                CUDA_R_32F,
                columns,
                x,
                CUDA_R_32F,
                inner,
                &beta,
                z,
                CUDA_R_32F,
                columns,
                compute,
                CUBLAS_GEMM_DEFAULT),
            "GEMM");
    };
    if (b.size() == 2) {
        invoke(elements(a) / k, left, right, output);
        return;
    }
    const auto batches = elements(Shape(node.shape.begin(), node.shape.end() - 2));
    if (a.size() == b.size() && std::equal(a.begin(), a.end() - 2, b.begin())) {
        check(
            impl->batched(
                impl->handle,
                CUBLAS_OP_N,
                CUBLAS_OP_N,
                columns,
                dimension(m),
                inner,
                &alpha,
                right,
                CUDA_R_32F,
                columns,
                k * n,
                left,
                CUDA_R_32F,
                inner,
                m * k,
                &beta,
                output,
                CUDA_R_32F,
                columns,
                m * n,
                dimension(batches),
                compute,
                CUBLAS_GEMM_DEFAULT),
            "batched GEMM");
    } else {
        for (size_t batch = 0; batch < batches; ++batch)
            invoke(
                m,
                left + batchOffset(batch, node.shape, a),
                right + batchOffset(batch, node.shape, b),
                output + batch * m * n);
    }
}
} // namespace camel::tiles::cuda_detail
#endif
