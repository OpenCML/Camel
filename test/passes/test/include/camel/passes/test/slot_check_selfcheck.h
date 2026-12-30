// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only: breaks the slot table of each graph the program compiled on purpose -- a read left
 * out, a result row turned into a drop, a constant result's copy left out -- and prints what the
 * static check makes of it (camel/runtime/exec_plan.h, checkSlotOwnership). */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kSlotCheckSelfCheckTestPass = "test:slot_check_selfcheck";
class SlotCheckSelfCheckPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
