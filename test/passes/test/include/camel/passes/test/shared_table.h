// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only pass for a function value over a graph two programs hold: `test:sharedtable`
 * builds the second program and puts one value of the shared graph, carrying the table its
 * program derives, into each of the case's two function-value slots, so the case calls the
 * shared graph through both and prints each call's own answer. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kSharedTableTestPass = "test:sharedtable";
class SharedTableTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
