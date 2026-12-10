// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/install.h"

#include "camel/registrations.kernel.builtin.generated.h"
#include "camel/registrations.kernel.executors.generated.h"

#include "builtin/executors/builtin.h"

#include <mutex>

// The kernel's built-in entry (S2 of the split design, 3.6). It is defined by the block whose
// registrations it walks: the built-in operators' executor factories and the factory of every
// built-in module (the prelude the empty name stands for, and the debug build's `profiler`) are
// written as macros under this directory, collected into the kernel block's tables by
// `scripts/gen-registrations.mjs`, and handed over here -- one call per table, and nothing
// registers while the library loads.
//
// The operators' protocols are registered here rather than by the prelude's `load`: a host that
// installs the kernel and loads no module has the built-in operators' executors (`""` and `array`),
// and the prelude importing has nothing to add.
//
// The operators' traits come with them: a trait is a record in the operator table, not an export of
// a module, so it is filed here rather than by the prelude's constructor. The prelude still answers
// the operators themselves (its groups, its signatures); what moves here is only the part a host
// needs before any context exists.

namespace {

std::once_flag builtinOnce;

} // namespace

extern "C" void camel_install_builtin() {
    // One registration per process: a host that installs twice registers nothing twice.
    std::call_once(builtinOnce, [] {
        // The built-in operators' executor factories, for the process: the core's own protocol, the
        // empty name, and `array`.
        static_cast<void>(::camel::registrations::kernel::installExecutorFactories());
        // The modules this block defines. The entry fills the kernel's table of built-in modules,
        // which is what a context asks for the empty name and for `profiler`.
        static_cast<void>(::camel::registrations::kernel::installBuiltinModuleFactories());
        // The built-in operators' purity records, then their signatures and the resources the ones
        // that touch any declare. The purity records are the check the rest is made against, so
        // they come first.
        registerBuiltinOperatorTraits();
    });
}