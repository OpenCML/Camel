// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

// The C installation entries of the two blocks, and the host's start-up entry (S2 of the split
// design, `internal/work/release-0-3-0/libcamel-split-design.cn.md` 3.6).
//
// One entry per block, not one for the library: an entry that registers everything references
// everything, so a static link keeps every translation unit the entry named, including the ones a
// closed program never calls. `camel_install_kernel` is what a closed program calls; a host that
// runs programs written in Camel calls `camel::boot()`, which installs `std` over the kernel.
//
// Every entry is idempotent: the second call registers nothing further and does not fail.
// Registration is single-threaded by design (it happens at a block's or a module's load phase), so
// the first caller's thread is the one that registers.

namespace camel {

/// The host's start-up entry: installs the kernel and `std`.
///
/// Not in the kernel: a host that installs only the kernel (a closed program) must not link `std`,
/// so the entry that names `std` lives where `std` does (`src/stdlib/std/install.cpp`). That keeps
/// the layer direction: the kernel does not name `std`.
void boot();

} // namespace camel

extern "C" {

/// Installs the kernel: the executor layer's pass-kernel store and lookup, and the pass kernels the
/// kernel's own sources declare. What every program needs, and nothing that only an analysis or a
/// compiler needs.
void camel_install_kernel();

/// Installs `std`: the kernel first (it depends on it), then the standard library's contributed
/// registrations -- the builtin module factories, the graph caller the node VM answers, and the
/// operator a pipeline's pass call is answered with. Called by `camel::boot()`.
void camel_install_std();

/// Installs the compiler: the registrations the compile layer contributes to the kernel.
/// Called by `camel::boot()`, and through the provider the kernel holds, by anything that wants a
/// module written in Camel loaded.
void camel_install_compiler();

} // extern "C"

namespace camel::runtime {

namespace detail {

/// The executor layer's half: its pass-kernel store answers the kernel's lookups, and that store is
/// where a pass is filed. Defined in `src/kernel/execute/executor.cpp`.
void installExecutorLayer();

/// The kernel's own table of pass kernels, walked once. Defined in
/// `src/kernel/runtime/install.cpp`.
void installKernelTable();

/// The builtin module factories the standard library carries: the default module and the profiler.
/// Defined in `src/stdlib/std/builtin/modules/factories.cpp`.
void installStdModuleFactories();

/// The graph caller the node VM answers: a pass written in Camel runs a program's graph through it.
/// Defined in `src/stdlib/std/nvm/nodevm.cpp`.
void installGraphCaller();

/// The operator a pipeline's pass call is answered with, handed to the executor layer that files
/// the pass kernels. Defined in `src/stdlib/std/exec/pass_call_operator.cpp`.
void installPassCallOperator();

} // namespace detail

} // namespace camel::runtime