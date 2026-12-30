// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/context.h"
#include "camel/passes/test/region_effects.h"

#include "camel/core/node_attrs.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/frozen_resource_owner.h"

#include <ostream>

namespace {

using namespace camel::runtime;

/// The same three kinds `computeRegionEffects` answers for: the two that run regions and the branch
/// whose arms are regions. Everything else is "no regions", and printing that per node would be one
/// line of noise each.
bool ownsRegions(GCNodeKind kind) {
    return kind == GCNodeKind::Loop || kind == GCNodeKind::Each || kind == GCNodeKind::Pick;
}

const char *kindName(GCNodeKind kind) {
    switch (kind) {
    case GCNodeKind::Loop:
        return "LOOP";
    case GCNodeKind::Each:
        return "EACH";
    case GCNodeKind::Pick:
        return "PICK";
    default:
        return "?";
    }
}

class RegionEffectsPrinter : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;

    const Function *apply(const Program *program, std::ostream &os) override {
        GCGraph *root = program->root();
        if (root == nullptr) {
            os << "REGION-FX none\n";
            return passResultFunction(program);
        }
        camel::facts::Store &store = context_->factsStore();
        const ResourceOwner owner   = frozenResourceOwner(*program);
        for (GCGraph *graph : collectReachableGraphs(*program, root)) {
            for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
                const GCNode *node = graph->node(ref);
                if (node == nullptr || !ownsRegions(node->kind)) {
                    continue;
                }
                os << "REGION-FX kg=" << kindName(node->kind) << " "
                   << fact::toString(fact::regionEffectsOf(store, *graph, ref));
                if (node->kind == GCNodeKind::Each) {
                    // A condition region that is not there and one that is there with no effects
                    // both print `cond(none)`. Naming the region says which: an each without an
                    // `if` has none, and the fact must not read region 0 (the graph's own body) in
                    // its place.
                    os << " condRegion="
                       << (ControlRegions(*graph).eachCondOf(ref) == 0 ? "absent" : "present");
                    // The compiler's verdict on rounds that write: they may overlap, because the
                    // resource they write is one whose writes cross each other.
                    os << " overlap=" << (camel::runtime::roundsOverlap(owner, *graph, ref) ? "yes" : "no");
                    os << " conflict=" << (camel::runtime::roundsConflict(owner, *graph, ref) ? "yes" : "no");
                }
                // A LOOP that collects a repetition's rounds says which word it was written as
                // (`comprehension`); a loop the program wrote carries nothing and prints nothing
                // here. The attribute is the graph's own answer, so the pass asks the graph rather
                // than recomputing it.
                const auto markKey = camel::core::attr::findKey("repetition.ordered");
                if (markKey.has_value()) {
                    const camel::core::attr::AttrValueId ordered =
                        camel::core::attr::valueOf(graph->nodeAttrs(ref), *markKey);
                    if (ordered != camel::core::attr::kNoValue) {
                        os << " repetition.ordered=" << camel::core::attr::valueText(ordered);
                    }
                }
                os << "\n";
            }
        }
        os << "REGION-FX done\n";
        return passResultFunction(program);
    }
};

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(regionEffectsKernel, kRegionEffectsTestPass, camel::execute::makePass<RegionEffectsPrinter>());

