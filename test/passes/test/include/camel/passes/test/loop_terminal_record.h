// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only producer of a terminal-record loop (`camel/runtime/exec_plan.h`,
 * `ExecLoop::terminalRecord`): no source syntax asks for one and no pass of the standard library
 * makes one yet, so a behavior test gives its LOOP/EACH nodes this form and prints their value.
 *
 * A state LOOP's value becomes the record `(final state, delivered rounds)`; an EACH's becomes
 * `(last delivered result, delivered rounds)`. The rounds count what the rounds actually
 * delivered. The terminal reader surface is P4a's; this pass only builds the terminal-mode loop
 * the runtime has to run, and its users print the record as the program already prints a value.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kLoopTerminalRecordTestPass = "test:loop_terminal_record";

class LoopTerminalRecordTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};