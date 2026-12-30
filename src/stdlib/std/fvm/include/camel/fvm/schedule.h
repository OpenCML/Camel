// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The fast VM's run, as a pass other modules reach from inside it.
 *
 * A higher-order operator that runs a graph itself (`jit:exec`) asks the pass that is running the
 * program to run the callee's graph, because the graph version's prepared state is the one this
 * run already has: the same back end, the same code cache, and no second machine. This header is
 * the whole of what such an operator needs from it -- the run on this thread, and the three calls
 * that decide whether a version has machine code, what a refusal says, and the call itself.
 *
 * Nothing else of the pass is here: its drivers, its frame population, its code cache and its
 * configuration stay in `fastvm.h`, which is the module's own header.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/slot.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include <optional>
#include <span>
#include <string>

class FastVMSchedPass;

/// The interpreter of this thread's run: an operator of one of this pass's runs finds its way back
/// to the run it belongs to. nullptr when the thread is not running one (`std::nvm`, `std::prl`,
/// or a pipeline whose scheduling pass does not run the program on this machine).
FastVMSchedPass *fastVmRunningPass() noexcept;

/// The two questions an operator that must not fall back to the interpreter asks of the running
/// pass, and the call it makes when the answer is yes.
class FastVMSchedPass {
  public:
    /// What a graph version's JIT compilation refused it for: the function the graph is, the
    /// operator the back end would not compile, the sentence and the pc.
    struct JitRefusal {
        std::string function;
        std::string rejectedOperator;
        std::string reason;
        size_t pc = 0;
    };

    /// Whether `graph`'s version has machine code: an entry the back end compiled for that version
    /// and that is still the version's own.
#if ENABLE_FASTVM_JIT
    bool ensureJitCodeFor(camel::runtime::GCGraph *graph, JitRefusal *why = nullptr);
#else
    /// A build without a code generator compiles no version, so no version has machine code: every
    /// version answers no, which is the refusal `jit:exec` states rather than replaying the graph.
    constexpr bool ensureJitCodeFor(camel::runtime::GCGraph *, JitRefusal * = nullptr) {
        return false;
    }
#endif

#if ENABLE_FASTVM_JIT
    /// The refusal recorded for `graph`'s version, when the back end would not compile it.
    std::optional<JitRefusal> jitRefusalOf(camel::runtime::GCGraph *graph) const;
#endif

    /// The call of `graph` at `program`, with the values the call passes to its parameters, the
    /// values it binds to the graph's `with` ports and the values it gives a closure.
    slot_t invoke(
        const camel::core::context::context_ptr_t &ctx, const camel::runtime::Program *program,
        camel::runtime::GCGraph *graph, std::span<const slot_t> arguments,
        std::span<const slot_t> withArguments, std::span<const slot_t> closure);
};