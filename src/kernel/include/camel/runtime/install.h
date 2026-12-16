// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

// The C installation entries of the two blocks, and the host's start-up entry (S2/S3 of the split
// design, `internal/work/release-0-3-0/libcamel-split-design.cn.md` 3.6).
//
// One entry per block, not one for the library: an entry that registers everything references
// everything, so a static link keeps every translation unit the entry named, including the ones a
// closed program never calls. `camel_install_kernel` is what a closed program calls; a host that
// runs programs written in Camel calls `camel::boot()`, which installs `std` over the kernel and
// hands the compiler's provider over (`camel_install_compiler_provider`). In the full-host shape
// the provider is the compiler's own entry; in the component shape the start-up object beside the
// kernel owns it and loads the compiler library on first need. `std` and boot name no compiler
// symbol, so they stay loadable where the compiler is not.
//
// Every entry is idempotent: the second call registers nothing further and does not fail.
// Registration is single-threaded by design (it happens at a block's or a module's load phase), so
// the first caller's thread is the one that registers.

namespace camel {

/// The host's start-up entry: installs the kernel and `std`, and hands the compiler's provider to
/// the kernel.
///
/// Not in the kernel: a host that installs only the kernel (a closed program) must not link `std`,
/// so the entry that names `std` lives where `std` does: `src/stdlib/std/install.cpp` for the
/// full-host shape, `src/stdlib/std/boot.cpp` (linked into the host as `camel-boot`) for the
/// component shape. That keeps the layer direction: the kernel does not name `std`.
void boot();

} // namespace camel

extern "C" {

/// Installs the kernel: the executor layer's pass-kernel store and lookup, and the pass kernels the
/// kernel's own sources declare. What every program needs, and nothing that only an analysis or a
/// compiler needs.
void camel_install_kernel();

/// Installs the builtin operators: the executors behind the `""` and `array` protocols, the builtin
/// modules the prelude needs, and the debugging build's `profiler` (design 3.6, the kernel's three
/// entries). The registrations are the builtin block's (`src/kernel/builtin`): its own table lists
/// them and its own file defines this entry, so what a caller names here is what the block hands
/// over and nothing above it installs them.
void camel_install_builtin();

/// Installs what only an analysis needs, so a program that runs one does not pay for the rest: the
/// four fact kinds today (`core.shape`, `core.permissions`, `core.instance`, `core.reorder`). They
/// are the facts block's until they move; this entry is the name the caller is written against.
void camel_install_kernel_analysis();

/// Installs the compiler: the registrations the compile layer contributes to the kernel.
/// Called through the provider the kernel holds -- by `camel_install_compiler_provider`'s slot, on
/// the first thing that needs a module written in Camel compiled -- and directly by a host that
/// wants the compiler installed before anything asks.
void camel_install_compiler();

/// Hands the compiler's provider to the kernel, without installing anything: the compiler is
/// installed the first time something needs it, and a host that never compiles never pays for it.
/// Defined by the compiler's block in the full-host shape and by `camel-boot` in the component
/// shape; the standard library does not name the compiler, and `camel::boot()` calls this entry.
void camel_install_compiler_provider();

} // extern "C"

namespace camel::runtime {

namespace detail {

/// The executor layer's half: its pass-kernel store answers the kernel's lookups, and that store is
/// where a pass is filed. Defined in `src/kernel/execute/executor.cpp`.
void installExecutorLayer();

/// The kernel's own table of pass kernels, walked once. Defined in
/// `src/kernel/runtime/install.cpp`.
void installKernelTable();

/// The operator a pipeline's pass call is answered with, handed to the executor layer that files
/// the pass kernels. Defined in `src/stdlib/std/exec/pass_call_operator.cpp`.
void installPassCallOperator();

} // namespace detail

} // namespace camel::runtime