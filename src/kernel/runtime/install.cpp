// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/install.h"

#include "camel/execute/pass_kernels.kernel.generated.h"
#include "camel/utils/log.h"

#include <cstddef>
#include <mutex>

namespace camel::runtime {

void install() {
    // One registration per process. A second call -- a host that installs at startup and a tool
    // whose ScopedRuntime installs again -- registers nothing and does not fail: `call_once` runs
    // the steps the first time and returns the result of the flag it shares afterwards.
    static std::once_flag once;
    static std::size_t kernels = 0;
    std::call_once(once, [&] {
        // The store first: the kernel's table below writes into it, and a pass that arrived before
        // the store was handed over would wait in the kernel's pending list instead.
        detail::installExecutorLayer();
        kernels = ::camel::pass_kernels::kernel::installAll();
        // The standard library's own: the factories a context looks a module up in, the caller the
        // pipeline runs a pass written in Camel through, and the operator it answers a pass call
        // with. Each is a call, so nothing in them runs while the library loads.
        detail::installStdModuleFactories();
        detail::installGraphCaller();
        detail::installPassCallOperator();
        // The table's size at `-vv` and above: this entry is what turns the macros into registered
        // kernels, so a run that shows 0 here is a run whose library contributed nothing. Nothing
        // is printed at the default threshold, which is why this is a log line and not a write to
        // stderr: a check compares what a case writes, and a registry reporting on every invocation
        // would change that.
        CAMEL_LOG_INFO_S("install", "runtime table: {} kernel(s)", kernels);
    });
}

} // namespace camel::runtime
