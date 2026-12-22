// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The computation of `core.controlRegions` (camel/facts/control_regions.h).
 *
 * The tree is built from the view's region records: regions whose kind only annotates (Inline,
 * Block) are looked through, and every other control region is placed in the one around it. It is
 * the same walk for every reader, and it is here rather than in the reader because a tree belongs
 * to a graph, not to whoever asked for it.
 *
 * The store is not made here: it is the context's (facts.h, "Which store holds a graph"), and a
 * reader finds it with `storeHolding` because the owner told it about the graph when it made it.
 * A frozen graph's content never changes, so the store's version for one is the constant 0 and a
 * stored fact about one is valid until the graph is freed; `forgetGraph` is that end.
 */

#include "camel/facts/control_regions.h"
#include "camel/facts/registration.h"

#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"

#include <format>

namespace camel::facts {

namespace {

bool isControl(camel::graph::RegionKind kind) {
    // An EACH's condition and body are control regions too: its rounds are the nodes of those two
    // regions, and they run in the order the plan's events give them rather than in the graph's --
    // the condition first, then the test the `if` decides, then the body. The plan keeps each
    // region's nodes in one range that ends at the node, which is
    // this tree's nesting read back.
    return kind == camel::graph::RegionKind::Arm || kind == camel::graph::RegionKind::LoopCond ||
           kind == camel::graph::RegionKind::LoopBody ||
           kind == camel::graph::RegionKind::LoopFilter ||
           kind == camel::graph::RegionKind::EachBody ||
           kind == camel::graph::RegionKind::EachCond ||
           kind == camel::graph::RegionKind::EachKey ||
           kind == camel::graph::RegionKind::JoinSegment;
}

/// The control region around `control`, from the enclosing control of every region.
std::uint32_t parentControlOf(
    const camel::graph::GraphView &view, const ControlRegionTree &tree, std::uint32_t control) {
    const std::uint32_t parent = view.region(control).parent;
    return parent == 0 || parent >= tree.enclosing.size() ? 0u : tree.enclosing[parent];
}

} // namespace

namespace {

/// The tree of `view`, reading every region record it is made of.
ControlRegionTree buildControlRegionTree(ReadLog &log, const graph::GraphView &view) {
    ControlRegionTree tree;
    const std::uint32_t count = view.regionCount();
    tree.enclosing.assign(count, 0);
    tree.tin.assign(count, 0);
    tree.last.assign(count, 0);
    tree.order.push_back(0);
    for (std::uint32_t region = 1; region < count; ++region) {
        log.region(region);
    }
    if (count == 0) {
        return tree;
    }
    // Parents have smaller ids than the regions in them only by accident of construction, so the
    // enclosing control region is resolved by walking up, once per region.
    std::vector<std::uint8_t> done(count, 0);
    std::vector<std::uint32_t> chain;
    for (std::uint32_t r = 1; r < count; ++r) {
        chain.clear();
        std::uint32_t at = r;
        while (at != 0 && at < count && !done[at]) {
            chain.push_back(at);
            if (isControl(view.region(at).kind)) {
                break;
            }
            at = view.region(at).parent;
        }
        std::uint32_t found = 0;
        if (at != 0 && at < count) {
            found = done[at] ? tree.enclosing[at] : (isControl(view.region(at).kind) ? at : 0);
        }
        for (const std::uint32_t id : chain) {
            tree.enclosing[id] = isControl(view.region(id).kind) ? id : found;
            done[id]           = 1;
        }
    }
    // The tree of the control regions, and a walk of it that visits a region before the regions in
    // it: a region and everything in it are the positions [tin, last].
    std::vector<std::vector<std::uint32_t>> children(count);
    for (std::uint32_t r = 1; r < count; ++r) {
        const camel::graph::RegionRecord region = view.region(r);
        if (!isControl(region.kind)) {
            continue;
        }
        children[parentControlOf(view, tree, r)].push_back(r);
        if (region.kind == camel::graph::RegionKind::Arm) {
            auto &arms = tree.arms[region.owner];
            if (arms.size() <= region.index) {
                arms.resize(region.index + 1, 0);
            }
            arms[region.index] = r;
        } else if (
            region.kind == camel::graph::RegionKind::LoopCond ||
            region.kind == camel::graph::RegionKind::LoopBody) {
            auto &parts =
                tree.loops.try_emplace(region.owner, std::array<std::uint32_t, 2>{0, 0}).first->second;
            parts[region.kind == camel::graph::RegionKind::LoopCond ? 0 : 1] = r;
        } else if (region.kind == camel::graph::RegionKind::LoopFilter) {
            // A LOOP's `if`: the region whose nodes decide whether a round runs its body.
            tree.loopFilters[region.owner] = r;
        } else if (region.kind == camel::graph::RegionKind::EachCond) {
            // An EachCond: the region whose nodes decide which rounds the value keeps.
            tree.eachConds[region.owner] = r;
        } else if (region.kind == camel::graph::RegionKind::EachKey) {
            // The key of one source of a keyed EACH: a control region like the condition, with no
            // part table of its own; the plan lists the key regions from the owner's regions.
        } else if (region.kind == camel::graph::RegionKind::JoinSegment) {
            // One segment of a join: the segments are the join's pieces, in the order they are
            // indexed, and none of them is the body of a repetition.
            auto &segments = tree.joinSegments[region.owner];
            if (segments.size() <= region.index) {
                segments.resize(region.index + 1, 0);
            }
            segments[region.index] = r;
        } else {
            // An EachBody: one region, owned by the node whose rounds are its nodes.
            tree.eaches[region.owner] = r;
        }
        // An EachBody has no part table of its own: the EACH node owns the one region it has, and
        // `regionsOwnedBy` answers it (gc_graph_view.cpp). The tree keeps it as a child, which is
        // the only question the plan asks of it.
    }
    std::vector<std::pair<std::uint32_t, std::size_t>> stack{{0, 0}};
    while (!stack.empty()) {
        auto &[region, next] = stack.back();
        if (next == 0 && region != 0) {
            tree.tin[region] = static_cast<std::uint32_t>(tree.order.size());
            tree.order.push_back(region);
        }
        if (next < children[region].size()) {
            const std::uint32_t child = children[region][next++];
            stack.push_back({child, 0});
            continue;
        }
        tree.last[region] = static_cast<std::uint32_t>(tree.order.size() - 1);
        stack.pop_back();
    }
    return tree;
}

} // namespace

CAMEL_FACT_KIND(
    camel::facts, controlRegionKind,
    ::camel::facts::registerKind<ControlRegionTree>(::camel::facts::Kind<ControlRegionTree>{
        .key        = "core.controlRegions",
        .owner      = "core",
        .version    = 1,
        .cls        = Class::Derived,
        .scope      = Scope::Graph,
        .dependence = Dependence::Reported,
        .monotone   = false,
        .compute    = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                         ReadLog &log) -> std::optional<ControlRegionTree> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node != kWholeGraph || !graphs.view) {
                return std::nullopt;
            }
            const graph::GraphView *view = graphs.view(*anchors[0].graph);
            if (view == nullptr) {
                return std::nullopt;
            }
            return buildControlRegionTree(log, *view);
        },
        // No merge: the tree of the union of two graphs is not the trees of the parts made one
        // (facts.h, "Merging and monotonicity"). The kind is a whole-graph answer, cached by
        // version alone.
        .merge = {},
        .print = [](const ControlRegionTree &tree) { return toString(tree); },
    }));

std::shared_ptr<const ControlRegionTree>
controlRegionsOf(Store &store, const graph::Graph &graph) {
    const Anchor anchor{&graph, kWholeGraph};
    return store.obtain<ControlRegionTree>(controlRegionKind(), anchor);
}

std::string toString(const ControlRegionTree &tree) {
    const std::size_t count = tree.order.empty() ? 0 : tree.order.size() - 1;
    return std::format("{} control region(s) in the body", count);
}

} // namespace camel::facts
