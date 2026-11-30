// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel_pass.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/module/module.h"
#include "camel/core/module/userdef.h"
#include "camel/core/node_attrs.h"
#include "camel/core/tags.h"
#include "camel/core/mm/gen.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/typevar.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/params.h"
#include "camel/runtime/definitions.h"
#include "camel/utils/assert.h"
#include "graph_caller.h"
#include "pass_declarations.h"

#include <algorithm>
#include <cstdio>
#include <format>
#include <vector>

using camel::core::context::context_ptr_t;
using camel::core::rtdata::Bool;
using camel::core::rtdata::Float32;
using camel::core::rtdata::Float64;
using camel::core::rtdata::Int32;
using camel::core::rtdata::Int64;
using camel::core::rtdata::toSlot;
using camel::core::type::TypeCode;
using camel::runtime::Program;

#include "camel/execute/pass/detail/camel_pass_tools.h"

using camel::execute::detail::CamelParam;
using camel::execute::detail::hasGenericPassSignature;
using camel::execute::detail::passNamesOf;
using camel::execute::detail::passParamsOf;
using camel::execute::detail::zeroOf;

namespace camel::execute {

namespace {

class CamelPass final : public GraphIRPass {
  public:
    CamelPass(
        const context_ptr_t &ctx, std::string module, std::string function,
        std::vector<CamelParam> params, const PassArgs &args)
        : GraphIRPass(ctx),
          module_(std::move(module)),
          function_(std::move(function)),
          params_(std::move(params)),
          args_(args) {}

    const Program *apply(const Program *program, std::ostream &os) override {
        (void)os;
        std::string problem;
        // A pass is generic in the function (`(f: F) => F!`): the program is offered to it as its
        // root function, and the instance for that function's type is the one that runs. The
        // snapshot stays on this side of the interface.
        const camel::runtime::GCGraph *root = program->root();
        ASSERT(root != nullptr && root->funcType() != nullptr, "A program has a root function.");
        camel::core::type::Type *subject = root->funcType();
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
        const auto tool = context_->definitions().libraryFunction(
            module_, function_, problem, &where, nullptr, expected);
        if (!tool.has_value()) {
            if (where.has_value()) {
                problem += ": " + where->message;
            }
            // The instance for this program's function cannot be built (its `when` refuses the
            // type, or its body is in error): the pass is not applicable, and the reason is the
            // compile's own.
            failWithErrorValue(camel::core::rtdata::makeError(
                "PassNotApplicable",
                problem.empty() ? std::string("the pass cannot be built for this program") : problem,
                "<" + module_ + "::" + function_ + ">"));
            return nullptr;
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
                withArgs.push_back(
                    toSlot(::String::from(args_.getString(param.name), camel::core::mm::autoSpace())));
                break;
            case TypeCode::Function:
                // The value the pipeline resolved, not a name: the pass calls it like any other
                // function value. The PassArgs keeps it rooted across the call.
                withArgs.push_back(args_.getFunction(param.name).value);
                break;
            default:
                ASSERT(false, "A pass parameter was checked when the pass was registered.");
            }
        }
        // The root function of the program: it captures nothing, since the root graph holds the
        // values of the top level itself.
        slot_t argument = 0;
        {
            camel::core::mm::NoCollectionScope noCollection;
            static const camel::core::type::TupleType *noClosure =
                camel::core::type::TupleType::create();
            argument = camel::core::rtdata::toSlot(::Function::create(
                program, program->root()->id(), noClosure, camel::core::mm::autoSpace()));
        }
        // What the pass body captured is not reached through a function value here: a library
        // function is looked up as a program, and its entry graph computes the values of its module
        // and binds them before it calls the function, so the captures are filled before the body
        // runs. There is no closure left for this caller to pass, and the entry graph, not a
        // function value, is what `callGraph` is for.
        //
        // This frame holds a program and the slots a call hands back, so it opens the run they are
        // only valid inside (graph_runtime_support.h, ProgramRunScope): the collector moves a
        // program's static values when it collects, and a `slot_t` in a C++ local is not a root.
        // The reference executor opens its own run inside this one -- the window is the holder's,
        // and the back end that runs the graph is not this file's business.
        camel::execute::ProgramRunScope runScope(*context_, tool->program);
        const slot_t result = camel::execute::detail::graphCaller()(
            context_,
            tool->program,
            tool->graph,
            std::span(&argument, 1),
            std::span<const slot_t>(withArgs),
            {});
        if (camel::core::rtdata::isErrorValue(result)) {
            // The pass is `(f: F) => F!` (design principles 9.1): it failed, and what
            // it returned is an error value like any other. It is handed to the driver, which
            // stops the pipeline there and reports it the way an error value nobody handled is
            // (3.9) -- the same report the value an entry graph returns gets. The module and the
            // function are in the error the pass made, not in a diagnostic of our own.
            failWithErrorValue(result);
            return nullptr;
        }
        // The function the pass handed back is the root of a program of its own (a commit makes
        // one); that program is what the pipeline goes on with.
        const auto *function = camel::core::rtdata::fromSlot<::Function *>(
            camel::core::rtdata::falliblePayload(result));
        const Program *produced = function->program();
        if (produced->root() == nullptr || produced->root()->id() != function->graphId()) {
            failWithErrorValue(camel::core::rtdata::makeError(
                "GraphInvalid",
                "the function a pass returns must be the root function it was given, transformed",
                "<" + module_ + "::" + function_ + ">"));
            return nullptr;
        }
        // Only the installed program is replaced. A pass over a private program (onnx.export's
        // working copy, a specialization's detached snapshot) leaves the context's program as it
        // is; the commit already keeps the produced program alive as a detached one.
        if (produced != program) {
            context_->installRuntimeProgramIfCurrent(program, produced);
        }
        return produced;
    }

