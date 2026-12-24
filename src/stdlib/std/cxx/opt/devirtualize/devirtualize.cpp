// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "devirtualize.h"

#include "../inline/engine.h"

#include "camel/execute/pass/registration.h"
#include "src/stdlib/std/cxx/opt/budget.h"

const Function *
DevirtualizeRewritePass::apply(const camel::runtime::Program *program, std::ostream &) {
    OptimizeRewriteConfig config{};
    config.growthBudget           = growthBudget_;
    config.enableDevirtualization = true;
    config.enableSpecialization   = false;
    config.enableInlining         = false;
    // The engine counts the runs that changed one graph; the count is this pass's, so it lives as
    // long as the pass and no longer (engine.cpp requires it).
    config.settleStreak = &settleStreak_;
    // Its growth budget is this pass's too: `stdlib/std.cml` declares `growth_budget` on the pass,
    // so the count a run spends is one the pass keeps, cleared here where the run starts.
    growthSpent_            = 0;
    config.growthSpentNodes = &growthSpent_;
    return passResultFunction(applyOptimizeRewritePass(context_, program, config));
}

using camel::execute::growthBudgetOf;

CAMEL_PASS_KERNEL(
    devirtualizeKernel, "std:cxx::devirtualize",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<DevirtualizeRewritePass>(
            ctx,
            growthBudgetOf(args, "std::cxx::devirtualize"));
    },
    true);
