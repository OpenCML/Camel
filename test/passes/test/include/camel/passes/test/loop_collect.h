// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only producer of the graph-level collect capability (camel/runtime/loop.h, "Collection
 * slots"): no source syntax declares collection slots, so the tests give a loop two of them and
 * observe the tapes and the state afterwards.
 *
 * The pass rewrites every LOOP node whose value is a sequence of its rounds: after the slots the
 * loop already collects, it adds two, the first collecting the next value of the first state, the
 * second the same value plus one (an int state; otherwise the same value twice). The body
 * graph's exit becomes (state…, existing slot values…, slot0, slot1) and the LOOP node's value
 * (state…, array0, array1). The program's loop value is the sequence member the builder made
 * before this pass (attachVisibleLoopSequence); its readers keep reading that member. Where the
 * program prints that sequence, the pass prints the two tapes after it, so the printed rows show
 * the sequence and then each tape; a user of the node itself sees (state, tape, tape). A loop with
 * no state or whose value is a stream is left as it is: it has no sequence value to replace.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kLoopCollectTestPass = "test:loop_collect";

class LoopCollectTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};