// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The regions of a graph and the chains inside them (camel/runtime/exec_plan.h, "The regions of
 * the graph, and the chains inside them").
 *
 * The cut is one answer for every back end: which piece of the graph one activation runs on its
 * own, which of its nodes are items of that piece in the linear order, which items nothing orders
 * against each other, and where a branch's arms start and end. A back end that runs the cut as a
 * task graph reads these columns; one that walks the graph node by node reads none of them.
 */

#include "camel/runtime/exec_plan.h"

#include "camel/core/operator_table.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/control_regions.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::runtime {

ChainCut cutChains(std::vector<std::vector<uint32_t>> &next) {
    ChainCut cut;
    const size_t n = next.size();
    for (auto &list : next) {
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
    }
    // Totally ordered: each item is ordered before the one that follows it.
    for (size_t i = 0; i + 1 < n; ++i) {
        if (!std::binary_search(next[i].begin(), next[i].end(), static_cast<uint32_t>(i + 1))) {
            cut.sequential = false;
            break;
        }
    }
    if (cut.sequential) {
        if (n != 0) {
            cut.chains.emplace_back();
            cut.chains.back().reserve(n);
            for (size_t i = 0; i < n; ++i) {
                cut.chains.back().push_back(static_cast<uint32_t>(i));
            }
        }
        return cut;
    }
    // Transitive reduction, so that a chain is recognised as one even when the graph also carries
    // the edges its path implies.
    cut.reduced = next;
    if (n <= 4096) {
        camel::execute::reduceImpliedSuccessors(cut.reduced);
    }
    std::vector<uint32_t> predCount(n, 0);
    std::vector<uint32_t> onlyPred(n, UINT32_MAX);
    for (size_t i = 0; i < n; ++i) {
        for (uint32_t succ : cut.reduced[i]) {
            ++predCount[succ];
            onlyPred[succ] = static_cast<uint32_t>(i);
        }
    }
    std::vector<uint32_t> chainOf(n, UINT32_MAX);
    for (size_t i = 0; i < n; ++i) {
        if (predCount[i] == 1 && cut.reduced[onlyPred[i]].size() == 1) {
            chainOf[i] = chainOf[onlyPred[i]];
        } else {
            chainOf[i] = static_cast<uint32_t>(cut.chains.size());
            cut.chains.emplace_back();
        }
        cut.chains[chainOf[i]].push_back(static_cast<uint32_t>(i));
    }
    for (size_t i = 0; i < n; ++i) {
        for (uint32_t succ : cut.reduced[i]) {
            if (chainOf[i] != chainOf[succ]) {
                cut.chainEdges.emplace_back(chainOf[i], chainOf[succ]);
            }
        }
    }
    std::sort(cut.chainEdges.begin(), cut.chainEdges.end());
    cut.chainEdges.erase(
        std::unique(cut.chainEdges.begin(), cut.chainEdges.end()),
        cut.chainEdges.end());
    return cut;
}

std::vector<ChainWriteConflict>
chainWriteConflicts(const GCGraph &graph, const std::vector<std::vector<gc_node_ref_t>> &chains) {
    std::vector<ChainWriteConflict> conflicts;
    std::unordered_map<int32_t, std::pair<uint32_t, gc_node_ref_t>> firstWriter;
    for (uint32_t c = 0; c < chains.size(); ++c) {
        for (gc_node_ref_t ref : chains[c]) {
            const GCNode *node = graph.node(ref);
            if (node == nullptr || node->kind == GCNodeKind::Data ||
                node->kind == GCNodeKind::Port || node->dataIndex <= 0) {
                continue;
            }
            const auto found = firstWriter.find(node->dataIndex);
            if (found == firstWriter.end()) {
                firstWriter.emplace(node->dataIndex, std::make_pair(c, ref));
                continue;
            }
            if (found->second.first == c) {
                continue;
            }
            ChainWriteConflict conflict;
            conflict.slot        = node->dataIndex;
            conflict.first       = found->second.second;
            conflict.second      = ref;
            conflict.firstChain  = found->second.first;
            conflict.secondChain = c;
            conflicts.push_back(conflict);
        }
    }
    return conflicts;
}

namespace {

struct ChainRowAccess {
    std::set<uint32_t> reads;
    std::set<uint32_t> clearWrites;
    std::set<uint32_t> fillWrites;
    std::set<uint32_t> nodeWrites;
};

} // namespace

