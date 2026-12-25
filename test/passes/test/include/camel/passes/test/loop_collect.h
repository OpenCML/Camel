// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only producer of the graph-level collect capability (camel/runtime/loop.h, "Collection
 * slots"): no source syntax declares collection slots, so the tests give a loop two of them and
 * observe the tapes and the state afterwards.
 *
 * The pass rewrites every LOOP node whose value is a sequence of its rounds and that has no
 * collection slot yet: two slots, the first collecting the next value of the first state, the
 * second the same value plus one (an int state; otherwise the same value twice). The body
 * graph's exit becomes (state…, slot0, slot1) and the LOOP node's value (state…, array0,
 * array1). The program's loop value is the sequence member the builder made before this pass
 * (attachVisibleLoopSequence); its readers keep reading that member, so adding the slots does
 * not print the tapes, while a user of the node itself sees (state, tape, tape). A loop with no
 * state or whose value is a stream is left as it is: it has no sequence value to replace.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kLoopCollectTestPass = "test:loop_collect";

class LoopCollectTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};