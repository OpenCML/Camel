// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/install.h"
#include "camel/core/module/source_loader.h"
#include "camel/execute/pass/base.h"
#include "camel/runtime/exec_plan_store.h"
#include "camel/std/install.h"

#include "exec/std_pass_call.h"
#include "nvm/region_opener.h"
#include "pass_kernels.std_module.generated.h"
#include "profile/profile.h"
#include "registrations.gen.h"

#include <mutex>

// The standard library's installation entry (S2 of the split design, 3.6). It installs the kernel
// first -- `std` depends on it -- and then the registrations `std` contributes, each made by a call
// in the translation unit that owns the thing, so nothing in them runs while the library loads.
//
// What `std` registers that is not a pass kernel is walked from the block's own table
// (`registrations.gen.cpp`, written by scripts/gen-registrations.mjs from the registration macros
// and compared against them at build time): the graph caller here, and the other kinds as each is
// turned into a macro. The table is generated from the macros rather than written down, so a
// caller whose macro no table carries is a check failure and not a slot that stays empty.
//
// Shape (b) also implements `camel::boot()` here, because the entry that installs `std` must name
// `std` and the kernel must not; the one full-host library carries the compiler, so boot hands
// the kernel the compiler's provider. Shape (c) has its start-up object in `boot.cpp`, which
// loads the compiler beside the kernel on first need and keeps this file free of the compiler.

namespace {

std::once_flag stdOnce;

} // namespace

extern "C" void camel_install_std() {
    // One registration per process; the kernel's own entries have their flags, so a host that
    // called `camel_install_kernel()` first has nothing left for this entry's kernel step to add.
    std::call_once(stdOnce, [] {
        camel_install_kernel();
        // The kernel's built-in entry: it is defined by the block that carries those
        // registrations, and this entry names the kernel's first, so the order is the design's
        // (3.6): the kernel's entries, then `std`'s own.
        camel_install_builtin();
        // The kernel's analysis kinds (`core.shape` and its family): the registrations below answer
        // questions about a graph with them, and `camel inspect --facts` names them, so the
        // kernel's kinds are installed before `std` hands over anything that answers one.
        camel_install_kernel_analysis();
        // The block's own table of pass kernels: the passes whose C++ side is the standard
        // library's, written as `CAMEL_PASS_KERNEL` macros under `src/stdlib/std` and collected by
        // `scripts/gen-registrations.mjs` into `pass_kernels.std_module.generated.*`. The entry
        // that installs the block walks it, not a module's `load()`: a kernel belongs to the block
        // that defines it, and a module's load files the kernels the module itself defines.
        static_cast<void>(::camel::pass_kernels::std_module::installAll());
        // The traits of the passes a program may name as values: a call to a pass yields a program
        // and reads nothing else, so it is pure. The check behind each URI is that the operator
        // table holds a pass kernel for it, and the line above has just filed them; this runs
        // before any declaration that names one of those passes is compiled.
        declareStdPassCallTraits();
        camel::registrations::std::installGraphCallers();
        camel::registrations::std::installPassCallOperators();
        camel::registrations::std::installFactKinds();
        // The reader behind the kernel's early question about a pipeline
        // (`pipelineAsksKernelTiming`): the pass that asks is the one this block declares, and its
        // own parameters say so, so the reader is handed over here. The driver asks it before the
        // first module compiles -- after this entry has run, never while the library loads.
        registerKernelTimingProbe(&profileAsksKernelTiming);
        // The execution plan's kind is `std`'s (the plan is computed here) and the kernel reads it
        // back through `camel::runtime::setExecPlanKind`: the table has just registered the kind,
        // so its id is stated here, once, instead of by an object that ran while the library
        // loaded. A reader before this point finds no kind and says so (`execPlanOf` in
        // camel/runtime/exec_plan_store.h), which is the contract: no `std`, no `std.execPlan`.
        camel::runtime::setExecPlanKind(camel::runtime::execPlanFactKind());
        camel::runtime::detail::installPassCallOperator();
    });
}

#if !defined(CAMEL_COMPONENT_SHARED) || !CAMEL_COMPONENT_SHARED
namespace camel {

void boot() {
    camel_install_std();
    // Handing the provider over installs nothing: in the full-host shape the compiler is in this
    // library, and the kernel calls the provider the first time a module written in Camel needs
    // compiling. A process that never compiles one never calls it.
    camel_install_compiler_provider();
}

} // namespace camel
#endif