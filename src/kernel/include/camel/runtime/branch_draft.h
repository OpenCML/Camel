// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One branch, written in three steps: begin it, add its arms, close it.
 *
 * A branch is one object made of two nodes that name each other: the `Brch` and the `Join` it
 * names. A draft that holds one of them and not the other holds something that is legal to store
 * and not a branch; the rules that make the pair a branch (`GCBrchBody`, `GCJoinBody`, the arms'
 * regions and the values they yield) were written out by hand at every site that made one -- eight
 * of them, in seven files, each stating the same five steps and each counting the others wrong.
 *
 * The steps are:
 *
 *   BranchScope<Draft> branch(draft);              // begin: the pair exists, no arm is named yet
 *   const uint32_t arm = branch.addArm(outer);     // one call per arm, in arm order
 *   ...write the arm's region, then: branch.setArmResult(arm, result);
 *   const gc_node_ref_t join = branch.finishBranch(joinType, condition);
 *
 * The arm count and the join's type are checked at the close and not at the beginning, because
 * only then are they known: a front end that makes a branch before its arms are typed starts it
 * early and adds the arms as it writes them. Nothing here needs an exception for that.
 *
 * `finishBranch` is the only exit. A scope that is destroyed without it aborts with the two node
 * ids it left open: a half branch is not a state a draft may be handed on in, and a silent one is
 * worse than a stopped program -- an unfinished branch that is committed computes something else.
 * (`setBrchJoin`, which can still move a `Brch` to another `Join` after the fact, stays for the one
 * fixture that builds a deliberately inconsistent draft to test the encoder.)
 */

#pragma once

#include "camel/core/type.h"
#include "camel/runtime/draft.h"
#include "camel/utils/assert.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <format>
#include <source_location>
#include <span>
#include <vector>

