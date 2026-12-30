// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "opt.h"

#include "camel/execute/pass/base.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/opt/generic.h"
#include "src/stdlib/std/cxx/opt/budget.h"

#include <format>

const Function *
OptimizeRewritePass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // A run starts from zero: what an earlier run of this instance counted was about a program this
    // one does not have (the count of not-settling runs is per run, and this is where a run starts).
    settleStreak_ = SettleStreak{};
    // The rounds of this pass are written against a program with no call through a function value
    // and no closure left, so the lowering is this pass's first step: what a pass does is its own
    // business (design principles 10.1), and a program that names `std::opt` gets the whole of it
    // without the driver choosing a step on its behalf (9.2). The step runs with its report off --
    // the program asked for the optimizer, not for a reading of the lowering, and a program that
    // wants that reading names `std::defunctionalize` itself.
    PassRunResult lowered =
        applyRegisteredPass(program, "std::defunctionalize report=false", context_, os, this);
    if (lowered.program == nullptr) {
        // The step refused (a program whose values have several writings needs an extraction the
        // pipeline did not name, say): the diagnostic is recorded, and this pass answers with it.
        return nullptr;
    }
    // The program is what this pass goes on with; the function value the step handed on with it
    // is not the answer, so the reference the result carried comes back here.
    lowered.releaseFunction();
    return passResultFunction(simplifyGraph(context_, lowered.program, config_, os, 16, this));
}

const Function *
OptimizeSaturatePass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // The laws live once, in stdlib/rules.cml (as they do for std::cxx::algebra): this pass is
    // `opt::saturate`, the library's saturation without its extraction, so a caller sees the state
    // with several writings. The two parameters are the library pass's own (design
    // principles 10.3).
    const PassRunResult result = applyRegisteredPass(
        program,
        std::format(
            "opt::saturate rounds={} strict={}", rounds_, strict_ ? "true" : "false"),
        context_,
        os,
        this);
    return result.function;
}

namespace {

using camel::execute::constantBudgetOf;
using camel::execute::growthBudgetOf;
using camel::execute::settleRunsOf;

/// `settle_runs` is how many settle rounds the engine may take before it reports where values
/// still have several writings. The declaration's type is `int` and leaves 0 writable; 0 is not a
/// number of rounds, so it is refused here, by the pass that reads it, and not by a table of pass
/// names in the pipeline (design principles 10: a pass is a function; what its parameters mean is
/// its own business).
std::optional<ParamRefusal> settleRunsRefusal(const PassArgs &args) {
    if (!args.given("settle_runs")) {
        return std::nullopt;
    }
    const int64_t rounds = args.getInt("settle_runs");
    if (rounds >= 1) {
        return std::nullopt;
    }
    return ParamRefusal{
        .name     = "settle_runs",
        .text     = args.text("settle_runs"),
        .expected = "at least 1",
        .reason = std::format("settle_runs must be at least 1, got {}", args.text("settle_runs"))};
}

/// The one construction of the C++ pipeline's pass: both names that select it (`std::opt`, the
/// default, and `std::cxx::opt`, the implementation's own name) read the same parameters and make
/// the same pass, and `passName` is only what a diagnostic about those parameters calls the pass.
std::unique_ptr<OptimizeRewritePass> makeOptimizePass(
    const camel::core::context::context_ptr_t &ctx, const PassArgs &args, const char *passName) {
    OptimizeRewriteConfig config;
    config.safeFloatingPoint   = args.getBool("safe_fp");
    config.checkScreens        = args.getBool("check_screens");
    config.growthBudget        = growthBudgetOf(args, passName);
    config.constantBudgetBytes = constantBudgetOf(args);
    config.settleRuns          = settleRunsOf(args);
    return std::make_unique<OptimizeRewritePass>(ctx, config);
}

} // namespace

/// `std::opt`, the C++ implementation the default pipeline's name `std::opt` selects.
CAMEL_PASS_KERNEL(
    optimizeKernel, "std:opt",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return makeOptimizePass(ctx, args, "std::opt");
    },
    settleRunsRefusal, true);

/// `std::cxx::opt`, the same implementation under the name the C++ stages are reached by: the one
/// pass and parameter reader above, under the standard library's `cxx` name.
CAMEL_PASS_KERNEL(
    cxxOptimizeKernel, "std:cxx::opt",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return makeOptimizePass(ctx, args, "std::cxx::opt");
    },
    settleRunsRefusal, true);

/// The saturation of the rules library, under the core's name. Like `std::cxx::algebra`, the laws
/// are the library's (`opt::saturate`); unlike it, the extraction is not made, so the program stops
/// in the state where a value has several writings.
CAMEL_PASS_KERNEL(
    saturateKernel, "std:cxx::saturate",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<OptimizeSaturatePass>(
            ctx,
            args.getInt("rounds"),
            args.getBool("strict"));
    },
    true);
