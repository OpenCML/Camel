// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Nesting is thread-local; Context is shared by parallel workers and must not own a callback.

#include "camel/execute/function_call.h"
#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/func.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include <string>
#include <utility>
namespace camel::execute {
namespace {
thread_local FunctionCallScope *currentScope = nullptr;
}
FunctionCallScope::FunctionCallScope(core::context::Context &context, FunctionInvoker invoker)
    : context_(&context), invoker_(std::move(invoker)), previous_(currentScope) {
    currentScope = this;
}
FunctionCallScope::~FunctionCallScope() { currentScope = previous_; }
bool hasCallScope() { return currentScope != nullptr; }
camel::runtime::ProgramHold holdClosure(core::context::Context &context, Function *&function) {
    camel::core::mm::RootHandle functionRoot(
        camel::core::mm::autoSpace(),
        function,
        nullptr,
        "camel.execute.closure");
    camel::runtime::ProgramHold closure(context, context.reserveProgram());
    closure.get()->holdClosureOf(*functionRoot.getAs<Function>());
    closure.get()->setContext(context.handle());
    function = functionRoot.getAs<Function>();
    return closure;
}
slot_t invokeFunction(
    core::context::Context &context, Function *function, std::span<const slot_t> withArguments,
    std::span<const slot_t> normalArguments) {
    // A native target carries the only identity it needs: its entry and counts run without a
    // graph-invocation scope, and never borrow the scope's invoker.
    if (function != nullptr && function->targetKind() == FunctionTargetKind::Native) {
        const NativeFunctionTarget &target = function->target().native;
        if (target.entry == nullptr ||
            static_cast<size_t>(target.normalCount) != normalArguments.size() ||
            static_cast<size_t>(target.withCount) != withArguments.size()) {
            core::error::throwRuntimeFault(
                core::error::RuntimeDiag::RuntimeError,
                "native function invocation has an invalid target or argument count: target "
                "expects " +
                    std::to_string(target.normalCount) + " normal and " +
                    std::to_string(target.withCount) + " with arguments");
        }
        return target.entry(function, normalArguments, withArguments, 0, context);
    }
    auto *scope = currentScope;
    if (!scope || scope->context_ != &context || !scope->invoker_)
        core::error::throwRuntimeFault(
            core::error::RuntimeDiag::RuntimeError,
            "native subgraph invocation requires a callsGraphs execution scope");
    if (!function || !function->graph() ||
        function->graph()->withPorts().size() != withArguments.size() ||
        function->graph()->normPorts().size() != normalArguments.size())
        core::error::throwRuntimeFault(
            core::error::RuntimeDiag::RuntimeError,
            "native subgraph invocation has an invalid function or argument count");
    // The call's base is the closure of the function value, not the program the value was made
    // in: its graph is the root and the tables its calls read are rebuilt in the closure.
    Function *callee                        = function;
    camel::runtime::ProgramHold closureHold = holdClosure(context, callee);
    return scope->invoker_(callee, closureHold.get(), withArguments, normalArguments);
}
} // namespace camel::execute
