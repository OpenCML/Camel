// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Synchronous native-operator calls through the currently executing backend.

#pragma once
#include "camel/core/rtdata.h"
#include "camel/runtime/graph.h"
#include <functional>
#include <span>
class Function;
namespace camel::runtime {
class Program;
}
namespace camel::core::context {
class Context;
}
namespace camel::execute {
/// Calls a graph function value in the closure named by the call's caller. The closure is the
/// whole-program program made from the value's graph and tables (`Program::holdClosureOf`); the
/// invoker reads callee graphs, entries and tables from it rather than from the value's maker.
using FunctionInvoker = std::function<slot_t(
    Function *, const camel::runtime::Program *, std::span<const slot_t>, std::span<const slot_t>)>;
class FunctionCallScope {
  public:
    // An empty invoker masks an outer scope for an operator without callsGraphs.
    FunctionCallScope(core::context::Context &context, FunctionInvoker invoker);
    ~FunctionCallScope();
    FunctionCallScope(const FunctionCallScope &)            = delete;
    FunctionCallScope &operator=(const FunctionCallScope &) = delete;

  private:
    friend slot_t invokeFunction(
        core::context::Context &, Function *, std::span<const slot_t>, std::span<const slot_t>);
    core::context::Context *context_;
    FunctionInvoker invoker_;
    FunctionCallScope *previous_;
};
/// Whether this thread is inside a call scope at all. An operator without `callsGraphs` installs an
/// empty scope to mask the one around it, and a caller that can see there is no scope around it can
/// leave the install out: with none, `invokeFunction` refuses with the same fault the empty scope
/// makes it refuse with (function_call.cpp).
bool hasCallScope();
/// Builds the whole-program closure of `function`'s graph and tables (`Program::holdClosureOf`)
/// and roots it for the returned handle's life. `function` is updated to where the collector put
/// the value while the closure was built. The caller that keeps the closure for a run notes its
/// program in `RunPrograms`.
camel::runtime::ProgramHold holdClosure(core::context::Context &context, Function *&function);
// Inputs must remain rooted until binding: they are borrowed, the callee is given one reference
// per counted formal by the entry (`applyBorrowedIncomingFormals`), and the caller's stay its own.
// Store/root the result before a safepoint.
// Only legal inside the current thread's declared callsGraphs native operator.
slot_t invokeFunction(
    core::context::Context &context, Function *function, std::span<const slot_t> withArguments,
    std::span<const slot_t> normalArguments);
} // namespace camel::execute
