// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The counterexample reading of `chainContiguousOrder`: see plan_chains_counterexample.h.

#include "camel/core/context/context.h"
#include "camel/passes/test/plan_chains_counterexample.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph_txn.h"

#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace {

using namespace camel::runtime;

/// A plan of two steps in one region whose one chain names the step that waits for the other
/// first. `topo` is the plan's own (valid) order: node `first` before node `second`.
ExecPlan counterexamplePlan(GCGraph &graph, gc_node_ref_t first, gc_node_ref_t second) {
    ExecPlan plan;
    plan.regionsBuilt = true;

    ExecPlan::ExecRegion region;
    region.parent      = -1;
    region.depth       = 0;
    region.sequential  = false;
    region.itemBegin   = 0;
    region.itemCount   = 2;
    region.chainBegin  = 0;
    region.chainCount  = 1;
    plan.regions.push_back(region);

    plan.items.push_back(ExecPlan::ExecItem{.node = first, .kind = ExecPlan::ExecItemKind::Leaf});
    plan.items.push_back(ExecPlan::ExecItem{.node = second, .kind = ExecPlan::ExecItemKind::Leaf});
    plan.regionItems = {0, 1};

    // One chain, in this order: the item of `second` before the item of `first`.
    plan.regionChains      = {1, 0};
    plan.regionChainStarts = {0, 2};

    plan.topo = {first, second};
    plan.topoIndexByRef.assign(static_cast<size_t>(graph.nodeCount()), ExecPlan::kNotInPlan);
    plan.topoIndexByRef[first]  = 0;
    plan.topoIndexByRef[second] = 1;
    plan.regionOf.assign(static_cast<size_t>(graph.nodeCount()), ExecPlan::kNoRegion);
    plan.regionOf[first]  = 0;
    plan.regionOf[second] = 0;
    return plan;
}

} // namespace

const Function *PlanChainsCounterexampleTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;

    // The graph: two steps, the second waiting for the first on an order edge.
    auto transaction = GraphTransaction::open(context_->graphIds().allocate());
    auto &draft      = transaction->edit();
    const gc_node_ref_t first =
        draft.addNode(DraftNodeInit{.kind = GCNodeKind::Oper, .origin = 100});
    const gc_node_ref_t second = draft.addNode(
        DraftNodeInit{
            .kind        = GCNodeKind::Oper,
            .origin      = 200,
            .orderInputs = std::span<const gc_node_ref_t>(&first, 1),
        });
    GCGraph *graph = draft.encode("plan_chains_counterexample", "plan_chains_counterexample");

    const ExecPlan plan = counterexamplePlan(*graph, first, second);

    std::vector<uint32_t> moved(plan.regions.size(), 0);
    std::string why;
    std::vector<gc_node_ref_t> order;
    const bool cut = chainContiguousOrder(*graph, plan, order, &why, &moved);
    os << std::format(
        "PLANCHAINS counterexample ok={} why={}\n", cut ? "yes" : "no", why.empty() ? "-" : why);
    return passResultFunction(program);
}

using camel::execute::makePass;

CAMEL_PASS_KERNEL(
    planChainsCounterexampleKernel,
    kPlanChainsCounterexampleTestPass,
    makePass<PlanChainsCounterexampleTestPass>());