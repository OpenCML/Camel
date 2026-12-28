// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* `test::pc_origin_images`: what a graph's instruction origins answer once the code image that
 * held them is released, or the range a version was given is given back and a later version
 * stands there; and what a query reads when the newest image that holds a pc has no row for it.
 * The reading is in the pass, the assertions are in
 * `test/plans/feat/runtime/pc_origin_images.plan.toml`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kPcOriginImagesTestPass = "test:pc_origin_images";
class PcOriginImagesTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;

  private:
    /// Whether the reading has been made and printed. A rewrite pass is applied once per graph of
    /// the program; the reading is about the debug map and not about any graph, so it is made
    /// once.
    bool reported_ = false;
};
