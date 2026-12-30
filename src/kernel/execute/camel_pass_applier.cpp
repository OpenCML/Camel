// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/// Applying a pass written in Camel.
///
/// A pass in Camel is an ordinary function `(f: F) => F!`, so a driver that resolves the word to a
/// function applies it to the root function value the same way a program's own call does: this is
/// that application, and it is the one the pipeline reaches -- a word resolved to a Camel function
/// is applied here, and nothing between the two copies a run of a pass.

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/mm/gen.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/module/module.h"
#include "camel/core/module/userdef.h"
#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/detail/camel_pass_tools.h"

#include "camel/execute/pass/detail/graph_caller.h"
#include "camel/execute/pass/detail/pass_declarations.h"
#include "camel/execute/pass/params.h"
#include "camel/runtime/definitions.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstdio>
#include <format>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using camel::core::context::context_ptr_t;
using camel::core::rtdata::Bool;
using camel::core::rtdata::Float32;
using camel::core::rtdata::Float64;
using camel::core::rtdata::Int32;
using camel::core::rtdata::Int64;
using camel::core::rtdata::toSlot;
using camel::core::type::TypeCode;

namespace camel::execute {

using camel::execute::detail::CamelParam;
using camel::runtime::Program;

namespace {

/// The graphs a pass is given through one root function value: the closure of the value (the
/// graph it names and the tables its names resolve in), not every graph of a program. A pass is
/// handed function values, so what it may read as given is what those values reach.
void appendGivenClosureGraphIds(const ::Function *function, std::vector<uint32_t> &ids) {
    if (function == nullptr || function->graph() == nullptr) {
        return;
    }
    for (camel::runtime::GCGraph *graph : camel::runtime::collectReachableGraphs(*function)) {
        if (graph != nullptr) {
            ids.push_back(camel::runtime::toValue(graph->id()));
        }
    }
}

class CamelPassApplier final : public GraphIRPass {
  public:
    CamelPassApplier(
        const context_ptr_t &ctx, std::string module, std::string function,
        std::vector<CamelParam> params, const PassArgs &args)
        : GraphIRPass(ctx), module_(std::move(module)), function_(std::move(function)),
          params_(std::move(params)), args_(args) {}

    const Function *apply(const Program *program, std::ostream &os) override {
        return applyImpl(program, nullptr, os);
    }

    const Function *applyWithFunction(
        const Program *program, const Function *rootFunction, std::ostream &os) override {
        return applyImpl(program, rootFunction, os);
    }

