// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only: prints the `core.regionEffects` fact at every node that owns regions, so a plan can
 * read a value that no command-line path can show. The kind declares no anchors for a bulk walk
 * (`src/kernel/runtime/core_facts.cpp`, `noBulkAnchors`): a region is not an anchor, so the answer
 * lives at the node that owns the region and is asked for there, one node at a time.
 *
 * It asks about LOOP, EACH and JOIN only. Every other kind has no regions to run, and its answer is
 * "no answer" -- asking would print one `none` line per node and say nothing.
 *
 *   REGION-FX kg=EACH arms() body() cond()
 *   REGION-FX kg=EACH arms() body() cond()     <- the one whose comprehension wrote an `if`: cond() stays
 *                                                 "no effect" because the condition region is there
 *                                                 only where the comprehension has one
 *   REGION-FX done
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kRegionEffectsTestPass = "test:region_effects";
class RegionEffectsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};