// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::plan_chains_counterexample` reads the refusal of `chainContiguousOrder`
 * (`camel/runtime/exec_plan.h`) on a graph the pass builds itself.
 *
 * The graph has two OPER steps: node 0 (origin 100) and node 1 (origin 200), with node 1 waiting
 * for node 0 on an order edge. The plan handed to `chainContiguousOrder` is the plan of that graph
 * with its one chain naming node 1 before node 0: the chain order puts the step before the step it
 * waits for and so breaks the edge. The reading is one line:
 *
 *     PLANCHAINS counterexample ok=no why=the node 1 (origin 200, step=yes, region 0, item 1)
 *     waits for 0 (origin 100, step=yes, region 0, item 0), which the order puts at 1 after it at 0
 *
 * `ok=no` means the function returned false; `why` is its reason, naming the edge and the
 * positions the order gave its ends. The plan is well formed apart from its chain order: the
 * plan's own order (`topo`) runs node 0 first, which is why a function that no longer checks the
 * order against the graph's edges accepts the chain order and prints `ok=yes` (or a reason that
 * names no edge) instead. The program the pass is run on is not used; it is returned unchanged.
 */

#pragma once

#include "camel/execute/pass/runtime_trans.h"

inline constexpr const char *kPlanChainsCounterexampleTestPass = "test:plan_chains_counterexample";

class PlanChainsCounterexampleTestPass : public RuntimeGraphTranslatePass {
  public:
    using RuntimeGraphTranslatePass::RuntimeGraphTranslatePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};