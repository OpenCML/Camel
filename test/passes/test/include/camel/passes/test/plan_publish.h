// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only pass for a plan's publication: `test:plan_publish` fills the plan of the case's
 * `step` graph, moves the environment-table generation, and asks for the plan again from a
 * filling thread paused inside the publication and from a reader thread beside it. It prints what
 * the reader did while the filler stood there. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kPlanPublishTestPass = "test:plan_publish";
class PlanPublishTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
