// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only: commits a graph that declares a value and has no value return node. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kNoValueReturnTestPass    = "test:no_value_return";
inline constexpr const char *kNoValueReturnRunTestPass = "test:no_value_return_run";

// A graph that declares a value and has no node to take it from is a graph whose value a caller can
// only read as 0. A program cannot write one: a body that gives nothing is rejected where it is
// written (SemanticDiag::BodyGivesNoValue), and std::fvm refuses to compile the graph. A pass can
// still build it, which is what makes this a reading of the runtime's own check rather than of a
// program's error: the root's return node is cleared while its signature goes on declaring what it
// declares, and the commit's answer is printed. `std::nvm` after this pass reads the value the
// graph does not have, and that read (`readRuntimeGraphReturn`, src/stdlib/std/exec) is an invariant
// of the compiler -- a defect, not an answer of 0.
class NoValueReturnTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The same edit, handed on: the pass after it (`std::nvm`) reads the value the graph does not have.
class NoValueReturnRunTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};