void orderRegionChainsByRows(ExecPlan &plan) {
    const std::vector<uint32_t> oldFrom = plan.regionChainEdgeFrom;
    const std::vector<uint32_t> oldTo   = plan.regionChainEdgeTo;
    std::vector<uint32_t> newFrom;
    std::vector<uint32_t> newTo;
    const GCGraph *graph = plan.graph;
    for (size_t regionIndex = 0; regionIndex < plan.regions.size(); ++regionIndex) {
        ExecPlan::ExecRegion &region = plan.regions[regionIndex];
        const uint32_t oldBegin      = region.chainEdgeBegin;
        const uint32_t oldCount      = region.chainEdgeCount;
        region.chainEdgeBegin        = static_cast<uint32_t>(newFrom.size());
        const size_t chainCount      = region.chainCount;
        std::vector<std::pair<uint32_t, uint32_t>> edges;
        if (oldBegin <= oldFrom.size() && oldCount <= oldFrom.size() - oldBegin) {
            for (uint32_t e = 0; e < oldCount; ++e) {
                edges.emplace_back(oldFrom[oldBegin + e], oldTo[oldBegin + e]);
            }
        }
        if (chainCount < 2 || region.chainBegin + chainCount > plan.regionChainHeadPlaces.size() ||
            region.chainBegin + chainCount > plan.regionChainAfterPlaces.size()) {
            for (const auto &[from, to] : edges) {
                newFrom.push_back(from);
                newTo.push_back(to);
            }
            region.chainEdgeCount = static_cast<uint32_t>(newFrom.size()) - region.chainEdgeBegin;
            continue;
        }

        // The rows a chain runs at a place are its path's: a region that is a branch arm asks
        // for that arm's scope, and a region outside the arms for scope zero. At a branch head
        // the arms' rows belong to the child regions, not to the chain that reaches the head.
        uint32_t chainScope = 0;
        for (uint32_t arm = 0; arm < plan.branchArmRegion.size(); ++arm) {
            if (plan.branchArmRegion[arm] == static_cast<uint32_t>(regionIndex)) {
                chainScope = arm + 1;
                break;
            }
        }

        std::vector<ChainRowAccess> access(chainCount);
        for (uint32_t c = 0; c < chainCount; ++c) {
            const uint32_t first = region.chainBegin + c;
            const uint32_t last  = first + 1;
            if (last >= plan.regionChainStarts.size()) {
                continue;
            }
            const auto visit = [&](uint32_t place) {
                if (place >= plan.topo.size()) {
                    return;
                }
                if (graph != nullptr) {
                    const gc_node_ref_t ref = plan.topo[place];
                    if (const GCNode *node = graph->node(ref); node != nullptr) {
                        for (gc_node_ref_t input : graph->normInputsOf(ref)) {
                            if (const GCNode *source = graph->node(input);
                                source != nullptr && source->dataIndex > 0) {
                                access[c].reads.insert(static_cast<uint32_t>(source->dataIndex));
                            }
                        }
                        for (gc_node_ref_t input : graph->withInputsOf(ref)) {
                            if (const GCNode *source = graph->node(input);
                                source != nullptr && source->dataIndex > 0) {
                                access[c].reads.insert(static_cast<uint32_t>(source->dataIndex));
                            }
                        }
                        if (node->kind != GCNodeKind::Data && node->kind != GCNodeKind::Port &&
                            node->dataIndex > 0) {
                            access[c].nodeWrites.insert(static_cast<uint32_t>(node->dataIndex));
                        }
                    }
                }
                for (const ExecPlan::SlotRow &row : plan.slotRowSegment(place, chainScope)) {
                    const auto frame = [](const ExecPlan::SlotRef &ref) -> uint32_t {
                        return ref.kind == ExecPlan::SlotHolderKind::FrameSlot ? ref.index : 0;
                    };
                    const uint32_t from = frame(row.from);
                    const uint32_t to   = frame(row.to);
                    using Kind          = ExecPlan::SlotRowKind;
                    switch (row.kind) {
                    case Kind::Copy:
                        access[c].reads.insert(from);
                        access[c].fillWrites.insert(to);
                        break;
                    case Kind::Move:
                        access[c].reads.insert(from);
                        access[c].clearWrites.insert(from);
                        access[c].fillWrites.insert(to);
                        break;
                    case Kind::Drop:
                        access[c].clearWrites.insert(from);
                        break;
                    case Kind::Make:
                        // The node's result write: the graph's edges order it.
                        break;
                    case Kind::Read:
                        access[c].reads.insert(from);
                        break;
                    case Kind::Unpack:
                        access[c].reads.insert(from);
                        if (!row.unpackCopies) {
                            access[c].clearWrites.insert(from);
                        }
                        for (uint32_t port = row.portsOffset;
                             port < row.portsOffset + row.portCount &&
                             port < plan.slotRowUnpackPorts.size();
                             ++port) {
                            access[c].fillWrites.insert(frame(plan.slotRowUnpackPorts[port]));
                        }
                        break;
                    case Kind::Spread:
                        access[c].reads.insert(from);
                        access[c].reads.insert(to);
                        if (!row.unpackCopies) {
                            access[c].clearWrites.insert(from);
                        }
                        access[c].fillWrites.insert(to);
                        break;
                    case Kind::Word:
                        access[c].reads.insert(from);
                        access[c].fillWrites.insert(to);
                        break;
                    }
                }
            };
            for (uint32_t k = plan.regionChainStarts[first]; k < plan.regionChainStarts[last];
                 ++k) {
                if (k >= plan.regionChains.size()) {
                    continue;
                }
                const uint32_t at = plan.regionChains[k];
                if (at >= region.itemCount) {
                    continue;
                }
                const uint32_t item = plan.regionItems[region.itemBegin + at];
                if (item >= plan.items.size() || item >= plan.itemHeadPlaces.size() ||
                    item >= plan.itemAfterPlaces.size()) {
                    continue;
                }
                const ExecPlan::ExecItem &entry = plan.items[item];
                const uint32_t head             = plan.itemHeadPlaces[item];
                const uint32_t after            = plan.itemAfterPlaces[item];
                if (entry.kind == ExecPlan::ExecItemKind::Branch &&
                    entry.branch < plan.branches.size()) {
                    // A branch item's arms are the child region's items: this chain runs the
                    // PICK's head and its merge, not the rows the child regions lay in between.
                    const ExecBranch &branch = plan.branches[entry.branch];
                    visit(branch.head);
                    if (branch.merge != branch.head) {
                        visit(branch.merge);
                    }
                    continue;
                }
                for (uint32_t place = head; place < after; ++place) {
                    visit(place);
                }
            }
            access[c].reads.erase(0);
            access[c].clearWrites.erase(0);
            access[c].fillWrites.erase(0);
            access[c].nodeWrites.erase(0);
        }

        std::vector<std::vector<uint32_t>> adjacency(chainCount);
        for (const auto &[from, to] : edges) {
            if (from < chainCount && to < chainCount) {
                adjacency[from].push_back(to);
            }
        }
        const auto reaches = [&](uint32_t from, uint32_t to) {
            std::vector<uint8_t> seen(chainCount, 0);
            std::vector<uint32_t> work{from};
            while (!work.empty()) {
                const uint32_t at = work.back();
                work.pop_back();
                if (at == to) {
                    return true;
                }
                if (seen[at] != 0) {
                    continue;
                }
                seen[at] = 1;
                for (uint32_t next : adjacency[at]) {
                    if (next < chainCount) {
                        work.push_back(next);
                    }
                }
            }
            return false;
        };
        bool conflict = false;
        std::set<std::pair<uint32_t, uint32_t>> added;
        const auto addEdge = [&](uint32_t from, uint32_t to) {
            if (from == to || from >= chainCount || to >= chainCount) {
                return false;
            }
            if (reaches(to, from)) {
                return false;
            }
            if (added.emplace(from, to).second) {
                adjacency[from].push_back(to);
            }
            return true;
        };
        std::set<uint32_t> slots;
        for (const ChainRowAccess &a : access) {
            slots.insert(a.reads.begin(), a.reads.end());
            slots.insert(a.clearWrites.begin(), a.clearWrites.end());
            slots.insert(a.fillWrites.begin(), a.fillWrites.end());
            slots.insert(a.nodeWrites.begin(), a.nodeWrites.end());
        }
        for (uint32_t slot : slots) {
            std::vector<uint32_t> readers;
            std::vector<uint32_t> clears;
            std::vector<uint32_t> fills;
            std::vector<uint32_t> nodeWriters;
            for (uint32_t c = 0; c < chainCount; ++c) {
                if (access[c].reads.contains(slot)) {
                    readers.push_back(c);
                }
                if (access[c].clearWrites.contains(slot)) {
                    clears.push_back(c);
                }
                if (access[c].fillWrites.contains(slot)) {
                    fills.push_back(c);
                }
                if (access[c].nodeWrites.contains(slot)) {
                    nodeWriters.push_back(c);
                }
            }
            std::set<uint32_t> writers;
            writers.insert(clears.begin(), clears.end());
            writers.insert(fills.begin(), fills.end());
            writers.insert(nodeWriters.begin(), nodeWriters.end());
            const std::vector<uint32_t> orderedWriters(writers.begin(), writers.end());
            for (size_t w1 = 0; w1 < orderedWriters.size(); ++w1) {
                for (size_t w2 = w1 + 1; w2 < orderedWriters.size(); ++w2) {
                    const uint32_t a = orderedWriters[w1];
                    const uint32_t b = orderedWriters[w2];
                    if (!reaches(a, b) && !reaches(b, a)) {
                        conflict = true; // two chains write one slot, neither ordered before
                    }
                }
            }
            for (uint32_t fill : fills) {
                for (uint32_t reader : readers) {
                    if (reader != fill && !reaches(fill, reader) && !reaches(reader, fill)) {
                        conflict = true; // a fill and another chain's read of the slot
                    }
                }
            }
            for (uint32_t clear : clears) {
                for (uint32_t reader : readers) {
                    if (reader == clear) {
                        continue;
                    }
                    if (reaches(reader, clear)) {
                        continue; // the cut already runs the chain after this read
                    }
                    if (reaches(clear, reader)) {
                        conflict = true; // the emptying chain runs before a later read
                        continue;
                    }
                    // The emptying chain waits for every chain that reads the slot. A reader
                    // whose chain comes after the emptying chain in cut order cannot be ordered
                    // by a forward edge, so the region falls back to a total chain order.
                    if (reader < clear && addEdge(reader, clear)) {
                        continue;
                    }
                    conflict = true;
                }
            }
        }
        if (conflict) {
            added.clear();
            adjacency.assign(chainCount, {});
            for (const auto &[from, to] : edges) {
                if (from < chainCount && to < chainCount) {
                    adjacency[from].push_back(to);
                }
            }
            for (uint32_t c = 0; c + 1 < chainCount; ++c) {
                added.emplace(c, c + 1);
            }
        }
        edges.insert(edges.end(), added.begin(), added.end());
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        for (const auto &[from, to] : edges) {
            newFrom.push_back(from);
            newTo.push_back(to);
        }
        region.chainEdgeCount = static_cast<uint32_t>(newFrom.size()) - region.chainEdgeBegin;
    }
    plan.regionChainEdgeFrom = std::move(newFrom);
    plan.regionChainEdgeTo   = std::move(newTo);
}

namespace {

constexpr uint32_t kNo = UINT32_MAX;

/// One region while it is being worked out: the items it holds (indexes into `ExecPlan::items`),
/// the edges between them by their place in this region's list, and the chains cut along the
/// reduced edges.
struct RegionWork {
    int32_t parent      = -1;
    uint32_t parentItem = 0;
    uint32_t depth      = 0;
    std::vector<uint32_t> items;
    std::vector<std::vector<uint32_t>> next;    // place in the list -> the places after it
    std::vector<std::vector<uint32_t>> reduced; // the same, transitively reduced
    std::vector<std::vector<uint32_t>> chains;  // the places of one chain, in the list's order
    std::vector<std::pair<uint32_t, uint32_t>> chainEdges;
    std::vector<ChainWriteConflict> conflicts;
    uint32_t tailChain = kNo; // index into `chains`, when this region has a tail-call chain
    bool sequential = true;
};

/// The item that is the tail of this region: a call in tail position, or a branch whose value is
/// the graph's tail value (`planRegions` marks such a branch item `afterTail`). The chain holding
/// it is the original thread's own and runs last.
bool isTailAnchorItem(const ExecPlan &plan, uint32_t itemIndex) {
    if (itemIndex >= plan.items.size()) {
        return false;
    }
    const auto &item = plan.items[itemIndex];
    if (item.tailCall) {
        return true;
    }
    return item.kind == ExecPlan::ExecItemKind::Branch && item.branch < plan.branches.size() &&
           plan.branches[item.branch].value == plan.tailValueRef;
}

bool isElided(GCNodeKind kind) { return kind == GCNodeKind::Data || kind == GCNodeKind::Port; }

bool hasAtomicRegion(GCGraph &graph) {
    for (uint32_t region = 1; region < graph.regionCount(); ++region) {
        const GCRegion *record = graph.region(region);
        if (record != nullptr && record->kind == GCRegionKind::Atomic) {
            return true;
        }
    }
    return false;
}

/// The places one item covers in the plan's order, as [head, after): a non-branch item is its
/// node's place, and a branch item runs from the PICK's head place through its merge. The plan's
/// branch table answers where a branch begins: `topoIndexByRef` keeps the last place of a node,
/// which for a branch's PICK is the merge, not the head. `why` is filled only when the plan cannot
/// give the item a span a chain boundary may stand on.
struct ItemSpan {
    size_t head  = 0;
    size_t after = 0;
    std::string why;
};

ItemSpan itemSpanOf(const ExecPlan &plan, uint32_t itemIndex) {
    if (itemIndex >= plan.items.size()) {
        return {
            0,
            0,
            std::format("item {} is past the plan's {} items", itemIndex, plan.items.size())};
    }
    const auto &item = plan.items[itemIndex];
    if (item.kind == ExecPlan::ExecItemKind::Branch) {
        if (item.branch >= plan.branches.size()) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}) names branch {}, past the plan's {} branches",
                    itemIndex,
                    item.node,
                    item.branch,
                    plan.branches.size())};
        }
        const auto &branch = plan.branches[item.branch];
        if (item.node != branch.pick) {
            return {
                0,
                0,
                std::format(
                    "item {} names node {} but its branch's PICK is node {}",
                    itemIndex,
                    item.node,
                    branch.pick)};
        }
        if (branch.value >= plan.topoIndexByRef.size()) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's value node {} is past the order's {} nodes",
                    itemIndex,
                    item.node,
                    branch.value,
                    plan.topoIndexByRef.size())};
        }
        if (branch.head >= plan.topo.size() || branch.merge >= plan.topo.size()) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's head place {} or merge place {} is past the "
                    "order's {} places",
                    itemIndex,
                    item.node,
                    branch.head,
                    branch.merge,
                    plan.topo.size())};
        }
        if (branch.head >= branch.merge) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's head place {} is not before its merge place "
                    "{}",
                    itemIndex,
                    item.node,
                    branch.head,
                    branch.merge)};
        }
        if (plan.topo[branch.head] != branch.pick) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): the order's head place {} holds node {}, not the branch's "
                    "PICK",
                    itemIndex,
                    item.node,
                    branch.head,
                    plan.topo[branch.head])};
        }
        if (plan.topo[branch.merge] != branch.value) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): the order's merge place {} holds node {}, not the branch's "
                    "value node {}",
                    itemIndex,
                    item.node,
                    branch.merge,
                    plan.topo[branch.merge],
                    branch.value)};
        }
        if (plan.topoIndexByRef[branch.value] != branch.merge) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's value node {} is placed last at {}, not at "
                    "its merge place {}",
                    itemIndex,
                    item.node,
                    branch.value,
                    plan.topoIndexByRef[branch.value],
                    branch.merge)};
        }
        return {branch.head, static_cast<size_t>(branch.merge) + 1, {}};
    }
    if (item.node >= plan.topoIndexByRef.size()) {
        return {
            0,
            0,
            std::format(
                "item {} names node {}, past the order's {} nodes",
                itemIndex,
                item.node,
                plan.topoIndexByRef.size())};
    }
    const size_t head = plan.topoIndexByRef[item.node];
    if (head >= plan.topo.size()) {
        return {
            0,
            0,
            std::format(
                "item {} (node {}) has place {}, past the order's {} places",
                itemIndex,
                item.node,
                head,
                plan.topo.size())};
    }
    if (plan.topo[head] != item.node) {
        return {
            0,
            0,
            std::format(
                "item {} (node {}): the order's place {} holds node {}",
                itemIndex,
                item.node,
                head,
                plan.topo[head])};
    }
    return {head, head + 1, {}};
}

