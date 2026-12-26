// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::resource_views` asks the runtime's one resource walk the same question of one
 * program through its two views (docs/design/effects/README.cn.md step 5; design principles 3.3).
 * For every graph the pass measures the frozen graph with `runtime::footprintOf` and the same
 * body decoded as a draft, then prints both readings and whether they are one answer:
 *
 *   VIEW <graph> frozen=<...> draft=<...> same=yes|no
 *
 * Both readings use the same walk (`runtime/resources.cpp#FootprintWalk`); a difference between
 * them is a difference between the graph's two views, not between two analyses. The comparison
 * covers the resources, their classes, their bindings and access modes, the external effect, the
 * result alias and what the body allocates. The program is returned unchanged.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kResourceViewsTestPass = "test:resource_views";

class ResourceViewsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
