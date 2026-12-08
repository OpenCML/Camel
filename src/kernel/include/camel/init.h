// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/utils/dll_path.h"
#include "camel/utils/env.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <mutex>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace camel {

/// Host-side initialization (SDK tools such as camel, camel-cpp, etc.): set up
/// library search paths and call this before using libcamel; idempotent.
/// Intended for executables running inside the SDK, with the exe directory as
/// the base (exe/, exe/libs, exe/../libs).
inline std::atomic<bool> &runtimeInitialized() {
    static std::atomic<bool> initialized{false};
    return initialized;
}

/// What a program or a tool writes to standard output and standard error is the same bytes on
/// every platform: a line ends with a line feed. On Windows the C runtime opens both in text
/// mode and writes CR LF for every line feed, which changes program output, JSON diagnostics
/// and everything that is compared with a recorded text. Standard input is left alone: a line
/// typed at a console ends with CR LF there, and text mode is what removes the CR.
inline void useBinaryStandardOutput() {
#ifdef _WIN32
    std::fflush(stdout);
    std::fflush(stderr);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
}

inline void initialize() {
    runtimeInitialized().store(true, std::memory_order_release);
    static std::once_flag once;
    std::call_once(once, []() {
        useBinaryStandardOutput();
        // A linked BLAS creates its worker pool in a constructor, at the machine's thread count,
        // when the module that links it is loaded. The tensor module sets the count through the
        // library's API, but that runs after the constructor: the pool is already there, alive and
        // unused, and even `-t 1` still has it. Seed the count before anything can be loaded, so
        // the library starts with one thread and the tensor pool is the process's only pool
        // (without this, 31 threads on a 32-thread host, on the canonical path too).
        //
        // A value the user set is left alone. Setting either variable re-introduces the second
        // pool, so the single-pool promise is conditional on them being unset; the GEMM path gives
        // the library pool only the run's own `-t` number, and only when a product the library runs
        // starts (stdlib/tensor/kernels/gemm.cpp#setGemmBudget), so a value above one is a pool the
        // user asked for beside the tensor pool rather than one the run installs.
        for (const char *name : {"OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS"}) {
            if (getEnv(name).empty()) {
                setEnv(name, "1");
            }
        }
        // A library worker waiting for work spins for the library's own timeout (26 s in the
        // OpenBLAS this host opens) before it sleeps, and a product's workers outlive the product:
        // a run that starts a pool and then prints, checks its bits or exits pays for that spin
        // until the process ends. One second keeps a burst of products warm and stops a finished
        // one from costing CPU for the rest of the run. Measured with the eight-thread pool: eight
        // workers cost 1076 ms of CPU over a 400 ms run and bought 4% of wall time
        // (test/plans/feat/modules/threads.plan.toml).
        if (getEnv("OPENBLAS_THREAD_TIMEOUT").empty()) {
            setEnv("OPENBLAS_THREAD_TIMEOUT", "1");
        }
        camel::utils::setupLibrarySearchPathForHost();
        auto installRoot = camel::utils::resolveInstallRoot();
        namespace fs     = std::filesystem;
        if (!fs::exists(installRoot / "bin") || !fs::exists(installRoot / "libs") ||
            !fs::exists(installRoot / "stdlib")) {
            std::cerr << "[camel] Warning: detected install root '"
                      << camel::utils::pathToUtf8(installRoot)
                      << "' misses one or more standard directories (bin/libs/stdlib)."
                      << " Set CAMEL_HOME to a valid SDK root if runtime loading fails.\n";
        }
    });
}

/// Host-side finalization: release global resources registered by initialize();
/// idempotent.
inline void finalize() {
    if (!runtimeInitialized().exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    // One finalization entry point: release global objects here as they are added.
}

/// Scope lifetime guard: call initialize() on construction and finalize() on destruction.
class ScopedRuntime {
  public:
    ScopedRuntime() { initialize(); }
    ~ScopedRuntime() { finalize(); }

    ScopedRuntime(const ScopedRuntime &)            = delete;
    ScopedRuntime &operator=(const ScopedRuntime &) = delete;
    ScopedRuntime(ScopedRuntime &&)                 = delete;
    ScopedRuntime &operator=(ScopedRuntime &&)      = delete;
};

} // namespace camel
