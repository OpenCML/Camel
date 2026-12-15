// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What the region model says about the order a back end emits a graph in: see plan_chains.h.

#include "camel/passes/test/plan_chains.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/reachable.h"

#include <cstdint>
#include <format>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kNo = UINT32_MAX;

/// The plan positions an item covers: the node itself, or a branch's head through its merge.
struct Span {
    size_t begin = 0;
    size_t end   = 0;
};

Span spanOf(const camel::runtime::ExecPlan &plan, const camel::runtime::ExecPlan::ExecItem &item) {
    Span span;
    const auto &planRefs = plan.topo;
    const size_t nodePos =
        item.node < plan.topoIndexByRef.size() ? plan.topoIndexByRef[item.node] : planRefs.size();
    span.begin = nodePos;
    span.end   = nodePos;
    if (item.kind == camel::runtime::ExecPlan::ExecItemKind::Branch) {
        const auto &branch = plan.branches[item.branch];
        span.begin         = branch.head;
        const size_t merge =
            branch.value < plan.topoIndexByRef.size() ? plan.topoIndexByRef[branch.value]
                                                      : plan.topoIndexByRef.size();
        span.end = std::max(span.begin, merge);
    }
    return span;
}

} // namespace

const camel::runtime::Program *
PlanChainsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *root = program->root();
    std::vector<camel::runtime::GCGraph *> allGraphs =
        camel::runtime::collectReachableGraphs(*program, root);

    size_t graphs           = 0;
    size_t withRegions      = 0;
    size_t forks            = 0;
    size_t interleavedTotal = 0;

    for (auto *graph : allGraphs) {
        const camel::runtime::ExecPlan &plan = graph->execPlan();
        ++graphs;
        if (!plan.regionsBuilt || plan.regions.empty()) {
            continue;
        }
        ++withRegions;

        size_t items = 0;
        for (const auto &region : plan.regions) {
            items += region.itemCount;
        }
        os << std::format(
            "PLANCHAINS graph={} steps={} items={} regions={} forks={}\n",
            graph->mangledName(),
            plan.topo.size(),
            items,
            plan.regions.size(),
            plan.forkPoints.size());

        for (size_t r = 0; r < plan.regions.size(); ++r) {
            const auto &region = plan.regions[r];
            // The chain of each item, in the order the plan names the items. A region whose items
            // are totally ordered is one chain and holds none.
            const uint32_t chains = region.chainCount == 0 ? 1u : region.chainCount;
            std::vector<uint32_t> chainOfPlace(region.itemCount, 0);
            if (region.chainCount != 0) {
                for (uint32_t c = 0; c < region.chainCount; ++c) {
                    const uint32_t begin = plan.regionChainStarts[region.chainBegin + c];
                    const uint32_t end   = plan.regionChainStarts[region.chainBegin + c + 1];
                    for (uint32_t k = begin; k < end; ++k) {
                        chainOfPlace[plan.regionChains[k]] = c;
                    }
                }
            }
            // The items of the region, in the plan's order, and whether they really are in it.
            std::vector<Span> spans(region.itemCount);
            bool sorted = true;
            for (uint32_t k = 0; k < region.itemCount; ++k) {
                const auto &item = plan.items[plan.regionItems[region.itemBegin + k]];
                spans[k]         = spanOf(plan, item);
                if (k != 0 && spans[k].begin < spans[k - 1].begin) {
                    sorted = false;
                }
            }
            std::string seq;
            for (uint32_t k = 0; k < region.itemCount; ++k) {
                if (k != 0) {
                    seq += ',';
                }
                seq += std::to_string(chainOfPlace[k]);
            }
            os << std::format(
                "PLANCHAINS region={} depth={} items={} chains={} sorted={} seq={}\n",
                r,
                region.depth,
                region.itemCount,
                chains,
                sorted ? "yes" : "no",
                seq);

            // Each chain's items, in place order: a chain is a run of `seq`.
            for (uint32_t c = 0; c < chains; ++c) {
                size_t first = kNo;
                size_t last  = kNo;
                size_t count = 0;
                for (uint32_t k = 0; k < region.itemCount; ++k) {
                    if (chainOfPlace[k] != c) {
                        continue;
                    }
                    if (first == kNo) {
                        first = k;
                    }
                    last = k;
                    ++count;
                }
                if (first == kNo) {
                    continue;
                }
                os << std::format(
                    "PLANCHAINS chain={}.{} items={} span={}..{}\n",
                    r,
                    c,
                    count,
                    spans[first].begin,
                    spans[last].end);
            }

            // Interleaved: a chain whose items are not one run of the region's places.
            std::vector<uint8_t> opened(chains, 0);
            bool interleaved = false;
            for (uint32_t k = 0; k < region.itemCount; ++k) {
                const uint32_t c = chainOfPlace[k];
                if (k != 0 && chainOfPlace[k - 1] == c) {
                    continue;
                }
                if (opened[c] != 0) {
                    interleaved = true;
                }
                opened[c] = 1;
            }
            if (region.chainCount > 1) {
                ++forks;
            }
            if (interleaved) {
                ++interleavedTotal;
            }
        }
    }

    os << std::format(
        "PLANCHAINS summary graphs={} withregions={} forks={} interleaved={} ok={}\n",
        graphs,
        withRegions,
        forks,
        interleavedTotal,
        interleavedTotal == 0 ? "yes" : "no");

    return program;
}

using camel::execute::makePass;

CAMEL_PASS_KERNEL(planChainsKernel, kPlanChainsTestPass, makePass<PlanChainsTestPass>());