    const Function *
    applyImpl(const Program *program, const Function *rootFunction, std::ostream &os) {
        // The function value the pipeline handed this pass lives on the heap and moves at
        // safepoints; building the pass instance allocates and can collect. Root it before
        // anything runs, and read it from this root at every use.
        std::shared_ptr<camel::core::mm::RootHandle> subjectRoot;
        if (rootFunction != nullptr) {
            subjectRoot = std::make_shared<camel::core::mm::RootHandle>(
                camel::core::mm::autoSpace(),
                const_cast<::Function *>(rootFunction),
                nullptr,
                "camel.pass.subject");
        }
        const auto subjectFunction = [&subjectRoot]() -> const ::Function * {
            return subjectRoot != nullptr ? subjectRoot->getAs<::Function>() : nullptr;
        };
        (void)os;
        // The graphs this pass builds run on the reference executor, and the standard library's
        // install entry is what registers it. A process without it has nowhere to run them, so the
        // report is made before the pass is built from its module: without this, what the build
        // reaches first is the type relation the missing declarations leave inconsistent, and the
        // process is told about that instead of about the executor nobody installed.
        const camel::execute::detail::GraphCaller caller = camel::execute::detail::graphCaller();
        if (caller == nullptr) {
            failWithErrorValue(
                camel::core::rtdata::makeErrorAt(
                    std::source_location::current(),
                    "NoReferenceExecutor",
                    "this process has no reference executor installed: a pass written in Camel "
                    "runs "
                    "the graphs it builds on one, and the standard library's install entry "
                    "registers "
                    "it",
                    "<" + module_ + "::" + function_ + ">"));
            return nullptr;
        }
        std::string problem;
        // A pass is generic in the function (`(f: F) => F!`): the function value the pipeline
        // holds is offered to it, and the instance for that function's type is the one that runs.
        // Without a function value, the program's root is offered as before. The snapshot stays
        // on this side of the interface.
        const camel::runtime::GCGraph *root = program->root();
        ASSERT(root != nullptr && root->funcType() != nullptr, "A program has a root function.");
        const ::Function *subjectValue = subjectFunction();
        const camel::runtime::GCGraph *subjectGraph =
            subjectValue != nullptr && subjectValue->graph() != nullptr ? subjectValue->graph()
                                                                        : root;
        ASSERT(
            subjectGraph != nullptr && subjectGraph->funcType() != nullptr,
            "A pass subject has a function type.");
        camel::core::type::Type *subject = subjectGraph->funcType();
        camel::core::type::FunctionTypeFactory factory;
        for (const CamelParam &param : params_) {
            factory.addWithArg(
                param.name,
                param.type != nullptr ? param.type : camel::core::type::Type::create(param.code),
                false);
        }
        factory.addNormArg("f", subject, false);
        factory.setExitType(camel::core::type::TupleType::fallible(subject));
        camel::core::type::FunctionType *expected = factory.build();
        std::optional<camel::core::error::DiagLabel> where;
        std::shared_ptr<const camel::core::error::Diagnostic> cause;
        const auto tool =
            context_->definitions()
                .libraryFunction(module_, function_, problem, &where, nullptr, expected, &cause);
        if (!tool.has_value()) {
            // The reason a person has to act on: the library's own sentence, and the position it
            // carries. A refusal that names the package and the pass but not the line is a fine
            // with no address. The range is the library's first error, so the position is the line
            // that has to be fixed, not the line that called into it.
            std::string reason = problem.empty()
                                     ? std::string("the pass cannot be built for this program")
                                     : problem;
            if (where.has_value() && !cause) {
                // No structured inner diagnostic to carry (an error with no position, or a caller
                // that only asked for the label): keep the sentence and the place in the reason.
                reason += ": " + where->message;
                if (const auto *range = std::get_if<camel::core::error::CharRange>(&where->range);
                    range != nullptr && !where->path.empty()) {
                    reason += std::format(
                        " (at {}:{}:{})",
                        where->path,
                        range->start.line + 1,
                        range->start.character + 1);
                }
            }
            // The instance for this program's function cannot be built (its `when` refuses the
            // type, or its body is in error): the pass is not applicable, and the reason is the
            // compile's own. The inner diagnostic, when the library's first error has a position,
            // travels beside the error value so `reportUnhandledError` can attach it as the cause
            // of the outer report instead of flattening its name and place into this sentence.
            failWithErrorValue(
                camel::core::rtdata::makeErrorAt(
                    std::source_location::current(),
                    "PassNotApplicable",
                    reason,
                    "<" + module_ + "::" + function_ + ">"),
                where.has_value() ? std::move(cause) : nullptr);
            return nullptr;
        }
        // Beside the target program, the pass is given its own parameters: the module that
        // declares it (the rule sets and function constants its body holds) and any
        // function-valued `with` argument. Their graphs are part of what the pass runs with; a
        // rule-held function value used while rewriting comes in this way, so the pass boundary
        // reads them as given rather than as a graph the pass introduced.
        static const camel::core::type::TupleType *noClosure =
            camel::core::type::TupleType::create();
        givenGraphIds_.clear();
        // The graphs the pass was given are the closures of the root function values it carries:
        // the library function the pass is, the subject value it is applied to, and each
        // function-valued `with` argument. Each value's closure is walked by the same rule the
        // collector traces a function value by (`collectReachableGraphs(const Function &)`), not
        // by walking every graph of a program.
        if (tool->program != nullptr && tool->graph != nullptr) {
            camel::core::mm::NoCollectionScope noCollection;
            // The graphs the library function reaches are read from the function value the pass
            // is handed: the graph it names and the table its names resolve in. The value is made
            // for the walk only (the library function itself is looked up as a program, see
            // below) and given back after it, as the subject value is.
            const camel::runtime::EnvTable *table =
                camel::runtime::holderTableOf(*tool->program, tool->graph);
            ::Function *value =
                ::Function::create(tool->graph, noClosure, camel::core::mm::autoSpace(), table);
            appendGivenClosureGraphIds(value, givenGraphIds_);
            value->releaseCount();
        }
        // The subject is the function value the pipeline holds, with the captures it was made
        // with; its closure is given to the pass, not an edit the pass made.
        if (const ::Function *subjectFunctionValue = subjectFunction();
            subjectFunctionValue != nullptr) {
            appendGivenClosureGraphIds(subjectFunctionValue, givenGraphIds_);
        }
        for (const CamelParam &param : params_) {
            if (param.code != TypeCode::Function || !args_.isFunction(param.name)) {
                continue;
            }
            if (const auto *function = camel::core::rtdata::fromSlot<::Function *>(
                    args_.getFunction(param.name).value);
                function != nullptr) {
                appendGivenClosureGraphIds(function, givenGraphIds_);
            }
        }
        // The values of the `with` parameters are bound to the ports of the tool graph's root
        // frame before it runs; a string is made in the auto space and rooted by that frame, so
        // no collection can take it away while the pass runs.
        std::vector<slot_t> withArgs;
        withArgs.reserve(params_.size());
        for (const CamelParam &param : params_) {
            switch (param.code) {
            case TypeCode::Bool:
                withArgs.push_back(toSlot<Bool>(args_.getBool(param.name)));
                break;
            case TypeCode::Int32:
                withArgs.push_back(toSlot<Int32>(static_cast<Int32>(args_.getInt(param.name))));
                break;
            case TypeCode::Int64:
                withArgs.push_back(toSlot<Int64>(args_.getInt(param.name)));
                break;
            case TypeCode::Float32:
                withArgs.push_back(
                    toSlot<Float32>(static_cast<Float32>(args_.getFloat(param.name))));
                break;
            case TypeCode::Float64:
                withArgs.push_back(toSlot<Float64>(args_.getFloat(param.name)));
                break;
            case TypeCode::String:
                withArgs.push_back(toSlot(
                    ::String::from(args_.getString(param.name), camel::core::mm::autoSpace())));
                break;
            case TypeCode::Function: {
                // The value the pipeline resolved, not a name: the pass calls it like any other
                // function value. The PassArgs keeps it rooted across the call, and the reference
                // the callee's formal owns is one this layer takes for it (`callGraph` takes one
                // per counted formal; a string or an array the pass is given is made here and born
                // with that reference).
                const auto &functionParam = args_.getFunction(param.name);
                withArgs.push_back(functionParam.value);
                camel::core::rtdata::fromSlot<::Function *>(functionParam.value)->retainCount();
                break;
            }
            case TypeCode::Array: {
                // `Rule[]`: the rule set is a constant -- the names the declaration lists, which
                // `[]` leaves empty -- so the pass takes the array of those rules, made of the
                // declared element type. Nothing was called to answer it (design principles
                // 11.2); the frame that takes the value is the tool graph's root frame, as for a
                // string.
                const std::vector<std::string> &rules = args_.getRuleNames(param.name);
                ASSERT(
                    rules.empty(),
                    "the pipeline has no word that writes a rule set naming rules: a set is "
                    "handed to a pass in source, where the compiler makes its value");
                withArgs.push_back(toSlot(
                    ::Array::create(
                        camel::core::mm::autoSpace(),
                        static_cast<const camel::core::type::ArrayType *>(param.type),
                        rules.size())));
                break;
            }
            default:
                ASSERT(false, "A pass parameter was checked when the pass was registered.");
            }
        }
        // The function the pipeline hands the pass is the subject it is applied to: the value
        // itself, with the captures it carries. Without one, the root function of the program is
        // the subject; it captures nothing, since the root graph holds the top level's values.
        slot_t argument = 0;
        if (const ::Function *subjectFunctionValue = subjectFunction();
            subjectFunctionValue != nullptr) {
            // The pipeline holds the value this borrows, and keeps its hold. The callee's formal
            // owns one reference of its own (`callGraph` takes one per counted formal), so the
            // borrowed subject takes that reference here: the callee gives it back, or hands it
            // on with the answer. Without it a pass that answers with another value has the
            // subject's last use inside the pass give back the pipeline's hold, and the pipeline
            // gives that hold back again when it takes the answer: the value is released twice
            // and the next pass's subject is freed under it. The entry value the branch below
            // makes is born with the reference the callee takes.
            argument = camel::core::rtdata::toSlot(const_cast<::Function *>(subjectFunctionValue));
            const_cast<::Function *>(subjectFunctionValue)->retainCount();
        } else {
            camel::core::mm::NoCollectionScope noCollection;
            argument = camel::core::rtdata::toSlot(
                ::Function::create(
                    program->root(),
                    noClosure,
                    camel::core::mm::autoSpace(),
                    camel::runtime::holderTableOf(*program, program->root())));
        }
        // What the pass body captured is not reached through a function value here: a library
        // function is looked up as a program, and its entry graph computes the values of its module
        // and binds them before it calls the function, so the captures are filled before the body
        // runs. There is no closure left for this caller to pass, and the entry graph, not a
        // function value, is what `callGraph` is for.
        //
        // This frame holds a program and the slots a call hands back, so it opens the run they are
        // only valid inside (camel/runtime/graph.h, ProgramRunScope): the collector moves a
        // program's static values when it collects, and a `slot_t` in a C++ local is not a root.
        // The reference executor opens its own run inside this one -- the window is the holder's,
        // and the back end that runs the graph is not this file's business.
        camel::runtime::ProgramRunScope runScope(*context_, tool->program);
        const slot_t result = caller(
            context_,
            tool->program,
            tool->graph,
            std::span(&argument, 1),
            std::span<const slot_t>(withArgs),
            {});
        if (camel::core::rtdata::isErrorValue(result)) {
            // The pass is `(f: F) => F!` (design principles 10.1): it failed, and what
            // it returned is an error value like any other. It is handed to the driver, which
            // stops the pipeline there and reports it the way an error value nobody handled is
            // (3.9) -- the same report the value an entry graph returns gets. The module and the
            // function are in the error the pass made, not in a diagnostic of our own.
            failWithErrorValue(result);
            return nullptr;
        }
        // The function value the pass handed back is the result: any function of the type it was
        // given, carrying its own program, graph, environment table and captures. The pass layer
        // no longer reaches into it for a program; the value itself is handed on.
        auto *function = camel::core::rtdata::fromSlot<::Function *>(
            camel::core::rtdata::falliblePayload(result));
        if (function == nullptr || function->graph() == nullptr) {
            failWithErrorValue(
                camel::core::rtdata::makeErrorAt(
                    std::source_location::current(),
                    "GraphInvalid",
                    "the function a pass returns must be a function value with a graph",
                    "<" + module_ + "::" + function_ + ">"));
            // The call's answer is the applier's value; it is not the answer the pass hands on, so
            // its reference is given back here.
            if (auto *box = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result);
                box != nullptr) {
                box->releaseCount();
            }
            return nullptr;
        }
        // The answer box the call returned holds the function value it answered with. The pass
        // layer takes the value on with one reference of its own: the value is retained for it and
        // the box's reference is given back with the box. Nothing collects between the retain and
        // the driver rooting the value, and the value it holds is a reference of its own until the
        // driver gives it back.
        function->retainCount();
        if (auto *box = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result);
            box != nullptr) {
            box->releaseCount();
        }
        return function;
    }

