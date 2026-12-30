// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The fork-group write proof: see plan_fork_writes.h.

#include "camel/core/context/context.h"
#include "camel/passes/test/plan_fork_writes.h"

#include "camel/core/operator_table.h"
#include "camel/execute/pass/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace {

using namespace camel::runtime;

const char *decisionWord(const ExecPlan &plan, gc_node_ref_t update) {
    switch (plan.storageReuseOf(update).value_or(StorageReuse::None)) {
    case StorageReuse::Input:
        return "in-place";
    case StorageReuse::ByArrayCount:
        return "by-count";
    case StorageReuse::Copy:
        return "copy";
    case StorageReuse::None:
        return "none";
    }
    return "?";
}

/// A graph whose three steps cut into three chains, two of which write slot 7: the wait GATE shares
/// the first step's slot, the shape a waiting statement has in the builder.
ExecPlan forkWritePlan(GCGraph &graph, gc_node_ref_t first, gc_node_ref_t wait, gc_node_ref_t gate) {
    ExecPlan plan;
    plan.topo = {first, wait, gate};
    plan.step.assign(3, ExecStep::Node);
    plan.topoIndexByRef.assign(static_cast<size_t>(graph.nodeCount()), ExecPlan::kNotInPlan);
    plan.topoIndexByRef[first] = 0;
    plan.topoIndexByRef[wait]  = 1;
    plan.topoIndexByRef[gate]  = 2;
    return plan;
}

} // namespace

const Function *PlanForkWritesTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    {
        auto transaction = GraphTransaction::open(context_->graphIds().allocate());
        auto &draft      = transaction->edit();
        const GCOperBody firstBody{.oper = camel::core::oper::CopyArray};
        const GCOperBody waitBody{.oper = camel::core::oper::CopyArray};
        const gc_node_ref_t first = draft.addNode(
            DraftNodeInit{
                .dataIndex = 7,
                .kind      = GCNodeKind::Oper,
                .origin    = 100,
                .payload   = std::as_bytes(std::span<const GCOperBody>(&firstBody, 1))});
        const gc_node_ref_t wait = draft.addNode(
            DraftNodeInit{
                .dataIndex = 8,
                .kind      = GCNodeKind::Oper,
                .origin    = 200,
                .payload   = std::as_bytes(std::span<const GCOperBody>(&waitBody, 1))});
        const gc_node_ref_t gate = draft.addNode(
            DraftNodeInit{
                .dataIndex   = 7,
                .kind        = GCNodeKind::Gate,
                .origin      = 300,
                .normInputs  = std::span<const gc_node_ref_t>(&first, 1),
                .orderInputs = std::span<const gc_node_ref_t>(&wait, 1)});
        GCGraph *graph = draft.encode("plan_fork_writes", "plan_fork_writes");

        ExecPlan plan = forkWritePlan(*graph, first, wait, gate);
        planRegions(*graph, plan, CalleeGraphOf{});

        // The cut the three items would have without the write proof: the two write chains and the
        // GATE's chain. The assertion is what turns this fork into one chain.
        std::vector<std::vector<uint32_t>> naturalNext = {{2}, {2}, {}};
        const ChainCut natural                          = cutChains(naturalNext);
        os << "FORKWRITES natural chains=" << natural.chains.size()
           << " sequential=" << (natural.sequential ? 1 : 0) << "\n";

        for (size_t r = 0; r < plan.regions.size(); ++r) {
            const ExecPlan::ExecRegion &region = plan.regions[r];
            for (const ChainWriteConflict &conflict : region.chainWriteConflicts) {
                os << "FORKWRITES synthetic graph=" << graph->mangledName()
                   << " region=" << r << " slot=" << conflict.slot
                   << " chains=" << conflict.firstChain << "," << conflict.secondChain
                   << " first=" << static_cast<uint32_t>(conflict.first)
                   << " second=" << static_cast<uint32_t>(conflict.second) << " sequential="
                   << (region.sequential ? 1 : 0) << " chainCount=" << region.chainCount
                   << " conflicts=" << region.chainWriteConflicts.size() << "\n";
            }
        }
    }

    std::vector<GCGraph *> allGraphs = collectReachableGraphs(*program, program->root());
    size_t records                    = 0;
    for (auto *graph : allGraphs) {
        const auto heldPlan  = graph->execPlan();
        const ExecPlan &plan = *heldPlan;
        for (const ExecPlan::ForkShared &shared : plan.forkShared) {
            ++records;
            os << "FORKSHARED graph=" << graph->mangledName();
            if (shared.loopIndex != UINT32_MAX) {
                os << " loop=" << shared.loopIndex;
            } else {
                os << " region=" << shared.region;
            }
            os << " value=" << static_cast<uint32_t>(shared.value)
               << " returnAt=" << shared.returnAt << " chains=";
            for (uint32_t c = 0; c < shared.chainCount; ++c) {
                if (c != 0) {
                    os << ",";
                }
                os << plan.forkSharedChains[shared.chainBegin + c];
            }
            os << " updates=";
            if (shared.updateCount == 0) {
                os << "none";
            } else {
                for (uint32_t u = 0; u < shared.updateCount; ++u) {
                    if (u != 0) {
                        os << ",";
                    }
                    const gc_node_ref_t update = plan.forkSharedUpdates[shared.updateBegin + u];
                    os << static_cast<uint32_t>(update) << ":" << decisionWord(plan, update);
                }
            }
            os << "\n";
        }
    }
    os << "FORKSHARED summary graphs=" << allGraphs.size() << " records=" << records << "\n";
    return passResultFunction(program);
}

using camel::execute::makePass;

CAMEL_PASS_KERNEL(
    planForkWritesKernel,
    kPlanForkWritesTestPass,
    makePass<PlanForkWritesTestPass>());