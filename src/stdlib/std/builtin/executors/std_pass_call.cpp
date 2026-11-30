// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "builtin/executors/std_pass_call.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/params.h"
#include "camel/runtime/program.h"

#include <cstdio>
#include <cstdlib>
#include <iostream>

using namespace camel::core::error;
using namespace camel::core::context;

namespace {

/// Runs a pass the way a caller of the stage's own driver does, and keeps the error value a failure
/// of it (`(f: F) => F!`) hands on instead of a program: `applyRegisteredPass` gives the error to
/// the caller that ran the pass, and for a call written in a program the caller is the call.
class PassCallDriver final : public GraphIRPass {
  public:
    explicit PassCallDriver(const context_ptr_t &ctx) : GraphIRPass(ctx) {}

    const camel::runtime::Program *apply(const camel::runtime::Program *, std::ostream &) override {
        return nullptr;
    }
};

/// The pass-as-function path, one kernel for every pass a program can name: the operator the call
/// runs names the pass (its URI is what the stage registered its kernel under), the ordinary
/// argument is the function value it is applied to, and the answer is a function value of the same
/// type -- `(f: F) => F!`, design principles 9.1.
///
/// The program is the one the argument belongs to, and the pass runs over it from its entry, the
/// way the same word on a command line runs: `applyRegisteredPass` reads the ambient resources of
/// the program it is given and refuses a pass that loses them, so a pass given a fragment of a
/// program (a graph taken out and rooted on its own) reports "changed the ambient resources the
/// program touches: before console (write), after nothing" -- the fragment does not hold what the
/// entry does. The function the call asks about is picked out of the program the pass hands back by
/// its graph id, and the program given in is immutable, so the function the caller still holds is
/// unchanged. A function the program does not reach is therefore left as it is, which is the same
/// answer the command line would give: a pass is over a program, not over a graph on its own.
///
/// Then the word the command line would have written is what runs: `applyRegisteredPass` resolves
/// the pass, builds it with the declaration's parameters, runs it, and asks the boundary checks it
/// asks a pipeline word (docs/design/effects/analysis.cn.md 4.1). That is what makes a program's
/// call and a pipeline's word one entry rather than two implementations that agree today.
slot_t applyPassToFunctionValue(ArgsView &norm, Context &ctx) {
    const camel::core::OperId oper = norm.oper();
    const std::string uri(camel::core::OperatorTable::instance().uri(oper));
    ASSERT(!uri.empty(), "A pass call names an operator the table knows.");
    auto *function = camel::core::rtdata::fromSlot<::Function *>(norm.slot(0));
    ASSERT(function != nullptr, "A pass call is given a function value.");
    // The graph the answer keeps: a rewrite keeps the id of the graph it rewrote, and the function
    // value handed back names the same graph (the way `functionOver` in rewrite/module.cpp reads
    // it). Read before the pass runs, since the argument may be moved while it does.
    const camel::runtime::GraphId subjectId       = function->graphId();
    const camel::runtime::Program *subjectProgram = function->program();
    ASSERT(subjectProgram != nullptr, "A function value belongs to a program.");
    PassCallDriver driver(ctx.handle());
    // The pass's own output (a report, a dump) is the run's stdout, the stream the pipeline hands
    // a pass: a call written in a program prints what the command line would have printed.
    std::ostream &out = std::cout;
    const auto run =
        applyRegisteredPass(subjectProgram, passDisplayName(uri), ctx.handle(), out, &driver);
    if (driver.hasErrorValue()) {
        // The pass's own answer when it failed: the call is fallible, and the value travels the
        // way any `(f: F) => F!` hands a failure on.
        return driver.errorValue();
    }
    if (run.program == nullptr) {
        // The pass reported why: its diagnostics are recorded, and the call has no function value
        // to hand back. A caller of a pass that returns nothing has nothing to return either.
        throw DiagnosticBuilder::of(RuntimeDiag::PassInternalError)
            .commit(
                passDisplayName(uri),
                "the pass failed without an error value and the call it was made from has none to "
                "hand back");
    }
    // The answer is the rewritten function: the same graph in the program the pass produced, with
    // the closure this value was made with (`functionOver` in rewrite/module.cpp does the same for
    // a function a transform hands back). The value is cloned rather than rebound, so the function
    // the caller held still names its own program. The argument is read again here, and not kept
    // from before the pass: `apply` runs a safepoint window, so a `Function *` read earlier names
    // memory the collector may have moved, and using it crashes in `materializeAggregate` with a
    // stale type ("that type has no aggregate layout").
    auto *held = camel::core::rtdata::fromSlot<::Function *>(norm.slot(0));
    ASSERT(held != nullptr, "A pass call is given a function value.");
    const camel::core::mm::NoCollectionScope noCollection;
    auto *result =
        static_cast<::Function *>(held->clone(camel::core::mm::autoSpace(), norm.type(0), false));
    result->rebind(
        run.program,
        run.program->graph(subjectId) != nullptr ? subjectId : run.program->root()->id());
    // The call's own answer is fallible (`(f: F) => F!`): an Ok carrying the function value, on the
    // type the call was written with, which is where `makeOk` reads the tag it sets. Handing the
    // bare function value back instead crashes in `materializeAggregate`: an `F!` result is a
    // tagged tuple, and the caller reads it field by field.
    const auto *fallible = static_cast<const camel::core::type::TupleType *>(norm.resultType());
    ASSERT(fallible != nullptr && fallible->isFallible(), "A pass call is written as fallible.");
    return camel::core::rtdata::makeOk(camel::core::rtdata::toSlot(result), fallible);
}

slot_t __pass_inline__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_fold__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_algebra__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_saturate__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_cse__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_dce__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_order__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}

