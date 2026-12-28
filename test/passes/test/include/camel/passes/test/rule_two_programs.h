// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only pass for a rule module compiled as two programs of one context: `test:ruletwoprograms`
 * makes a rule instance for the first program, releases that program and its table, and hands the
 * second program on, so the case applies the rule in the second and prints its answer. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kRuleTwoProgramsTestPass = "test:ruletwoprograms";
class RuleTwoProgramsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
