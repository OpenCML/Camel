// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/module/compiler_service.h"

#include <atomic>

#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/internal.h"

namespace camel::core::module {

namespace {

/// The published service. A pointer instead of the members themselves so that "is there a
/// compiler" is one acquire-load of one word, and so that the members are never observed
/// half-written: `publishCompilerService` fills the storage first and stores the pointer last.
std::atomic<const CompilerService *> published{nullptr};

/// Where the one published service lives. Plain storage, written before the pointer is stored.
CompilerService storage;

} // namespace

const CompilerService *compilerService() { return published.load(std::memory_order_acquire); }

void publishCompilerService(CompilerService service) {
    // The caller -- `camel_install_compiler()` -- runs under the kernel's compiler lock, so this is
    // the process's only writer.
    storage = service;
    published.store(&storage, std::memory_order_release);
}

const char *noCompilerSentence() {
    return "this process has no compiler: nothing written in Camel can be compiled here; "
           "`camel::boot()` installs the standard library, and a host hands the compiler this "
           "build carries over with `camel_install_compiler_provider()`";
}

void reportNoCompiler(camel::core::error::Diagnostics &diagnostics) {
    diagnostics.of(camel::core::error::InternalDiag::KernelHasNoCompiler)
        .commit(noCompilerSentence());
}

} // namespace camel::core::module