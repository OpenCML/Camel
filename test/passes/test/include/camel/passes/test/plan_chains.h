// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::plan_chains` reads the region model of every graph of the program and prints,
 * per region, the order its items are named in and which chain each of them belongs to, the way a
 * back end that emits the plan as one run reads it:
 *
 *   PLANCHAINS graph=<name> steps=.. items=.. regions=.. forks=..
 *   PLANCHAINS region=<r> depth=<d> items=.. chains=.. sorted=yes|no crosses=.. cycle=yes|no
 *     seq=<c,c,...>
 *   PLANCHAINS chain=<r>.<c> items=.. span=<first>..<last>
 *   PLANCHAINS summary graphs=.. withregions=.. forks=.. interleaved=.. ok=yes|no
 *
 * `seq` is the chain of each item, in the order the plan names the items; `span` is the plan
 * position of the chain's first and last item. A region whose chains are runs of `seq` is
 * contiguous; `interleaved` counts the regions that are not, and `ok` is yes only when there are
 * none. `sorted` says whether the region's items are in the plan's own order (yes unless a reorder
 * moved one ahead of the item before it). `crosses` counts the pairs of chains whose places
 * interleave -- one starts inside the other and ends after it -- which is zero when every chain is
 * a run; `cycle` says whether the edges between the chains, taken as a graph, have a cycle, which
 * is yes only when no order runs the chains one after another.
 *
 * Only nameable when CAMEL_ENABLE_TEST_PASSES is set. The program is returned unchanged.
 */

#pragma once

#include "camel/execute/pass/runtime_trans.h"

inline constexpr const char *kPlanChainsTestPass = "test:plan_chains";

class PlanChainsTestPass : public RuntimeGraphTranslatePass {
  public:
    using RuntimeGraphTranslatePass::RuntimeGraphTranslatePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};