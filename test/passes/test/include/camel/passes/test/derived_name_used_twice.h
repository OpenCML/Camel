// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* `test::derived_name_used_twice`: a graph derived from a source function keeps that function's
 * name as its own, so `std::cml` prints it as a named function and accepts a program holding its
 * value more than once. The reading is in the pass, the assertions are in
 * `test/plans/feat/compile/transforms.plan.toml`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kDerivedNameUsedTwiceTestPass = "test:derived_name_used_twice";
class DerivedNameUsedTwiceTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
