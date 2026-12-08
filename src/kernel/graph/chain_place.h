// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The questions about where a chain statement stands that a draft and a frozen graph answer the
 * same way, written once over the view: which block a node is a statement of, whether a gate's
 * value reaches the value of its block, and whether a chain gate is one nothing reads or follows
 * (`GraphDraft::eraseOrphanedChainGates` takes those out; the screens of the generic passes ask
 * the same question of the frozen graph, so that a screen admits what the pass writes).
 */

#pragma once

#include "camel/graph/graph_view.h"

#include <algorithm>
#include <initializer_list>
#include <unordered_set>
#include <vector>

namespace camel::graph {

/// The region a node's statements belong to: its own, looking through the regions a splice put
/// around code that came from another function (`RegionKind::Inline`) -- that code is the code of
/// the block it was moved into (edges.cn.md 5.7).
inline RegionId statementRegionOf(const GraphView &view, NodeRef node) {
    RegionId region = view.regionOf(node);
    while (region != kNoRegion && region != 0 && region < view.regionCount() &&
           view.region(region).kind == RegionKind::Inline) {
        region = view.region(region).parent;
    }
    return region == kNoRegion ? 0 : region;
}

/// Whether `node` or anything reading it (through a normal or a context port) is the value of the
/// block `node` is a statement of: the graph's exit for the body (and any other node the caller
/// names as a value of the body, which a draft keeps as its output and return nodes), the result
/// of a region otherwise.
inline bool reachesBlockValue(
    const GraphView &view, NodeRef node, std::initializer_list<NodeRef> bodyValues = {}) {
    const auto isOwnBlockValue = [&](NodeRef current) {
        const RegionId actual = statementRegionOf(view, current);
        if (actual == 0 &&
            (view.exit() == current ||
             std::find(bodyValues.begin(), bodyValues.end(), current) != bodyValues.end())) {
            return true;
        }
        for (RegionId r = 1; r < view.regionCount(); ++r) {
            const RegionRecord record = view.region(r);
            if (record.result != current) {
                continue;
            }
            RegionId block = r;
            while (block != 0 && block != kNoRegion &&
                   view.region(block).kind == RegionKind::Inline) {
                block = view.region(block).parent;
            }
            if (block == actual) {
                return true;
            }
        }
        return false;
    };
    std::vector<NodeRef> work{node};
    std::unordered_set<NodeRef> seen;
    while (!work.empty()) {
        const NodeRef current = work.back();
        work.pop_back();
        if (!seen.insert(current).second || !view.contains(current)) {
            continue;
        }
        if (isOwnBlockValue(current)) {
            return true;
        }
        for (const PortGroup group : {PortGroup::Normal, PortGroup::Context}) {
            for (NodeRef user : view.users(current, group)) {
                work.push_back(user);
            }
        }
    }
    return false;
}

/// Whether GATE `node` waits for statements, nothing is written after it, and neither it nor
/// anything that reads it is the value of a block: the gate `eraseOrphanedChainGates` takes out.
inline bool isOrphanedChainGate(const GraphView &view, NodeRef node) {
    return view.contains(node) && view.kindOf(node) == NodeKind::Gate &&
           !view.predecessors(node, EdgeKind::Sync).empty() &&
           view.successors(node, EdgeKind::Sync).empty() && !reachesBlockValue(view, node);
}

} // namespace camel::graph
