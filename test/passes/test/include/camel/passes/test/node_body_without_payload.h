// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only producer of one class of violation: asks a node without a payload for its body. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kNodeBodyWithoutPayloadTestPass = "test:node_body_without_payload";
class NodeBodyWithoutPayloadTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};