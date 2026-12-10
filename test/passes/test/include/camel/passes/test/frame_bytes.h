// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only check that a frame's bytes are one number: the graph's own answer, the store's answer
 * for the same layout, and the size that layout cached when it was finalized. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kFrameBytesTestPass = "test:frame_bytes";
class FrameBytesTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};