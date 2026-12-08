// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/install.h"

#include <mutex>

// The standard library's installation entry (S2 of the split design, 3.6). It installs the kernel
// first -- `std` depends on it -- and then the registrations `std` contributes, each made by a call
// in the translation unit that owns the thing, so nothing in them runs while the library loads.
//
// This file is also where `camel::boot()` is implemented, because the entry that installs `std`
// must name `std` and the kernel must not.

namespace {

std::once_flag stdOnce;

} // namespace

extern "C" void camel_install_std() {
    // One registration per process; the kernel's half has its own flag, so a host that called
    // `camel_install_kernel()` first registers only what is left.
    std::call_once(stdOnce, [] {
        camel_install_kernel();
        camel::runtime::detail::installStdModuleFactories();
        camel::runtime::detail::installGraphCaller();
        camel::runtime::detail::installPassCallOperator();
    });
}

namespace camel {

void boot() { camel_install_std(); }

} // namespace camel