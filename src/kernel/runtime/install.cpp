// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/install.h"
#include "camel/core/module/source_loader.h"

#include "camel/execute/pass_kernels.kernel.generated.h"
#include "camel/registrations.kernel.generated.h"
#include "camel/runtime/core_facts.h"
#include "camel/utils/log.h"

#include <atomic>
#include <cstddef>
#include <mutex>

namespace camel::runtime::detail {

namespace {
std::once_flag kernelOnce;
std::once_flag kernelAnalysisOnce;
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

void installKernelAnalysis() {
    std::call_once(kernelAnalysisOnce, [] {
        // The kinds the facts block defines, in the order the macros are written. The table is what
        // says which kinds this block carries: nothing here registers while the library loads, and
        // a kind that is not in the table is a check failure rather than a kind `registeredKinds`
        // silently cannot name.
        const std::size_t kinds = ::camel::registrations::kernel::installFactKinds();
        CAMEL_LOG_INFO_S("install", "runtime analysis table: {} kind(s)", kinds);
        // The kinds the older store registers (`camel/runtime/core_facts.h`: `core.effects` and its
        // family) are this block's too, and this entry is the one place they are registered: a name
        // is known because this entry ran, not because a store was made, so a table read before the
        // store exists answers with the kind instead of with its absence. Making a store registers
        // nothing; a reader that asks for a kind id asks `coreKinds()`.
        (void)::camel::runtime::fact::coreKinds();
    });
}

} // namespace camel::runtime::detail

namespace camel::core::module {

bool kernelInstalled() { return ::camel::runtime::detail::isKernelInstalled(); }

} // namespace camel::core::module

extern "C" void camel_install_kernel() { ::camel::runtime::detail::installKernelTable(); }

// The kernel's other two entries (design 3.6): one filled, one still waiting for its registrations.
//
//   camel_install_builtin         the executors behind the `""` and `array` protocols, the builtin
//                                 modules the prelude needs and the debug build's `profiler`.
//                                 `camel_install_std()` installs them today; they move wholesale
//                                 when `src/kernel/builtin` lands.
//   camel_install_kernel_analysis the kinds of fact this block defines (`core.shape`,
//                                 `core.permissions`, `core.instance`, `core.reorder`,
//                                 `core.arrangeable` and the control-region kind). They were
//                                 function-local registrations made on the first reader's call, two
//                                 of them forced to exist at library load by a file-scope object;
//                                 the table is walked here instead, so `registeredKinds` names
//                                 every kind this block carries as soon as the analysis entry is
//                                 installed.
extern "C" void camel_install_builtin() {}

extern "C" void camel_install_kernel_analysis() {
    ::camel::runtime::detail::installKernelAnalysis();
}