/// Why the plan's chain facts are not the layout its chain columns, items and order name; empty
/// when they are. The premises are the ones a reader of the facts relies on: every region item's
/// span is the one its node (or, for a branch, its head and merge) gives it, every chain is one
/// run of the region's items in the plan's order, and the chain runs follow one another.
std::string chainLayoutRefusal(const GCGraph &graph, const ExecPlan &plan) {
    if (!plan.regionsBuilt) {
        return {};
    }
    const size_t chainColumns =
        plan.regionChainStarts.empty() ? 0 : plan.regionChainStarts.size() - 1;
    bool factsChecked = false;
    for (size_t r = 0; r < plan.regions.size(); ++r) {
        const auto &region = plan.regions[r];
        if (region.chainCount < 2) {
            continue;
        }
        if (!factsChecked) {
            if (plan.itemHeadPlaces.size() != plan.items.size() ||
                plan.itemAfterPlaces.size() != plan.items.size() ||
                plan.regionChainHeadPlaces.size() != chainColumns ||
                plan.regionChainAfterPlaces.size() != chainColumns) {
                return std::format(
                    "graph '{}': the plan's chain facts hold {} item heads, {} item afters, {} "
                    "chain heads and {} chain afters, but its item and chain columns hold {} and "
                    "{}",
                    graph.name(),
                    plan.itemHeadPlaces.size(),
                    plan.itemAfterPlaces.size(),
                    plan.regionChainHeadPlaces.size(),
                    plan.regionChainAfterPlaces.size(),
                    plan.items.size(),
                    chainColumns);
            }
            factsChecked = true;
        }
        const size_t firstChain = region.chainBegin;
        const size_t chainCount = region.chainCount;
        if (firstChain + chainCount >= plan.regionChainStarts.size()) {
            return std::format(
                "graph '{}', region {}: its {} chains from chain column {} do not fit the plan's "
                "{} chain starts",
                graph.name(),
                r,
                chainCount,
                firstChain,
                plan.regionChainStarts.size());
        }
        const size_t itemBegin = region.itemBegin;
        const size_t itemCount = region.itemCount;
        if (itemBegin + itemCount > plan.regionItems.size()) {
            return std::format(
                "graph '{}', region {}: its items {}..{} run past the plan's {} region items",
                graph.name(),
                r,
                itemBegin,
                itemBegin + itemCount,
                plan.regionItems.size());
        }
        for (size_t place = 0; place < itemCount; ++place) {
            const uint32_t itemIndex = plan.regionItems[itemBegin + place];
            if (itemIndex >= plan.items.size()) {
                return std::format(
                    "graph '{}', region {}: item place {} names item {}, past the plan's {} items",
                    graph.name(),
                    r,
                    place,
                    itemIndex,
                    plan.items.size());
            }
        }
        std::vector<uint32_t> owner(itemCount, UINT32_MAX);
        std::vector<size_t> firstPlace(chainCount, 0), lastPlace(chainCount, 0);
        std::vector<uint32_t> firstNode(chainCount, 0), lastNode(chainCount, 0);
        std::vector<size_t> chainHead(chainCount, 0), chainAfter(chainCount, 0);
        for (size_t c = 0; c < chainCount; ++c) {
            const size_t column = firstChain + c;
            const uint32_t from = plan.regionChainStarts[column];
            const uint32_t to   = plan.regionChainStarts[column + 1];
            if (from > to) {
                return std::format(
                    "graph '{}', region {}, chain {} (chain column {}): its columns run from {} "
                    "back to {}",
                    graph.name(),
                    r,
                    c,
                    column,
                    from,
                    to);
            }
            if (to > plan.regionChains.size()) {
                return std::format(
                    "graph '{}', region {}, chain {} (chain column {}): its columns {}..{} run "
                    "past the plan's {} chain columns",
                    graph.name(),
                    r,
                    c,
                    column,
                    from,
                    to,
                    plan.regionChains.size());
            }
            if (from == to) {
                return std::format(
                    "graph '{}', region {}, chain {} (chain column {}): it holds no item, so the "
                    "region's {} chains are not laid one after another",
                    graph.name(),
                    r,
                    c,
                    column,
                    chainCount);
            }
            for (uint32_t k = from; k < to; ++k) {
                const size_t place = plan.regionChains[k];
                if (place >= itemCount) {
                    return std::format(
                        "graph '{}', region {}, chain {} (chain column {}): column {} names region "
                        "item place {}, past the region's {} items",
                        graph.name(),
                        r,
                        c,
                        column,
                        k,
                        place,
                        itemCount);
                }
                if (owner[place] != UINT32_MAX) {
                    return std::format(
                        "graph '{}', region {}, chain {} (chain column {}): item place {} is in "
                        "chain {} and again in chain {}; the chains do not hold the region's items "
                        "once each",
                        graph.name(),
                        r,
                        c,
                        column,
                        place,
                        owner[place],
                        c);
                }
                owner[place]             = static_cast<uint32_t>(c);
                const uint32_t itemIndex = plan.regionItems[itemBegin + place];
                const ItemSpan span      = itemSpanOf(plan, itemIndex);
                if (!span.why.empty()) {
                    return std::format(
                        "graph '{}', region {}, chain {} (chain column {}), item place {}: {}",
                        graph.name(),
                        r,
                        c,
                        column,
                        place,
                        span.why);
                }
                if (plan.itemHeadPlaces[itemIndex] != span.head ||
                    plan.itemAfterPlaces[itemIndex] != span.after) {
                    return std::format(
                        "graph '{}', region {}, chain {} (chain column {}), item place {} (node "
                        "{}): the plan's item facts put it at {}..{}, but its order gives {}..{}",
                        graph.name(),
                        r,
                        c,
                        column,
                        place,
                        plan.items[itemIndex].node,
                        plan.itemHeadPlaces[itemIndex],
                        plan.itemAfterPlaces[itemIndex],
                        span.head,
                        span.after);
                }
                if (k > from) {
                    const size_t previousAfter = chainAfter[c];
                    if (span.head < previousAfter) {
                        return std::format(
                            "graph '{}', region {}, chain {} (chain column {}): item place {} "
                            "(node {}) starts at place {}, but the item before it in the chain "
                            "(place {}, node {}) runs through place {}; the chain is not one run "
                            "of the plan's order",
                            graph.name(),
                            r,
                            c,
                            column,
                            place,
                            plan.items[itemIndex].node,
                            span.head,
                            lastPlace[c],
                            plan.items[plan.regionItems[itemBegin + lastPlace[c]]].node,
                            previousAfter - 1);
                    }
                }
                if (k == from) {
                    firstPlace[c] = place;
                    firstNode[c]  = plan.items[itemIndex].node;
                    chainHead[c]  = span.head;
                }
                lastPlace[c]  = place;
                lastNode[c]   = plan.items[itemIndex].node;
                chainAfter[c] = span.after;
            }
            if (plan.regionChainHeadPlaces[column] != chainHead[c] ||
                plan.regionChainAfterPlaces[column] != chainAfter[c]) {
                return std::format(
                    "graph '{}', region {}, chain {} (chain column {}): the plan's chain facts put "
                    "it at {}..{}, but its items give {}..{}",
                    graph.name(),
                    r,
                    c,
                    column,
                    plan.regionChainHeadPlaces[column],
                    plan.regionChainAfterPlaces[column],
                    chainHead[c],
                    chainAfter[c]);
            }
        }
        for (size_t place = 0; place < itemCount; ++place) {
            if (owner[place] == UINT32_MAX) {
                const uint32_t itemIndex = plan.regionItems[itemBegin + place];
                return std::format(
                    "graph '{}', region {}: item place {} (node {}) is in none of its {} chains; "
                    "the chains do not hold the region's items",
                    graph.name(),
                    r,
                    place,
                    plan.items[itemIndex].node,
                    chainCount);
            }
        }
        for (size_t c = 0; c + 1 < chainCount; ++c) {
            if (chainHead[c] >= chainHead[c + 1]) {
                return std::format(
                    "graph '{}', region {}: chain {}'s first item (place {}, node {}) starts at "
                    "place {}, at or after chain {}'s first item (place {}, node {}) at place {}; "
                    "the chains are not laid in the plan's chain order",
                    graph.name(),
                    r,
                    c,
                    firstPlace[c],
                    firstNode[c],
                    chainHead[c],
                    c + 1,
                    firstPlace[c + 1],
                    firstNode[c + 1],
                    chainHead[c + 1]);
            }
            if (chainAfter[c] > chainHead[c + 1]) {
                return std::format(
                    "graph '{}', region {}: chain {}'s last item (place {}, node {}) runs through "
                    "place {}, after chain {}'s first item (place {}, node {}) starts at place {}; "
                    "chain {} and chain {} interleave in the plan's order",
                    graph.name(),
                    r,
                    c,
                    lastPlace[c],
                    lastNode[c],
                    chainAfter[c] - 1,
                    c + 1,
                    firstPlace[c + 1],
                    firstNode[c + 1],
                    chainHead[c + 1],
                    c,
                    c + 1);
            }
        }
        // The tail chain is one fact with the chain order: it is the last chain, holds the tail
        // anchor and nothing after it depends on it. A group with a tail anchor and no such chain
        // would offer the tail chain or lay it before its siblings; both are refused here.
        bool tailHasAnchor  = false;
        bool otherHasAnchor = false;
        for (size_t c = 0; c < chainCount; ++c) {
            const size_t column = firstChain + c;
            const uint32_t from = plan.regionChainStarts[column];
            const uint32_t to   = plan.regionChainStarts[column + 1];
            for (uint32_t k = from; k < to && k < plan.regionChains.size(); ++k) {
                const uint32_t place = plan.regionChains[k];
                if (place >= itemCount) {
                    continue;
                }
                const uint32_t itemIndex = plan.regionItems[itemBegin + place];
                if (!isTailAnchorItem(plan, itemIndex)) {
                    continue;
                }
                if (c == region.tailChain) {
                    tailHasAnchor = true;
                } else {
                    otherHasAnchor = true;
                }
            }
        }
        if (region.tailChain != ExecPlan::kNoChain) {
            if (region.tailChain >= chainCount || region.tailChain + 1 != chainCount) {
                return std::format(
                    "graph '{}', region {}: the tail chain is {}, but the region's {} chains are "
                    "laid out in columns {}..{}; the tail chain must be the last one",
                    graph.name(),
                    r,
                    region.tailChain,
                    chainCount,
                    firstChain,
                    firstChain + chainCount - 1);
            }
            if (!tailHasAnchor || otherHasAnchor) {
                return std::format(
                    "graph '{}', region {}: tail chain {} {} a tail anchor{}",
                    graph.name(),
                    r,
                    region.tailChain,
                    tailHasAnchor ? "holds" : "does not hold",
                    otherHasAnchor ? ", while another chain does" : "");
            }
            if (region.chainEdgeBegin + region.chainEdgeCount > plan.regionChainEdgeFrom.size()) {
                return std::format(
                    "graph '{}', region {}: its {} chain edges from {} run past the plan's {} "
                    "chain "
                    "edges",
                    graph.name(),
                    r,
                    region.chainEdgeCount,
                    region.chainEdgeBegin,
                    plan.regionChainEdgeFrom.size());
            }
            for (uint32_t e = region.chainEdgeBegin;
                 e < region.chainEdgeBegin + region.chainEdgeCount;
                 ++e) {
                if (plan.regionChainEdgeFrom[e] == region.tailChain) {
                    return std::format(
                        "graph '{}', region {}: chain {} depends on the tail chain {}; the tail "
                        "chain is the original thread's last and cannot be waited for",
                        graph.name(),
                        r,
                        plan.regionChainEdgeTo[e],
                        region.tailChain);
                }
            }
        } else if (otherHasAnchor) {
            return std::format(
                "graph '{}', region {}: a chain holds a tail anchor, but the region names no tail "
                "chain",
                graph.name(),
                r);
        }
    }
    return {};
}

} // namespace

