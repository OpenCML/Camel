// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * OpenBLAS, opened at run time.
 *
 * The tree vendors no CBLAS header and links no BLAS: the few types and symbols this file needs are
 * declared here, and the library is opened the way ONNX Runtime is
 * (`src/stdlib/onnx/ort_library.h`): a platform loader call on a name, then the addresses of the
 * four functions the GEMM path uses. A build on a machine with cblas.h and a build on one without
 * are the same binary, and there is one build configuration to read rather than two (the
 * compile-time `CAMEL_TENSOR_BLAS` option and its `find_package(BLAS)` arm are gone).
 *
 * Where it is looked for is fixed and ordered: the directory the executable is in first, then the
 * platform's own search (the `PATH` on Windows, `LD_LIBRARY_PATH` on Linux). The executable's
 * directory comes first so that a library placed beside the installation is the one used even when
 * the machine also has one installed system-wide: a run's GEMM source must not depend on what
 * happens to be on `PATH`. A reading that wants a particular build points the platform loader at
 * it for the process (`PATH`/`LD_LIBRARY_PATH`); there is no `CAMEL_*` variable for the library,
 * because the library's position is not a setting (design principles 10).
 *
 * What was opened is reported, not assumed: `Library::status` is the line a reading meta carries
 * ("openblas@bin/openblas.dll version=0.3.34 sha256=…", or "builtin (openblas not opened: …)" with
 * every candidate name tried and the loader's error). A machine without the library therefore
 * says so, and the canonical kernel it falls back to is the one the numbers came from.
 *
 * Threads: the library's own pool is seeded to one thread at open, before anything runs, and
 * settable afterwards (`openblas_set_num_threads`). The GEMM path sets it from the run's thread
 * budget (`-t`), and the product is one whole call, not rows split over the tensor pool: with the
 * library's own pool taking the budget there is one pool, and the two-pool arrangement that the
 * rows split served (one library thread per chunk) is what the fallback kernel does instead.
 */

#pragma once

#include <string>
#include <string_view>

namespace camel::tensor::kernels::blas {

/// The CBLAS enumerations, by value: `CblasRowMajor` is 101 and `CblasNoTrans`/`CblasTrans` are
/// 111/112 in the header the tree does not vendor. These are the values cblas.h has published for
/// every release the library is opened from.
inline constexpr int kRowMajor    = 101;
inline constexpr int kNoTranspose = 111;
inline constexpr int kTranspose   = 112;

using SgemmFn = void (*)(
    int order, int transA, int transB, int m, int n, int k, float alpha, const float *a, int lda,
    const float *b, int ldb, float beta, float *c, int ldc);
using SetNumThreadsFn = void (*)(int threads);
using GetNumThreadsFn = int (*)();

/// The library this process opened, and what it says about itself.
struct Library {
    bool opened = false;
    /// The file's absolute path, as the loader reports it (`dladdr`/`GetModuleFileName`): the file
    /// that is actually mapped, not the name that was asked for.
    std::string path;
    /// `path` as a reading writes it: relative to the directory the executable is in when it is
    /// below it (so a reading stays meaningful when the installation moves), the absolute path
    /// otherwise.
    std::string display;
    /// The version from `openblas_get_config()` ("0.3.34" for "OpenBLAS 0.3.34 …"), "unknown" when
    /// the function is absent or its string does not start with "OpenBLAS".
    std::string version;
    /// The loader's own account of the failure, every path tried with the loader's error for it, or
    /// the reason an opened file is unusable (no `cblas_sgemm`): part of `statusLine()`.
    std::string statusSuffix;
    /// The loader's handle, kept for the run (`dlclose`/`FreeLibrary` never runs: the library's
    /// statics must outlive everything the run does).
    void *handle = nullptr;

    SgemmFn sgemm              = nullptr;
    SetNumThreadsFn setThreads = nullptr;
    GetNumThreadsFn getThreads = nullptr;
};

/// The one library this process opened, opened by the first call and kept for the run.
const Library &library();

/// The whole story, as a reading writes it: `openblas@<display> version=<v> sha256=<h>
/// threads=<n>`, or `builtin (openblas not opened: tried <path>, …)`: every path tried, in the
/// order tried, and the two ways to make the library found. The file's half (path, version, digest)
/// is read once, the first time this is asked; the thread count is asked of the library on every
/// call, because a budget set after the load changes it and a reading must not carry the count from
/// the load.
const std::string &statusLine();

/// Asks the library how many threads it has right now and answers it: what a reading of
/// "the BLAS thread count" is, rather than our own bookkeeping of what was requested.
int libraryThreads();

/// Sets the library's own pool (clamped to at least one). A no-op when nothing was opened, so the
/// caller does not have to ask first.
void setLibraryThreads(int threads);

} // namespace camel::tensor::kernels::blas