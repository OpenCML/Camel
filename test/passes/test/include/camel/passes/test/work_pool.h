// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::work_pool` runs the work-stealing pool's own checks and prints them as
 * `WORKPOOL ...` lines, the way `test::tags` prints what a scheduler would read:
 *
 *   WORKPOOL oldest ok=yes|no top=... bottom=...   the queue takes the oldest token at the top
 *   WORKPOOL p1 threads=0 ran=3                    one thread starts no thread and runs the fork here
 *   WORKPOOL stress ok=yes|no ran=... sum=...      every token runs once, under TSan
 *   WORKPOOL wake-race ok=yes|no held=yes|no attempts=.. lost=0   a push at the park is not lost
 *   WORKPOOL benchSample samples=.. rounds=.. minNs=.. p50Ns=.. p90Ns=.. p99Ns=.. maxNs=..
 *   WORKPOOL bench pushPopNs=.. emptyLoopNs=.. ratio=..   the queue's own cost
 *   WORKPOOL bench takeToStartNs=.. forks=.. stolen=.. selfPops=..
 *   WORKPOOL idle threads=15 cpuMs=..              a pool of 16 participants (15 started) stopped
 *
 * Only nameable when CAMEL_ENABLE_TEST_PASSES is set. The program is returned unchanged.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kWorkPoolTestPass = "test:work_pool";

class WorkPoolTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};