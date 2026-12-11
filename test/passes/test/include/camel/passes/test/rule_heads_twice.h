// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only check that reading a ruleset module's collected heads is idempotent: the same module
 * read twice hands out the same batch both times, and filing that batch twice leaves one rule per
 * key (the index already ignores the same name filed again). */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kRuleHeadsTwiceTestPass = "test:rule_heads_twice";
class RuleHeadsTwiceTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};