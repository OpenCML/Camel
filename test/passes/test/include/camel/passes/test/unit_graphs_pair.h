// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only pass for a unit shared between programs: `test:unitgraphspair` builds an entry program
 * and a pass library that both import one library, and two pass libraries that share it, and reads
 * the root graph tables and the rule instance around those builds. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kUnitGraphsPairTestPass = "test:unitgraphspair";
class UnitGraphsPairTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
