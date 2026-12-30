// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What the region model says about the order a back end emits a graph in: see plan_chains.h.

#include "camel/passes/test/plan_chains.h"

#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr uint32_t kNo = UINT32_MAX;

/// The name of an item's kind, as the region model spells it.
const char *kindName(camel::runtime::ExecPlan::ExecItemKind kind) {
    switch (kind) {
    case camel::runtime::ExecPlan::ExecItemKind::Leaf:
        return "leaf";
    case camel::runtime::ExecPlan::ExecItemKind::Call:
        return "call";
    case camel::runtime::ExecPlan::ExecItemKind::Mark:
        return "mark";
    case camel::runtime::ExecPlan::ExecItemKind::NativeCall:
        return "native";
    case camel::runtime::ExecPlan::ExecItemKind::Branch:
        return "branch";
    }
    return "?";
}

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

namespace {

/// The item a plan position belongs to: the innermost item whose span covers it (a nested
/// region's items sit inside their parent item's range, so later regions are walked last).
struct Owner {
    uint32_t region    = kNo;
    uint32_t itemPlace = kNo;
};

std::vector<Owner> ownersOf(const camel::runtime::ExecPlan &plan) {
    std::vector<Owner> owners(plan.topo.size());
    for (size_t r = 0; r < plan.regions.size(); ++r) {
        const auto &region = plan.regions[r];
        for (uint32_t k = 0; k < region.itemCount; ++k) {
            const auto &item = plan.items[plan.regionItems[region.itemBegin + k]];
            const Span span  = spanOf(plan, item);
            const size_t last = std::min(span.end, owners.empty() ? 0 : owners.size() - 1);
            for (size_t at = std::min(span.begin, last); at <= last; ++at) {
                owners[at] = Owner{static_cast<uint32_t>(r), k};
            }
        }
    }
    return owners;
}

} // namespace

