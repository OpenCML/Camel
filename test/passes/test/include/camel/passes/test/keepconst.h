// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only passes for the escaped constant function value: `test:keepconst` builds the scenario
 * and hands the program on (the case runs it), `test:keepconstcheck` builds the same scenario and
 * reads whether the program the constant names is kept by a collection while the constant is held
 * and freed once it is let go. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kKeepConstTestPass = "test:keepconst";
class KeepConstTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

inline constexpr const char *kKeepConstCheckTestPass = "test:keepconstcheck";
class KeepConstCheckTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};
