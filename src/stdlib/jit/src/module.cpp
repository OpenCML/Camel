// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The `jit` module: the rewrite half of the `#jit` promise.
 *
 * `jit::compile` replaces a call of a function whose graph carries `#jit` with `jit:exec` on that
 * function's value (compile_pass.cpp), and `jit:exec` is the operator that runs the machine code
 * the JIT entry of the function emits. This build has the pass and the graph and no code generator
 * for an operator, so the kernel refuses and names what is missing: a `#jit` function is never
 * replayed on the interpreter, which is the one thing the tag promises not to do. When the JIT\r?\n
 * * entry and its `invoke` land, the kernel is the one line that changes: it runs the entry instead
 * of reporting that it cannot.
 *
 * The operator surface is declared, not exported here: `stdlib/jit.cml` declares `jit:exec` the way
 * `stdlib/onnx.cml` declares `onnx:run` -- one signature in one place -- and this module keeps the
 * kernel, the executor and the purity (design principles 6.4).
 */

#include "src/stdlib/jit/src/compile_pass.h"
#include "src/stdlib/jit/src/jit_exec.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/module/builtin.h"
#include "camel/core/operator_table.h"
#include "camel/core/tags.h"
#include "camel/execute/executor.h"
#include "camel/execute/pass/opt.h"

#include <memory>
#include <string>
#include <unordered_map>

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

/// The kernel of `jit:exec` in a build without the code generator. The graph and the function value
/// are here, and the call the pass replaced is gone; what is missing is the machine code, and this
/// says so instead of running the function another way. It is defined at namespace scope, where the
/// declaration in `jit_exec.h` is: the operator node the pass writes (`compile_pass.cpp`) and the
/// executor table above both name this one function.
slot_t jitExecKernel(ArgsView &, ArgsView &, camel::core::context::Context &) {
    camel::core::error::throwRuntimeFault(camel::core::error::RuntimeDiag::JitExecHasNoKernel);
}

} // namespace camel::jit

extern "C" camel::core::module::Module *camel_module_create(camel::core::context::Context *ctx) {
    return new camel::jit::JitModule(ctx->shared_from_this());
}