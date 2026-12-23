// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/pass_call.h"

#include "builtin/executors/builtin.h"
#include "registrations.gen.h"
#include "std_pass_call.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/execute/executor.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/detail/pass_declarations.h"
#include "camel/execute/pass/params.h"
#include "camel/runtime/install.h"
#include "camel/runtime/program.h"

#include <iostream>
#include <sstream>

using namespace camel::core::error;

namespace camel::execute {

namespace {

/// Runs a pass the way a caller of the stage's own driver does, and keeps the error value a failure
/// of it (`(f: F) => F!`) hands on instead of a program: `applyRegisteredPass` gives the error to
/// the caller that ran the pass, and for a call written in a program the caller is the call.
class PassCallDriver final : public GraphIRPass {
  public:
    explicit PassCallDriver(const camel::core::context::context_ptr_t &ctx) : GraphIRPass(ctx) {}

    const camel::runtime::Program *apply(const camel::runtime::Program *, std::ostream &) override {
        return nullptr;
    }
};

} // namespace

namespace {

/// The pass specification a call writes: the pass's own name and, for each `with` parameter the
/// call gave, the word a command line would write for it -- `std::jgir canonical=true`. A call's
/// `with` parameters are the same parameters a pipeline word gives (`std`'s `jgir::<F>` is declared
/// `with <canonical: bool = false, egraph: bool = false>`), and the declaration is what names them:
/// the slots of the call's `with` view are in the declaration's order, so a parameter is matched to
/// its name by its place (design principles 9.3).
///
/// The value is written the way the declaration's type reads a word. A `string` parameter takes a
/// word as written, so the value is quoted and its quotes and backslashes escaped: a value with a
/// space stays one word. A function-valued parameter has no word of its own -- the word names the
/// function, and a call already holds the value, not a name -- so a call that writes one is refused
/// here rather than run with the parameter dropped (the defect this function exists to end).
std::string passSpecOfCall(
    const std::string &uri, ArgsView &with, const camel::core::context::context_ptr_t &ctx) {
    const std::string display = passDisplayName(uri);
    // A name the table does not give (a draft a rewrite folds has no operator identity to name: the
    // call there is the same node, but its view carries no operator) is the empty word, and
    // `applyRegisteredPass` is the one that reports it. A call that wrote no parameter has the name
    // as its whole word.
    if (display.empty() || with.size() == 0) {
        return display;
    }
    const size_t sep         = display.find("::");
    const std::string module = sep == std::string::npos ? std::string() : display.substr(0, sep);
    const std::string name =
        sep == std::string::npos ? display : display.substr(sep + std::string("::").size());
    const auto *declaration = camel::execute::detail::findPassDeclaration(module, name, ctx);
    if (declaration == nullptr || with.size() > declaration->params.size()) {
        // A declaration that cannot be read names nothing, and a call cannot write more parameters
        // than the declaration has: the name is written without words and the pipeline reports what
        // it always reports for that pass.
        return display;
    }
    std::string spec = display;
    for (size_t i = 0; i < with.size(); ++i) {
        const PassParam &param = declaration->params[i];
        if (param.type == PassParamType::Function) {
            // A function-valued parameter has no word of its own: the word names the function
            // (`rewrite::extract<cost>` and the pass parameters that take a cost function), and a
            // call holds the value rather than a name. No word is written for it, which is the same
            // thing as a word not written: the declaration's default stands.
            continue;
        }
        std::ostringstream word;
        camel::core::rtdata::printValue(word, with.slot(i), with.type(i));
        std::string text = word.str();
        if (param.type == PassParamType::String) {
            // A quoted value is what keeps a string with a space one word (bindArgs reads a quoted
            // word as the string constant it is, and a bare word as its own text).
            std::string quoted = "\"";
            for (const char c : text) {
                if (c == '"' || c == '\\')
                    quoted += '\\';
                quoted += c;
            }
            quoted += '"';
            text = std::move(quoted);
        }
        spec += " " + param.name + "=" + text;
    }
    return spec;
}

} // namespace

/// The pass-as-function path, one kernel for every pass a program can name: the operator the call
/// runs names the pass (its URI is what the stage registered its kernel under), the ordinary
/// argument is the function value it is applied to, and the answer is a function value of the same
/// type -- `(f: F) => F!`, design principles 9.1.
///
/// The program is the one the argument belongs to: `applyRegisteredPass` reads the ambient
/// resources of the program it is given and refuses a pass that loses them, so a pass given a
/// fragment of a program (a graph taken out and rooted on its own) reports "changed the ambient
/// resources the program touches: before console (write), after nothing" -- the fragment does not
/// hold what the entry does. A rewrite pass runs the program from its entry, the way the same word
/// on a command line runs; an execution pass runs the graph the call is about (`entry` below)
/// instead, because the program's entry holds the driver's own `main` and running that again from
/// inside it is the recursion the call must not make. The function the call asks about is picked
/// out of the program the pass hands back by its graph id, and the program given in is immutable,
/// so the function the caller still holds is unchanged. A function the program does not reach is
/// therefore left as it is, which is the same answer the command line would give: a pass is over a
/// program, not over a graph on its own.
///
/// Then the word the command line would have written is what runs: `applyRegisteredPass` resolves
/// the pass, builds it with the declaration's parameters, runs it, and asks the boundary checks it
/// asks a pipeline word (docs/design/effects/analysis.cn.md 4.1). That is what makes a program's
/// call and a pipeline's word one entry rather than two implementations that agree today -- the
/// call's `with` arguments are written into that word (`passSpecOfCall`), so a parameter means the
/// same thing on both sides.
slot_t
applyPassToFunctionValue(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    const camel::core::OperId oper = norm.oper();
    const std::string uri(camel::core::OperatorTable::instance().uri(oper));
    ASSERT(!uri.empty(), "A pass call names an operator the table knows.");
    // The bytecode VM named directly by a program that is still running does not return into that
    // program: the run comes back and the process dies on the instruction after the call (the
    // defect `fvm_in_program` stands on). Until that is fixed this road is closed by name, before
    // the engine is entered -- a diagnostic the caller and its test can read beats a dead process,
    // and `->run` on the same function value is the road that works today (`std::run` hands the
    // graph to its target itself, and that road returns correctly). The command line is untouched:
    // it does not come through here.
    const std::string named = passDisplayName(uri);
    if (named == "std::fvm" || named == "std::jit") {
        throw DiagnosticBuilder::of(RuntimeDiag::PassCalledFromInsideItsOwnRun).commit(named);
    }
    auto *function = camel::core::rtdata::fromSlot<::Function *>(norm.slot(0));
    ASSERT(function != nullptr, "A pass call is given a function value.");
    // The graph the answer keeps: a rewrite keeps the id of the graph it rewrote, and the function
    // value handed back names the same graph (the way `functionOver` in rewrite/module.cpp reads
    // it). Read before the pass runs, since the argument may be moved while it does.
    const camel::runtime::GraphId subjectId =
        function->graph() != nullptr ? function->graph()->id() : camel::runtime::kInvalidGraphId;
    const camel::runtime::Program *subjectProgram = function->program();
    ASSERT(subjectProgram != nullptr, "A function value belongs to a program.");
    PassCallDriver driver(ctx.handle());
    // The pass's own output (a report, a dump) is the run's stdout, the stream the pipeline hands
    // a pass: a call written in a program prints what the command line would have printed.
    std::ostream &out = std::cout;
    // The graph the call is about: an execution pass runs this one rather than the program's entry,
    // which holds the driver's own `main` (running that again from inside it is the recursion this
    // answers). A rewritten graph keeps its id, so the id the value names is the one to ask for; an
    // id the program no longer holds leaves the pass the program's entry, as it had before.
    const auto *entry = subjectProgram->graph(subjectId);
    const auto run    = applyRegisteredPass(
        subjectProgram,
        passSpecOfCall(uri, with, ctx.handle()),
        ctx.handle(),
        out,
        &driver,
        entry);
    if (driver.hasErrorValue()) {
        // The pass's own answer when it failed: the call is fallible, and the value travels the
        // way any `(f: F) => F!` hands a failure on.
        return driver.errorValue();
    }
    if (run.program == nullptr && run.executedTheProgram) {
        // An execution pass ran and the program it ran is spent: what the call hands back is the
        // function value it was given -- the program has finished, the value is still a value. No
        // empty program is made for it (the repository has no such entry, and making one would be a
        // change to the lifetime of programs, not to what this call answers).
        auto *held = camel::core::rtdata::fromSlot<::Function *>(norm.slot(0));
        ASSERT(held != nullptr, "A pass call is given a function value.");
        const camel::core::mm::NoCollectionScope noCollection;
        auto *result = static_cast<::Function *>(
            held->clone(camel::core::mm::autoSpace(), norm.type(0), false));
        const auto *fallible = static_cast<const camel::core::type::TupleType *>(norm.resultType());
        ASSERT(
            fallible != nullptr && fallible->isFallible(),
            "A pass call is written as fallible.");
        return camel::core::rtdata::makeOkAt(
            std::source_location::current(),
            camel::core::rtdata::toSlot(result),
            fallible);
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
    auto *subjectGraph = run.program->graph(subjectId);
    if (subjectGraph == nullptr) {
        subjectGraph = run.program->root();
    }
    result->rebind(run.program, subjectGraph, run.program->tableForGraph(subjectGraph));
    // The call's own answer is fallible (`(f: F) => F!`): an Ok carrying the function value, on the
    // type the call was written with, which is where `makeOk` reads the tag it sets. Handing the
    // bare function value back instead crashes in `materializeAggregate`: an `F!` result is a
    // tagged tuple, and the caller reads it field by field.
    const auto *fallible = static_cast<const camel::core::type::TupleType *>(norm.resultType());
    ASSERT(fallible != nullptr && fallible->isFallible(), "A pass call is written as fallible.");
    return camel::core::rtdata::makeOkAt(
        std::source_location::current(),
        camel::core::rtdata::toSlot(result),
        fallible);
}

slot_t passCallOperator(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    return applyPassToFunctionValue(with, norm, ctx);
}

} // namespace camel::execute

namespace camel::runtime::detail {

/// The runtime's install entry, not a constructor: the executor layer answers a pipeline's pass
/// call with this operator (`camel/execute/executor.h`, `setPassCallOperator`), and it is handed
/// over here, when a host says the runtime is installed. The setter is the kernel's, at the global
/// scope that header declares it in -- not `camel::execute`, whose members are the executor's own.
///
/// The `std` protocol's executor is registered here as well, beside the operator that answers its
/// calls. The protocol is the standard library's own: no module owns it, so no module's load
/// registers it, and a host that never loads the module which would otherwise have carried the
/// table still has the protocol. Registering it is what makes a pass a program names as a value
/// resolve at all -- the executor is the table `std:cxx::cse` and its family are answered from.
///
/// The traits of those calls are declared by the module's load instead, after its table of kernels
/// (`GlobalsBuiltinModule::load`), and by `Executor::find` for a call answered on demand. They
/// cannot be declared here: the declaration is checked against the kernels, and this entry runs
/// before any module loads, so a call to it from here stops the process on the first URI of the
/// list -- the kernels are filed twenty lines above that check's own home, not above this one.
void installPassCallOperator() {
    ::camel::registrations::std::installPassCallOperators();
    ::setInstalledExecutorFactory(
        "std",
        [](camel::core::context::context_ptr_t ctx) -> ::executor_ptr_t {
            // The core's URIs carry this protocol too, and the operator one of them names is in the
            // built-in table. So the table here is both: the pass calls over the built-in
            // operators, a pass call's entry winning a name the two share. A URI on the core's
            // protocol reaches the operator the core implements, and a name neither table knows is
            // still "no operator". Built on the first executor, not at install: the built-in table
            // is data a host that never asks for an executor has no reason to build.
            static const std::unordered_map<std::string, operator_t> coreAndPassCalls = [] {
                std::unordered_map<std::string, operator_t> table = ::getOpsImplMap();
                for (const auto &[name, op] : ::getStdProtocolOpsMap()) {
                    table[name] = op;
                }
                return table;
            }();
            return std::make_shared<::Executor>(ctx, coreAndPassCalls);
        });
}

} // namespace camel::runtime::detail

// The operator this file answers a pass call with, named where the table that hands it over reads
// it: `camel_install_std()` walks the table when the runtime is installed, so the slot is filled
// during the load phase and not by a static object while the library loads.
CAMEL_PASS_CALL_OPERATOR(passCall, camel::execute::passCallOperator);
