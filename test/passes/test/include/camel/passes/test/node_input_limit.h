// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `test::node_input_limit`: the witness of the 65535-input format limit of a node record.
 *
 * A program cannot write 65536 arguments into one call in reasonable time, so the pass builds the
 * over-limit node from the program it is handed: it takes the `std::io/println` node of `main` and
 * gives that node 65536 copies of its own input. The node is already part of the graph and has a
 * source origin, so the commit reaches the encoder and the driver must report
 * RuntimeDiag::NodeInputLimitExceeded at the `println` call, not as a pass defect and not as a
 * runtime fault of the program. The commit raises; the pass does not catch it.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kNodeInputLimitTestPass = "test:node_input_limit";

class NodeInputLimitTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};