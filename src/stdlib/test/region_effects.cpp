// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/passes/test/region_effects.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/reachable.h"

#include <ostream>

namespace {

using namespace camel::runtime;

/// The same three kinds `computeRegionEffects` answers for: the two that run regions and the branch
/// whose arms are regions. Everything else is "no regions", and printing that per node would be one
/// line of noise each.
bool ownsRegions(GCNodeKind kind) {
    return kind == GCNodeKind::Loop || kind == GCNodeKind::Each || kind == GCNodeKind::Join;
}

const char *kindName(GCNodeKind kind) {
    switch (kind) {
    case GCNodeKind::Loop:
        return "LOOP";
    case GCNodeKind::Each:
        return "EACH";
    case GCNodeKind::Join:
        return "JOIN";
    default:
        return "?";
    }
}

class RegionEffectsPrinter : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;

    const Program *apply(const Program *program, std::ostream &os) override {
        GCGraph *root = program->root();
        if (root == nullptr) {
            os << "REGION-FX none\n";
            return program;
        }
        fact::FactStore &store = context_->facts();
        for (GCGraph *graph : collectReachableGraphs(*program, root)) {
            for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
                const GCNode *node = graph->node(ref);
                if (node == nullptr || !ownsRegions(node->kind)) {
                    continue;
                }
                os << "REGION-FX kg=" << kindName(node->kind) << " "
                   << fact::toString(fact::regionEffectsOf(store, *program, *graph, ref));
                if (node->kind == GCNodeKind::Each) {
                    // A condition region that is not there and one that is there with no effects
                    // both print `cond(none)`. Naming the region says which: an each without an
                    // `if` has none, and the fact must not read region 0 (the graph's own body) in
                    // its place.
                    os << " condRegion="
                       << (ControlRegions(*graph).eachCondOf(ref) == 0 ? "absent" : "present");
                }
                os << "\n";
            }
        }
        os << "REGION-FX done\n";
        return program;
    }
};

using camel::execute::makePass;
using camel::execute::PassKernel;

const PassKernel regionEffectsKernel(
    kRegionEffectsTestPass, makePass<RegionEffectsPrinter>());

} // namespace