// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* `test::reach_readback`: a reading of which values reach a tangent-typed port, kept on a draft
 * the way the forward rewrite keeps it, read again after an edge-only change. Rewiring the value
 * onto the port adds no node, so a key that is the node count keeps the old answer while the
 * draft's mutation count moves and the reading is taken again. The reading is in the pass, the
 * assertion is in `test/plans/feat/runtime/reach_readback.plan.toml`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kReachReadbackTestPass = "test:reach_readback";
class ReachReadbackTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
