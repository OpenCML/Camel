// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/compiler_service.h"

#include <atomic>

namespace camel::execute::detail {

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
    // the process's only writer. The two members are the one registration each side needs, and
    // they are made in this order: the reader, then the loader the kernel reads as "installed".
    setPassSourceReader(service.reader);
    camel::core::module::registerSourceModuleLoader(service.loader);
    storage = service;
    published.store(&storage, std::memory_order_release);
}

} // namespace camel::execute::detail