void planRegions(const GCGraph &graph, ExecPlan &plan, const CalleeGraphOf &calleeOf) {
    // The helpers of graph_runtime_support read the graph through its const interface only.
    GCGraph &mutableGraph = const_cast<GCGraph &>(graph);

    plan.items.clear();
    plan.regions.clear();
    plan.regionOf.assign(mutableGraph.nodeCount(), ExecPlan::kNoRegion);
    plan.regionItems.clear();
    plan.regionChains.clear();
    plan.regionChainStarts.clear();
    plan.itemHeadPlaces.clear();
    plan.itemAfterPlaces.clear();
    plan.regionChainHeadPlaces.clear();
    plan.regionChainAfterPlaces.clear();
    plan.regionEdgeFrom.clear();
    plan.regionEdgeTo.clear();
    plan.regionReducedFrom.clear();
    plan.regionReducedTo.clear();
    plan.regionChainEdgeFrom.clear();
    plan.regionChainEdgeTo.clear();
    plan.branchArmRegion.assign(plan.branchArmEntries.size(), ExecPlan::kNoRegion);
    plan.regionRefusal.clear();
    plan.regionsBuilt = false;

    bool failed       = false;
    const auto refuse = [&](std::string reason) {
        plan.regionRefusal = std::move(reason);
        plan.regionsBuilt  = false;
        failed             = true;
    };

    auto &topo          = plan.topo;
    const size_t blocks = mutableGraph.nodeCount();
    const auto &table   = camel::core::OperatorTable::instance();

    // The rounds of a loop run in the frame, in the order of the plan: a graph with one is
    // evaluated node by node (and, when it is serial, as bytecode).
    if (!plan.loops.empty()) {
        refuse("it has a loop");
        return;
    }
    // A join owns its segments as one piece and runs them one pull at a time; it is evaluated by
    // the node-by-node walk (and its producer opens the segments), not as a task graph.
    if (!plan.joins.empty()) {
        refuse("it has a join");
        return;
    }
    // An atomic block takes its locks around the nodes of its region, which one activation runs on
    // one thread: the node-by-node evaluator does that, the regions do not.
    if (hasAtomicRegion(mutableGraph)) {
        refuse("it has an atomic block");
        return;
    }
    // A node whose result arrives later (a wait: `time:until` today) is complete only when the
    // runtime's table takes the arrival, and a region runs each node through to its value in
    // place: this path cannot end a node and finish it later, so the graph is evaluated node by
    // node, where the walk can stop at it (design principles 3.3). Which node it is comes from
    // what the operator declares, not from its name, so the next operator with the fact refuses
    // its own graph by the same sentence.
    for (size_t i = 0; i < topo.size(); ++i) {
        const gc_node_ref_t ref = topo[i];
        const GCNode *node      = ref < blocks ? mutableGraph.node(ref) : nullptr;
        if (node == nullptr || node->kind != GCNodeKind::Oper) {
            continue;
        }
        const auto *body = mutableGraph.nodeBodyAs<GCOperBody>(ref);
        if (body == nullptr || !table.arrivesLater(body->oper)) {
            continue;
        }
        refuse(
            std::format(
                "it has a wait (`{}`), and the structured path cannot end a node and finish it "
                "later",
                table.uri(body->oper)));
        return;
    }
    std::vector<uint32_t> pos(blocks, kNo);
    for (size_t i = 0; i < topo.size(); ++i) {
        if (topo[i] >= blocks) {
            refuse("a node ref lies outside the node table");
            return;
        }
        pos[topo[i]] = static_cast<uint32_t>(i);
    }
    const uint32_t anchorPos =
        plan.tailAnchorOk && plan.tailValueRef < blocks ? pos[plan.tailValueRef] : kNo;

    // Where each executable node lives: its region and its item there. PICK and its merge map to
    // the item of their region.
    struct ItemLoc {
        int32_t region = -1;
        uint32_t item  = 0;
    };
    std::vector<ItemLoc> loc(blocks);
    std::vector<RegionWork> works;

    const auto newRegion = [&](int32_t parent, uint32_t parentItem) {
        RegionWork work;
        work.parent     = parent;
        work.parentItem = parentItem;
        work.depth      = parent < 0 ? 0 : works[static_cast<size_t>(parent)].depth + 1;
        works.push_back(std::move(work));
        return static_cast<int32_t>(works.size() - 1);
    };
    const auto place = [&](gc_node_ref_t ref, int32_t region, uint32_t item) {
        if (ref >= blocks) {
            return true;
        }
        if (loc[ref].region >= 0) {
            refuse("a node belongs to two branch arms");
            return false;
        }
        loc[ref] = ItemLoc{region, item};
        return true;
    };
    const auto pushItem = [&](int32_t region, const ExecPlan::ExecItem &item) {
        const uint32_t itemIdx =
            static_cast<uint32_t>(works[static_cast<size_t>(region)].items.size());
        works[static_cast<size_t>(region)].items.push_back(
            static_cast<uint32_t>(plan.items.size()));
        plan.items.push_back(item);
        return itemIdx;
    };

    // The region tree, read off the linear order exactly as the node-by-node evaluator walks it:
    // an arm is the range from its entry to its tail, the merge follows the arms, and what lies
    // between a PICK and its merge outside every arm range never runs.
    std::function<bool(int32_t, size_t, size_t)> parse = [&](int32_t regionIdx,
                                                             size_t lo,
                                                             size_t hi) {
        for (size_t i = lo; i < hi;) {
            const gc_node_ref_t ref = topo[i];
            if (ref >= blocks) {
                refuse("a node of the order is not in the node table");
                return false;
            }
            const GCNode *node = mutableGraph.node(ref);
            if (node == nullptr) {
                refuse("a node of the order is not in the node table");
                return false;
            }
            if (isElided(node->kind)) {
                ++i;
                continue;
            }
            ExecPlan::ExecItem item;
            item.node = ref;
            if (plan.step[i] == ExecStep::BranchMerge) {
                refuse("the merge of a branch is reached outside its branch region");
                return false;
            }
            if (node->kind == GCNodeKind::Pick) {
                const auto at = plan.branchIndexByNode.find(ref);
                const ExecBranch *branch =
                    at == plan.branchIndexByNode.end() ? nullptr : &plan.branches[at->second];
                const gc_node_ref_t join = branch != nullptr ? branch->value : kInvalidNodeRef;
                if (branch == nullptr || join >= blocks || pos[join] == kNo) {
                    refuse("a PICK has no reachable merge");
                    return false;
                }
                const uint32_t branchIdx = at->second;
                const size_t joinPos     = pos[join];
                if (joinPos <= i || joinPos >= hi) {
                    refuse("a merge lies outside the range of its PICK");
                    return false;
                }
                item.kind              = ExecPlan::ExecItemKind::Branch;
                item.branch            = branchIdx;
                item.afterTail         = anchorPos != kNo && join == plan.tailValueRef;
                const uint32_t itemIdx = pushItem(regionIdx, item);
                if (!place(ref, regionIdx, itemIdx)) {
                    return false;
                }
                for (uint32_t arm = 0; arm < branch->armCount; ++arm) {
                    const uint32_t entryAt = plan.branchArmEntries[branch->armBegin + arm];
                    const uint32_t tailAt  = plan.branchArmTails[branch->armBegin + arm];
                    const gc_node_ref_t entry =
                        entryAt < topo.size() ? topo[entryAt] : kInvalidNodeRef;
                    if (entry == join) {
                        // The arm runs nothing: no region, and nothing to place.
                        plan.branchArmRegion[branch->armBegin + arm] = ExecPlan::kNoRegion;
                        continue;
                    }
                    const gc_node_ref_t tail =
                        tailAt < topo.size() ? topo[tailAt] : kInvalidNodeRef;
                    if (entry >= blocks || tail >= blocks || pos[entry] == kNo ||
                        pos[tail] == kNo) {
                        refuse("a branch arm is not in the linear order");
                        return false;
                    }
                    const size_t entryPos = pos[entry];
                    const size_t tailPos  = pos[tail];
                    if (!(i < entryPos && entryPos <= tailPos && tailPos < joinPos)) {
                        refuse("a branch arm is not a range between the head and merge of a PICK");
                        return false;
                    }
                    const int32_t armRegion                      = newRegion(regionIdx, itemIdx);
                    plan.branchArmRegion[branch->armBegin + arm] = static_cast<uint32_t>(armRegion);
                    if (!parse(armRegion, entryPos, tailPos + 1)) {
                        return false;
                    }
                }
                i = joinPos + 1;
                continue;
            }

            // Which effect a node contributes is the kind table's answer, and here that effect is
            // what decides the item: a call through a value and a named function are call items; an
            // operator is a leaf, or a marked or graph-calling step; every other contribution is a
            // step of the region the plan records as one -- it names no callee, marks nothing,
            // calls no graph and owns no branch. The five contributions are listed one by one
            // rather than taken by a `default:` so that one the kind table gains later is a
            // question the compiler asks here, beside the one it asks of the facts table in the
            // header. Three kinds do not reach this switch at all -- a value and a port are elided
            // before it, and a PICK is read as the branch it heads -- and their contributions are
            // listed all the same: what this listing says is that the contributions have no other
            // value, not that every one of them arrives.
            switch (kindFactsOf(node->kind).effect) {
            case EffectContribution::Callee:
            case EffectContribution::Call:
                item.kind     = ExecPlan::ExecItemKind::Call;
                item.tailCall = plan.isTailCall(ref);
                break;
            case EffectContribution::Operator: {
                const auto *body = mutableGraph.nodeBodyAs<GCOperBody>(ref);
                item.kind = body == nullptr                 ? ExecPlan::ExecItemKind::Leaf
                            : table.isMarked(body->oper)    ? ExecPlan::ExecItemKind::Mark
                            : table.callsGraphs(body->oper) ? ExecPlan::ExecItemKind::NativeCall
                                                            : ExecPlan::ExecItemKind::Leaf;
                item.leaveAfter = body != nullptr && !table.isBuiltin(body->oper);
                break;
            }
            case EffectContribution::None:
            case EffectContribution::Loop:
                item.kind = ExecPlan::ExecItemKind::Leaf;
                break;
            }
            item.afterTail         = anchorPos != kNo && i > anchorPos;
            const uint32_t itemIdx = pushItem(regionIdx, item);
            if (!place(ref, regionIdx, itemIdx)) {
                return false;
            }
            ++i;
        }
        return true;
    };
    (void)newRegion(-1, 0);
    if (!parse(0, 0, topo.size())) {
        return;
    }

    // What lies behind a tail call (the GATEs that forward its value, the JOINs of the nested
    // branches it sits in) is skipped once that call has been taken: the frame is refilled for the
    // callee and there is no value to forward or join.
    {
        std::vector<gc_node_ref_t> work(plan.tailCalls.begin(), plan.tailCalls.end());
        std::vector<uint8_t> seen(blocks, 0);
        while (!work.empty()) {
            const gc_node_ref_t ref = work.back();
            work.pop_back();
            for (auto outputs :
                 {mutableGraph.view().users(ref, camel::graph::PortGroup::Normal),
                  mutableGraph.view().users(ref, camel::graph::PortGroup::Context),
                  mutableGraph.uses().sync(ref)}) {
                for (gc_node_ref_t out : outputs) {
                    if (out >= blocks || seen[out] != 0) {
                        continue;
                    }
                    seen[out] = 1;
                    work.push_back(out);
                    if (loc[out].region >= 0) {
                        const RegionWork &holder = works[static_cast<size_t>(loc[out].region)];
                        plan.items[holder.items[loc[out].item]].afterTail = true;
                    }
                }
            }
        }
    }

    // The executable nodes a node waits for, seen through the nodes that execute nothing.
    std::vector<std::vector<gc_node_ref_t>> waitsFor(blocks);
    std::vector<uint8_t> waitsForDone(blocks, 0);
    std::function<const std::vector<gc_node_ref_t> &(gc_node_ref_t)> collectWaits =
        [&](gc_node_ref_t ref) -> const std::vector<gc_node_ref_t> & {
        if (waitsForDone[ref] != 0) {
            return waitsFor[ref];
        }
        waitsForDone[ref] = 1;
        std::vector<gc_node_ref_t> out;
        const auto addWait = [&](gc_node_ref_t input) {
            if (input >= blocks) {
                return;
            }
            if (loc[input].region >= 0) {
                out.push_back(input);
            } else if (mutableGraph.node(input) != nullptr) {
                // A node that executes nothing: one of the elided kinds, or a node in the range of
                // a branch that no arm covers. The second kind matters: an arm reads a value of the
                // enclosing region through a GATE placed there (the GATE never runs; its reader
                // resolves the forwarded value), so the reader waits for whatever the GATE waits
                // for.
                const auto &inner = collectWaits(input);
                out.insert(out.end(), inner.begin(), inner.end());
            }
        };
        // What the node waits for is read from the one function that says it
        // (camel::execute::executionPredecessorsOf), every kind of edge included: the order edge
        // orders two nodes that both run, and a plan that ignored it would run them at once.
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(mutableGraph, ref)) {
            addWait(predecessor.node);
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        waitsFor[ref] = std::move(out);
        return waitsFor[ref];
    };

    // No edge is taken out of the item graph below, and this is the place to say why: a `Sync`
    // edge is the statement order a `sync` block declares and an `Order` edge is a conflict on one
    // resource (design 3.4 and 3.3), so both are what the program says happens in that order, and a
    // plan that dropped one to buy a second task would be scheduling over the program instead of
    // over its graph. A divide whose halves are each worth a task is written in a body that does
    // not order them -- `benchmarks/parallel/cases/merge_sort.cml` writes the two recursive calls
    // of a split in a function that is not `sync`, with nothing between them -- and the same divide
    // written in a `sync` body says, by that word, that the two halves run in the order written.

    // Every edge orders two items of the innermost region that contains both of its ends.
    for (size_t s = 0; s < works.size(); ++s) {
        works[s].next.assign(works[s].items.size(), std::vector<uint32_t>{});
    }
    const auto parentOf = [&](ItemLoc at) {
        const RegionWork &work = works[static_cast<size_t>(at.region)];
        return ItemLoc{work.parent, work.parentItem};
    };
    const auto depthOf = [&](ItemLoc at) { return works[static_cast<size_t>(at.region)].depth; };
    for (gc_node_ref_t ref : topo) {
        if (loc[ref].region < 0) {
            continue;
        }
        for (gc_node_ref_t input : collectWaits(ref)) {
            ItemLoc from = loc[input];
            ItemLoc to   = loc[ref];
            while (depthOf(from) > depthOf(to)) {
                from = parentOf(from);
            }
            while (depthOf(to) > depthOf(from)) {
                to = parentOf(to);
            }
            while (from.region != to.region) {
                from = parentOf(from);
                to   = parentOf(to);
            }
            if (from.item == to.item) {
                continue; // inside one item: PICK -> arm, arm -> merge, or two arms of one branch
            }
            if (from.item > to.item) {
                refuse("an edge runs against the linear order");
                return;
            }
            works[static_cast<size_t>(from.region)].next[from.item].push_back(to.item);
        }
    }

    // Nothing here decides which items are worth a task: that question is the run's (a worker is
    // free or it is not). What the plan states, and all it states, is the shape: which items are
    // ordered against which, and whether that order is total.
    for (RegionWork &work : works) {
        ChainCut cut    = cutChains(work.next);
        work.sequential = cut.sequential;
        // Two chains that write one slot cannot run beside each other: the region is one chain
        // and holds no fork point, but the conflict stays readable.
        if (!cut.sequential && cut.chains.size() > 1) {
            std::vector<std::vector<gc_node_ref_t>> chainNodes(cut.chains.size());
            for (size_t c = 0; c < cut.chains.size(); ++c) {
                for (uint32_t place : cut.chains[c]) {
                    chainNodes[c].push_back(plan.items[work.items[place]].node);
                }
            }
            work.conflicts = chainWriteConflicts(graph, chainNodes);
        }
        // A group with a tail call lays the tail chain last and leaves it to the original thread.
        // The chains before it converge first; no chain after it may depend on the tail call,
        // because the thread's own chain is the one that never comes back to the region.
        if (work.conflicts.empty() && !cut.sequential && cut.chains.size() > 1) {
            uint32_t tail = kNo;
            bool several  = false;
            for (size_t c = 0; c < cut.chains.size() && !several; ++c) {
                for (uint32_t place : cut.chains[c]) {
                    if (!isTailAnchorItem(plan, work.items[place])) {
                        continue;
                    }
                    if (tail != kNo && tail != c) {
                        several = true;
                        break;
                    }
                    tail = static_cast<uint32_t>(c);
                }
            }
            bool outgoing = false;
            if (tail != kNo) {
                for (const auto &[from, to] : cut.chainEdges) {
                    if (from == tail && to != tail) {
                        outgoing = true;
                        break;
                    }
                }
            }
            if (several || outgoing) {
                // More than one tail anchor, or a chain that depends on the tail call: this
                // region cannot both keep its chains and put the tail chain last. It runs as one
                // chain, which is what a group that cannot fork does everywhere else.
                work.sequential = true;
                cut.chains.clear();
                cut.reduced.clear();
                cut.chainEdges.clear();
                work.tailChain = kNo;
            } else if (tail != kNo) {
                if (tail + 1 != cut.chains.size()) {
                    const uint32_t last = static_cast<uint32_t>(cut.chains.size() - 1);
                    auto chain          = std::move(cut.chains[tail]);
                    cut.chains.erase(cut.chains.begin() + tail);
                    cut.chains.push_back(std::move(chain));
                    const auto moved = [&](uint32_t c) {
                        if (c == tail) {
                            return last;
                        }
                        return c > tail ? c - 1 : c;
                    };
                    for (auto &[from, to] : cut.chainEdges) {
                        from = moved(from);
                        to   = moved(to);
                    }
                    tail = last;
                }
                work.tailChain = tail;
            }
        }
        if (!work.conflicts.empty()) {
            work.sequential = true;
            work.tailChain  = kNo;
            work.chains.clear();
            work.reduced.clear();
            work.chainEdges.clear();
        } else if (!work.sequential) {
            work.chains     = std::move(cut.chains);
            work.reduced    = std::move(cut.reduced);
            work.chainEdges = std::move(cut.chainEdges);
        }
    }

    // The columns, region by region: its items in the list's order, its chains, the two edge
    // tables and the region's own record.
    plan.regions.reserve(works.size());
    plan.regionChainStarts.push_back(0);
    for (size_t s = 0; s < works.size(); ++s) {
        const RegionWork &work = works[s];
        ExecPlan::ExecRegion region;
        region.parent     = work.parent;
        region.parentItem = work.parentItem;
        region.depth      = work.depth;
        region.sequential = work.sequential;
        region.tailChain           = work.tailChain;
        region.chainWriteConflicts = work.conflicts;
        region.itemBegin  = static_cast<uint32_t>(plan.regionItems.size());
        region.itemCount  = static_cast<uint32_t>(work.items.size());
        for (uint32_t itemIdx : work.items) {
            plan.regionItems.push_back(itemIdx);
            plan.regionOf[plan.items[itemIdx].node] = static_cast<uint32_t>(s);
        }
        region.chainBegin = static_cast<uint32_t>(plan.regionChainStarts.size() - 1);
        region.chainCount = static_cast<uint32_t>(work.chains.size());
        for (const auto &chain : work.chains) {
            for (uint32_t place_ : chain) {
                plan.regionChains.push_back(place_);
            }
            plan.regionChainStarts.push_back(static_cast<uint32_t>(plan.regionChains.size()));
        }
        region.edgeBegin = static_cast<uint32_t>(plan.regionEdgeFrom.size());
        for (size_t i = 0; i < work.next.size(); ++i) {
            for (uint32_t succ : work.next[i]) {
                plan.regionEdgeFrom.push_back(static_cast<uint32_t>(i));
                plan.regionEdgeTo.push_back(succ);
            }
        }
        region.edgeCount = static_cast<uint32_t>(plan.regionEdgeFrom.size()) - region.edgeBegin;
        region.chainEdgeBegin = static_cast<uint32_t>(plan.regionChainEdgeFrom.size());
        for (const auto &[from, to] : work.chainEdges) {
            plan.regionChainEdgeFrom.push_back(from);
            plan.regionChainEdgeTo.push_back(to);
        }
        region.chainEdgeCount =
            static_cast<uint32_t>(plan.regionChainEdgeFrom.size()) - region.chainEdgeBegin;
        plan.regions.push_back(region);
    }
    for (size_t s = 0; s < works.size(); ++s) {
        const RegionWork &work = works[s];
        if (work.reduced.empty()) {
            continue;
        }
        ExecPlan::ExecRegion &region = plan.regions[s];
        region.reducedBegin          = static_cast<uint32_t>(plan.regionReducedFrom.size());
        for (size_t i = 0; i < work.reduced.size(); ++i) {
            for (uint32_t succ : work.reduced[i]) {
                plan.regionReducedFrom.push_back(static_cast<uint32_t>(i));
                plan.regionReducedTo.push_back(succ);
            }
        }
        region.reducedCount =
            static_cast<uint32_t>(plan.regionReducedFrom.size()) - region.reducedBegin;
    }
    // The chain segments as facts: each item's span, and for each chain column the head of its
    // first item and the place after its last item's span. The plan's branch table gives a branch
    // item's head; `topoIndexByRef` keeps a PICK's last place, its merge.
    plan.itemHeadPlaces.assign(plan.items.size(), 0);
    plan.itemAfterPlaces.assign(plan.items.size(), 0);
    for (size_t item = 0; item < plan.items.size(); ++item) {
        const ItemSpan span = itemSpanOf(plan, static_cast<uint32_t>(item));
        if (span.why.empty()) {
            plan.itemHeadPlaces[item]  = static_cast<uint32_t>(span.head);
            plan.itemAfterPlaces[item] = static_cast<uint32_t>(span.after);
        }
    }
    const size_t chainColumns =
        plan.regionChainStarts.empty() ? 0 : plan.regionChainStarts.size() - 1;
    plan.regionChainHeadPlaces.assign(chainColumns, 0);
    plan.regionChainAfterPlaces.assign(chainColumns, 0);
    for (size_t r = 0; r < plan.regions.size(); ++r) {
        const auto &region = plan.regions[r];
        for (uint32_t c = 0; c < region.chainCount; ++c) {
            const uint32_t column = region.chainBegin + c;
            if (column + 1 >= plan.regionChainStarts.size()) {
                continue;
            }
            const uint32_t from = plan.regionChainStarts[column];
            const uint32_t to   = plan.regionChainStarts[column + 1];
            if (from >= to || to > plan.regionChains.size()) {
                continue;
            }
            const uint32_t firstPlace = plan.regionChains[from];
            const uint32_t lastPlace  = plan.regionChains[to - 1];
            if (firstPlace >= region.itemCount || lastPlace >= region.itemCount) {
                continue;
            }
            const uint32_t firstItem = plan.regionItems[region.itemBegin + firstPlace];
            const uint32_t lastItem  = plan.regionItems[region.itemBegin + lastPlace];
            if (firstItem >= plan.itemHeadPlaces.size() ||
                lastItem >= plan.itemAfterPlaces.size()) {
                continue;
            }
            plan.regionChainHeadPlaces[column]  = plan.itemHeadPlaces[firstItem];
            plan.regionChainAfterPlaces[column] = plan.itemAfterPlaces[lastItem];
        }
    }
    plan.regionsBuilt = true;
}

