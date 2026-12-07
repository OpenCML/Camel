// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The built-in modules of the standard library, entered in the table the kernel keeps of them
// (camel/core/module/builtin.h) by `camel::runtime::install()`: a host calls the install entry
// before it builds a context, so the table is filled by a call and not by a constructor. A static
// link that pulls the runtime library in therefore has the default module, whether or not anything
// here was referenced by name.

#include "camel/core/module/builtin.h"
#include "camel/runtime/install.h"

#include "globals.h"
#include "profiler.h"

using namespace camel::core::context;

namespace camel::runtime::detail {

void installStdModuleFactories() {
    auto &factories = camel::core::module::builtinModuleFactories();
    factories[""]   = [](context_ptr_t ctx) { return GlobalsBuiltinModule::create(ctx); };
#ifndef NDEBUG
    factories["profiler"] = [](context_ptr_t ctx) { return ProfilerBuiltinModule::create(ctx); };
#endif
}

} // namespace camel::runtime::detail
