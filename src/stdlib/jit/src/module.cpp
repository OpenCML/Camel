// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The `jit` module: the `#jit` promise, both halves.
 *
 * `jit::compile` replaces a call of a function whose graph carries `#jit` with `jit:exec` on that
 * function's value (compile_pass.cpp), and `jit:exec` runs it: on the machine that met the call, by
 * the fast VM's own entry for a graph and its arguments (`FastVMSchedPass::invoke`, the entry the
 * scheduler's pass calls, the JIT bindings call and `test::invoke_twice` reads). The kernel does
 * not open a second machine: it asks the backend that is running the program to run the callee's
 * graph, which is the one JIT entry that graph version's code is stored under, and a version the
 * back end declined to compile, a back end that is not the fast VM and a build with no code
 * generator run the original graph, which is what the operator means.
 *
 * The operator surface is declared, not exported here: `stdlib/jit.cml` declares `jit:exec` the way
 * `stdlib/onnx.cml` declares `onnx:run` -- one signature in one place -- and this module keeps the
 * kernel, the executor and the purity (design principles 6.4).
 */

#include "src/stdlib/jit/src/compile_pass.h"
#include "src/stdlib/jit/src/jit_exec.h"

#include "src/stdlib/std/fvm/fastvm.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/module/builtin.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/tags.h"
#include "camel/execute/executor.h"
#include "camel/execute/function_call.h"
#include "camel/execute/pass/opt.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace camel::jit {
namespace {

using namespace camel::core::context;
using camel::core::module::BuiltinModule;

class JitModule final : public BuiltinModule {
  public:
    explicit JitModule(context_ptr_t ctx) : BuiltinModule("jit", ctx) {
        // The pass this module provides, under the operator URI its declaration names: the pipeline
        // writes `jit::compile` and this is what that name runs (operator, one kernel:
        // registerModulePass in camel/execute/pass/opt.h).
        registerModulePass(
            "jit:compile",
            [](const camel::core::context::context_ptr_t &context) -> std::unique_ptr<GraphIRPass> {
                return createJitCompilePass(context);
            });
        // `#jit` is a standard tag of the core (design principles 13.4) and this pass is its
        // reader: registering as one is what keeps a pipeline that writes the tag and names the
        // pass from being reported as writing a fact nobody reads (design principles 9.4).
        camel::core::tag::declareReader("jit::compile");
    }

    bool load() override {
        if (loaded_) {
            return true;
        }
        context_->registerExecutorFactory("jit", [ctx = context_]() -> executor_ptr_t {
            return std::make_shared<Executor>(
                ctx,
                std::unordered_map<std::string, operator_t>{{"exec", &jitExecKernel}});
        });
        // The effect of `jit:exec` is the effect of the function it was given (design
        // principles 3.3,
        // `ResourceSpec::functionOperand`): a call of a pure function touches nothing, a call of
        // one that prints writes `console`, and the declaration names the operand the function
        // arrives in -- its `with` 0 -- rather than any resource. Without that, every operand reads
        // conservatively and a graph whose type declares its own `uses` clause would be refused at
        // the commit.
        camel::core::OperatorTable::instance().declareResources(
            "jit:exec",
            camel::core::sem::ResourceSpec{
                .functionOperand = camel::core::sem::ResourceBinding{
                    .kind  = camel::core::sem::ResourceBinding::Kind::With,
                    .index = 0}});
        camel::core::OperatorTable::instance().set(
            "jit:exec",
            {.pure = false, .callsGraphs = true, .readsGraphs = true});
        loaded_ = true;
        return true;
    }
};

} // namespace

/// The kernel of `jit:exec`: the callee's graph, run as machine code where there is some, and
/// otherwise as the graph it is. The operator means "call the original graph": the machine code is
/// that graph made faster, never a different meaning, so a program rewritten by `jit::compile` gives
/// the answer the program gave before it, on every back end. The graph and the function value are
/// the pass's (`compile_pass.cpp` writes the value as the operator's `with` 0); the answer and the
/// errors are the callee's.
///
/// Where the program runs on the fast VM and its code generator compiled the function, the call is
/// that VM's own entry for a graph and its arguments (`FastVMSchedPass::invoke`), the one JIT entry
/// the graph version's code is stored under. The code generator is asked before anything runs
/// (`ensureJitCodeFor`), so a function it will not compile is learned before the first call and not
/// by a replay. Every other case -- a build with no code generator, a back end that is not the fast
/// VM, a graph the code generator declined -- calls the function through the call the running back
/// end makes of any function value (`invokeFunction`). It is defined at namespace scope, where the
/// declaration in `jit_exec.h` is: the operator node the pass writes, the executor table above and
/// this body all name one function.
slot_t jitExecKernel(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    ::Function *callee = with.size() >= 1 ? with.get<::Function *>(0) : nullptr;
    GUARD(
        callee != nullptr && callee->graph() != nullptr && callee->program() != nullptr,
        "jit:exec was not given the function value jit::compile writes as its `with` 0.");
    std::vector<slot_t> arguments(norm.size());
    for (size_t i = 0; i < norm.size(); ++i) {
        arguments[i] = norm.slot(i);
    }
    // The values of the call that was replaced: its ordinary inputs are the function's parameters,
    // and the `with` values it bound are the callee graph's `with` arguments. `with` 0 is the
    // function itself (`compile_pass.cpp` writes it first); the rest are the call's own `with`
    // inputs in the callee's port order, and the callee binds them to its `with` ports the way a
    // call node binds its callee's. A call that bound none leaves the span empty, which is the same
    // run it always was.
    std::vector<slot_t> withArguments(with.size() - 1);
    for (size_t i = 1; i < with.size(); ++i) {
        withArguments[i - 1] = with.slot(i);
    }
    // The back end that met the call, not a new one: `jit:exec` runs where the program runs, so the
    // graph version's prepared state is the one this run already has (a `#jit` function called
    // twice is compiled once), and a version the collector freed is gone with its entry.
    FastVMSchedPass *backend = fastVmRunningPass();
    if (backend != nullptr && backend->ensureJitCodeFor(callee->graph(), nullptr)) {
        // A caller that holds the graph and not the function value leaves the body's captured
        // values as the graph has them (`invoke`'s own contract).
        return backend->invoke(
            ctx.shared_from_this(),
            callee->program(),
            callee->graph(),
            arguments,
            withArguments,
            std::span<const slot_t>());
    }
    return camel::execute::invokeFunction(ctx, callee, withArguments, arguments);
}

} // namespace camel::jit

extern "C" camel::core::module::Module *camel_module_create(camel::core::context::Context *ctx) {
    return new camel::jit::JitModule(ctx->shared_from_this());
}