namespace {

/// Whether one item enters another graph: a call of a named function, a call through a value, a
/// higher-order operator that calls its element function, or an operator that calls graphs.
bool itemEntersGraph(const ExecPlan::ExecItem &item) {
    return item.kind == ExecPlan::ExecItemKind::Call ||
           item.kind == ExecPlan::ExecItemKind::NativeCall ||
           item.kind == ExecPlan::ExecItemKind::Mark;
}

/// Whether a region holds an item that enters another graph, in its own items or in an arm of a
/// branch it holds. The answer is memoized per region: a branch item asks it of each arm.
bool regionEntersGraph(const ExecPlan &plan, uint32_t regionIndex, std::vector<int8_t> &memo) {
    if (regionIndex >= plan.regions.size()) {
        return false;
    }
    int8_t &known = memo[regionIndex];
    if (known >= 0) {
        return known != 0;
    }
    known                              = 0;
    const ExecPlan::ExecRegion &region = plan.regions[regionIndex];
    for (uint32_t place = 0; place < region.itemCount; ++place) {
        const ExecPlan::ExecItem &item = plan.items[plan.regionItems[region.itemBegin + place]];
        if (itemEntersGraph(item)) {
            known = 1;
            return true;
        }
        if (item.kind != ExecPlan::ExecItemKind::Branch || item.branch >= plan.branches.size()) {
            continue;
        }
        const ExecBranch &branch = plan.branches[item.branch];
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t armRegion = plan.branchArmRegion[branch.armBegin + arm];
            if (armRegion != ExecPlan::kNoRegion && regionEntersGraph(plan, armRegion, memo)) {
                known = 1;
                return true;
            }
        }
    }
    return false;
}

