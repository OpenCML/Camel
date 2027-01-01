// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Bounded wait analysis over order and sync paths, preserving branch boundaries. */

#include "camel/runtime/control.h"
#include "camel/graph/graph_view.h"

#include <algorithm>
#include <unordered_set>
#include <vector>

namespace camel::runtime {
namespace {

bool isBoundary(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    const auto *h = draft.header(id);
    return !h || h->kind == GCNodeKind::Pick;
}

bool waitPath(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t predecessor,
    gc_node_ref_t user, size_t &maxWork) {
    const auto &draft = transaction.graph();
    if (predecessor == user || isBoundary(transaction, predecessor) || isBoundary(transaction, user)) {
        return false;
    }
    std::vector<gc_node_ref_t> work{user};
    std::unordered_set<gc_node_ref_t> seen;
    while (!work.empty() && maxWork) {
        const auto node = work.back();
        work.pop_back();
        if (!seen.insert(node).second || isBoundary(transaction, node)) {
            continue;
        }
        for (auto group :
             {draft.view().predecessors(node, camel::graph::EdgeKind::Sync),
              draft.view().predecessors(node, camel::graph::EdgeKind::Order)}) {
            for (auto input : group) {
                if (!maxWork) {
                    return false;
                }
                --maxWork;
                if (input == predecessor) {
                    return true;
                }
                work.push_back(input);
            }
        }
    }
    return false;
}

} // namespace

bool hasWaitPath(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t predecessor,
    gc_node_ref_t user, size_t maxWork) {
    return waitPath(transaction, predecessor, user, maxWork);
}

std::vector<gc_node_ref_t> waitFrontier(
    const camel::runtime::GraphTransaction &transaction, std::span<const gc_node_ref_t> inputs,
    size_t maxWork) {
    std::vector<gc_node_ref_t> roots;
    std::unordered_set<gc_node_ref_t> unique;
    for (auto input : inputs) {
        if (unique.insert(input).second) {
            roots.push_back(input);
        }
    }
    std::vector<bool> removed(roots.size(), false);
    for (size_t i = 0; i < roots.size() && maxWork; ++i) {
        for (size_t j = 0; j < roots.size() && maxWork; ++j) {
            if (i == j || removed[j]) {
                continue;
            }
            --maxWork; // bound pair probes as well as the edges they inspect
            if (waitPath(transaction, roots[i], roots[j], maxWork)) {
                removed[i] = true;
                break;
            }
        }
    }
    std::vector<gc_node_ref_t> keep;
    for (size_t i = 0; i < roots.size(); ++i) {
        if (!removed[i]) {
            keep.push_back(roots[i]);
        }
    }
    return keep;
}

bool appendWait(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t predecessor, gc_node_ref_t user,
    size_t maxWork) {
    auto &draft = transaction.edit();
    if (predecessor == user) {
        return false;
    }
    const auto waits = [&](gc_node_ref_t node) {
        const auto syncPreds  = draft.view().predecessors(user, camel::graph::EdgeKind::Sync);
        const auto orderPreds = draft.view().predecessors(user, camel::graph::EdgeKind::Order);
        return std::ranges::find(syncPreds, node) != syncPreds.end() ||
               std::ranges::find(orderPreds, node) != orderPreds.end();
    };
    if (waits(predecessor)) {
        return false;
    }
    const auto *h = draft.header(user);
    // A direct value input already orders ordinary users after its producer. Calls are
    // excluded: the inliner intentionally adds explicit argument ordering just before it
    // removes the call and may discard an unused argument. That edge must reach the body.
    const auto *source = draft.header(predecessor);
    // Nothing runs a port: a value that is a region's port is there before any node of the region
    // reads it, so waiting for one orders nothing (`reduceControlDependencies` drops such edges for
    // the same reason). The edge is not written either, because the node that waits may stand in
    // another region than the one whose port it would name -- a gate bypassed inside a repetition's
    // body hands its wait to its readers, and one of them can be outside the body.
    if (h && source && source->kind == GCNodeKind::Port && h->kind != GCNodeKind::Gate) {
        return false;
    }
    if (h && source && source->kind != GCNodeKind::Pick && h->kind != GCNodeKind::Loop &&
        h->kind != GCNodeKind::Func && h->kind != GCNodeKind::Call &&
        !isBoundary(transaction, user) &&
        (h->kind != GCNodeKind::Gate ||
         !draft.view().predecessors(user, camel::graph::EdgeKind::Sync).empty())) {
        for (auto inputs : {draft.normInputsOf(user), draft.withInputsOf(user)}) {
            for (auto input : inputs) {
                if (!maxWork) {
                    break;
                }
                --maxWork;
                if (input == predecessor) {
                    return false;
                }
            }
        }
    }
    if (hasWaitPath(transaction, predecessor, user, maxWork)) {
        return false;
    }
    return draft.appendWait(user, predecessor);
}

namespace {

/// Which edges a reduction reads as ordering, and which of them it may drop. An edge A -> C goes
/// away when a path of at least two edges that order already orders the two ends inside the region
/// that holds the edge, which is what "when both run the predecessor runs first" makes redundant.
enum class OrderingReading {
    /// `std::cxx::order` on a graph a pass still rewrites: order edges are the candidates, and the
    /// proof walks order edges and sync edges -- the two kinds that order without passing "used"
    /// (docs/design/evaluation/evaluation.cn.md 2). Data and control edges stay out of the proof: a
    /// pass may
    /// still rewrite them, so an order edge they would cover is the conservative answer while they
    /// are there.
    Pass,
    /// A document, compared by the order a program keeps: order edges and sync links are the
    /// candidates, and the proof walks every kind that orders (data, sync, order, control). A chain
    /// link a data path already reaches says nothing more about the order (
    /// docs/design/testing/checking.cn.md 9).
    Document,
};

size_t reduceOrderingEdges(
    camel::runtime::GraphTransaction &transaction, size_t maxWork, OrderingReading reading) {
    auto &draft = transaction.edit();
    if (!maxWork) {
        return 0;
    }
    const bool readsEveryKind = reading == OrderingReading::Document;
    const size_t slots        = draft.nodeSlotCount();
    std::vector<size_t> seen(slots, 0);
    size_t removed = 0;
    size_t epoch   = 0;
    for (gc_node_ref_t user = 0; user < slots && maxWork; ++user) {
        // The view answers a fresh list, so the copy the storage form needed is not made here.
        const std::vector<gc_node_ref_t> order =
            draft.view().predecessors(user, camel::graph::EdgeKind::Order);
        const std::vector<gc_node_ref_t> sync =
            draft.view().predecessors(user, camel::graph::EdgeKind::Sync);
        const bool considerSync = readsEveryKind && !sync.empty();
        if (order.empty() && !considerSync) {
            continue;
        }
        // A graph a pass edits reads a node that two order edges meet in: with one such edge the
        // proof would be a longer path of order edges, which the pass leaves to the document
        // reading. A document also reads a single edge, because the path that implies it may be a
        // data path rather than another ordering edge.
        if (!readsEveryKind && order.size() < 2) {
            continue;
        }
        const uint32_t region = draft.nodeRegion(user);
        const auto implied    = [&](gc_node_ref_t predecessor) {
            ++epoch;
            // Breadth first, so the direct edge is the first level: the walk has proven a longer
            // path only when it reaches `user` at depth two or more.
            bool proven  = false;
            size_t depth = 0;
            std::vector<gc_node_ref_t> level{predecessor};
            seen[predecessor] = epoch;
            while (!level.empty() && !proven && maxWork) {
                ++depth;
                std::vector<gc_node_ref_t> next;
                const auto walk = [&](std::span<const gc_node_ref_t> users) {
                    for (gc_node_ref_t to : users) {
                        if (!maxWork || proven) {
                            return;
                        }
                        --maxWork;
                        if (to == user) {
                            // The direct edge is level one and proves nothing. The pass's
                            // reading stops this node's list there, which is where its screen
                            // left the walk; the document's reading has a kind per list to
                            // walk, so it goes on with the list it has.
                            proven = depth >= 2;
                            if (!readsEveryKind || proven) {
                                return;
                            }
                            continue;
                        }
                        if (seen[to] == epoch || !draft.header(to) ||
                            draft.nodeRegion(to) != region) {
                            continue;
                        }
                        seen[to] = epoch;
                        next.push_back(to);
                    }
                };
                for (gc_node_ref_t from : level) {
                    walk(draft.orderUsersOf(from));
                    walk(draft.syncUsersOf(from));
                    if (readsEveryKind) {
                        walk(draft.normUsersOf(from));
                        walk(draft.withUsersOf(from));
                    }
                    if (proven || !maxWork) {
                        break;
                    }
                }
                level = std::move(next);
            }
            return proven;
        };
        std::vector<gc_node_ref_t> orderKeep;
        for (gc_node_ref_t predecessor : order) {
            if (implied(predecessor)) {
                ++removed;
                continue;
            }
            orderKeep.push_back(predecessor);
        }
        std::vector<gc_node_ref_t> syncKeep;
        if (considerSync) {
            const gc_node_ref_t chainPrev = draft.chainPrevOf(user);
            for (gc_node_ref_t predecessor : sync) {
                // The recorded chain predecessor is graph content, not an edge another path can
                // imply away: keep it even when the pass would drop the other edge as redundant.
                if (implied(predecessor) && predecessor != chainPrev) {
                    ++removed;
                    continue;
                }
                syncKeep.push_back(predecessor);
            }
        }
        if (orderKeep.size() != order.size()) {
            draft.setOrderInputs(user, orderKeep);
        }
        if (considerSync && syncKeep.size() != sync.size()) {
            draft.setSyncInputs(user, syncKeep);
        }
    }
    return removed;
}

} // namespace

/// Names the transaction, not the draft, for the same reason the rest of this family does. It still
/// reads control waits: the question of whether a pass may stop making them at all (edges 2a) is
/// undecided, and until it is, a reduction that ignored them would be answering a question about a
/// graph the compiler does not build.
size_t reduceOrderDependencies(camel::runtime::GraphTransaction &transaction, size_t maxWork) {
    return reduceOrderingEdges(transaction, maxWork, OrderingReading::Pass);
}

size_t reduceDocumentOrdering(camel::runtime::GraphTransaction &transaction, size_t maxWork) {
    return reduceOrderingEdges(transaction, maxWork, OrderingReading::Document);
}

} // namespace camel::runtime

