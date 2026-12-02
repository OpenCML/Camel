// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One branch, written in three steps: begin it, add its arms, close it.
 *
 * A branch is one node, the `Brch`: it owns the regions of its arms, its inputs are the selector
 * (and, for a `match`, the values the cases compare with) and the value each arm hands on, and its
 * value is the value of the arm taken. A draft that holds a `Brch` whose arms were never named or
 * whose inputs were never written holds something that is legal to store and not a branch; the
 * rules that make it a branch (`GCBrchBody`, the arms' regions and the values they yield) were
 * written out by hand at every site that made one, each stating the same steps and each counting
 * the others wrong.
 *
 * The steps are:
 *
 *   BranchScope<Draft> branch(draft);              // begin: the node exists, no arm is named yet
 *   const uint32_t arm = branch.addArm(outer);     // one call per arm, in arm order
 *   ...write the arm's region, then: branch.setArmResult(arm, result);
 *   const gc_node_ref_t value = branch.finishBranch(valueType, condition);
 *
 * The arm count and the branch's type are checked at the close and not at the beginning, because
 * only then are they known: a front end that makes a branch before its arms are typed starts it
 * early and adds the arms as it writes them. Nothing here needs an exception for that.
 *
 * `finishBranch` consumes the branch: a branch has one closing, and the handle that holds it is
 * move-only so that "who closes it" has one answer. The two endings are `finishBranch` and
 * `discard`; there is no third. `discard` is for a caller that is throwing the whole draft away (a
 * refusal path), not for skipping a branch: a draft that holds a branch begun and neither closed
 * nor discarded is refused when it is encoded (see `finishedBranches`), which is the check that
 * keeps a half branch from reaching a graph.
 *
 * `beginBranch(draft, existing)` exists for one shape and one only: a rewrite where the node that
 * is to become the branch has to exist before the branch is written, because a consumer of its
 * value is copied first (stdlib/transforms/rule_expand.cpp, the defunctionalizer). The node is the
 * one the caller already holds; the close makes it the branch and still checks the type, the
 * condition and the arm count.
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
#include <type_traits>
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

/// The branch's number in this process, so a report can say which branch was left open as well as
/// which two nodes it left; the other half of that answer is where it was begun.
inline uint64_t nextBranchOrdinal() {
    static std::atomic<uint64_t> next{0};
    return next.fetch_add(1, std::memory_order_relaxed);
}

/// The ports of a region already made: one `Port` node per type, in that order, and the region's
/// port list. The caller writes what the region's condition is and what it yields.
///

enum class BranchState : uint8_t { Open, Finished, Discarded };

/// One branch's state, moved where it has to live: onto the stack (in a `BranchScope`), or into a
/// map for a rewrite whose begin and close are at different points of a walk.
///
/// It is move-only. A copy would be a second claim on one pair of nodes -- two closings, or a
/// closing followed by a "never closed" report -- so the copy is deleted and the move is the only
/// way to give the branch to someone else. A handle that is destroyed while still open aborts: a
/// handle that silently disappears is the third ending this does not have.
template <class Draft> class BranchHandle {
  public:
    BranchHandle(BranchHandle &&other) noexcept
        : draft_(other.draft_), brch_(other.brch_), armRegions_(std::move(other.armRegions_)),
          armResults_(std::move(other.armResults_)), ordinal_(other.ordinal_),
          location_(other.location_), state_(other.state_) {
        // A moved-from handle owns no branch: the node is the receiver's claim now, so the source
        // must not report "never closed" when it dies. `Discarded` is the only state that says
        // "this handle holds nothing"; a handle that still owns a branch is unchanged by this, and
        // the invariant remains loud for it.
        other.state_ = BranchState::Discarded;
        other.draft_ = nullptr;
    }
    BranchHandle &operator=(BranchHandle &&other) noexcept {
        if (this == &other) {
            return *this;
        }
        // Whatever this handle held is dropped here, and dropping a branch silently is the third
        // ending the primitive does not have: a handle that still owns one is reported instead.
        if (state_ == BranchState::Open) {
            reportOpen(
                "A branch was begun and never closed (finishBranch) or given up (discard), and the "
                "handle was then given another branch, so the draft holds a node that is not a "
                "branch");
        }
        draft_       = other.draft_;
        brch_        = other.brch_;
        armRegions_  = std::move(other.armRegions_);
        armResults_  = std::move(other.armResults_);
        ordinal_     = other.ordinal_;
        location_    = other.location_;
        state_       = other.state_;
        other.state_ = BranchState::Discarded;
        other.draft_ = nullptr;
        return *this;
    }
    BranchHandle(const BranchHandle &)            = delete;
    BranchHandle &operator=(const BranchHandle &) = delete;

    ~BranchHandle() {
        if (state_ != BranchState::Open) {
            return;
        }
        reportOpen(
            "A branch was begun and never closed (finishBranch) or given up (discard): the handle "
            "died with the branch open, so the draft holds a node that is not a branch");
    }

    /// The `Brch`: the arms belong to it, its condition is wired at the close, and its value is
    /// the value of the arm taken.
    gc_node_ref_t brch() const { return brch_; }
    BranchState state() const { return state_; }

    /// Opens the next arm's region in `outer`, in arm order, and returns it: the caller writes the
    /// arm's nodes into it and hands back what the arm yields with `setArmResult`.
    uint32_t addArm(uint32_t outer) {
        requireOpen("addArm");
        const uint32_t region = draft_->addRegion(
            GCRegionKind::Arm,
            outer,
            brch_,
            static_cast<uint32_t>(armRegions_.size()));
        recordArm(region);
        return region;
    }

    /// What the arm whose region is `arm` yields.
    void setArmResult(uint32_t arm, gc_node_ref_t result) {
        requireOpen("setArmResult");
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

    /// The only close: writes the arm count, the selector and the arms' results into the `Brch`
    /// and returns it. `valueType` is what the arms write (the caller synthesises it when it is not
    /// the source value's); `condition` is what chooses the arm. Consumes the handle: after this
    /// it is neither open nor usable.
    gc_node_ref_t finishBranch(camel::core::type::Type *valueType, gc_node_ref_t condition) {
        requireOpen("finishBranch");
        GUARD(valueType != nullptr, "finishBranch without a type for the branch.");
        GUARD(condition != kInvalidNodeRef, "finishBranch without a condition.");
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

        DraftNodeInit init = branch_draft_detail::snapshotOf(*draft_, brch_);
        // A branch begun on a node the caller already holds (a rewrite that reuses the node the
        // branch's value was going to be written into) is that node only in id: the close is what
        // makes it a `Brch`, so the kind and the payload are written here and not taken from the
        // snapshot.
        init.kind = GCNodeKind::Brch;
        GCBrchBody body;
        body.armCount = static_cast<gc_cnt_t>(armRegions_.size());
        if (init.payload.size() >= sizeof(GCBrchBody) && snapshotWasBranch_) {
            body.choiceSlot =
                reinterpret_cast<const GCBrchBody *>(init.payload.data())->choiceSlot;
        } else {
            body.choiceSlot = draft_->allocateRuntimeSlot(camel::core::type::Type::Int64());
        }
        init.payload = std::span<const std::byte>(
            reinterpret_cast<const std::byte *>(&body),
            sizeof(body));
        // A node begun without a type has no value slot yet, and a type without a slot is a node
        // whose value the runtime cannot carry: the slot is taken here, with the type, before the
        // rewrite that states both. (`setNodeDataType` alone is not enough -- it writes the header
        // and leaves the node with no slot;
        // `src/kernel/runtime/draft_construct.cpp#GraphDraft::setNodeDataType`.)
        if (init.dataIndex == 0) {
            init.dataIndex = draft_->allocateRuntimeSlot(valueType);
        }
        init.dataType = valueType;
        // The selector, then the value each arm hands on.
        std::vector<gc_node_ref_t> normInputs;
        normInputs.reserve(1 + armResults_.size());
        normInputs.push_back(condition);
        normInputs.insert(normInputs.end(), armResults_.begin(), armResults_.end());
        init.normInputs = normInputs;
        draft_->rewriteNode(brch_, init);
        // The value each arm hands the branch is the result of that arm's region: the branch reads
        // it as an input and the region says it as its result, and the close writes both, so the
        // two cannot name different nodes.
        for (size_t at = 0; at < armRegions_.size(); ++at) {
            draft_->setRegionResult(armRegions_[at], armResults_[at]);
        }

        // The property the encoder asks for: a branch was written by a close, not by someone
        // reaching into the draft. `finishedBranches` is what it reads.
        draft_->noteFinishedBranch(brch_);
        state_ = BranchState::Finished;
        return brch_;
    }

    /// Gives the branch up. Its one legal use: the caller is abandoning the whole draft, which is
    /// what a refusal path does -- it answers "no" and the graph it was writing is dropped, so
    /// there is no branch to finish and nothing to hand anywhere. It is not "skip this branch":
    /// the node stays in the draft unwritten, and a draft that holds one is refused when encoded,
    /// so `discard` is the sentence "this draft is dead", never "this branch is optional".
    void discard() {
        requireOpen("discard");
        state_ = BranchState::Discarded;
        // The encoder asks a begun branch to be one of the two endings; this is the second, so it
        // is recorded here as the close records the first.
        draft_->noteDiscardedBranch(brch_);
    }

  private:
    /// The one arm bookkeeping both ways in go through: the arm's place is its order here, and the
    /// close reads the count from this one list.
    void recordArm(uint32_t region) {
        for (uint32_t known : armRegions_) {
            GUARD(
                known != region,
                std::format(
                    "the same region {} is registered as two arms of one branch (scope #{}, Brch "
                    "{}).",
                    region,
                    ordinal_,
                    brch_));
        }
        armRegions_.push_back(region);
    }

    template <class D>
    friend BranchHandle<D>
    beginBranch(D &draft, gc_node_ref_t existing, std::source_location location);

    BranchHandle(Draft &draft, gc_node_ref_t existing, uint64_t ordinal, std::source_location location)
        : draft_(&draft),
          brch_(existing != kInvalidNodeRef ? existing : draft.addBrchNode(nullptr, 0)),
          ordinal_(ordinal), location_(location) {
        const auto *header = draft.header(brch_);
        snapshotWasBranch_ = header != nullptr && header->kind == GCNodeKind::Brch;
        // The branch is recorded as begun, so the encoder asks about the branches this primitive
        // made and not about every `Brch` a draft holds: a graph the front end wrote still
        // carries branches of its own, and asking about those here would refuse a graph whose
        // branches were not this primitive's business at all.
        draft_->noteBegunBranch(brch_);
    }

    void requireOpen(const char *what) const {
        GUARD(
            state_ == BranchState::Open,
            std::format(
                "{} on a branch that was already closed: the handle is the closing's only claim, "
                "and it was {} (scope #{}, Brch {}).",
                what,
                state_ == BranchState::Finished ? "finished" : "discarded",
                ordinal_,
                brch_));
    }

    [[noreturn]] void reportOpen(const char *head) const {
        GUARD(
            false,
            std::format(
                "{}: scope #{} begun at {}:{} left the Brch {} in the draft.",
                head,
                ordinal_,
                location_.file_name(),
                location_.line(),
                brch_));
    }

    Draft *draft_;
    gc_node_ref_t brch_;
    std::vector<uint32_t> armRegions_;
    std::vector<gc_node_ref_t> armResults_;
    uint64_t ordinal_;
    std::source_location location_;
    BranchState state_       = BranchState::Open;
    bool snapshotWasBranch_ = false;
};

/// Begins a branch: the `Brch` exists (made now, or `existing` when the node has to exist before
/// its branch), no arm is named yet. Move the handle where it has to live; close it once.
template <class Draft>
BranchHandle<Draft> beginBranch(
    Draft &draft, gc_node_ref_t existing = kInvalidNodeRef,
    const std::source_location location = std::source_location::current()) {
    return BranchHandle<Draft>(draft, existing, nextBranchOrdinal(), location);
}

/// The same three steps, for a branch that lives on the stack for its whole life: a handle that is
/// destroyed open reports it (the handle's destructor is the only place that does).
template <class Draft> class BranchScope {
  public:
    explicit BranchScope(
        Draft &draft, gc_node_ref_t existing = kInvalidNodeRef,
        const std::source_location location = std::source_location::current())
        : handle_(beginBranch(draft, existing, location)) {}

    BranchScope(const BranchScope &)            = delete;
    BranchScope(BranchScope &&)                 = delete;
    BranchScope &operator=(const BranchScope &) = delete;
    BranchScope &operator=(BranchScope &&)      = delete;

    gc_node_ref_t brch() const { return handle_.brch(); }
    uint32_t addArm(uint32_t outer) { return handle_.addArm(outer); }
    void setArmResult(uint32_t arm, gc_node_ref_t result) { handle_.setArmResult(arm, result); }
    gc_node_ref_t finishBranch(camel::core::type::Type *valueType, gc_node_ref_t condition) {
        return handle_.finishBranch(valueType, condition);
    }
    void discard() { handle_.discard(); }

    BranchHandle<std::remove_reference_t<Draft>> handle_;
};

} // namespace camel::runtime