// The core's own passes, beside the `cxx::` ones: a pipeline word a program may write as a call
// (`f->std::opt`) enters its own kernel the same way. One function per operator, because the
// executor a call looks up is keyed by the operator and not by the pass; what runs is still the
// pass of the URI's name, through `applyRegisteredPass` -- so a call and the command line's word
// are one entry, and nothing here decides how a pass is applied.
slot_t __pass_std_opt__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_std_nvm__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}
slot_t __pass_std_macro__(ArgsView &, ArgsView &norm, Context &ctx) {
    return applyPassToFunctionValue(norm, ctx);
}

/// The passes a program may call as a function, written once so this file can say which operators
/// its executors answer for. It is not the list of every pass: the executor layer's store is that
/// list, and it also holds passes this file has no executor for. The two are kept apart on purpose
/// -- this one is an assertion about the store, checked at startup below, not a second copy of its
/// contents.
constexpr const char *kPassCallUris[] = {
    "std:cxx::inline",
    "std:cxx::fold",
    "std:cxx::algebra",
    "std:cxx::saturate",
    "std:cxx::cse",
    "std:cxx::dce",
    "std:cxx::order",
    "std:opt",
    "std:nvm",
    "std:macro",
};

} // namespace

const std::unordered_map<std::string, operator_t> &getStdProtocolOpsMap() {
    // The executor is handed the operator after the protocol's colon: for `std:cxx::cse` that is
    // `cxx::cse` (ExecutorManager::find strips the protocol and one character).
    static const std::unordered_map<std::string, operator_t> map = {
        {"cxx::inline", __pass_inline__},
        {"cxx::fold", __pass_fold__},
        {"cxx::algebra", __pass_algebra__},
        {"cxx::saturate", __pass_saturate__},
        {"cxx::cse", __pass_cse__},
        {"cxx::dce", __pass_dce__},
        {"cxx::order", __pass_order__},
        {"opt", __pass_std_opt__},
        {"nvm", __pass_std_nvm__},
        {"macro", __pass_std_macro__},
    };
    return map;
}

void declareStdPassCallTraits() {
    auto &table = camel::core::OperatorTable::instance();
    for (const char *uri : kPassCallUris) {
        // The list above is an assertion, and this is where it is checked: a name in it that the
        // table does not hold as a pass kernel would be a call this file answers for and the table
        // does not know is a pass. It is a development-time mistake, said out loud rather than
        // discovered later as a call that quietly did nothing.
        if (::passKernelOf(table.intern(uri)) == nullptr) {
            std::fprintf(
                stderr,
                "camel: operator '%s' is listed as callable as a pass but the table holds no pass "
                "kernel for it\n",
                uri);
            std::abort();
        }
        table.set(uri, {.pure = true});
    }
}
