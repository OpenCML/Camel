// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The fork points of a plan: the chains of each repetition's body, and whether its rounds may be
 * arranged freely (camel/execute/fork_points.h says what the answers are).
 *
 * The body is read off the plan's own order, the range `[condEnd, position)` of a repetition in
 * `ExecPlan::topo`, and the chains are cut the way a region's are (`plan_regions.cpp`): the
 * executable items of that range, the edges between them that the graph states
 * (`executionPredecessorsOf`, every kind of edge included), and a chain that goes on while an item
 * has one predecessor and that predecessor has one successor.
 *
 * Whether a LOOP's rounds are freely arrangeable is the `core.arrangeable` predicate at the LOOP
 * node (`camel/facts/arrangeable.h`): the node stands for its form and every region it owns, the
 * condition and the body, so this one answer includes the known-termination term of the form as
 * well as the terms of the body.
 */

#include "camel/execute/fork_points.h"

#include "camel/execute/graph_runtime_support.h"
#include "camel/facts/arrangeable.h"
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
    std::vector<uint32_t> items;               // the topo index of each item
    std::vector<std::vector<uint32_t>> next;   // place -> the places after it
    std::vector<std::vector<uint32_t>> chains; // the places of one chain, in the list's order
    bool sequential = true;
};

} // namespace

void planForkPoints(const GCGraph &graph, ExecPlan &plan) {
    plan.forkPoints.clear();
    plan.forkPointChainItems.clear();
    plan.forkPointChainStarts.clear();
    plan.forkPointChainStarts.push_back(0);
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
        ChainCut cut    = cutChains(work.next);
        work.sequential = cut.sequential;
        work.chains     = std::move(cut.chains);

        // Two chains that write one slot cannot run beside each other: the body is one chain and
        // gets no fork point, but the conflict stays readable. An EACH is still cuttable by round:
        // the conflict is about its body's chains inside one round, while the rounds are separate
        // work and can be arranged across workers.
        std::vector<ChainWriteConflict> conflicts;
        if (!cut.sequential && work.chains.size() > 1) {
            std::vector<std::vector<gc_node_ref_t>> chainNodes(work.chains.size());
            for (size_t c = 0; c < work.chains.size(); ++c) {
                for (uint32_t place : work.chains[c]) {
                    chainNodes[c].push_back(topo[bodyTopo[place]]);
                }
            }
            conflicts = chainWriteConflicts(graph, chainNodes);
        }
        if (!conflicts.empty()) {
            point.sequential          = true;
            point.bodyChains          = 1;
            point.widestChain         = point.bodyItems;
            point.chainWriteConflicts = std::move(conflicts);
            point.canSplit            = point.each && !point.pulls && !loop.delivers;
            point.why =
                point.canSplit ? ""
                : point.pulls
                    ? "the space is pulled (a stream): a round starts where the one before it read"
                : loop.delivers ? "the sequence is delivered as a stream"
                                : "the body's chains write the same slot";
            plan.forkPoints.push_back(std::move(point));
            continue;
        }

        point.sequential = work.sequential;
        point.chainBegin = static_cast<uint32_t>(plan.forkPointChainStarts.size() - 1);
        point.chainCount = static_cast<uint32_t>(work.chains.size());
        for (const auto &chain : work.chains) {
            for (uint32_t place : chain) {
                plan.forkPointChainItems.push_back(bodyTopo[place]);
            }
            plan.forkPointChainStarts.push_back(
                static_cast<uint32_t>(plan.forkPointChainItems.size()));
        }
        point.bodyChains  = static_cast<uint32_t>(work.chains.size());
        point.widestChain = 0;
        for (const auto &chain : work.chains) {
            point.widestChain = std::max(point.widestChain, static_cast<uint32_t>(chain.size()));
        }

        // The design's answers: an EACH splits unless its space is pulled or its sequence is
        // delivered as a stream; its body's chain count does not matter, because a round is the
        // unit handed to a worker. A LOOP splits only when it carries no state from a round to the
        // next, its rounds are freely arrangeable, and its body has more than one chain. The
        // arrangeable predicate is asked of the LOOP node: the node is the conjunction of its form
        // (its termination) and every region it owns (the condition and the body), so a round is
        // freely arrangeable only when the whole repetition is.
        const auto freelyArrangeable = [&]() {
            return camel::facts::nodeIsFreelyArrangeable(graph, topo[loop.position]);
        };
        if (point.pulls) {
            point.why =
                "the space is pulled (a stream): a round starts where the one before it read";
        } else if (point.each && loop.delivers) {
            point.why = "the sequence is delivered as a stream";
        } else if (!point.each && loop.stateCount != 0) {
            point.why = "the rounds carry state";
        } else if (!point.each && !freelyArrangeable()) {
            point.why = "the rounds are not freely arrangeable";
        } else if (!point.each && point.bodyChains < 2) {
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
        for (const ChainWriteConflict &conflict : point.chainWriteConflicts) {
            std::fprintf(
                out,
                "FORKPOINT conflict loop=%u slot=%d chains=%u,%u nodes=%u,%u\n",
                point.loopIndex,
                static_cast<int>(conflict.slot),
                conflict.firstChain,
                conflict.secondChain,
                static_cast<uint32_t>(conflict.first),
                static_cast<uint32_t>(conflict.second));
        }
    }
    if (plan.forkPoints.empty()) {
        std::fprintf(
            out,
            "FORKPOINT none: the plan has no repetition%s\n",
            plan.regionRefusal.empty() ? "" : " (regions: none needed)");
    }
}

} // namespace camel::runtime