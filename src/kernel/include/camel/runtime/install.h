// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

namespace camel::runtime {

/// Registers what the runtime library contributes: the pass kernels its sources declare, and the
/// things a host needs before a program can run (S2 of the split design,
/// `internal/work/release-0-3-0/libcamel-split-design.cn.md`).
///
/// Nothing registers while the library loads. The kernels are functions the build step
/// `scripts/generate-pass-kernel-registry.mjs` collected from the `CAMEL_PASS_KERNEL` macros, and
/// this entry walks the table it wrote; the executor layer's store, the builtin module factories,
/// the graph caller and the pass-call operator are registered by the calls below, each defined in
/// the block that owns the thing. A static library therefore contributes everything it was compiled
/// with, whether or not anything referenced it by name, and this file is the whole of what a host
/// gets: a reader of it sees every registration, in order.
///
/// **Reentrant.** A host calls it at startup, in its own entry point and after
/// `camel::ScopedRuntime` has set the runtime up; the second call registers nothing further and
/// does not fail. Registration is single-threaded by the design's own rule (registration happens at
/// the load phase of a module), so the first caller's thread is the one that registers.
void install();

namespace detail {

/// The executor layer's half: its pass-kernel store answers the kernel's lookups, and that store is
/// where a pass is filed. Defined in `src/kernel/execute/executor.cpp`.
void installExecutorLayer();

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