/// Whether one chain of a region holds an item that enters another graph; a branch item does when
/// any of its arms does.
bool chainEntersGraph(
    const ExecPlan &plan, uint32_t regionIndex, uint32_t chain, std::vector<int8_t> &memo) {
    const ExecPlan::ExecRegion &region = plan.regions[regionIndex];
    const uint32_t begin               = plan.regionChainStarts[region.chainBegin + chain];
    const uint32_t end                 = plan.regionChainStarts[region.chainBegin + chain + 1];
    for (uint32_t k = begin; k < end; ++k) {
        const ExecPlan::ExecItem &item =
            plan.items[plan.regionItems[region.itemBegin + plan.regionChains[k]]];
        if (itemEntersGraph(item)) {
            return true;
        }
        if (item.kind != ExecPlan::ExecItemKind::Branch || item.branch >= plan.branches.size()) {
            continue;
        }
        const ExecBranch &branch = plan.branches[item.branch];
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t armRegion = plan.branchArmRegion[branch.armBegin + arm];
            if (armRegion != ExecPlan::kNoRegion && regionEntersGraph(plan, armRegion, memo)) {
                return true;
            }
        }
    }
    return false;
}

/// The chains of a region in the order they run: the chain graph the cut already names
/// (`regionChainEdgeFrom`/`To`, by the chain's place), and where that leaves a choice the chain the
/// plan numbers first. The order the plan has is one of those orders -- the cut refuses the regions
/// whose item graph no order covers -- so a set of runs always exists; a cycle would be a cut the
/// plan did not make, and keeps the chains in the order the plan names them.
///
/// The one exception is the preparation of a second call: when the chain the plan would take next
/// enters another graph, a ready chain that enters none and that another chain entering a graph
/// directly waits for runs before it. That is the only chain moved ahead of the chosen one; every
/// other ready chain keeps the plan's chain number, and a tail call's chain is the original
/// thread's own and stays last.
std::vector<uint32_t>
chainsInRunOrder(const ExecPlan &plan, uint32_t regionIndex, std::vector<int8_t> &regionMemo) {
    const ExecPlan::ExecRegion &region = plan.regions[regionIndex];
    const uint32_t chains = region.chainCount == 0 ? 1 : region.chainCount;
    const uint32_t tail   = region.tailChain != ExecPlan::kNoChain && region.tailChain < chains
                                ? region.tailChain
                                : chains;
    std::vector<std::vector<uint32_t>> successors(chains);
    std::vector<uint32_t> waiting(chains, 0);
    for (uint32_t e = 0; e < region.chainEdgeCount; ++e) {
        const uint32_t from = plan.regionChainEdgeFrom[region.chainEdgeBegin + e];
        const uint32_t to   = plan.regionChainEdgeTo[region.chainEdgeBegin + e];
        if (from >= chains || to >= chains || from == tail || to == tail) {
            continue;
        }
        successors[from].push_back(to);
        ++waiting[to];
    }
    std::vector<uint8_t> entersGraph(chains, 0);
    for (uint32_t c = 0; c < chains; ++c) {
        entersGraph[c] = chainEntersGraph(plan, regionIndex, c, regionMemo) ? 1 : 0;
    }
    std::vector<uint32_t> order;
    order.reserve(chains);
    std::set<uint32_t> ready;
    for (uint32_t c = 0; c < chains; ++c) {
        if (c != tail && waiting[c] == 0) {
            ready.insert(c);
        }
    }
    while (!ready.empty()) {
        uint32_t chain = *ready.begin();
        if (entersGraph[chain]) {
            uint32_t preparation = chains;
            for (const uint32_t candidate : ready) {
                if (candidate == chain || entersGraph[candidate]) {
                    continue;
                }
                const bool awaitedByCall = std::any_of(
                    successors[candidate].begin(),
                    successors[candidate].end(),
                    [&](uint32_t after) { return entersGraph[after] != 0; });
                if (awaitedByCall) {
                    preparation = candidate;
                    break;
                }
            }
            if (preparation < chains) {
                chain = preparation;
            }
        }
        ready.erase(chain);
        order.push_back(chain);
        for (const uint32_t after : successors[chain]) {
            if (--waiting[after] == 0) {
                ready.insert(after);
            }
        }
    }
    if (order.size() + (tail < chains ? 1 : 0) != chains) {
        order.clear();
        for (uint32_t c = 0; c < chains; ++c) {
            order.push_back(c);
        }
    } else if (tail < chains) {
        order.push_back(tail);
    }
    return order;
}

} // namespace

