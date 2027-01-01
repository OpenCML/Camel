// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only producer of one class of violation: attaches a tree node to a second parent. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kTreeReparentGuardTestPass = "test:tree_reparent_guard";
class TreeReparentGuardTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
