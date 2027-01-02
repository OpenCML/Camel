// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The node VM's run, as a module reaches it from inside: one function or one graph of a program
 * run on this thread's node VM, with the captures the caller holds.
 *
 * The pass itself (`src/stdlib/std/nvm/nodevm.h`) is the standard library's: its drivers, frames,
 * walk and helpers stay there. What another module needs from it is the run -- the two calls that
 * hand a function or a graph the arguments and read the value back, and the lifetime that keeps
 * one pass for the caller -- so this header declares `NodeVMRunner`, which owns one pass and
 * nothing of the pass's interface.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/slot.h"
#include "camel/execute/call_result.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include <memory>
#include <span>

class Function;

/// The node VM's run, held by a module that runs a function or a graph of a program itself (a
/// rule's condition, the `when` of a rule, a sample a validation pass draws): one pass for the
/// runner's lifetime, and the node VM's own reading of the call.
class NodeVMRunner {
  public:
    explicit NodeVMRunner(const camel::core::context::context_ptr_t &ctx);
    ~NodeVMRunner();
    NodeVMRunner(const NodeVMRunner &)            = delete;
    NodeVMRunner &operator=(const NodeVMRunner &) = delete;

    /// Runs `function` -- the pipeline's value, whose graph is the program's root -- with
    /// `arguments` for its ordinary parameters and `withArguments` for its `with` parameters, and
    /// returns its value. This is the entry point for calling a function *value*: what its body
    /// captured where it was written lives in the closure the value was made with
    /// (`function->tuple()`), which only the holder of the value knows, so a caller that holds the
    /// value has no way of leaving those captures empty. `callGraph` is the entry point below it,
    /// for the graph of a function whose value the caller does not hold, and there the closure is
    /// the caller's to pass, and empty when the caller has none. Arguments are borrowed: the callee
    /// takes its own reference for every counted formal and gives it back. The answer is the
    /// caller's own result: a counted object carries one reference and is rooted while the result
    /// lives, and gives that reference back when the result leaves scope; a scalar carries none.
    camel::execute::CallResult callFunction(
        ::Function *function, std::span<const slot_t> arguments,
        std::span<const slot_t> withArguments = {});

    /// Runs `graph` of `program` once with `arguments` for its ordinary parameters,
    /// `withArguments` for its `with` parameters, `closure` for the values its body captured, and
    /// returns its value. For a function written in Camel that a native caller runs (a pass
    /// written in Camel, a rule's condition); `program` must stay alive and rooted for the call,
    /// and so must the arguments. A body that captured values reads them from the closure nodes of
    /// its graph, which only the caller can fill: a caller holding the function value passes
    /// `function->tuple()` (what the indirect calls of the graph runtime do), and a caller that
    /// passes no closure leaves them empty. Arguments are borrowed and the answer is the caller's
    /// own result, as `callFunction` states.
    camel::execute::CallResult callGraph(
        const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
        std::span<const slot_t> arguments, std::span<const slot_t> withArguments = {},
        std::span<const slot_t> closure = {});

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