namespace camel::runtime {

namespace branch_draft_detail {

template <class Draft> DraftNodeInit snapshotOf(const Draft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    DraftNodeInit init;
    init.dataIndex    = header->dataIndex;
    init.dataType     = header->dataType;
    init.kind         = header->kind;
    init.runtimeFlags = header->runtimeFlags;
    init.origin       = header->origin;
    init.permissions  = header->permissions;
    init.attrs        = header->attrs;
    init.region       = header->region;
    init.name         = header->name;
    init.payload      = draft.payloadOf(id);
    init.normInputs   = draft.normInputsOf(id);
    init.withInputs   = draft.withInputsOf(id);
    init.ctrlInputs   = draft.ctrlInputsOf(id);
    init.orderInputs  = draft.orderInputsOf(id);
    init.syncInputs   = draft.syncInputsOf(id);
    return init;
}

} // namespace branch_draft_detail

/// The scope's number in this process, so a report from a destructor can say which branch was left
/// open as well as which two nodes it left; the other half of that answer is where it was begun.
inline uint64_t nextBranchOrdinal() {
    static std::atomic<uint64_t> next{0};
    return next.fetch_add(1, std::memory_order_relaxed);
}

/// The ports of a region already made: one `Port` node per type, in that order, and the region's
/// port list. The caller writes what the region's condition is and what it yields.
///
/// This is the other half of the editing primitive the kernel owes the libraries: the transpose of
/// a loop and the reverse pass of autodiff both state the condition region of a counting loop, and
/// today one of them reaches into the other's header for it.
template <class Draft, class Types>
std::vector<gc_node_ref_t> addRegionPorts(Draft &draft, uint32_t region, const Types &stateTypes) {
    std::vector<gc_node_ref_t> ports;
    ports.reserve(static_cast<size_t>(std::distance(std::begin(stateTypes), std::end(stateTypes))));
    for (camel::core::type::Type *type : stateTypes) {
        ports.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
    }
    draft.setRegionPorts(region, ports);
    return ports;
}

/// A branch being written: its `Brch`, the `Join` it names, and the arms written so far.
///
/// One scope is one branch and one branch only: it holds two node ids of a draft, so two copies of
/// it would be two destructors for one pair -- a `finishBranch` that closed the pair would be
/// followed by a scope reporting it as unfinished, or worse, writing the body a second time. The
/// copy and the move are deleted for that reason, not for style.
template <class Draft> class BranchScope {
public:
    /// Begins a branch. `join` names a `Join` already in the draft (a rewrite that keeps the node
    /// and names the branch later); invalid begins one. `location` is where the branch was begun,
    /// kept so that a branch that is never closed can name the site as well as the nodes.
    explicit BranchScope(
        Draft &draft, gc_node_ref_t join           = kInvalidNodeRef,
        const std::source_location location        = std::source_location::current())
        : draft_(draft),
          join_(join != kInvalidNodeRef ? join : draft.addJoinNode(nullptr, kInvalidNodeRef, 0)),
          brch_(draft.addBrchNode(camel::core::type::Type::Int64(), join_, 0)),
          ordinal_(nextBranchOrdinal()),
          location_(location) {}

    BranchScope(const BranchScope &)            = delete;
    BranchScope(BranchScope &&)                 = delete;
    BranchScope &operator=(const BranchScope &) = delete;
    BranchScope &operator=(BranchScope &&)      = delete;

    ~BranchScope() {
        GUARD(
            finished_,
            std::format(
                "A branch was begun and never closed (BranchScope::finishBranch): scope #{} begun "
                "at {}:{} left the Brch {} and the Join {} in the draft as a pair that is not a "
                "branch.",
                ordinal_,
                location_.file_name(),
                location_.line(),
                brch_,
                join_));
    }

    /// The `Brch` of the pair: the arms belong to it, and its condition is wired at the close.
    gc_node_ref_t brch() const { return brch_; }
    /// The `Join` of the pair: what the arms' results land in.
    gc_node_ref_t join() const { return join_; }

    /// Opens the next arm's region in `outer`, in arm order, and returns it: the caller writes the
    /// arm's nodes into it and hands back what the arm yields with `setArmResult`.
    uint32_t addArm(uint32_t outer) {
        GUARD(
            !finished_,
            std::format(
                "addArm after finishBranch on the same branch (scope #{}, Brch {}, Join {}).",
                ordinal_,
                brch_,
                join_));
        const uint32_t index  = static_cast<uint32_t>(armRegions_.size());
        const uint32_t region = draft_.addRegion(GCRegionKind::Arm, outer, brch_, index);
        armRegions_.push_back(region);
        return region;
    }

    /// What the arm whose region is `arm` yields.
    void setArmResult(uint32_t arm, gc_node_ref_t result) {
        GUARD(
            !finished_,
            std::format(
                "setArmResult after finishBranch on the same branch (scope #{}, Brch {}, Join {}).",
                ordinal_,
                brch_,
                join_));
        for (size_t at = 0; at < armRegions_.size(); ++at) {
            if (armRegions_[at] == arm) {
                if (armResults_.size() <= at) {
                    armResults_.resize(at + 1, kInvalidNodeRef);
                }
                armResults_[at] = result;
                return;
            }
        }
        GUARD(
            false,
            std::format(
                "setArmResult names region {}, which is not an arm of this branch (scope #{}, Brch "
                "{}).",
                arm,
                ordinal_,
                brch_));
    }

    /// Gives the branch up: for a caller that is abandoning the whole draft, which is what a
    /// refusal path does -- it answers "no" and the graph it was writing is dropped, so there is no
    /// branch to finish and nothing to hand anywhere. The pair stays in the draft unpaired; a draft
    /// that holds one must not be committed, and the commit-time check refuses it. That check is
    /// what keeps this from being a quiet way out: `discard` is the sentence "this draft is dead",
    /// not "this branch is optional".
    void discard() {
        GUARD(
            !finished_,
            std::format(
                "discard after finishBranch on the same branch (scope #{}, Brch {}, Join {}).",
                ordinal_,
                brch_,
                join_));
        finished_  = true;
        discarded_ = true;
    }
    /// Whether the branch was given up rather than closed (a refusal path, see `discard`).
    bool discarded() const { return discarded_; }

    /// The only close: names the pair, writes the arms' results into the `Join`, and returns it.
    /// `joinType` is what the arms write (the caller synthesises it when it is not the source
    /// value's); `condition` is what chooses the arm, wired into the `Brch` only when it is named.
    gc_node_ref_t finishBranch(
        camel::core::type::Type *joinType, gc_node_ref_t condition = kInvalidNodeRef) {
        GUARD(!finished_, "finishBranch called twice on the same branch.");
        GUARD(joinType != nullptr, "finishBranch without a type for the Join.");
        GUARD(!armRegions_.empty(), "finishBranch on a branch with no arm: armCount == 0.");
        GUARD(
            armResults_.size() == armRegions_.size(),
            std::format(
                "finishBranch on a branch with an arm whose result was never set: {} arms, {} "
                "results.",
                armRegions_.size(),
                armResults_.size()));
        for (gc_node_ref_t result : armResults_) {
            GUARD(
                result != kInvalidNodeRef,
                "finishBranch on a branch with an arm that yields nothing.");
        }

        const gc_cnt_t armCount = static_cast<gc_cnt_t>(armRegions_.size());
        // The `Brch` names the `Join` and the number of arms: the two are written together, so a
        // reader of either sees one branch.
        const GCBrchBody brchBody{.join = join_, .armCount = armCount};
        DraftNodeInit brchInit = branch_draft_detail::snapshotOf(draft_, brch_);
        brchInit.payload       = std::span<const std::byte>(
            reinterpret_cast<const std::byte *>(&brchBody), sizeof(brchBody));
        const std::array<gc_node_ref_t, 1> conditionInput{condition};
        if (condition != kInvalidNodeRef) {
            brchInit.normInputs =
                std::span<const gc_node_ref_t>(conditionInput.data(), conditionInput.size());
        }
        draft_.rewriteNode(brch_, brchInit);

        // The `Join` is the type the arms write, names the `Brch`, and takes their results. A
        // `Join` begun without a type has no value slot yet, and a type without a slot is a node
        // whose value the runtime cannot carry: the slot is taken here, with the type, before the
        // rewrite that states both. (`setNodeDataType` alone is not enough -- it writes the header
        // and leaves the node with no slot.)
        const GCJoinBody joinBody{.brch = brch_, .armCount = armCount};
        DraftNodeInit joinInit = branch_draft_detail::snapshotOf(draft_, join_);
        // A `Join` begun on a node the caller already holds (a rewrite that reuses the node the
        // branch's value was going to be written into) is that node only in id: the close is what
        // makes it a `Join`, so the kind is written here and not taken from the snapshot.
        joinInit.kind = GCNodeKind::Join;
        if (joinInit.dataIndex == 0 && joinType != nullptr) {
            joinInit.dataIndex = draft_.allocateRuntimeSlot(joinType);
        }
        joinInit.dataType = joinType;
        joinInit.payload  = std::span<const std::byte>(
            reinterpret_cast<const std::byte *>(&joinBody), sizeof(joinBody));
        const std::array<gc_node_ref_t, 1> joinInput{brch_};
        joinInit.normInputs = std::span<const gc_node_ref_t>(joinInput.data(), joinInput.size());
        joinInit.withInputs = armResults_;
        draft_.rewriteNode(join_, joinInit);

        finished_ = true;
        return join_;
    }

private:
    Draft &draft_;
    gc_node_ref_t join_;
    gc_node_ref_t brch_;
    std::vector<uint32_t> armRegions_;
    std::vector<gc_node_ref_t> armResults_;
    uint64_t ordinal_;
    std::source_location location_;
    bool finished_  = false;
    bool discarded_ = false;
};

} // namespace camel::runtime