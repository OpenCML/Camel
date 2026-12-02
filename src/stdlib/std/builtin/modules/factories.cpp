// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The built-in modules of the standard library, entered in the table the kernel keeps of them
// (camel/core/module/builtin.h) while the program loads.

#include "camel/core/module/builtin.h"

#include "globals.h"
#include "profiler.h"
#include "test_attrs.h"

using namespace camel::core::context;

namespace {

struct BuiltinModulesRegistered {
    BuiltinModulesRegistered() {
        auto &factories = camel::core::module::builtinModuleFactories();
        factories[""]   = [](context_ptr_t ctx) { return GlobalsBuiltinModule::create(ctx); };
        // Exports its decorators always; no environment variable gates them (test_attrs.h).
        factories["test_attrs"] = [](context_ptr_t ctx) {
            return TestAttrsBuiltinModule::create(ctx);
        };
#ifndef NDEBUG
        factories["profiler"] = [](context_ptr_t ctx) {
            return ProfilerBuiltinModule::create(ctx);
        };
#endif
    }
};

const BuiltinModulesRegistered builtinModulesRegistered;

} // namespace