    /// A pass written in Camel rewrites a graph only through the graph module's API (`open`,
    /// `replace`, `erase`, `add_constant` and the rest of stdlib/graph.cml). That API cannot make a
    /// node that carries an access, splice a body in or change what a node is, so the two commit
    /// checks of the effect analysis are theorems for it, and they
    /// are not asked of it (docs/design/effects/analysis.cn.md 4.1).
    ///
    /// This is the fact, and it holds in every build. Which builds act on it is not this answer's
    /// to give: the caller asks `camelPassCommitChecksEnabled` as well, so a shipped build reads the
    /// theorem, and a debug or test build checks it. A pass whose
    /// rewriting interface widens has to answer false here; nothing about the build changes that.
    bool rewritesThroughTheGraphModuleOnly() const override { return true; }

  private:
    std::string module_;
    std::string function_;
    std::vector<CamelParam> params_;
    PassArgs args_;
};

/// A Camel pass says which tags it reads with `#reads(...)` on its function: that is what
/// makes a tag's facts read, exactly as a C++ module's `read_by` does (design principles
/// 6.2). The module is the one the pass was compiled from (already in the context).
void declareReads(
    const camel::core::module::module_ptr_t &owner, const std::string &module,
    const std::string &function) {
    try {
        if (owner) {
            const auto facts =
                camel::core::tag::ofDeclaration(*owner, Reference(function));
            const auto value = camel::core::attr::valueOf(facts, camel::core::attr::key("reads"));
            if (value != camel::core::attr::kNoValue) {
                const camel::core::attr::Value decoded = camel::core::attr::value(value);
                const auto declare = [&](const std::string &writen) {
                    // The reader is recorded under the tag's qualified name, which is what a use
                    // of it in a program names (the program writes the short name).
                    std::string key = writen;
                    if (const auto id = camel::core::tag::find(module, writen)) {
                        key = camel::core::tag::get(*id)->name;
                    } else if (const auto core = camel::core::tag::find(writen)) {
                        key = camel::core::tag::get(*core)->name;
                    }
                    camel::core::tag::declareTagReader(key, module + "::" + function);
                };
                if (decoded.kind == camel::core::attr::ValueKind::Symbol) {
                    declare(decoded.text);
                } else if (decoded.kind == camel::core::attr::ValueKind::Tuple) {
                    for (const auto item : decoded.items) {
                        const camel::core::attr::Value tag = camel::core::attr::value(item);
                        if (tag.kind == camel::core::attr::ValueKind::Symbol) {
                            declare(tag.text);
                        }
                    }
                }
            }
        }
    } catch (const std::exception &) {
        // The declaration cannot be read here; the pass still runs and the tag simply has no
        // reader recorded for it (the pipeline warns when that leaves it unread).
    }
}

} // namespace

