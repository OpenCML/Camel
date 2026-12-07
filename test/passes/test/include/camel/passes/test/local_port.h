// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::local_port` names a graph's local resource port (`PortGroup::Local`) and commits
 * the draft, so that the three questions the seal asks about one (streams note 1.6,
 * `validateRuntimeLocalPorts` in src/runtime/graph.cpp) are read on a graph instead of only argued:
 *
 *   `lp_ok`   a function whose parameter the body does not read: the port is a PORT of region 0
 *             with nothing reading it, so a commit that makes it the local resource has nothing to
 *             refuse;
 *   `lp_read` the same with a body that reads the parameter: its reader is neither a `yield` nor
 *             the exit gate, and the seal refuses it;
 *   `lp_none` a function with no parameter at all: there is no port to name, so the pass names the
 *             node the graph hands on, which is not a PORT, and the seal refuses that.
 *
 * The pass prints which of the two the commit did, per graph, and hands the program back, so the
 * program still runs: a refusal is a reading of the check, not a failed case.
 *
 * Only nameable when CAMEL_ENABLE_TEST_PASSES is set (fault.h).
 */

#pragma once

#include "camel/execute/pass/opt.h"

/// The name a plan writes; the header declares it so the name and the class that answers it are one
/// fact.
inline constexpr const char *kLocalPortTestPass = "test:local_port";

class LocalPortTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};