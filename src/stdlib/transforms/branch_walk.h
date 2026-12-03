// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The regions a branch's arms live in, and the branch itself, written before a walk reaches it.
 *
 * A branch's arms are regions of the same graph, and a region is a property of the graph rather
 * than of a node: the value an arm yields is the region's result, not an input of the `Brch`, so a
 * walk that copies node by node does not reach the arms through the graph's edges
 * (`docs/design/program-transforms/README.cn.md` 4.1). The arms are therefore made first, one
 * region per region of the body, and the branch is begun there; the walk writes each arm's nodes
 * into its region as it copies them, and the close happens after, when every arm has yielded.
 *
 * How a branch is written -- begin it, add one region per arm in arm order, close it -- is
 * `camel/runtime/branch_draft.h`, and it stays there. What this type answers is the two things a
 * walk would otherwise answer for itself: which region of the copy is which arm, and which branch
 * is which `Brch`. Both walks that lift a body with branches read it (the walk every rule set
 * shares, and the forward lift's own), so neither keeps a second table of those two.
 */

#pragma once

#include "camel/runtime/branch_draft.h"
#include "camel/runtime/graph.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::transforms {

/// The regions of one branch's arms, and the branch itself, in the draft being written.
///
/// One instance per member being written: the handles are the branch's states, and a handle that
/// outlives its walk is a handle nobody closed.
template <class Draft> class BranchRegions {
  public:
    using Handle = camel::runtime::BranchHandle<Draft>;

    explicit BranchRegions(Draft &draft) : draft_(draft) {}

    /// One region of the copy per region of `source`, and one branch begun per `Brch`.
    ///
    /// `lifted` is filled with the copy's region of every source region; region 0 is the graph
    /// itself and is the caller's `member`. An arm region is opened on its branch (`addArm`, which
    /// numbers the arms in the order they are opened), any other region is a copy of the source's
    /// kind, parent, owner and number. An arm's place among its branch's arms is the arm number the
    /// source gave it (`GCRegion::index`), not the order its region happens to stand in the graph:
    /// the condition selects an arm by that number, so a copy that numbers them in region order
    /// answers another arm than the one written. `onBegin`, when given, is told each branch's node
    /// once, before the walk, so a caller can record what it decides about a branch without
    /// scanning the graph a second time. A `Brch` met twice is one branch with one handle: a second
    /// handle would be begun and closed by nobody.
    void openRegions(
        const camel::runtime::GCGraph &source, std::vector<uint32_t> &lifted,
        const std::function<void(camel::runtime::gc_node_ref_t, const camel::runtime::GCNode &)>
            &onBegin = {}) {
        lifted.assign(
            source.regionCount() > 0 ? static_cast<size_t>(source.regionCount()) : 1,
            static_cast<uint32_t>(0));
        // Every region that is not an arm first: a branch node lives in one of them, so this pass
        // begins every branch, and the arms of a branch are added once its branch is begun -- the
        // arms of a branch that is itself inside an arm are added in a later round.
        openIn(source, 0, 0, onBegin);
        std::vector<uint32_t> pending;
        for (uint32_t r = 1; r < source.regionCount(); ++r) {
            const camel::runtime::GCRegion *from = source.region(r);
            if (from == nullptr) {
                continue;
            }
            if (from->kind == camel::runtime::GCRegionKind::Arm) {
                pending.push_back(r);
                continue;
            }
            const uint32_t parent = from->parent < lifted.size() ? lifted[from->parent] : 0;
            lifted[r] = draft_.addRegion(
                from->kind, parent, camel::runtime::kInvalidNodeRef, from->index);
            openIn(source, r, lifted[r], onBegin);
        }
        while (!pending.empty()) {
            // The arms whose branch is begun, grouped by branch and in the order the source
            // numbered them; the rest wait for the round that opens the region holding their
            // branch.
            std::unordered_map<camel::runtime::gc_node_ref_t, std::vector<uint32_t>> byBranch;
            std::vector<uint32_t> waiting;
            for (const uint32_t r : pending) {
                const camel::runtime::GCRegion *from = source.region(r);
                if (from == nullptr || branchOf(from->owner) == nullptr) {
                    waiting.push_back(r);
                    continue;
                }
                byBranch[from->owner].push_back(r);
            }
            for (auto &entry : byBranch) {
                Handle *branch = branchOf(entry.first);
                std::vector<uint32_t> &regions = entry.second;
                std::sort(
                    regions.begin(), regions.end(), [&source](uint32_t a, uint32_t b) {
                        const camel::runtime::GCRegion *left  = source.region(a);
                        const camel::runtime::GCRegion *right = source.region(b);
                        return (left != nullptr ? left->index : 0) <
                               (right != nullptr ? right->index : 0);
                    });
                for (const uint32_t r : regions) {
                    const camel::runtime::GCRegion *from = source.region(r);
                    const uint32_t parent =
                        from->parent < lifted.size() ? lifted[from->parent] : 0;
                    lifted[r] = branch->addArm(parent);
                    openIn(source, r, lifted[r], onBegin);
                }
            }
            GUARD(
                waiting.size() < pending.size(),
                "an arm region whose branch is not a branch of this graph");
            pending = std::move(waiting);
        }
    }

    /// The branch `brch` is, or nullptr when the copy has no branch for it.
    Handle *branchOf(camel::runtime::gc_node_ref_t brch) {
        const auto at = branches_.find(brch);
        return at == branches_.end() ? nullptr : &at->second;
    }

    /// Every branch that was begun and neither closed nor given up. A caller that is throwing the
    /// whole draft away (a refusal path) ends them as discarded, because a draft that holds a
    /// branch begun and never ended is refused when it is encoded (`finishedBranches`). A caller
    /// that closed every branch before this reaches it leaves nothing to do.
    void discardAll() {
        for (auto &entry : branches_) {
            if (entry.second.state() == camel::runtime::BranchState::Open) {
                entry.second.discard();
            }
        }
    }

    /// How many branches the copy has: the reading a caller prints when it says what it built.
    size_t count() const { return branches_.size(); }

    /// How many branches are begun and not yet closed or given up. A walk that reaches its exit
    /// with any of them open stopped somewhere before a close, and says so rather than encoding a
    /// draft that holds a `Brch` whose arms were never named.
    size_t openCount() const {
        size_t open = 0;
        for (const auto &entry : branches_) {
            if (entry.second.state() == camel::runtime::BranchState::Open) {
                ++open;
            }
        }
        return open;
    }

  private:
    /// The branches one region of `source` holds, begun with the insert region set to the copy's
    /// region so that a draft that places a node by the insertion point places it there.
    void openIn(
        const camel::runtime::GCGraph &source, uint32_t sourceRegion, uint32_t liftedIn,
        const std::function<void(camel::runtime::gc_node_ref_t, const camel::runtime::GCNode &)>
            &onBegin) {
        draft_.setInsertRegion(liftedIn);
        for (camel::runtime::gc_node_ref_t ref = 0; ref < source.nodeCount(); ++ref) {
            const camel::runtime::GCNode *node = source.node(ref);
            if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Brch ||
                source.nodeRegion(ref) != sourceRegion) {
                continue;
            }
            if (branches_.contains(ref)) {
                continue;
            }
            auto branch = camel::runtime::beginBranch(draft_);
            branches_.try_emplace(ref, std::move(branch));
            if (onBegin) {
                onBegin(ref, *node);
            }
        }
        draft_.setInsertRegion(0);
    }

    Draft &draft_;
    std::unordered_map<camel::runtime::gc_node_ref_t, Handle> branches_;
};

} // namespace camel::transforms