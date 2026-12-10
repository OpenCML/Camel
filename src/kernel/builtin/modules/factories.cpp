// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The built-in modules of the standard library, entered in the table the kernel keeps of them
// (camel/core/module/builtin.h) by `camel::boot()`: a host calls the install entry
// before it builds a context, so the table is filled by a call and not by a constructor. A static
// link that pulls the runtime library in therefore has the default module, whether or not anything
// here was referenced by name.
//
// Each module is written as a `CAMEL_BUILTIN_MODULE`: the macro names the protocol a program loads
// it by and the function that makes it, and the `std` block's `registrations.gen.*` table collects
// them and is walked by `camel_install_std()`, so the table and the code that makes each module are
// one fact. The profiler is a debug build's module, so its factory is written under the same
// condition here and the generated table carries that condition.

#include "camel/core/module/builtin.h"

#include "globals.h"
#include "profiler.h"

CAMEL_BUILTIN_MODULE(globals, "", GlobalsBuiltinModule::create);

#ifndef NDEBUG
CAMEL_BUILTIN_MODULE(profiler, "profiler", ProfilerBuiltinModule::create);
#endif