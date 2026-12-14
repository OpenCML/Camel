// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The fork points of a plan: the chains of each repetition's body, and whether its rounds may be
 * arranged freely (camel/execute/fork_points.h says what the three answers are).
 *
 * The body is read off the plan's own order, the range `[condEnd, position)` of a repetition in
 * `ExecPlan::topo`, and the chains are cut the way a region's are (`plan_regions.cpp`): the
 * executable items of that range, the edges between them that the graph states
 * (`executionPredecessorsOf`, every kind of edge included), and a chain that goes on while an item
 * has one predecessor and that predecessor has one successor.
 */

#include "camel/execute/fork_points.h"

#include "camel/execute/graph_runtime_support.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/stored_kinds.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace camel::runtime {

namespace {

constexpr uint32_t kNo = UINT32_MAX;

bool isElidedNode(GCNodeKind kind) { return kind == GCNodeKind::Data || kind == GCNodeKind::Port; }

/// One repetition's body while it is being read: its items by their place in the body's list, the
/// edges between them, and the chains cut along those edges.
struct BodyWork {
    std::vector<uint32_t> items;                // the topo index of each item
    std::vector<std::vector<uint32_t>> next;    // place -> the places after it
    std::vector<std::vector<uint32_t>> reduced; // the same, transitively reduced
    std::vector<std::vector<uint32_t>> chains;  // the places of one chain, in the list's order
    bool sequential = true;
};

} // namespace

