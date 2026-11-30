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


/// A Camel pass says which tags it reads with `#reads(...)` on its function. The rule and its
/// record are `detail::declareReads` (camel_pass_tools.h), where the standard library can reach
/// them too: this file only names the pass.
void declareReads(
    const camel::core::module::module_ptr_t &owner, const std::string &module,
    const std::string &function) {
    camel::execute::detail::declareReads(owner, module, function);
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
                generic.make = [module,
                                function,
                                genericParams](const context_ptr_t &ctx, const PassArgs &args) {
                    return makeCamelPassApplier(ctx, module, function, genericParams, args);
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
