// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: prints the `core.sequenceUse` program fact of every function graph whose answer is not
 * `none`, as `SEQUENCE_USE <graph> <first ordinary parameter type> <question>`. The type tells the
 * array and stream overloads of one reader apart. It reads the fact, not the function's name, so a
 * reader in the standard library and a function written for a test answer through the same path.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kSequenceUseTestPass = "test:sequence_use";

class SequenceUseTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};