bool chainContiguousOrder(
    const GCGraph &graph, const ExecPlan &plan, std::vector<gc_node_ref_t> &order, std::string *why,
    std::vector<uint32_t> *movedByRegion) {
    order.clear();
    // Every answer that leaves `plan` as the plan that runs (false) guards the chain facts a
    // reader places its boundaries on: the answer that names another order is asked again of the
    // plan built in that order, so the plan a back end reads is one this guard answered for.
    const auto guardChainFacts = [&]() {
        const std::string refusal = chainLayoutRefusal(graph, plan);
        GUARD(
            refusal.empty(),
            std::format(
                "The plan's chain segments are not the runs its order names: {}.",
                refusal));
    };
    if (!plan.regionsBuilt || plan.regions.empty() || plan.topo.empty()) {
        guardChainFacts();
        if (why != nullptr) {
            *why = "the graph has no regions to run chain by chain";
        }
        return false;
    }
    const size_t blocks = graph.nodeCount();

    // A step is one item's own place in the order: its node, or -- for a branch -- its PICK at the
    // head, the items of each arm, and its PICK again where the arms meet. The steps are named
    // chain after chain, which is what makes a chain one run of positions; a region whose items are
    // totally ordered holds no chain columns and is one chain.
    struct Step {
        gc_node_ref_t node = kInvalidNodeRef;
        uint32_t topology  = 0; // its place in the order the plan already has
    };
    std::vector<Step> steps;
    steps.reserve(plan.topo.size());
    std::vector<int8_t> regionMemo(plan.regions.size(), -1);
    std::function<void(uint32_t)> emitRegion = [&](uint32_t regionIdx) {
        const ExecPlan::ExecRegion &region = plan.regions[regionIdx];
        const auto emitItem                = [&](uint32_t itemIdx) {
            const ExecPlan::ExecItem &item = plan.items[itemIdx];
            if (item.kind != ExecPlan::ExecItemKind::Branch) {
                steps.push_back({item.node, plan.topoIndexByRef[item.node]});
                return;
            }
            const ExecBranch &branch = plan.branches[item.branch];
            steps.push_back({branch.pick, branch.head});
            for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                const uint32_t armRegion = plan.branchArmRegion[branch.armBegin + arm];
                if (armRegion != ExecPlan::kNoRegion) {
                    emitRegion(armRegion);
                }
            }
            steps.push_back({branch.pick, branch.merge});
        };
        if (region.chainCount == 0) {
            for (uint32_t place = 0; place < region.itemCount; ++place) {
                emitItem(plan.regionItems[region.itemBegin + place]);
            }
            return;
        }
        for (const uint32_t c : chainsInRunOrder(plan, regionIdx, regionMemo)) {
            const uint32_t begin = plan.regionChainStarts[region.chainBegin + c];
            const uint32_t end   = plan.regionChainStarts[region.chainBegin + c + 1];
            for (uint32_t k = begin; k < end; ++k) {
                emitItem(plan.regionItems[region.itemBegin + plan.regionChains[k]]);
            }
        }
    };
    emitRegion(0);

    // Every node of the order that names no step keeps the place the plan gave it: a value or a
    // port the plan elides, a merge, and a node in a range of a branch that no arm covers keep that
    // place and the order the graph gave them, so nothing that runs is moved across them and a
    // reader of what they carry still comes after them. The place the chains give the steps is what
    // decides: a node that would stand before a step it waits for, or after a step that waits for
    // it, takes the nearest place that satisfies both, and a node whose edges leave no place at all
    // is named in the reason.
    std::vector<int64_t> stepAt(plan.topo.size(), -1); // the place of the step a slot names
    for (size_t i = 0; i < steps.size(); ++i) {
        if (steps[i].topology < stepAt.size()) {
            stepAt[steps[i].topology] = static_cast<int64_t>(i);
        }
    }
    // The bucket the plan's own order gives a node: the step it stands before.
    std::vector<int64_t> bucket(plan.topo.size(), 0);
    {
        int64_t next = static_cast<int64_t>(steps.size());
        for (size_t at = plan.topo.size(); at-- > 0;) {
            if (stepAt[at] >= 0) {
                next = stepAt[at];
                continue;
            }
            bucket[at] = next;
        }
    }
    // What a node waits for, and what waits for it, by slot. One pass over the graph's own edge
    // reader: every kind of edge, and through nothing -- the two nodes are both nodes of the plan.
    // A branch's PICK names two steps: the head, where the arm is chosen, and the merge, where the
    // PICK runs. A value an arm gives is read where the PICK runs, at the merge; the head does not
    // wait for it. Counting the head as waiting would hold an arm's own value before the head,
    // where the arm has not run. The condition and the values the cases compare with are read at
    // the head, and they still wait for it.
    // The branch table names the heads; a plan that carries no branch table has none to read and
    // no tree of regions to ask, so the tree is made only once a head is found.
    std::optional<camel::runtime::ControlRegions> regions;
    std::vector<std::vector<uint32_t>> waitsFor(plan.topo.size());
    std::vector<std::vector<uint32_t>> waitsOn(plan.topo.size());
    for (size_t at = 0; at < plan.topo.size(); ++at) {
        const camel::runtime::ExecBranch *atBranch = plan.branchAtStep(at);
        const camel::runtime::ExecBranch *head =
            atBranch != nullptr && atBranch->head == at ? atBranch : nullptr;
        if (head != nullptr && !regions.has_value()) {
            regions.emplace(graph);
        }
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(graph, plan.topo[at])) {
            if (predecessor.node >= blocks) {
                continue;
            }
            if (head != nullptr && regions->inBranch(predecessor.node, head->pick)) {
                continue;
            }
            const uint32_t slot = plan.topoIndexByRef[predecessor.node];
            if (slot >= plan.topo.size() || slot == at) {
                continue;
            }
            waitsFor[at].push_back(slot);
            waitsOn[slot].push_back(static_cast<uint32_t>(at));
        }
    }
    const uint32_t noNode = kInvalidNodeRef;
    // The first place a node may take and the last: after every step it waits for, before every
    // step that waits for it. The place the plan gave it decides among the places left over, so a
    // node whose place still satisfies both stays where it is.
    std::vector<int64_t> earliest(plan.topo.size(), 0);
    std::vector<int64_t> latest(plan.topo.size(), static_cast<int64_t>(steps.size()));
    std::vector<uint32_t> earliestAfter(plan.topo.size(), noNode);
    std::vector<uint32_t> latestBefore(plan.topo.size(), noNode);
    for (size_t at = 0; at < plan.topo.size(); ++at) {
        if (stepAt[at] >= 0) {
            continue;
        }
        for (const uint32_t slot : waitsFor[at]) {
            const int64_t need = stepAt[slot] >= 0 ? stepAt[slot] + 1 : earliest[slot];
            if (need > earliest[at]) {
                earliest[at]      = need;
                earliestAfter[at] = static_cast<uint32_t>(slot);
            }
        }
    }
    for (size_t at = plan.topo.size(); at-- > 0;) {
        if (stepAt[at] >= 0) {
            continue;
        }
        for (const uint32_t slot : waitsOn[at]) {
            const int64_t limit = stepAt[slot] >= 0 ? stepAt[slot] : latest[slot];
            if (limit < latest[at]) {
                latest[at]       = limit;
                latestBefore[at] = static_cast<uint32_t>(slot);
            }
        }
    }
    std::vector<std::vector<gc_node_ref_t>> before(steps.size() + 1);
    uint32_t moved = 0;
    // In the plan's own order: nodes that share a place keep the order the graph gave them, so two
    // readings of one plan differ only where a node had to move.
    for (size_t at = 0; at < plan.topo.size(); ++at) {
        if (stepAt[at] >= 0) {
            continue;
        }
        if (earliest[at] > latest[at]) {
            if (why != nullptr) {
                const uint32_t waitedFor =
                    earliestAfter[at] == noNode ? noNode : plan.topo[earliestAfter[at]];
                const uint32_t waiting =
                    latestBefore[at] == noNode ? noNode : plan.topo[latestBefore[at]];
                *why = std::format(
                    "the node {} (origin {}) waits for {} (origin {}), which the order puts at "
                    "{}, and {} (origin {}) waits for it at {}: the chains leave no place "
                    "between them",
                    plan.topo[at],
                    graph.nodeOrigin(plan.topo[at]),
                    waitedFor,
                    graph.nodeOrigin(waitedFor),
                    earliest[at] - 1,
                    waiting,
                    graph.nodeOrigin(waiting),
                    latest[at]);
            }
            guardChainFacts();
            order.clear();
            return false;
        }
        const int64_t place = std::min(std::max(bucket[at], earliest[at]), latest[at]);
        if (place != bucket[at]) {
            ++moved;
            if (movedByRegion != nullptr && place < static_cast<int64_t>(steps.size())) {
                const gc_node_ref_t following = steps[static_cast<size_t>(place)].node;
                if (following < plan.regionOf.size() &&
                    plan.regionOf[following] != ExecPlan::kNoRegion) {
                    ++(*movedByRegion)[plan.regionOf[following]];
                }
            }
        }
        before[static_cast<size_t>(place)].push_back(plan.topo[at]);
    }
    order.reserve(plan.topo.size());
    for (size_t i = 0; i < steps.size(); ++i) {
        order.insert(order.end(), before[i].begin(), before[i].end());
        order.push_back(steps[i].node);
    }
    order.insert(order.end(), before[steps.size()].begin(), before[steps.size()].end());

    // A run of the chains is an order only if the graph runs in it: every node after the nodes it
    // waits for. The chains are cut along the item graph, which leaves out the written order
    // between two halves of a divide, so the order the chains name can cross one of those edges;
    // that order is not one a back end may walk, and the plan keeps the order it already had. The
    // two ends say whether each names a step, which is what tells a node that was left where the
    // plan had it from a place the chains gave it.
    const auto namesStep = [&](gc_node_ref_t node) {
        if (node >= plan.topoIndexByRef.size()) {
            return false;
        }
        const uint32_t slot = plan.topoIndexByRef[node];
        return slot < stepAt.size() && stepAt[slot] >= 0;
    };
    // Where a node sits in the plan: the region that holds it and the item's place there. A node
    // that names no step has neither, and says so.
    const auto whereOf = [&](gc_node_ref_t node, uint32_t &regionOut, uint32_t &itemOut) {
        regionOut = ExecPlan::kNoRegion;
        itemOut   = ExecPlan::kNoRegion;
        if (node >= plan.regionOf.size()) {
            return;
        }
        const uint32_t r = plan.regionOf[node];
        if (r == ExecPlan::kNoRegion || r >= plan.regions.size()) {
            return;
        }
        regionOut                          = r;
        const ExecPlan::ExecRegion &region = plan.regions[r];
        for (uint32_t k = 0; k < region.itemCount; ++k) {
            if (plan.items[plan.regionItems[region.itemBegin + k]].node == node) {
                itemOut = k;
                return;
            }
        }
    };
    if (order.size() != plan.topo.size()) {
        if (why != nullptr) {
            *why = std::format(
                "the chains name {} steps for {} nodes",
                order.size(),
                plan.topo.size());
        }
        guardChainFacts();
        order.clear();
        return false;
    }
    std::vector<int64_t> place(blocks, -1);
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] < blocks) {
            place[order[i]] = static_cast<int64_t>(i);
        }
    }
    // A node that names two steps -- a branch's PICK, once where the branch opens and once where
    // its arms meet -- is listed twice and runs at the second of them. An edge into it is read
    // against the place it runs at: the node does not wait from the place where the arms have not
    // run yet, and the edges it waits on are data, sync and order (`executionPredecessorsOf`), not
    // the control edges that hold an arm under its branch. The place of every other node is its
    // only one, so nothing is skipped for them and a real violation is still refused.
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] < blocks && place[order[i]] != static_cast<int64_t>(i)) {
            continue;
        }
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(graph, order[i])) {
            if (predecessor.node >= blocks) {
                continue;
            }
            if (place[predecessor.node] >= static_cast<int64_t>(i)) {
                if (why != nullptr) {
                    uint32_t regionOfNode = 0;
                    uint32_t itemOfNode   = 0;
                    uint32_t regionOfPred = 0;
                    uint32_t itemOfPred   = 0;
                    whereOf(order[i], regionOfNode, itemOfNode);
                    whereOf(predecessor.node, regionOfPred, itemOfPred);
                    *why = std::format(
                        "the node {} (origin {}, step={}, region {}, item {}) waits for {} (origin "
                        "{}, step={}, region {}, item {}), which the order puts at {} after it at "
                        "{}",
                        order[i],
                        graph.nodeOrigin(order[i]),
                        namesStep(order[i]) ? "yes" : "no",
                        regionOfNode,
                        itemOfNode,
                        predecessor.node,
                        graph.nodeOrigin(predecessor.node),
                        namesStep(predecessor.node) ? "yes" : "no",
                        regionOfPred,
                        itemOfPred,
                        place[predecessor.node],
                        i);
                }
                guardChainFacts();
                order.clear();
                return false;
            }
        }
    }
    if (order == plan.topo) {
        if (why != nullptr) {
            *why = std::format(
                "the chains already run in the order the plan has, and moved {} of {} nodes that "
                "name no step",
                moved,
                plan.topo.size() - steps.size());
        }
        guardChainFacts();
        order.clear();
        return false;
    }
    if (why != nullptr) {
        *why = std::format(
            "moved {} of {} nodes that name no step",
            moved,
            plan.topo.size() - steps.size());
    }
    return true;
}

} // namespace camel::runtime