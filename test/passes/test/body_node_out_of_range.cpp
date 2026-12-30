// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The pass of body_node_out_of_range.h.
 */

#include "camel/passes/test/body_node_out_of_range.h"

#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <memory>
#include <vector>

namespace {

using namespace camel::runtime;

/// The plan of `graph`, written through as the order a back end runs, with its positions renumbered:
/// a test pass that reorders `topo` has to keep the position of a ref in step with it.
bool takePlan(GCGraph *graph, std::shared_ptr<const ExecPlan> &heldPlan) {
    if (graph == nullptr || !graph->hasNodePayload() || graph->nodeCount() == 0) {
        return false;
    }
    heldPlan = graph->execPlan();
    return heldPlan->topo.size() > 1;
}

void renumber(ExecPlan &plan) {
    for (uint32_t position = 0; position < plan.topo.size(); ++position) {
        plan.topoIndexByRef[plan.topo[position]] = position;
    }
}

/// Moves `topo[first, last)` to stand at `at` (positions after it keep their order).
void moveRange(ExecPlan &plan, uint32_t first, uint32_t last, uint32_t at) {
    const std::vector<gc_node_ref_t> moved(plan.topo.begin() + first, plan.topo.begin() + last);
    plan.topo.erase(plan.topo.begin() + first, plan.topo.begin() + last);
    const uint32_t to = at > first ? at - static_cast<uint32_t>(moved.size()) : at;
    plan.topo.insert(plan.topo.begin() + to, moved.begin(), moved.end());
    renumber(plan);
}

} // namespace

const Function *BodyNodeOutOfRangeTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    for (auto *graph : program->graphs()) {
        std::shared_ptr<const ExecPlan> heldPlan;
        if (!takePlan(graph, heldPlan) || heldPlan->loops.empty()) {
            continue;
        }
        ExecPlan *plan = const_cast<ExecPlan *>(heldPlan.get());
        const camel::graph::GraphView &view = graph->view();
        for (const ExecLoop &loop : plan->loops) {
            if (loop.guard) {
                continue; // a guard record is no repetition of its own
            }
            if (loop.position == 0 || loop.position >= plan->topo.size()) {
                continue;
            }
            const gc_node_ref_t ref = plan->topo[loop.position];
            uint32_t bodyRegion     = loop.bodyRegion;
            if (bodyRegion == 0) {
                // An EACH keeps no body region of its own in the record: the graph is asked, and
                // only where it answers one region.
                const std::vector<camel::graph::RegionId> owned = view.regionsOwnedBy(ref);
                if (owned.size() == 1) {
                    bodyRegion = owned.front();
                }
            }
            if (bodyRegion == 0) {
                continue;
            }
            // The last node of the body that this order runs: the node the move takes out of the
            // round's range. Ports of the region are not among its nodes, and a node the plan runs
            // nowhere has no position to move.
            uint32_t member = ExecPlan::kNotInPlan;
            for (const camel::graph::NodeRef node : view.regionNodes(bodyRegion)) {
                const gc_node_ref_t nodeRef = node;
                if (nodeRef >= plan->topoIndexByRef.size()) {
                    continue;
                }
                const uint32_t position = plan->topoIndexByRef[nodeRef];
                if (position == ExecPlan::kNotInPlan || position >= loop.position) {
                    continue;
                }
                if (member == ExecPlan::kNotInPlan || position > member) {
                    member = position;
                }
            }
            if (member == ExecPlan::kNotInPlan) {
                continue; // this repetition's body holds no node the order runs
            }
            // The node after the LOOP node: the round ends before the node that belongs to it.
            moveRange(*plan, member, member + 1, loop.position + 1);
            os << "test::body_node_out_of_range: graph '" << graph->name()
               << "': a node of the loop's body is put after the LOOP node that ends the round\n";
            rebuildLoopTablesForTests(*graph, *plan);
            return passResultFunction(program);
        }
    }
    os << "test::body_node_out_of_range: no graph with a repetition that has a body was found\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only pass this file implements. The name is the constant its own header declares, so
/// the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(bodyNodeOutOfRangeKernel, kBodyNodeOutOfRangeTestPass, camel::execute::makePass<BodyNodeOutOfRangeTestPass>());