void registerCamelPass(
    const context_ptr_t &ctx, const std::string &module, const std::string &function,
    std::string &problem, std::optional<camel::core::error::DiagLabel> *errorLocation,
    MissingCamelPass *missing) {
    camel::runtime::DefinitionStore::LibraryLookup lookup;
    const auto tool = ctx->definitions().libraryFunction(
        module, function, problem, errorLocation, &lookup);
    if (lookup.absent) {
        // The module is there and compiles, and the name is not one of its passes: the reason to
        // give is what it does provide, not a "not found" over the whole pipeline. A name
        // whose module is not there (or is not written in Camel) stays unknown, with `problem`
        // cleared: the pipeline lists the passes it does know.
        problem.clear();
        if (missing != nullptr && lookup.moduleFound && lookup.module) {
            missing->moduleHasNoSuchPass = true;
            missing->declaresUnexported  = lookup.declaresUnexported;
            missing->provided            = passNamesOf(*lookup.module, module, ctx);
        }
        return;
    }
    if (!tool) {
        // A generic pass over a function is not built until the function it transforms is
        // known: it is registered from its declaration.
        if (lookup.module) {
            for (const auto &function_ : lookup.module->exportedFunctions()) {
                std::vector<CamelParam> genericParams;
                std::string genericProblem;
                if (function_.name != function || function_.type == nullptr ||
                    !hasGenericPassSignature(*function_.type, genericParams, genericProblem)) {
                    continue;
                }
                problem.clear();
                PassDescriptor generic;
                for (const CamelParam &param : genericParams) {
                    generic.params.push_back(PassParam{
                        param.name,
                        param.passType,
                        zeroOf(param.passType),
                        "the `with` parameter '" + param.name + "' of " + module + "::" + function,
                        true});
                }
                generic.make = [module, function, genericParams](
                                   const context_ptr_t &ctx, const PassArgs &args) {
                    return std::make_unique<CamelPass>(ctx, module, function, genericParams, args);
                };
                // The `#reads(...)` tags are read from the declaration the lookup above made: the
                // module was compiled as a program of its own (`compileAsProgram`), and its
                // declaration -- every declaration-level fact with it -- is that program's, made
                // into its own builder. So it is not declared a second time here: declaring it
                // into the context's own program (`compileForLoad` with `Done`, which for a
                // module that is not the entry declares and does not build) would put the pass
                // library's declaration graphs in the entry program, whose composition is
                // whatever its own build linked.
                declareReads(lookup.module, module, function);
                // The URI the operator table files it under: a pass written in Camel declares its
                // `with` list in its own signature and no `#op`, so its operator is its own
                // `module:name`
                // (`pass_declarations.h`, and `operatorUriOf` in pass.cpp).
                registerModulePass(module + ":" + function, std::move(generic));
                return;
            }
        }
        return;
    }
    // A function that was built as it stands, with no type variable to bind to the program's
    // function, is not a pass.
    problem = std::format(
        "'{}::{}' is not a pass: a pass is a function (f: F) => F! of a function f (its `with` "
        "parameters are its parameters).",
        module,
        function);
}

} // namespace camel::execute
