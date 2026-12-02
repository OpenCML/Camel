// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only: the port groups of the node-kind table against the graphs' inputs (see node_ports.cpp). */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kNodePortsTestPass = "test:node_ports";
class NodePortsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};
