// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only check of an EACH draft: the node and its body region. A comprehension is lowered to one
 * by the front end; this pass
 * drafts one directly on a graph of the program it is given, prints the three documents a reader
 * compares (`std::jgir`, the same with `canonical=true`, and the DOT form) with the EACH node in
 * them, and then commits the draft.
 *
 * The commit takes a write to a shared resource in its body: the rounds of an EACH have no order
 * against each other, so the same access in every round is the program's own statement and there is
 * no order between rounds for the commit to ask for. What the pass prints is the answer the commit
 * gave, together with the position of the write.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kEachNodeTestPass = "test:each_node";

// Prints "EACH_SELFTEST ..." lines: the EACH node as each of the three documents writes it, and
// what the commit answered. Reads the three documents from the draft, so nothing is committed.
class EachNodeTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};