void planForkPoints(const GCGraph &graph, ExecPlan &plan) {
    plan.forkPoints.clear();
    if (plan.loops.empty()) {
        return;
    }

    GCGraph &mutableGraph = const_cast<GCGraph &>(graph);
    const size_t blocks   = mutableGraph.nodeCount();
    const auto &topo      = plan.topo;

    for (size_t loopIndex = 0; loopIndex < plan.loops.size(); ++loopIndex) {
        const ExecLoop &loop = plan.loops[loopIndex];
        if (loop.position >= topo.size() || loop.begin > loop.condEnd ||
            loop.condEnd > loop.position) {
            continue;
        }
        ExecPlan::PlanForkPoint point;
        point.loopIndex = static_cast<uint32_t>(loopIndex);
        point.position  = loop.position;
        point.each      = loop.join != ExecLoop::Join::Loop;
        point.pulls     = loop.cursorSlot != UINT32_MAX;

        std::vector<uint32_t> bodyTopo;
        std::vector<uint32_t> itemOf(topo.size(), kNo);
        for (uint32_t p = loop.condEnd; p < loop.position; ++p) {
            const gc_node_ref_t ref = topo[p];
            if (ref >= blocks) {
                continue;
            }
            const GCNode *node = mutableGraph.node(ref);
            if (node == nullptr || isElidedNode(node->kind)) {
                continue;
            }
            itemOf[p] = static_cast<uint32_t>(bodyTopo.size());
            bodyTopo.push_back(p);
        }
        point.bodyItems = static_cast<uint32_t>(bodyTopo.size());
        point.emptyBody = bodyTopo.empty();

        if (bodyTopo.empty()) {
            point.why = "the body executes nothing";
            plan.forkPoints.push_back(std::move(point));
            continue;
        }

        BodyWork work;
        work.items = bodyTopo;
        work.next.assign(bodyTopo.size(), {});
        for (size_t place = 0; place < bodyTopo.size(); ++place) {
            const gc_node_ref_t ref = topo[bodyTopo[place]];
            for (const camel::execute::ExecutionPredecessor &predecessor :
                 camel::execute::executionPredecessorsOf(mutableGraph, ref)) {
                const gc_node_ref_t input = predecessor.node;
                if (input >= blocks) {
                    continue;
                }
                const uint32_t at = plan.topoIndexByRef[input];
                if (at == ExecPlan::kNotInPlan || at >= topo.size() || at < loop.condEnd ||
                    at >= loop.position) {
                    continue; // read from the round before, or from outside the round
                }
                const uint32_t from = itemOf[at];
                if (from == kNo || from >= place) {
                    continue;
                }
                work.next[from].push_back(static_cast<uint32_t>(place));
            }
        }
        for (auto &list : work.next) {
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        }

        // Totally ordered: every item is ordered before the one after it.
        work.sequential = true;
        for (size_t i = 0; i + 1 < work.items.size(); ++i) {
            if (!std::binary_search(
                    work.next[i].begin(),
                    work.next[i].end(),
                    static_cast<uint32_t>(i + 1))) {
                work.sequential = false;
                break;
            }
        }
        work.reduced = work.next;
        if (!work.sequential && work.items.size() <= 4096) {
            // Transitive reduction, so a chain is one chain even where the graph also carries the
            // edges its own path implies.
            const size_t n     = work.items.size();
            const size_t words = (n + 63) / 64;
            std::vector<uint64_t> reach(n * words, 0);
            for (size_t i = n; i-- > 0;) {
                uint64_t *mine = reach.data() + i * words;
                std::vector<uint32_t> kept;
                for (uint32_t succ : work.reduced[i]) {
                    if ((mine[succ / 64] >> (succ % 64)) & 1U) {
                        continue;
                    }
                    kept.push_back(succ);
                    mine[succ / 64] |= uint64_t{1} << (succ % 64);
                    const uint64_t *theirs = reach.data() + static_cast<size_t>(succ) * words;
                    for (size_t w = 0; w < words; ++w) {
                        mine[w] |= theirs[w];
                    }
                }
                work.reduced[i] = std::move(kept);
            }
        }
        if (work.sequential) {
            work.chains.emplace_back();
            for (uint32_t i = 0; i < work.items.size(); ++i) {
                work.chains.back().push_back(i);
            }
        } else {
            const size_t n = work.items.size();
            std::vector<uint32_t> predCount(n, 0);
            std::vector<uint32_t> onlyPred(n, kNo);
            for (size_t i = 0; i < n; ++i) {
                for (uint32_t succ : work.reduced[i]) {
                    ++predCount[succ];
                    onlyPred[succ] = static_cast<uint32_t>(i);
                }
            }
            std::vector<uint32_t> chainOf(n, kNo);
            for (size_t i = 0; i < n; ++i) {
                if (predCount[i] == 1 && work.reduced[onlyPred[i]].size() == 1) {
                    chainOf[i] = chainOf[onlyPred[i]];
                } else {
                    chainOf[i] = static_cast<uint32_t>(work.chains.size());
                    work.chains.emplace_back();
                }
                work.chains[chainOf[i]].push_back(static_cast<uint32_t>(i));
            }
        }

        point.sequential  = work.sequential;
        point.bodyChains  = static_cast<uint32_t>(work.chains.size());
        point.widestChain = 0;
        for (const auto &chain : work.chains) {
            point.widestChain = std::max(point.widestChain, static_cast<uint32_t>(chain.size()));
        }

        // The design's three answers: an EACH splits unless its space is pulled, a LOOP only when
        // it carries no state from a round to the next, and neither splits where the body is one
        // chain.
        if (point.pulls) {
            point.why =
                "the space is pulled (a stream): a round starts where the one before it read";
        } else if (!point.each && loop.stateCount != 0) {
            point.why = "the rounds carry state";
        } else if (point.bodyChains < 2) {
            point.why = "the body is one chain";
        } else {
            point.canSplit = true;
            point.why.clear();
        }
        plan.forkPoints.push_back(std::move(point));
    }
}

void printForkPoints(const ExecPlan &plan, std::FILE *out) {
    if (out == nullptr) {
        return;
    }
    for (const ExecPlan::PlanForkPoint &point : plan.forkPoints) {
        std::fprintf(
            out,
            "FORKPOINT loop=%u pos=%u kind=%s items=%u chains=%u widest=%u sequential=%d "
            "can_split=%d",
            point.loopIndex,
            point.position,
            point.each ? "each" : "loop",
            point.bodyItems,
            point.bodyChains,
            point.widestChain,
            point.sequential ? 1 : 0,
            point.canSplit ? 1 : 0);
        if (!point.why.empty()) {
            std::fprintf(out, " why=\"%s\"", point.why.c_str());
        }
        std::fputc('\n', out);
    }
    if (plan.forkPoints.empty()) {
        std::fprintf(
            out,
            "FORKPOINT none: the plan has no repetition%s\n",
            plan.regionRefusal.empty() ? "" : " (regions: none needed)");
    }
}

} // namespace camel::runtime