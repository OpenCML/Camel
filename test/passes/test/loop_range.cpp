// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The passes of loop_range.h.
 */

#include "camel/passes/test/loop_range.h"

#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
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

const Function *InterleaveLoopRangeTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    for (auto *graph : program->graphs()) {
        std::shared_ptr<const ExecPlan> heldPlan;
        if (!takePlan(graph, heldPlan) || heldPlan->loops.size() < 2) {
            continue;
        }
        ExecPlan *plan = const_cast<ExecPlan *>(heldPlan.get());
        const ExecLoop &first  = plan->loops.front();
        const ExecLoop &second = plan->loops[1];
        if (first.position < 2 || second.position <= first.position) {
            continue;
        }
        // The last node of the second loop's range, put in the middle of the first loop's range:
        // the two loops' nodes now interleave, and neither set is one range any more.
        const uint32_t member = second.position - 1;
        const uint32_t at     = (first.begin + first.position) / 2;
        if (at <= first.begin || at >= first.position) {
            continue;
        }
        // Which graph and which violation, and no coordinate: the node ids and the position the
        // interleave lands on belong to this layout, and the refusal's own message names the loop
        // and the node that is not one of its nodes.
        os << "test::interleave_loop_range: graph '" << graph->name()
           << "': a node of one loop is put inside the other loop's range, so neither loop's nodes "
              "are one range any more\n";
        moveRange(*plan, member, member + 1, at);
        rebuildLoopTablesForTests(*graph, *plan);
        return passResultFunction(program);
    }
    os << "test::interleave_loop_range: no graph with two loops was found\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only pass this file implements. The name is the constant its own header declares, so
/// the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(interleaveLoopRangeKernel, kInterleaveLoopRangeTestPass, camel::execute::makePass<InterleaveLoopRangeTestPass>());

