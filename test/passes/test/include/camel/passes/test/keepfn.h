// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only check that a function value of the heap keeps its Program through a collection and
 * lets the program go once the value is dropped: prints `alive=` and `freed=` for the plan. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kKeepFnTestPass = "test:keepfn";
class KeepFnTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};
