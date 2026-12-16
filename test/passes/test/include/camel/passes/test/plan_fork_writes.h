// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::plan_fork_writes` reads the plan's fork-group write proof.
 *
 * Two readings in one pass:
 *
 * - a synthetic graph with two chains writing data slot 7: an OPER step, a second OPER step, and a
 *   wait GATE that shares the first step's slot and waits for the second. The region cut would
 *   fork it into three chains; the plan's write proof refuses that, keeps the conflict row naming
 *   slot 7 and chains 0 and 2, and reports the region as one chain. `FORKWRITES` lines carry the
 *   conflict and the natural cut the graph would have without the proof.
 * - every reachable graph of the program is read for its `forkShared` rows: a value read by two
 *   chains of a fork group, the group's join, and each update the plan proved Copy. `FORKSHARED`
 *   lines carry the group, the value, the join and the update with the plan's decision.
 *
 * The program is returned unchanged.
 */

#pragma once

#include "camel/execute/pass/runtime_trans.h"

inline constexpr const char *kPlanForkWritesTestPass = "test:plan_fork_writes";

class PlanForkWritesTestPass : public RuntimeGraphTranslatePass {
  public:
    using RuntimeGraphTranslatePass::RuntimeGraphTranslatePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};