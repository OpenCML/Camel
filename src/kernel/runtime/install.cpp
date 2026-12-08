// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/install.h"
#include "camel/core/module/source_loader.h"

#include "camel/execute/pass_kernels.kernel.generated.h"
#include "camel/utils/log.h"

#include <atomic>
#include <cstddef>
#include <mutex>

namespace camel::runtime::detail {

namespace {
std::once_flag kernelOnce;
std::atomic<bool> kernelInstalledFlag{false};
} // namespace

void installKernelTable() {
    // One registration per process. A second call -- a host that installs at startup and a tool
    // whose ScopedRuntime installs again -- registers nothing and does not fail: `call_once` runs
    // the steps the first time and returns the result of the flag it shares afterwards.
    std::call_once(kernelOnce, [] {
        // The store first: the kernel's table below writes into it, and a pass that arrived before
        // the store was handed over would wait in the kernel's pending list instead.
        installExecutorLayer();
        const std::size_t kernels = ::camel::pass_kernels::kernel::installAll();
        // The table's size at `-vv` and above: this entry is what turns the macros into registered
        // kernels, so a run that shows 0 here is a run whose library contributed nothing. Nothing
        // is printed at the default threshold, which is why this is a log line and not a write to
        // stderr: a check compares what a case writes, and a registry reporting on every invocation
        // would change that.
        CAMEL_LOG_INFO_S("install", "runtime table: {} kernel(s)", kernels);
        // Set last, after the registrations above: a reader that sees `true` sees a filled table.
        kernelInstalledFlag.store(true, std::memory_order_release);
    });
}

bool isKernelInstalled() { return kernelInstalledFlag.load(std::memory_order_acquire); }

} // namespace camel::runtime::detail

namespace camel::core::module {

bool kernelInstalled() { return ::camel::runtime::detail::isKernelInstalled(); }

} // namespace camel::core::module

extern "C" void camel_install_kernel() { ::camel::runtime::detail::installKernelTable(); }