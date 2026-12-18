// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only check of the run's arrival table: one table per Context, its WaitId registration and
 * forgetting, the virtual clock's advance, the blocking `waitFor`, and the arrival hook an operator
 * declared for `time:until`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kArrivalTableTestPass = "test:arrival_table";
class ArrivalTableTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};