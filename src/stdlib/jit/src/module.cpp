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
 * graph, which is the one JIT entry that graph version's code is stored under -- under `std::fvm`
 * too, which compiles no call site of its own and still holds the code generator the operator
 * names. A version the back end declined to compile, a back end that is not the fast VM and a
 * build with no code generator are refused, never replayed on the interpreter: that is the
 * promise `stdlib/jit.cml` makes for `#jit`.
 *
 * The operator surface is declared, not exported here: `stdlib/jit.cml` declares `jit:exec` the way
 * `stdlib/onnx.cml` declares `onnx:run` -- one signature in one place -- and this module keeps the
 * kernel, the executor and the purity (design principles 9.4).
 */

#include "src/stdlib/jit/src/compile_pass.h"
#include "src/stdlib/jit/src/jit_exec.h"

#include "camel/fvm/schedule.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/module/builtin.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/tags.h"
#include "camel/execute/executor.h"
#include "camel/execute/function_call.h"
#include "camel/execute/pass/opt.h"
#include "camel/runtime/program_fwd.h"
#include "camel/runtime/program_graph_hold.h"

#include "registrations.gen.h"
#include <array>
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
        // `#jit` is a standard tag of the core (design principles 13.7) and this pass is its
        // reader: registering as one is what keeps a pipeline that writes the tag and names the
        // pass from being reported as writing a fact nobody reads (design principles 9.6).
    }

    bool load() override {
        if (loaded_) {
            return true;
        }
        ::camel::registrations::jit::installExecutorFactories(context_);
        // The effect of `jit:exec` is the effect of the function it was given (design
        // principles 3.3,
        // `ResourceSpec::functionSlots`): a call of a pure function touches nothing, a call of
        // one that prints writes `console`, and the declaration names the operand the function
        // arrives in -- its `with` 0 -- rather than any resource. Without that, every operand reads
        // conservatively and a graph whose type declares its own `uses` clause would be refused at
        // the commit.
        camel::core::OperatorTable::instance().declareResources(
            "jit:exec",
            camel::core::sem::ResourceSpec{
                .functionSlots = {camel::core::sem::ResourceBinding{
                    .kind  = camel::core::sem::ResourceBinding::Kind::With,
                    .index = 0}}});
        camel::core::OperatorTable::instance().set(
            "jit:exec",
            {.pure = false, .callsGraphs = true, .readsGraphs = true});
        loaded_ = true;
        return true;
    }
};

} // namespace

