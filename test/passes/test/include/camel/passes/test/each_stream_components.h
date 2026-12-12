// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The execution of an EACH over a space written as several sequences (`for (x, y) in (a, b)`): one
 * consumption per component that is a stream, and a round that is over when the shorter side is.
 *
 * The front end that writes such a space has not landed yet -- `take` and `zip` stop at
 * `ComprehensionSourceRefused`, "has no elements to take" -- so this pass is the only producer of
 * the shape for now, as `test:each_node` is for the EACH node itself. It drafts three repetitions
 * over hand-made streams (a sequence recipe over an array, the form a stream has once its elements
 * already exist), commits them, and lets a back end run them: the collected array of every one of
 * them is printed by the program, and that is the reading. **When the front end lands, this entry
 * should run a real `zip`/`take` program instead; what stays then is this pass as the executor's
 * own direct test.**
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kEachStreamComponentsTestPass = "test:each_stream_components";

// Prints "EACH_STREAM_CASE <name> a=<n> b=<m>" for each repetition it drafts, and its statements
// print what each repetition collected -- the rounds' sums `x + y`, the two components of the
// round's element read out of the tuple -- and then how many elements that value has. Those are the
// lines a plan asserts: a pair of components of different lengths collects the shorter one's count
// of sums, paired by position, and a pair with an empty side collects none.
class EachStreamComponentsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};