const Function *PlanChainsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *root = program->root();
    std::vector<camel::runtime::GCGraph *> allGraphs =
        camel::runtime::collectReachableGraphs(*program, root);

    size_t graphs           = 0;
    size_t withRegions      = 0;
    size_t forks            = 0;
    size_t tails            = 0;
    size_t interleavedTotal = 0;

    for (auto *graph : allGraphs) {
        const auto heldPlan                  = graph->execPlan();
        const camel::runtime::ExecPlan &plan = *heldPlan;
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

        // What the plan's own cut says about this graph: whether the chains can be run one after
        // another, and when they cannot, the node and the edge that stop it. A node that names no
        // step and that the chains had to move is counted by the region of the step it now stands
        // before; the digest of the order the plan has lets two readings be compared case by case
        // without keeping the text.
        {
            std::vector<uint32_t> moved(plan.regions.size(), 0);
            std::string why;
            std::vector<camel::runtime::gc_node_ref_t> candidate;
            const bool cut =
                camel::runtime::chainContiguousOrder(*graph, plan, candidate, &why, &moved);
            os << std::format(
                "PLANCHAINS chaincut ok={} why={}\n", cut ? "yes" : "no", why.empty() ? "-" : why);
            uint64_t digest = 1469598103934665603ull; // FNV-1a 64 over the order's node refs
            for (const camel::runtime::gc_node_ref_t node : plan.topo) {
                for (int shift = 0; shift < 32; shift += 8) {
                    digest ^= (static_cast<uint64_t>(node) >> shift) & 0xffull;
                    digest *= 1099511628211ull;
                }
            }
            os << std::format("PLANCHAINS orderdigest={:016x}\n", digest);
            for (size_t r = 0; r < moved.size(); ++r) {
                os << std::format("PLANCHAINS moved={} count={}\n", r, moved[r]);
            }
        }

        const std::vector<Owner> owners = ownersOf(plan);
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
            // The chain graph the cut names for this region, by the chains' places: an edge says the
            // chain on its left runs before the one on its right, and it is what a run of the chains
            // must not cross. A cycle in it is a set of chains no order can run one after another.
                        std::vector<int32_t> cutAt(region.chainCount, -1);
            bool cutCycle = false;
            {
                std::vector<uint32_t> waiting(region.chainCount, 0);
                for (uint32_t e = 0; e < region.chainEdgeCount; ++e) {
                    ++waiting[plan.regionChainEdgeTo[region.chainEdgeBegin + e]];
                }
                std::vector<uint8_t> placed(region.chainCount, 0);
                uint32_t next = 0;
                for (uint32_t step = 0; step < region.chainCount; ++step) {
                    int32_t pick = -1;
                    for (uint32_t c = 0; c < region.chainCount; ++c) {
                        if (placed[c] == 0 && waiting[c] == 0) {
                            pick = static_cast<int32_t>(c);
                            break;
                        }
                    }
                    if (pick < 0) {
                        cutCycle = true;
                        break;
                    }
                    placed[static_cast<size_t>(pick)]       = 1;
                    cutAt[static_cast<size_t>(pick)]        = static_cast<int32_t>(next++);
                    const uint32_t from = static_cast<uint32_t>(pick);
                    for (uint32_t e = 0; e < region.chainEdgeCount; ++e) {
                        if (plan.regionChainEdgeFrom[region.chainEdgeBegin + e] == from) {
                            --waiting[plan.regionChainEdgeTo[region.chainEdgeBegin + e]];
                        }
                    }
                }
            }
            // How many pairs of chains interleave: two chains interleave when one's places start
            // inside the other's and end after it. Chains that are runs of the region's order
            // interleave with none, so the count is what a reader compares with zero.
            std::vector<size_t> firstPlace(chains, kNo);
            std::vector<size_t> lastPlace(chains, kNo);
            for (uint32_t k = 0; k < region.itemCount; ++k) {
                const uint32_t c = chainOfPlace[k];
                if (firstPlace[c] == kNo) {
                    firstPlace[c] = k;
                }
                lastPlace[c] = k;
            }
            uint32_t crosses = 0;
            for (uint32_t a = 0; a < chains; ++a) {
                if (firstPlace[a] == kNo) {
                    continue;
                }
                for (uint32_t b = a + 1; b < chains; ++b) {
                    if (firstPlace[b] == kNo) {
                        continue;
                    }
                    const bool aInside = firstPlace[a] < firstPlace[b] && firstPlace[b] <= lastPlace[a] &&
                                         lastPlace[a] < lastPlace[b];
                    const bool bInside = firstPlace[b] < firstPlace[a] && firstPlace[a] <= lastPlace[b] &&
                                         lastPlace[b] < lastPlace[a];
                    if (aInside || bInside) {
                        ++crosses;
                    }
                }
            }
            os << std::format(
                "PLANCHAINS region={} depth={} items={} chains={} sorted={} crosses={} cycle={} "
                "seq={}\n",
                r,
                region.depth,
                region.itemCount,
                chains,
                sorted ? "yes" : "no",
                crosses,
                cutCycle ? "yes" : "no",
                seq);
            if (region.tailChain != camel::runtime::ExecPlan::kNoChain) {
                ++tails;
                os << std::format(
                    "PLANCHAINS tailchain={}.{} last={}\n",
                    r,
                    region.tailChain,
                    region.tailChain + 1 == chains ? std::string_view("yes") : std::string_view("no"));
            }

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

            // The chain graph the cut names for this region, by the chains' places: an edge says the
            // chain on its left runs before the one on its right, and it is what a run of the chains
            // must not cross. Printed before the region's own line so a reader of an interleaved
            // region has the edges beside it.
            for (uint32_t e = 0; e < region.chainEdgeCount; ++e) {
                os << std::format(
                    "PLANCHAINS chainedge={}.{} {}>{}\n",
                    r,
                    e,
                    plan.regionChainEdgeFrom[region.chainEdgeBegin + e],
                    plan.regionChainEdgeTo[region.chainEdgeBegin + e]);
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
            if (interleaved) {
                // What a cut that runs the chains one after another would run into: the chain order
                // its own region edges allow (a Kahn walk, smallest chain first), and every edge
                // between two items of the region whose chains that order puts the wrong way round
                // -- an edge a cut cannot honour without splitting one of the two chains.
                std::string cutSeq;
                for (uint32_t c = 0; c < region.chainCount; ++c) {
                    if (c != 0) {
                        cutSeq += ',';
                    }
                    cutSeq += std::to_string(cutAt[c]);
                }
                os << std::format(
                    "PLANCHAINS cut={} cycle={} order={}\n",
                    r,
                    cutCycle ? "yes" : "no",
                    cutSeq);

                // What a reader needs to name the shape: each item's chain, the plan positions it
                // covers, and its kind -- a branch item covers its head through its merge, so one
                // item's range can hold another chain's item.
                for (uint32_t k = 0; k < region.itemCount; ++k) {
                    const auto &item = plan.items[plan.regionItems[region.itemBegin + k]];
                    os << std::format(
                        "PLANCHAINS item={}.{} chain={} span={}..{} kind={}\n",
                        r,
                        k,
                        chainOfPlace[k],
                        spans[k].begin,
                        spans[k].end,
                        kindName(item.kind));
                }

                // The edges between the region's items, named with the chains they join. A node a
                // nested region owns is climbed to the item of this region that holds it, so an
                // edge whose end is inside a branch or an arm is named too.
                size_t checked  = 0;
                size_t crossing = 0;
                for (uint32_t k = 0; k < region.itemCount; ++k) {
                    const auto &item    = plan.items[plan.regionItems[region.itemBegin + k]];
                    const uint32_t toChain = chainOfPlace[k];
                    for (size_t at = spans[k].begin; at <= spans[k].end && at < plan.topo.size(); ++at) {
                        const auto to = plan.topo[at];
                        for (const camel::execute::ExecutionPredecessor &predecessor :
                             camel::execute::executionPredecessorsOf(*graph, to)) {
                            const auto position = plan.topoIndexByRef[predecessor.node];
                            if (position >= owners.size()) {
                                continue;
                            }
                            uint32_t child     = owners[position].region;
                            uint32_t fromPlace = owners[position].itemPlace;
                            if (child == kNo || fromPlace == kNo) {
                                continue;
                            }
                            // The item of this region that holds the edge's other end.
                            while (child != r && child != kNo) {
                                fromPlace = plan.regions[child].parentItem;
                                child     = plan.regions[child].parent;
                            }
                            if (child != r || fromPlace == kNo || fromPlace >= region.itemCount) {
                                continue;
                            }
                            const uint32_t fromChain = chainOfPlace[fromPlace];
                            if (fromChain == toChain) {
                                continue;
                            }
                            ++checked;
                            const bool crosses = cutAt[fromChain] >= 0 && cutAt[toChain] >= 0 &&
                                                 cutAt[fromChain] > cutAt[toChain];
                            os << std::format(
                                "PLANCHAINS edge={}.{} chain={}>{} cut={}>{} places={}>{} "
                                "origin={}>{} kind={} crosses={}\n",
                                r,
                                k,
                                fromChain,
                                toChain,
                                cutAt[fromChain],
                                cutAt[toChain],
                                position,
                                at,
                                graph->nodeOrigin(predecessor.node),
                                graph->nodeOrigin(to),
                                kindName(item.kind),
                                crosses ? "yes" : "no");
                            if (!crosses) {
                                continue;
                            }
                            ++crossing;
                            os << std::format(
                                "PLANCHAINS blocked={} chain={}>{} cut={}>{} from={}.{} "
                                "places={}>{} origin={}>{} kind={}\n",
                                k,
                                fromChain,
                                toChain,
                                cutAt[fromChain],
                                cutAt[toChain],
                                owners[position].region,
                                fromPlace,
                                position,
                                at,
                                graph->nodeOrigin(predecessor.node),
                                graph->nodeOrigin(to),
                                kindName(item.kind));
                        }
                    }
                }
                os << std::format(
                    "PLANCHAINS edges={} checked={} crossing={}\n", r, checked, crossing);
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
        "PLANCHAINS summary graphs={} withregions={} forks={} tails={} interleaved={} ok={}\n",
        graphs,
        withRegions,
        forks,
        tails,
        interleavedTotal,
        interleavedTotal == 0 ? "yes" : "no");

    return passResultFunction(program);
}

using camel::execute::makePass;

CAMEL_PASS_KERNEL(planChainsKernel, kPlanChainsTestPass, makePass<PlanChainsTestPass>());