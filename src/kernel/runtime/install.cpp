// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/install.h"
#include "camel/core/module/source_loader.h"

#include "camel/execute/pass_kernels.kernel.generated.h"
#include "camel/registrations.kernel.analysis.generated.h"
#include "camel/utils/log.h"

#include <atomic>
#include <cstddef>
#include <mutex>

namespace camel::runtime::detail {

namespace {
std::once_flag kernelAnalysisOnce;
std::atomic<bool> kernelInstalledFlag{false};
} // namespace

void installKernel() {
    // The deployment runtime -- memory, the basic types, the fault exits and the entry arguments --
    // is the kernel's static code (`camel/rt`), so a program that only runs its generated C++ needs
    // no registration at all. This marks it installed for the context's `kernelInstalled()` check.
    // The pass-kernel store and the pass kernels are analysis and compiler needs and are installed
    // by `installKernelAnalysis()`.
    kernelInstalledFlag.store(true, std::memory_order_release);
}

bool isKernelInstalled() { return kernelInstalledFlag.load(std::memory_order_acquire); }

void installKernelAnalysis() {
    std::call_once(kernelAnalysisOnce, [] {
        // The pass-kernel store first: the kernel's table below writes into it, and a pass that
        // arrived before the store was handed over would wait in the kernel's pending list instead.
        installExecutorLayer();
        const std::size_t kernels = ::camel::pass_kernels::kernel::installAll();
        // The kinds the facts block defines, in the order the macros are written. The table is what
        // says which kinds this block carries: nothing here registers while the library loads, and
        // a kind that is not in the table is a check failure rather than a kind `registeredKinds`
        // silently cannot name.
        const std::size_t kinds = ::camel::registrations::kernel::installFactKinds();
        // The table's size at `-vv` and above: this entry is what turns the macros into registered
        // kernels and kinds, so a run that shows 0 here is a run whose library contributed nothing.
        // Nothing is printed at the default threshold, which is why this is a log line and not a
        // write to stderr: a check compares what a case writes, and a registry reporting on every
        // invocation would change that.
        CAMEL_LOG_INFO_S(
            "install",
            "runtime analysis: {} kernel(s), {} fact kind(s)",
            kernels,
            kinds);
    });
}

} // namespace camel::runtime::detail

namespace camel::core::module {

bool kernelInstalled() { return ::camel::runtime::detail::isKernelInstalled(); }

} // namespace camel::core::module

extern "C" void camel_install_kernel() { ::camel::runtime::detail::installKernel(); }

// The kernel's other two entries (design 3.6).
//
//   camel_install_builtin         defined in `src/kernel/builtin/install.cpp`: the builtin block
//                                 owns the registrations it installs, the way `camel_install_std`
//                                 is defined by the block that carries `std`'s.
//   camel_install_kernel_analysis the executor layer, the pass kernels the kernel's sources
//                                 declare (`std:run` today), and the kinds of fact this block
//                                 defines (`core.shape`, `core.permissions`, `core.instance`,
//                                 `core.reorder`, `core.arrangeable` and the control-region kind).
//                                 They were function-local registrations made on the first reader's
//                                 call, two of them forced to exist at library load by a file-scope
//                                 object; the tables are walked here instead, so the analysis
//                                 installation names every kernel and kind as soon as it is called.
extern "C" void camel_install_kernel_analysis() {
    ::camel::runtime::detail::installKernelAnalysis();
}