    /// A pass written in Camel rewrites a graph only through the graph module's API (`open`,
    /// `replace`, `erase`, `add_constant` and the rest of stdlib/graph.cml). That API cannot make a
    /// node that carries an access, splice a body in or change what a node is, so the two commit
    /// checks of the effect analysis are theorems for it, and they
    /// are not asked of it (docs/design/evaluation/effect-facts.cn.md 4).
    ///
    /// This is the fact, and it holds in every build. Which builds act on it is not this answer's
    /// to give: the caller asks `camelPassCommitChecksEnabled` as well, so a shipped build reads
    /// the theorem, and a debug or test build checks it. A pass whose rewriting interface widens
    /// has to answer false here; nothing about the build changes that.
    bool rewritesThroughTheGraphModuleOnly() const override { return true; }

    /// The graphs of the pass's own library program and of its function-valued `with` parameters,
    /// read when it ran. They are what the pass was given beside the target program.
    std::vector<uint32_t> parameterGraphIds() const override { return givenGraphIds_; }

  private:
    std::vector<uint32_t> givenGraphIds_;
    std::string module_;
    std::string function_;
    std::vector<CamelParam> params_;
    PassArgs args_;
};

} // namespace

/// The pass `<module>::<function>`, as the pipeline applies it: the pass's `with` parameters are
/// bound as the call's arguments, and applying it hands back the function value it produced (or
/// null, with the error value recorded on the context).
std::unique_ptr<GraphIRPass> makeCamelPassApplier(
    const context_ptr_t &ctx, std::string module, std::string function,
    std::vector<CamelParam> params, const PassArgs &args) {
    return std::make_unique<CamelPassApplier>(
        ctx,
        std::move(module),
        std::move(function),
        std::move(params),
        args);
}

} // namespace camel::execute
