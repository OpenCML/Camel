// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One line per graph and node, in the order the back ends run them:
 *   PLAN <graph> <position> node <ref> <kind> region <id> [entry/tail of the arms]
 *
 * Then one line per control region, which is the answer liveness is seeded from: a region's
 * `result` is a seed, its members are its range, and both are read here so that a change to
 * either is a reading and not an argument:
 *   REGION <graph> <id> kind <n> owner <ref> result <ref> or none, members <n>, in-plan <n>
 */

#include "camel/passes/test/exec_plan.h"

#include <string>
#include <unordered_set>

#include "camel/execute/pass/registration.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/program.h"

const Function *ExecPlanTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    // The graphs the entry runs: a declaration no live node uses is not run, and `std::stats`
    // counts the same closure in the same run.
    for (auto *graph : runGraphs(*program, program->root())) {
        if (!graph->hasNodePayload()) {
            continue;
        }
        const auto heldPlan  = graph->execPlan();
        const ExecPlan &plan = *heldPlan;
        for (size_t i = 0; i < plan.topo.size(); ++i) {
            const gc_node_ref_t ref = plan.topo[i];
            const GCNode *node      = graph->node(ref);
            os << "PLAN " << graph->name() << " " << i << " node " << ref << " kind "
               << static_cast<int>(node->kind) << " region " << graph->nodeRegion(ref);
            if (plan.step[i] == ExecStep::BranchHead) {
                const ExecBranch &branch = *plan.branchAtStep(i);
                const auto entries       = plan.armEntriesOf(branch);
                const auto tails         = plan.armTailsOf(branch);
                for (size_t k = 0; k < entries.size(); ++k) {
                    os << " arm" << k << "=" << plan.topo[entries[k]] << ".." << plan.topo[tails[k]];
                }
            }
            os << "\n";
        }
        const ControlRegions regions(*graph);
        std::unordered_set<gc_node_ref_t> inPlan(plan.topo.begin(), plan.topo.end());
        for (uint32_t at = 1; at < static_cast<uint32_t>(regions.size()); ++at) {
            const uint32_t id      = regions.regionAt(at);
            const GCRegion *region = graph->region(id);
            if (region == nullptr) {
                continue;
            }
            size_t members = 0;
            size_t laid    = 0;
            for (gc_node_ref_t n = 0; n < static_cast<gc_node_ref_t>(graph->nodeCount()); ++n) {
                if (!graph->containsNodeRef(n) || regions.controlOf(n) != id) {
                    continue;
                }
                ++members;
                laid += inPlan.contains(n) ? 1 : 0;
            }
            os << "REGION " << graph->name() << " " << id << " kind "
               << static_cast<int>(region->kind) << " owner " << region->owner << " result "
               << (region->result == kInvalidNodeRef ? std::string("<none>")
                                                     : std::to_string(region->result))
               << " members " << members << " in-plan " << laid << "\n";
        }
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(execPlanKernel, kExecPlanTestPass, camel::execute::makePass<ExecPlanTestPass>());