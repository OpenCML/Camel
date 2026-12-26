// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* `test::resource_closure_revision`: the revision the builder's footprint cache gives a body,
 * over two bodies that call each other, read before and after one body grows an effect. The
 * reading is in the pass, the assertion is in
 * `test/plans/feat/runtime/resource_closure_revision.plan.toml`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kResourceClosureRevisionTestPass = "test:resource_closure_revision";
class ResourceClosureRevisionTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