/// The kernel of `jit:exec`: the callee's graph, run by the backend that is running this program.
/// The graph and the function value are the pass's (`compile_pass.cpp` writes the value as the
/// operator's `with` 0); the answer and the errors are the callee's. It is defined at namespace
/// scope, where the declaration in `jit_exec.h` is: the operator node the pass writes, the executor
/// table above and this body all name one function.
///
/// The refusal it keeps is the promise (`src/stdlib/jit.cml`): a build whose JIT has no code
/// generator, a program run by a backend that is not the fast VM, and a graph version the back end
/// refused to compile are all "the machine code for this function is not there" -- so the call is
/// reported, never replayed on the interpreter. The refusal is learned the one way it can be
/// without either refusing a version the JIT has not warmed up yet or letting the interpreter run
/// it once: **after a compile attempt and before any execution** (`ensureJitCodeFor`). There is one
/// diagnostic for all three, and it names what could not be compiled: the function, and the
/// operator when the backend named one (the refusal the fast VM records per graph version; a
/// refusal after the blocker scan names none, and the message says so rather than guessing one).
slot_t jitExecKernel(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    const auto refuse = [](const std::string &function, const std::string &operand) -> slot_t {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::JitExecHasNoKernel,
            function,
            operand.empty() ? std::string("(the back end named no operator)") : operand);
    };
    if (with.size() < 1) {
        return refuse("(no function value was written)", "");
    }
    ::Function *callee = with.get<::Function *>(0);
    if (callee == nullptr || callee->graph() == nullptr) {
        return refuse("(the function value names no graph)", "");
    }
    const std::string function = callee->graph()->name();
    // The back end that met the call, not a new one: `jit:exec` runs where the program runs, so the
    // graph version's prepared state is the one this run already has (a `#jit` function called
    // twice is compiled once), and a version the collector freed is gone with its entry.
    FastVMSchedPass *backend = fastVmRunningPass();
    if (backend == nullptr) {
        // No fast VM on this thread: `std::nvm`, `std::prl`, or a pipeline whose scheduling pass
        // does not run the program on this machine. The operator means the callee's machine code,
        // and there is none to run here.
        return refuse(function, "");
    }
    // The compile attempt, before any execution: asking "has this version code" before it would
    // refuse a program the JIT has simply not warmed up yet (`hot_threshold`), and asking after the
    // call would let the interpreter run it once -- with the function's effects. `ensureJitCodeFor`
    // compiles this version now, whatever policy the scheduling pass was asked for (`std::fvm`
    // compiles no call site of its own, yet the operator names a graph), and answers. A false
    // answer is the whole refusal: the function is not run another way, and the names it reports
    // are the backend's own record (`jitRefusalOf`, which `ensureJitCodeFor` fills when it refuses
    // -- the nested type is the backend's, so the record is read through the accessor rather than
    // named here).
    if (!backend->ensureJitCodeFor(callee->graph(), nullptr)) {
        std::string namedFunction = function;
        std::string namedOperator;
#if ENABLE_FASTVM_JIT
        if (const auto refusal = backend->jitRefusalOf(callee->graph())) {
            if (!refusal->function.empty()) {
                namedFunction = refusal->function;
            }
            namedOperator = refusal->rejectedOperator;
        }
#endif
        return refuse(namedFunction, namedOperator);
    }
    // The slots of the call, on the machine stack: a `#jit` function is called once per sample in a
    // loop, and the call sites of the programs this operator is written for pass a handful of values
    // (a row, an index, the function itself). Two vectors here were two allocations per call.
    constexpr size_t kInlineSlots = 16;
    std::array<slot_t, kInlineSlots> normInline{};
    std::vector<slot_t> normHeap;
    slot_t *arguments = normInline.data();
    if (norm.size() > kInlineSlots) {
        normHeap.resize(norm.size());
        arguments = normHeap.data();
    }
    for (size_t i = 0; i < norm.size(); ++i) {
        arguments[i] = norm.slot(i);
    }
    // The values of the call that was replaced: its ordinary inputs are the function's parameters,
    // and the `with` values it bound are the callee graph's `with` arguments. `with` 0 is the
    // function itself (`compile_pass.cpp` writes it first); the rest are the call's own `with`
    // inputs in the callee's port order, and the callee binds them to its `with` ports the way a
    // call node binds its callee's. A call that bound none leaves the span empty, which is the same
    // run it always was.
    std::array<slot_t, kInlineSlots> withInline{};
    std::vector<slot_t> withHeap;
    slot_t *withArguments = withInline.data();
    if (with.size() - 1 > kInlineSlots) {
        withHeap.resize(with.size() - 1);
        withArguments = withHeap.data();
    }
    for (size_t i = 1; i < with.size(); ++i) {
        withArguments[i - 1] = with.slot(i);
    }
    // A caller that holds the graph and not the function value leaves the body's captured values as
    // the graph has them (`invoke`'s own contract). The call's base is the closure of the value's
    // graph version and table, not a program the value was made in: the pair names the program the
    // backend runs the call at.
    const camel::runtime::Program *program = camel::runtime::closureProgramFor(ctx, callee);
    return backend->invoke(
        ctx.shared_from_this(),
        program,
        callee->graph(),
        std::span<const slot_t>(arguments, norm.size()),
        std::span<const slot_t>(withArguments, with.size() - 1),
        std::span<const slot_t>());
}

} // namespace camel::jit

extern "C" camel::core::module::Module *
camel_module_create_jit(camel::core::context::Context *ctx) {
    return new camel::jit::JitModule(ctx->shared_from_this());
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(jit, "jit", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<Executor>(
        ctx,
        std::unordered_map<std::string, operator_t>{{"exec", &camel::jit::jitExecKernel}});
});
