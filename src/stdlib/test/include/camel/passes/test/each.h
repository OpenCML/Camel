// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only check of an EACH draft: the node and its body region. A comprehension is lowered to one
 * when the front end is told to (`--comprehension=each`, `ComprehensionLowering::Each`); this pass
 * drafts one directly on a graph of the program it is given, prints the three documents a reader
 * compares (`std::jgir`, the same with `canonical=true`, and the DOT form) with the EACH node in
 * them, and then commits the draft.
 *
 * The commit must be refused: the rounds of an EACH have no order against each other, so a write to
 * a shared resource in its body is one access repeated in every round with nothing that orders one
 * round against another. The refusal is the one the order reading already gives
 * (`RuntimeDiag::PassEffectOrder`), stated in the kind's words, and it carries the position of the
 * write.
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