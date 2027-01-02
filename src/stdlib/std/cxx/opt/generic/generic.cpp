// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Generic optimization passes and the integrated pipeline (algebra lives in algebra.cpp).
 */

#include "generic.h"
#include "camel/core/context/context.h"
#include "camel/facts/chain_place.h"
#include "camel/graph/graph_view.h"

#include "rewrite.h"

#include <atomic>
#include <source_location>
#include <utility>

#include "../inline/engine.h"

#include "camel/passes/opt/constant_bytes.h"
#include "camel/passes/opt/static_access.h"

#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/fill.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/sequence_use.h"
#include "camel/core/subscript_form.h"
#include "camel/core/symbol.h"
#include "camel/core/tags.h"
#include "camel/execute/executor.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/registration.h"
#include "camel/execute/pass/warnings.h"
#include "camel/execute/shaped_operators.h"
#include "camel/runtime/control.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/draft_types.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/program.h"
#include "camel/runtime/stream_constructs.h"

#include <algorithm>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <tuple>
#include <unordered_set>
#include <vector>

using namespace camel::passes::generic;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::isWrittenInPlace;
using camel::runtime::kInvalidNodeRef;
namespace type = camel::core::type;

namespace {

/// The predecessors of `ref` along the named kinds of edge, asked through the graph view: the
/// semantic layer is the one place that enumerates what an edge kind is, so the kinds are named
/// here and not read from the draft's per-kind accessors.
std::vector<gc_node_ref_t> predecessorsAlong(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t ref,
    std::initializer_list<camel::graph::EdgeKind> kinds) {
    std::vector<gc_node_ref_t> found;
    for (const camel::graph::EdgeKind kind : kinds) {
        for (const auto pred : transaction.graph().view().predecessors(ref, kind)) {
            found.push_back(pred);
        }
    }
    return found;
}

/// How many constant branches were left standing because dissolving one would have stranded an
/// effect. Counted, not silent: what keeping the effects costs is read off the log.
///
/// The count belongs to the process, not to a run: `std::opt` is a pass like any other and the same
/// process may run it again (a second program, a second pipeline), and the pass layer has no place
/// to reset a counter at. The log line says so, and does not claim "in this run", which nothing
/// would keep true. Atomic because the pass may be run by more than one thread at a time.
std::atomic<size_t> g_foldsKeptForEffects{0};

/// Records a fold the optimizer refused to keep the effects around it running, and says why.
void keepBranchForEffects(camel::runtime::gc_node_ref_t pick, const char *why) {
    const size_t kept = g_foldsKeptForEffects.fetch_add(1, std::memory_order_relaxed) + 1;
    CAMEL_LOG_INFO_S(
        "Opt",
        "std::opt: kept the constant branch at node {} ({}) -- {} fold(s) kept for effects in this "
        "process so far",
        (unsigned)pick,
        why,
        kept);
}

// ---------------------------------------------------------------- branch regions

/**
 * For every node, the control regions it lies in (the arms of a branch, the parts of a loop and the
 * parts of an EACH around it, sorted). Two nodes may only be merged when they lie in exactly the
 * same ones, so the survivor runs whenever the replaced node would have.
 */
std::vector<std::vector<uint64_t>> armRegions(const camel::runtime::GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    std::vector<std::vector<uint64_t>> regions(draft.nodeSlotCount());
    for (gc_node_ref_t n = 0; n < regions.size(); ++n) {
        if (!draft.alive(n)) {
            continue;
        }
        for (uint32_t r = draft.nodeRegion(n); r != 0; r = draft.region(r).parent) {
            if (camel::runtime::isControlRegionKind(draft.region(r).kind)) {
                regions[n].push_back(r);
            }
        }
        std::ranges::sort(regions[n]);
    }
    return regions;
}

// ---------------------------------------------------------------- fold

/// Operator arguments backed by static slots.
class StaticArgsView final : public ArgsView {
  public:
    StaticArgsView(std::vector<slot_t> slots, std::vector<type::Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    type::TypeCode code(size_t index) const override { return types_[index]->code(); }
    type::Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<type::Type *> types_;
};

/// Whether a fold left no value at all. A lowering applied to the case its tag does not select
/// returns the zero slot (tagged.cpp), and a member the constant does not have reads as one: that
/// is no value of a type that has no null. Materializing it would put a constant where the type
/// promises an object, and a later fold would read the empty slot as that object -- `kind(v)` of
/// a failed `Json!`, in the match arm the tag does not take, read a document at a null pointer.
bool holdsNoValue(slot_t value, type::Type *type) {
    return value == NullSlot && type != nullptr && type::isGCTraced(type->code()) &&
           type::asNullable(type) == nullptr;
}

/**
 * Whether a folded value may be put into the graph as a constant. A value above the pass's
 * `constant_budget` is left as the computation that builds it: not truncated and not refused, so
 * the program means the same and runs the same, only with that computation still in it. A budget
 * of 0 materializes nothing at all, like `growth_budget`'s 0 copying nothing.
 *
 * The question is asked after the operator ran, because its result's size is not known before: a
 * value too large for the budget still costs the one allocation that built it (and, for an
 * operator whose type does not carry the extents, the pass cannot know earlier). What the budget
 * bounds is what the graph keeps, which is what the program would carry and what the export
 * would write; the value itself is dropped here and collected as garbage.
 */
bool fitsConstantBudget(slot_t value, type::Type *type, size_t budget) {
    return camel::passes::opt::constantBytesOf(value, type, budget) < budget;
}

/// Static DATA, seen through GATEs or a merge whose arms all forward the same scalar bits.
/// This proves a value, not permission to discard its producer: replaceNode retains ordering.
/// A shared budget bounds gate walks; nested JOINs are not recursively expanded.
std::optional<std::pair<slot_t, type::Type *>>
staticValueOf(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    size_t budget     = 128;
    const auto ungate = [&](gc_node_ref_t node) {
        while (budget) {
            --budget;
            const auto *h = draft.header(node);
            if (!h || h->kind != GCNodeKind::Gate || draft.normInputsOf(node).size() != 1 ||
                isWrittenInPlace(draft, node)) {
                return node;
            }
            node = draft.normInputsOf(node).front();
        }
        return kInvalidNodeRef;
    };
    const auto dataValue =
        [&](gc_node_ref_t node) -> std::optional<std::pair<slot_t, type::Type *>> {
        const auto *h = draft.header(node);
        if (!h || h->kind != GCNodeKind::Data || h->dataIndex >= 0) {
            return std::nullopt;
        }
        const auto index = static_cast<size_t>(-h->dataIndex);
        if (index >= draft.staticSlots().size() || isWrittenInPlace(draft, node)) {
            return std::nullopt;
        }
        type::Type *ty = draft.staticSlotTypes()[index];
        return std::pair{draft.staticSlots()[index], ty ? ty : h->dataType};
    };
    id            = ungate(id);
    const auto *h = draft.header(id);
    if (!h || !draft.view().isBranchValue(id)) {
        return dataValue(id);
    }
    if (!h->dataType || !type::isPrimitive(h->dataType->code()) ||
        type::isGCTraced(h->dataType->code()) || isWrittenInPlace(draft, id)) {
        return std::nullopt;
    }
    std::optional<std::pair<slot_t, type::Type *>> common;
    for (auto arm : draft.view().armResultsOf(id)) {
        const auto value = dataValue(ungate(arm));
        // Slot equality preserves signed zero and NaN payloads; floating-point == would not.
        if (!value || value->second != h->dataType || (common && *common != *value)) {
            return std::nullopt;
        }
        common = value;
    }
    return common;
}

/// True when `id` can be replaced by another node holding its value: it does not anchor the
/// graph, nothing writes it in place, and nothing its value is computed from reads a slot the
/// program writes. A written node is not one value: it is a variable's cell or an object an
/// operator changes in place (a constant's object is shared by every run of the graph), and
/// readers ordered after the writer see what it wrote. The same holds of the nodes a value is
/// computed from -- a slot holding what each write put there is the value of one read, not of the
/// graph -- so folding across such a read gives every reader the value of one of them.
///
/// The value the graph returns is not one of the anchors that pin a node: it is the value of the
/// function's last expression, and when that expression is the one being folded, the function
/// returns what the fold computed. In a function graph the returned value is also the graph's
/// exit and output value (the EXIT marker is drawn from it when the graph is encoded), so those
/// anchors follow it as well (`replaceFoldResult`). Leaving it pinned is what kept a conversion
/// written in return position (the CAST a named result type adds) in the graph forever: every
/// folding round skipped it, and every inlining of that function copied the unfolded conversion.
/// A GATE that stands in a chain is a statement of it, and a statement is not the value it passes
/// on: folding it into that value would put the value where the statement was, and the statement
/// after it would be left with a control wait only (`holdsChainPlace`, src/passes/opt/generic/
/// rewrite.h -- the judgement the constant merge below reads as well). A returned value that waits
/// on anything else is not folded either: it is the tail of the graph's effect order
/// (docs/design/evaluation/evaluation.cn.md 2).
bool isSyncWaitingGate(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto *node = transaction.graph().header(id);
    return node != nullptr && node->kind == GCNodeKind::Gate &&
           camel::runtime::holdsChainPlace(transaction, id);
}

/// A node that stands in a chain cannot be folded into its value, and a returned value that waits
/// on anything is not folded either: it is the tail of the graph's effect order.
bool isFoldable(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    if (isSyncWaitingGate(transaction, id)) {
        return false;
    }
    const bool waits       = draft.hasWaits(id);
    const bool valueAnchor =
        camel::runtime::isReplaceable(transaction, id) || (id == draft.returnNode() && !waits);
    return valueAnchor && !isWrittenInPlace(draft, id) &&
           camel::runtime::readsNoWrittenSlot(transaction, id);
}

/// The place a folded node held, given to the statement that takes its place.
///
/// A statement of a chain holds its place from both sides (see `holdsChainPlace`, rewrite.h): the
/// statement written after it waits on it (`syncUsersOf`) and it waits on the one before
/// (`syncInputsOf`). Folding it into a constant takes the node out of the chain, and the wait its
/// successor had on it may not simply go: a wait does not disappear because what it waited on
/// became a constant, it only changes what it waits on. `closeChainOver`
/// (src/kernel/runtime/draft.cpp, what `eraseNode` calls) does the splice -- `P --SYNC--> F
/// --SYNC--> S` becomes `P --SYNC--> S`, and a successor of a chain head heads the chain itself --
/// but it only does it when it can name a predecessor that still stands, and *silently keeps
/// nothing* when it cannot. That is how `test/cases/opt/e9/rc00_seed30.cml` lost the place of its
/// first `:io/println` while the fold that removed the block between the two prints was considered
/// done: the successor was left with the source-order edge alone, which carries no place
/// (`docs/design/evaluation/evaluation.cn.md` 2), and `std::cxx::dce` then reported an effect
/// node with neither a read of its value nor a place in its chain.
///
/// So after a fold, a statement that had a place and lost it gets one back: the statement written
/// Replaces `id` by `replacement` (see replaceNode) and leaves the graph's exit, output and
/// returned value naming the node that stands for the value wherever `id` was one of them.
///
/// Which node that is, is `replaceNode`'s answer, not this wrapper's: it hands each anchor this
/// node held to the node the readers see, and that node is not always `replacement`. A fold that
/// takes the last read of the `GATE` at the end of a `sync` block's chain takes the write behind
/// that gate out of the graph's reach, so `replaceNode` hangs the value on a `GATE` that waits on
/// it (`keepThroughValue`) and names that gate. Writing `replacement` over the anchor here undid
/// that: the exit read the constant directly and the `println` the gate carried stopped running.
/// The shape is a call whose result the fold computes away after inlining the callee:
/// `func q(a:int):int sync { println('L1'); return a+1 }` with `main` written
/// `let x = q(41); return x - 42` prints `L1` with no pass and with `std::cxx::inline`, and printed
/// nothing at all under `std::opt` until this anchor was left to `replaceNode`.
void replaceFoldResult(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, gc_node_ref_t replacement) {
    auto &draft          = transaction.edit();
    const bool wasExit   = draft.exitNode() == id;
    const bool wasOutput = draft.outputNode() == id;
    const bool wasReturn = draft.returnNode() == id;
    const auto kind      = draft.returnKind();
    std::vector<gc_node_ref_t> inputs;
    inputs.insert(inputs.end(), draft.normInputsOf(id).begin(), draft.normInputsOf(id).end());
    inputs.insert(inputs.end(), draft.withInputsOf(id).begin(), draft.withInputsOf(id).end());
    for (gc_node_ref_t wait : draft.waitInputsOf(id)) {
        inputs.push_back(wait);
    }
    camel::runtime::replaceNode(transaction, id, replacement);
    // The place `id` held in the chain is not the replacement's (`placeLostStatements`, what
    // `foldDraft` runs once the round's folds are done: a statement that lost its place is given
    // the one the statement written after it holds, which is the same walk this wrapper would have
    // to repeat node by node).
    if (replacement == kInvalidNodeRef) {
        return;
    }
    // Only an anchor the splice left naming nothing gets one here; one it has already moved names
    // the node that stands for the value, and that is the answer.
    if (wasExit && draft.exitNode() == kInvalidNodeRef) {
        draft.setExitNode(replacement);
    }
    if (wasOutput && draft.outputNode() == kInvalidNodeRef) {
        draft.setOutputNode(replacement);
    }
    if (wasReturn && draft.returnNode() == kInvalidNodeRef) {
        draft.setReturnNode(replacement, kind);
    }
    // The value inputs the fold leaves unread go through the draft's erase-unused operation; a
    // value that is dead when unread is what this pass may drop beyond the questions the operation
    // already owns.
    draft.eraseUnusedInputs(inputs, replacement, [&](gc_node_ref_t node, bool) {
        return camel::runtime::isDeadWhenUnread(transaction, node);
    });
}

std::optional<StaticArgsView> staticArgs(
    const camel::runtime::GraphTransaction &transaction, std::span<const gc_node_ref_t> inputs) {
    std::vector<slot_t> slots;
    std::vector<type::Type *> types;
    for (gc_node_ref_t in : inputs) {
        auto value = staticValueOf(transaction, in);
        if (!value || !value->second) {
            return std::nullopt;
        }
        slots.push_back(value->first);
        types.push_back(value->second);
    }
    return StaticArgsView(std::move(slots), std::move(types));
}

// ---------------------------------------------------------------- branch pruning

/// The arm a PICK takes, when its condition (and, for a match, every case) is a static scalar.
std::optional<size_t>
staticArmOf(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t pick) {
    const auto &draft = transaction.graph();
    // The selector is the branch's first normal input; the others are the values its arms give.
    const auto conds = draft.normInputsOf(pick);
    if (conds.empty()) {
        return std::nullopt;
    }
    const auto cond = staticValueOf(transaction, conds[0]);
    if (!cond || !cond->second || type::isGCTraced(cond->second->code())) {
        return std::nullopt;
    }
    const auto cases = draft.withInputsOf(pick);
    if (cases.empty()) {
        // if/else: arm 0 when true (same selection as the VMs).
        return camel::core::rtdata::fromSlot<bool>(cond->first) ? 0 : 1;
    }
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto value = staticValueOf(transaction, cases[i]);
        if (!value || !value->second || type::isGCTraced(value->second->code())) {
            return std::nullopt;
        }
        if (value->first == cond->first) {
            return i;
        }
    }
    return cases.size(); // the default arm
}

/**
 * The nodes of each arm of `pick`: those in the region of the arm (the branches inside the arm
 * included), or nullopt when an arm has no region.
 */
std::optional<std::vector<std::vector<gc_node_ref_t>>> branchArmNodes(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t pick, size_t armCount) {
    const auto &draft = transaction.graph();
    std::vector<uint32_t> armRegion(armCount, 0);
    for (uint32_t r = 1; r < draft.regionCount(); ++r) {
        const auto &region = draft.region(r);
        if (region.kind == camel::runtime::GCRegionKind::Arm && region.owner == pick &&
            region.index < armCount) {
            armRegion[region.index] = r;
        }
    }
    if (std::ranges::find(armRegion, 0u) != armRegion.end()) {
        return std::nullopt;
    }
    std::vector<std::vector<gc_node_ref_t>> arms(armCount);
    for (gc_node_ref_t n = 0; n < draft.nodeSlotCount(); ++n) {
        if (!draft.alive(n)) {
            continue;
        }
        for (uint32_t r = draft.nodeRegion(n); r != 0; r = draft.region(r).parent) {
            const auto &region = draft.region(r);
            if (region.kind == camel::runtime::GCRegionKind::Arm && region.owner == pick &&
                region.index < armCount) {
                arms[region.index].push_back(n);
                break;
            }
        }
    }
    return arms;
}

/**
 * Replaces a branch whose arm is statically known by that arm's code: the other arms are removed,
 * the merge's users read the taken arm's result, and the taken arm runs after what the PICK ran
 * after. Returns false (and changes nothing) for shapes it does not handle.
 */
/// The statements of one block are one chain (docs/design/graph-model/model.cn.md 5.3), but they do
/// not always arrive as one: a splice lays the body it moved in inside the arm of a branch, and a
/// prune moves that arm's code back out, so a block collects the code of several bodies with one
/// head and one tail of its own each. The fragments are joined here in dependency order: a fragment
/// that waits on another follows it, since the join writes a sync edge to the head of the fragment
/// placed after, and a fragment placed before what it waits on would leave the two in no order that
/// runs. Node order is not that order -- a statement's argument can be computed by a fragment whose
/// node ids are lower than the statement's, and the argument's fragment is the one that has to come
/// first. A fragment that starts with a pure value is joined through the GATE that takes the value
/// (docs/design/evaluation/evaluation.cn.md 4), the value's wait on the GATE staying where it is.
/// Returns the head and the tail of the chain the block's statements make, or two invalid refs
/// when they do not make one.
std::pair<gc_node_ref_t, gc_node_ref_t>
joinBlockFragments(camel::runtime::GraphTransaction &transaction, gc_node_ref_t anchor) {
    auto &draft = transaction.edit();
    const std::pair<gc_node_ref_t, gc_node_ref_t> none{kInvalidNodeRef, kInvalidNodeRef};
    if (anchor == kInvalidNodeRef || !draft.alive(anchor)) {
        return none;
    }
    const auto inBlock = [&](gc_node_ref_t n) {
        return draft.alive(n) && camel::runtime::sameSyncBlock(draft, n, anchor);
    };
    std::vector<gc_node_ref_t> heads;
    for (gc_node_ref_t n = 0; n < draft.nodeSlotCount(); ++n) {
        if (!camel::runtime::occupiesChainPlace(draft, n) ||
            !camel::runtime::sameSyncBlock(draft, n, anchor)) {
            continue;
        }
        if (!draft.waitsForAny(n, inBlock)) {
            heads.push_back(n);
        }
    }
    if (heads.empty()) {
        return none;
    }
    std::vector<gc_node_ref_t> tails;
    std::vector<std::vector<gc_node_ref_t>> fragments;
    bool joinable = true;
    for (gc_node_ref_t head : heads) {
        gc_node_ref_t tail = head;
        std::vector<gc_node_ref_t> fragment{head};
        std::unordered_set<gc_node_ref_t> walked{head};
        for (;;) {
            gc_node_ref_t next = kInvalidNodeRef;
            for (gc_node_ref_t user : draft.syncUsersOf(tail)) {
                if (!inBlock(user) || draft.header(user) == nullptr) {
                    continue;
                }
                // What follows the fragment is the chain link recorded on the next statement, or
                // a GATE that carries the place on. A wait beside the chain is not a successor:
                // several waits on a write are not a fork of the chain.
                if (draft.header(user)->kind != GCNodeKind::Gate &&
                    draft.chainPrevOf(user) != tail) {
                    continue;
                }
                if (next != kInvalidNodeRef) {
                    joinable = false; // the fragment forks: it has no one tail
                    break;
                }
                next = user;
            }
            if (!joinable || next == kInvalidNodeRef) {
                break;
            }
            if (!walked.insert(next).second) {
                joinable = false; // the chain closes on itself
                break;
            }
            tail = next;
            fragment.push_back(next);
        }
        if (!joinable) {
            break;
        }
        tails.push_back(tail);
        fragments.push_back(fragment);
    }
    if (!joinable || tails.size() != heads.size()) {
        return none;
    }
    // Does `from` wait on `target`, directly or through any edge kind? The fragments are ordered by
    // the data and sync edges that run before what, as the block's chain says. A join is written
    // only where no path at all runs from the tail to the next head: an order edge a splice left
    // between the arm's effects says the call follows the effect, and chaining the effect after the
    // call's place (the tail a join reaches) would close a cycle the commit check then drops.
    const auto waitsOn = [&](gc_node_ref_t from, gc_node_ref_t target) {
        return draft.waitsOn(from, target, camel::runtime::GraphDraft::WaitEdges::DataAndSync);
    };
    const auto waitsOnAnyPath = [&](gc_node_ref_t from, gc_node_ref_t target) {
        return draft.waitsOn(from, target, camel::runtime::GraphDraft::WaitEdges::All);
    };
    // The fragments in the order they can be chained: a fragment that waits on another follows it.
    // A fragment may wait on any node of another, not only on its head, and the wait can be through
    // a node of the other fragment's chain (the taken arm's `format` waiting for the `idx_arr` that
    // computes its argument is such a wait). Fragments that do not wait on each other keep the
    // order their heads were laid out in.
    std::vector<size_t> chainOrder;
    std::vector<bool> placed(fragments.size(), false);
    while (chainOrder.size() < fragments.size()) {
        size_t next = fragments.size();
        for (size_t i = 0; i < fragments.size() && next == fragments.size(); ++i) {
            if (placed[i]) {
                continue;
            }
            bool waitsOnOther = false;
            for (size_t j = 0; j < fragments.size() && !waitsOnOther; ++j) {
                if (j == i || placed[j]) {
                    continue;
                }
                for (gc_node_ref_t from : fragments[i]) {
                    if (waitsOnOther) {
                        break;
                    }
                    for (gc_node_ref_t to : fragments[j]) {
                        if (waitsOn(from, to)) {
                            waitsOnOther = true;
                            break;
                        }
                    }
                }
            }
            if (!waitsOnOther) {
                next = i;
            }
        }
        if (next == fragments.size()) {
            return none; // the fragments wait on one another: no chain order exists
        }
        placed[next] = true;
        chainOrder.push_back(next);
    }
    gc_node_ref_t chainHead = heads[chainOrder.front()];
    gc_node_ref_t chainTail = tails[chainOrder.front()];
    for (size_t k = 1; k < chainOrder.size(); ++k) {
        const size_t i = chainOrder[k];
        // A fragment that starts with a value is joined through the GATE that takes the value
        // (docs/design/evaluation/evaluation.cn.md 4): the chain reaches the GATE, the wait the
        // GATE has on the value stays, and no link is written into the value.
        gc_node_ref_t head = heads[i];
        if (!camel::runtime::isChainStatement(draft, head)) {
            std::vector<gc_node_ref_t> work;
            for (gc_node_ref_t user : draft.syncUsersOf(head)) {
                work.push_back(user);
            }
            std::unordered_set<gc_node_ref_t> seen{head};
            while (!work.empty() && head == heads[i]) {
                const gc_node_ref_t at = work.back();
                work.pop_back();
                if (!inBlock(at) || !seen.insert(at).second) {
                    continue;
                }
                const camel::runtime::DraftNodeHeader *header = draft.header(at);
                if (header == nullptr) {
                    continue;
                }
                if (header->kind == GCNodeKind::Gate) {
                    head = at;
                    break;
                }
                if (camel::runtime::isChainStatement(draft, at)) {
                    continue;
                }
                for (gc_node_ref_t user : draft.syncUsersOf(at)) {
                    work.push_back(user);
                }
            }
        }
        if (waitsOnAnyPath(chainTail, head)) {
            return none;
        }
        if (head != heads[i]) {
            // Beside the wait the GATE has on the value it hands on, not instead of it.
            std::vector<gc_node_ref_t> waits = draft.waitInputsOf(head);
            if (std::ranges::find(waits, chainTail) == waits.end()) {
                waits.push_back(chainTail);
                draft.setSyncInputs(head, waits);
            }
        } else {
            const gc_node_ref_t exit = draft.appendChainStatement(head, chainTail);
            if (exit == kInvalidNodeRef) {
                return none;
            }
        }
        chainTail = tails[i];
    }
    return {chainHead, chainTail};
}

bool pruneBranch(camel::runtime::GraphTransaction &transaction, gc_node_ref_t pick) {
    auto &draft    = transaction.edit();
    const auto arm = staticArmOf(transaction, pick);
    if (!arm) {
        return false;
    }
    const auto &view         = draft.view();
    const gc_node_ref_t join = view.branchValueOf(pick);
    const size_t armCount    = draft.armCountOf(pick);
    const auto armResults    = view.armResultsOf(pick);
    if (*arm >= armCount || join == camel::graph::kNoNode || !view.isBranchValue(join) ||
        armResults.size() != armCount) {
        return false;
    }
    const gc_node_ref_t result = armResults[*arm];
    // The merge's type is what its consumers may reach: the union of what the arms hand on. The arm
    // that stays can state less than that -- a loop's value is the open `int..` its body produces,
    // whatever resources the body touches -- so the union has to travel with the value that takes
    // the branch's place. Without it a consumer reads the value as open and its access as unknown.
    camel::core::type::Type *const joinType = draft.header(join)->dataType;

    auto found = branchArmNodes(transaction, pick, armCount);
    if (!found) {
        return false;
    }
    const auto &regions = *found;
    // The arms' code must stay inside the branch: nothing but the merge may read it.
    for (const auto &region : regions) {
        for (gc_node_ref_t n : region) {
            for (auto users :
                 {draft.normUsersOf(n),
                  draft.withUsersOf(n),
                  draft.syncUsersOf(n)}) {
                for (gc_node_ref_t u : users) {
                    if (u != join && std::ranges::find(region, u) == region.end()) {
                        return false;
                    }
                }
            }
        }
    }

    std::vector<gc_node_ref_t> pickPreds              = draft.waitInputsOf(pick);
    const std::vector<gc_node_ref_t> branchOrderPreds = draft.orderedAfterOf(pick);
    for (gc_node_ref_t pred : branchOrderPreds) {
        if (std::ranges::find(pickPreds, pred) == pickPreds.end()) {
            pickPreds.push_back(pred);
        }
    }
    // The branch also ran after what its condition was ordered after: a condition whose value
    // is known may still wait on an effect (the result of a call that prints, seen through a
    // GATE). With the PICK gone nothing else may reach that effect, and it was silently dropped.
    for (gc_node_ref_t source : camel::runtime::orderedSources(transaction, pick)) {
        if (source != pick && std::ranges::find(pickPreds, source) == pickPreds.end()) {
            pickPreds.push_back(source);
        }
    }

    // What ran after the PICK (the taken arm's head, and any other control user outside the
    // removed arms) now runs after the PICK's predecessors. With none, it waits on nothing; GATEs
    // left waiting on nothing are dissolved below.
    std::vector<bool> dropped(draft.nodeSlotCount(), false);
    for (size_t i = 0; i < regions.size(); ++i) {
        for (gc_node_ref_t n : regions[i]) {
            dropped[n] = i != *arm;
        }
    }
    const auto removed = [&](gc_node_ref_t n) {
        return n < dropped.size() && static_cast<bool>(dropped[n]);
    };
    // The taken arm's chain tail: the statement the arm's block value reads -- the sync predecessor
    // of the value the arm gives, when that value is the gate forwarding it -- or, when the block's
    // value carries no chain of its own (a void block, whose value is a constant), the last
    // statement of the arm's chain: the node of the arm that nothing of the arm follows
    // (docs/design/graph-model/model.cn.md 5.3: the chain's tail is what the block's value reads).
    //
    // With the branch gone the taken arm's code is code of this block, so the statements written
    // after the branch wait on this node and the arm's code stands in the chain in the branch's
    // place. The chain is what says which statements are reached from the graph's result and run
    // (docs/design/evaluation/evaluation.cn.md 1): waiting on the arm's value alone instead steps
    // over the arm's code whenever that value is not a statement of it. `opt_lambda_effect_lost` is
    // the counterexample -- a `null` arm value with a lambda call in the arm, whose effect stopped
    // running -- and it is why both ends are written and not just the one at the value.
    const std::vector<gc_node_ref_t> armNodes(regions[*arm]);
    const auto inArm = [&](gc_node_ref_t n) {
        return std::ranges::find(armNodes, n) != armNodes.end();
    };
    // The control region of the arm, as against the regions nested in it. A node of a nested
    // control region -- the condition or body of a loop written in the arm, the arm of a branch
    // written in it that is still there -- runs when that region runs, not whenever the branch
    // runs: the loop's condition runs inside the loop, and an inner arm only when that inner branch
    // takes it. The place the branch stood in is taken by a node the whole block reaches, so only a
    // node that runs with the arm may stand there; handing it to a node of a nested region makes
    // the statements after the branch wait on a value that region computes, and the commit refuses
    // that graph (17, 4.1: a node reads only nodes that run whenever it does).
    //
    // `Inline`, `Block`, `Atomic` and `Dead` are not control regions (control_regions.h): they only
    // say where code came from, and their nodes run with the region around them, which is why the
    // test below looks through them rather than comparing region ids. An inlined body's tail is
    // such a node.
    //
    // Which kinds those are is `isControlRegionKind`'s answer and not a list kept here: it is the
    // one reading of "control region" on the payload side, and the validator, the encode and the
    // draft ask it. The loop below walks past the kinds that predicate refuses -- the four above --
    // and stops at the first it accepts, which is the question the list answered here a second
    // time; a second place is where the two answers drift apart.
    const auto controlRegionOf = [&](uint32_t region) {
        while (region != 0 && region < draft.regionCount()) {
            if (camel::runtime::isControlRegionKind(draft.region(region).kind)) {
                break;
            }
            region = draft.region(region).parent;
        }
        return region;
    };
    const uint32_t armRegion  = draft.armRegionOf(pick, *arm);
    const uint32_t armControl = controlRegionOf(armRegion);
    const auto inArmRegion    = [&](gc_node_ref_t n) {
        return armControl != 0 && draft.alive(n) &&
               controlRegionOf(draft.nodeRegion(n)) == armControl;
    };
    // The statements of the taken arm are the statements of this block once the branch is gone, and
    // a block's statements are one chain (docs/design/graph-model/model.cn.md 5.3). They do not
    // always arrive as one, so the fragments the arm brings are joined before the branch's place is
    // handed over: only one of them would take the place, and the statements of the others would be
    // reached by nothing and would stop running (2).
    gc_node_ref_t armBlockNode = kInvalidNodeRef;
    if (armRegion != 0) {
        for (gc_node_ref_t n = 0; n < draft.nodeSlotCount(); ++n) {
            if (draft.alive(n) && inArmRegion(n)) {
                armBlockNode = n;
                break;
            }
        }
    }
    const auto chainTo = [&](gc_node_ref_t user, gc_node_ref_t pred) {
        if (pred == kInvalidNodeRef || !draft.alive(pred)) {
            return;
        }
        // Only the user's place in the chain changes; the waits it has on the writes it reads
        // stay beside it (resources.cn.md 7).
        draft.setChainInputs(user, {});
        (void)draft.appendChainStatement(user, pred);
    };
    gc_node_ref_t armChainHead = kInvalidNodeRef;
    gc_node_ref_t armChainTail = kInvalidNodeRef;
    if (armBlockNode != kInvalidNodeRef) {
        const auto chain = joinBlockFragments(transaction, armBlockNode);
        armChainHead     = chain.first;
        armChainTail     = chain.second;
    }
    gc_node_ref_t armTail = kInvalidNodeRef;
    if (inArmRegion(result)) {
        armTail = result;
    } else {
        const gc_node_ref_t inArm = draft.lastWaitMatching(result, inArmRegion);
        if (inArm != kInvalidNodeRef) {
            armTail = inArm;
        }
    }
    // A result inside the taken arm is the arm's own exit. `prepareChainPlace` decides whether
    // that value can continue the chain directly or needs a GATE; its predecessor is not a
    // shortcut.
    if (armTail == kInvalidNodeRef) {
        for (gc_node_ref_t n : armNodes) {
            if (!inArmRegion(n) || !carriesOrdering(draft, n)) {
                continue;
            }
            bool followed = false;
            for (gc_node_ref_t user : draft.syncUsersOf(n)) {
                if (inArm(user)) {
                    followed = true;
                    break;
                }
            }
            if (!followed) {
                armTail = n;
                break;
            }
        }
    }
    // The place the arm's chain ends in is a statement or the GATE that hands the arm's value on. A
    // result that is a pure value is not a place of the chain: the GATE waiting on the value it
    // hands on is where the chain's tail connects (docs/design/evaluation/evaluation.cn.md 4). The
    // readings below that start from `armTail` -- a lone statement of the arm and the chain a GATE
    // hands on -- read the place, not the value.
    const auto armTailPlace = [&](gc_node_ref_t value) {
        if (value == kInvalidNodeRef || !draft.alive(value)) {
            return value;
        }
        const auto *header = draft.header(value);
        if (header == nullptr || header->kind == GCNodeKind::Gate ||
            camel::runtime::isChainStatement(draft, value)) {
            return value;
        }
        for (gc_node_ref_t user : draft.syncUsersOf(value)) {
            const auto *userHeader = draft.header(user);
            if (userHeader != nullptr && userHeader->kind == GCNodeKind::Gate &&
                inArmRegion(user)) {
                return user;
            }
        }
        return value;
    };
    armTail = armTailPlace(armTail);
    // The chain the arm's fragments were joined into is what the branch's place is handed to: its
    // tail is where the statements written after the branch follow, and its head is entered from
    // where the branch stood.
    // The gate that carries the chain's place into the branch (the inliner writes one for a
    // condition computed in the call's place) is read by the branch alone: the chain enters the
    // branch through it, so its own predecessor is where the branch stood in the chain, and the
    // gate goes with the branch.
    // Only the selector enters the branch: the other inputs of the branch are the values its arms
    // hand on, and the gates among them stand in an arm and are the arm's, not the branch's entry.
    std::vector<gc_node_ref_t> entryGates;
    if (const auto selectors = draft.normInputsOf(pick); !selectors.empty()) {
        const gc_node_ref_t input = selectors.front();
        const auto *inputHeader   = draft.header(input);
        if (inputHeader != nullptr && inputHeader->kind == GCNodeKind::Gate &&
            draft.hasWaits(input) && draft.withUsersOf(input).empty() &&
            draft.normUsersOf(input).size() == 1) {
            entryGates.push_back(input);
        }
    }
    std::vector<gc_node_ref_t> branchChainPreds = draft.waitsToInheritFrom(pick);
    for (gc_node_ref_t gate : entryGates) {
        for (gc_node_ref_t pred : draft.waitsToInheritFrom(gate)) {
            branchChainPreds.push_back(pred);
        }
    }
    const auto placeablePred = [&](gc_node_ref_t pred) {
        return pred != pick && pred != join && pred != kInvalidNodeRef && draft.alive(pred) &&
               !removed(pred);
    };
    // Where the branch stood, when the branch itself stands in no chain of its block: code the
    // builder or the inliner spliced beside the chain, entered by a control edge (a statement of an
    // arm is entered from its PICK that way), leaves the branch ordered but chained to nothing. The
    // place it then occupies is read off the chain it sits beside: the statement the branch ran
    // after (`pickPreds`, the edges it waits on whichever kind they are) and the one statement that
    // successor continues with. The arm's chain goes between them -- after `slot`, before `heir` --
    // which is 5.7's "the arm's statements take the branch's place" for a place that was only ever
    // derived from control edges.
    //
    // `heir` is reported only when exactly one statement follows `slot` and it is not the branch
    // itself, not code of the arms that go away, and not the arm's own tail (a statement the arm
    // already follows). A place with no successor is left alone: there is nothing to splice into,
    // and a branch that cannot be placed is not dissolved below.
    const auto spliceHeir = [&](gc_node_ref_t *slotOut) {
        for (gc_node_ref_t pred : pickPreds) {
            if (!placeablePred(pred)) {
                continue;
            }
            const gc_node_ref_t slot = pred;
            if (slot == kInvalidNodeRef || !draft.alive(slot) || removed(slot) || slot == pick ||
                slot == join) {
                continue;
            }
            // The arm's own code is not a place the branch stood in: the arm's tail gate is one of
            // the branch's predecessors (it is where the branch reads its arms' values), and the
            // statements of the arm are reached through it. Splicing the arm's head in after a
            // node of the arm closes the arm's chain on itself -- the head already reaches the
            // tail through the arm -- and a chain that waits on its own end never runs its head.
            if (inArm(slot) || slot == armChainTail) {
                continue;
            }
            gc_node_ref_t heir = kInvalidNodeRef;
            size_t count       = 0;
            for (gc_node_ref_t user : draft.syncUsersOf(slot)) {
                if (user == pick || user == join || removed(user) || inArm(user) ||
                    user == armChainTail) {
                    continue;
                }
                // The arm's code becomes the block's code, so the statement that place continued
                // must run whenever the arm runs. A successor in a nested control region -- the
                // body of a LOOP written after the branch, an arm of an inner branch -- runs on
                // that region's own schedule, and chaining it to the arm's tail writes a sync edge
                // between two blocks: the arm's tail runs with this block and the successor does
                // not. The commit refuses that graph (design principles 2.2, 6.1: a node reads only
                // nodes that run whenever it does), so the branch is left standing instead. The
                // region to read the successor against is the one the arm's code runs with once
                // the branch is gone: its tail still sits in the arm's own region, which the
                // dissolve removes, so it is the branch's own region that says where the arm's
                // statements will run. The same reading as `inArmRegion` above: it is the control
                // region a node runs with that decides, not the region id (`Inline`, `Block` and
                // `Dead` are not control regions).
                if (controlRegionOf(draft.nodeRegion(user)) !=
                    controlRegionOf(draft.nodeRegion(pick))) {
                    continue;
                }
                heir = user;
                ++count;
            }
            if (count == 1 && heir != kInvalidNodeRef && heir != armChainHead) {
                if (slotOut != nullptr) {
                    *slotOut = slot;
                }
                return heir;
            }
        }
        return kInvalidNodeRef;
    };
    // A branch is dissolved only where the arm's chain can take the place it held: entered from
    // where the branch stood, and followed by the statements that waited on it (5.7). Where neither
    // the branch's own chain predecessor nor the place derived from its control edges can be
    // entered, the arm's statements would hang in no chain of the graph and an effect among them
    // would stop running, silently (2, 9.7). The branch is left standing there instead: the runtime
    // then takes it as the program wrote it, which costs the fold and keeps the effect.
    const auto armPlaceable = [&] {
        for (gc_node_ref_t pred : branchChainPreds) {
            if (placeablePred(pred)) {
                return true;
            }
        }
        if (draft.waitsForAny(armChainHead, placeablePred)) {
            return true;
        }
        // The place the branch held is also handed to the arm's tail: the statement written after
        // the branch waits on the arm's code, so the arm's statements are reached from the graph's
        // result and run (2) even where the entry side had no place to write.
        for (gc_node_ref_t user : draft.syncUsersOf(join)) {
            if (user != pick && user != armChainHead && draft.alive(user) && !removed(user)) {
                return true;
            }
        }
        return spliceHeir(nullptr) != kInvalidNodeRef;
    };
    // An arm whose only statement is its value (a call that nothing before or after it in the arm
    // chains) has no chain to join: a statement standing alone holds no place yet
    // (`occupiesChainPlace`), so the joined chain above found none. Where the branch stood after a
    // statement, that statement has to keep a follower, so the lone statement is the chain's head
    // and its tail both and is entered from where the branch stood like any other head. Where the
    // branch stood after nothing there is no place to write, and the arm is taken as it was.
    if (armChainHead == kInvalidNodeRef && armTail != kInvalidNodeRef && draft.alive(armTail) &&
        inArmRegion(armTail) && draft.header(armTail)->kind != GCNodeKind::Gate &&
        camel::runtime::isChainStatement(draft, armTail) && !draft.hasWaits(armTail) &&
        draft.syncUsersOf(armTail).empty() &&
        std::ranges::any_of(branchChainPreds, placeablePred)) {
        armChainHead = armTail;
        armChainTail = armTail;
    }
    // The same for an arm that hands its value on through gates: the chain is read back from the
    // gate the arm gives, one wait at a time, to the statement that waits for nothing -- that
    // statement is the head, and the gate is the tail. Several gates waiting for one statement make
    // no fork (a gate waits for any number of statements), so the joined chain above, which takes
    // one follower for the next link, found none.
    if (armChainHead == kInvalidNodeRef && armTail != kInvalidNodeRef && draft.alive(armTail) &&
        draft.header(armTail)->kind == GCNodeKind::Gate && inArmRegion(armTail) &&
        std::ranges::any_of(branchChainPreds, placeablePred)) {
        gc_node_ref_t head = armTail;
        for (size_t guard = 0; guard < 4096; ++guard) {
            if (!draft.hasWaits(head)) {
                break;
            }
            const gc_node_ref_t before = draft.soleWaitOf(head);
            if (before == kInvalidNodeRef || !draft.alive(before) || !inArmRegion(before)) {
                head = kInvalidNodeRef;
                break;
            }
            head = before;
        }
        if (head != kInvalidNodeRef && head != armTail &&
            draft.header(head)->kind != GCNodeKind::Gate &&
            camel::runtime::isChainStatement(draft, head)) {
            armChainHead = head;
            armChainTail = armTail;
        }
    }
    // The gate the arm gives can also wait for values beside the statement before it: a call's
    // arguments computed in the arm are pure values, and the chain is the one wait that carries
    // order. There is no sole wait to read the chain back from, so follow the chain recorded on the
    // statement waits: the wait with a chain predecessor is the tail of the arm's chain, and its
    // chain leads to the head that waits for nothing. (The argument values are not chain
    // statements, so they are never read as the chain.)
    if (armChainHead == kInvalidNodeRef && armTail != kInvalidNodeRef && draft.alive(armTail) &&
        draft.header(armTail)->kind == GCNodeKind::Gate && inArmRegion(armTail) &&
        std::ranges::any_of(branchChainPreds, placeablePred)) {
        for (gc_node_ref_t wait : draft.waitInputsOf(armTail)) {
            if (wait == armTail || !draft.alive(wait) || !inArmRegion(wait) ||
                !camel::runtime::isChainStatement(draft, wait)) {
                continue;
            }
            gc_node_ref_t head = wait;
            for (size_t guard = 0; guard < 4096; ++guard) {
                const gc_node_ref_t before = draft.chainPrevOf(head);
                if (before == kInvalidNodeRef || !draft.alive(before) || !inArmRegion(before)) {
                    break;
                }
                head = before;
            }
            if (head != armTail && draft.header(head)->kind != GCNodeKind::Gate &&
                camel::runtime::isChainStatement(draft, head)) {
                armChainHead = head;
                armChainTail = armTail;
                break;
            }
        }
    }
    if (armChainHead != kInvalidNodeRef) {
        bool armCarriesOrder = false;
        for (gc_node_ref_t n : armNodes) {
            if (inArmRegion(n) && carriesOrdering(draft, n)) {
                armCarriesOrder = true;
                break;
            }
        }
        if (armCarriesOrder && !armPlaceable()) {
            keepBranchForEffects(pick, "its arm's chain has no place to be entered from");
            return false;
        }
    }
    // An arm that brings no chain of its own -- a constant value, or code its region does not hold
    // -- leaves nothing for the branch's place to be handed to. `eraseNode` closes the chain over
    // the branch and gives its predecessor the branch's successors, so a branch with no sync
    // successor at all leaves that predecessor's chain ending with nothing: the statement written
    // after the branch is only ordered after it, by a control edge, and the effects written before
    // the branch stop running with it (a recursion that prints in its own body drops the prints
    // under `std::opt`). The branch is left standing, and the fold it costs is counted.
    //
    // Only a branch that stood *in* the block's chain holds such a place. The sync wait an inline
    // splice writes beside the chain -- the branch of an inlined body waiting on the statement
    // before the call (evaluation 4) -- is not a link of it: the statement before the call keeps
    // its chain over the body's place, and dissolving the branch leaves it with a follower. Read
    // as a chain link, that wait kept the constant branch of every inlined copy standing, and the
    // copies `std::opt` had to fold and shrink were never folded (the growth budget then went to
    // the copies' code and the specializations the root still reaches were lost).
    if (armChainHead == kInvalidNodeRef && !branchChainPreds.empty()) {
        bool continues = false;
        for (gc_node_ref_t user : draft.syncUsersOf(join)) {
            if (user != pick && draft.alive(user) && !removed(user)) {
                continues = true;
                break;
            }
        }
        bool onChain = false;
        for (gc_node_ref_t pred : branchChainPreds) {
            if (!camel::facts::inlinedBodyWait(draft.view(), pred, pick)) {
                onChain = true;
                break;
            }
        }
        if (!continues && onChain) {
            keepBranchForEffects(pick, "its arm brings no chain and nothing waits on its place");
            return false;
        }
    }
    if (armChainTail != kInvalidNodeRef) {
        armTail = armChainTail;
    }
    std::vector<gc_node_ref_t> armRoots;
    if (armChainHead != kInvalidNodeRef && carriesOrdering(draft, armChainHead)) {
        armRoots.push_back(armChainHead);
    } else {
        for (gc_node_ref_t n : armNodes) {
            if (!inArmRegion(n) || !carriesOrdering(draft, n)) {
                continue;
            }
            bool hasArmPredecessor = false;
            for (auto inputs : {predecessorsAlong(
                     transaction,
                     n,
                     {camel::graph::EdgeKind::Data,
                      camel::graph::EdgeKind::Order,
                      camel::graph::EdgeKind::Sync})}) {
                for (gc_node_ref_t input : inputs) {
                    if (inArmRegion(input)) {
                        hasArmPredecessor = true;
                        break;
                    }
                }
                if (hasArmPredecessor) {
                    break;
                }
            }
            if (!hasArmPredecessor) {
                armRoots.push_back(n);
            }
        }
    }
    // An order edge is not read by the `EffectAfter` walk (`GraphDraft::dependenciesOf` leaves the
    // order inputs out), so the one table stays true while the edges below are written.
    std::vector<gc_node_ref_t> orderStations = armRoots;
    orderStations.insert(orderStations.end(), branchOrderPreds.begin(), branchOrderPreds.end());
    camel::runtime::EffectAfter orderAfter(draft, orderStations);
    for (gc_node_ref_t root : armRoots) {
        for (gc_node_ref_t pred : branchOrderPreds) {
            if (draft.alive(root) && draft.alive(pred) && !orderAfter.computedAfter(root, pred) &&
                !orderAfter.computedAfter(pred, root)) {
                (void)draft.appendOrderDependency(root, pred);
            }
        }
    }
    const auto &preds = pickPreds;
    // The branch is one node, so what waits on it is of two kinds: a statement of one of its arms,
    // which waited for the branch to start, and what is written after it, which waits for the
    // branch to finish. The first now waits for what the branch waited for; the second is handled
    // with the value below.
    const auto inSomeArm = [&](gc_node_ref_t n) {
        for (const auto &region : regions) {
            if (std::ranges::find(region, n) != region.end()) {
                return true;
            }
        }
        return false;
    };
    const std::vector<gc_node_ref_t> pickCtrlUsers = draft.waitUsersOf(pick);
    for (gc_node_ref_t user : pickCtrlUsers) {
        if (user == join || removed(user) || !inSomeArm(user)) {
            continue;
        }
        for (gc_node_ref_t pred : preds) {
            camel::runtime::appendWait(transaction, pred, user);
        }
    }
    // An arm is not entered by an edge from its branch: the statements of the arm that is kept
    // first run after what the branch waited for, written here where they become statements of the
    // block.
    // The selector is read by the branch, and the arm waited for the branch, so the arm's
    // statements also come after whatever computed the selector.
    std::vector<gc_node_ref_t> armEntryPreds(preds.begin(), preds.end());
    if (const auto selectors = draft.normInputsOf(pick); !selectors.empty()) {
        const gc_node_ref_t selector = selectors.front();
        const auto *selectorHeader   = draft.header(selector);
        if (selectorHeader != nullptr && selectorHeader->kind != GCNodeKind::Data &&
            selectorHeader->kind != GCNodeKind::Port) {
            armEntryPreds.push_back(selector);
        }
    }
    // The first statements of the arm: those that carry an order and wait for no other statement
    // of the arm (a constant the arm holds does not make a statement wait).
    std::vector<gc_node_ref_t> armEntries;
    for (gc_node_ref_t n : armNodes) {
        if (!inArmRegion(n) || !carriesOrdering(draft, n)) {
            continue;
        }
        bool waitsForArm = false;
        for (auto inputs : {predecessorsAlong(
                 transaction,
                 n,
                 {camel::graph::EdgeKind::Data,
                  camel::graph::EdgeKind::Order,
                  camel::graph::EdgeKind::Sync})}) {
            for (gc_node_ref_t input : inputs) {
                waitsForArm = waitsForArm || (inArmRegion(input) && carriesOrdering(draft, input));
            }
        }
        if (!waitsForArm) {
            armEntries.push_back(n);
        }
    }
    std::vector<gc_node_ref_t> entryStations = armEntries;
    entryStations.insert(entryStations.end(), armEntryPreds.begin(), armEntryPreds.end());
    camel::runtime::EffectAfter entryAfter(draft, entryStations);
    for (gc_node_ref_t root : armEntries) {
        if (!draft.alive(root) || removed(root)) {
            continue;
        }
        for (gc_node_ref_t pred : armEntryPreds) {
            if (pred == root || !draft.alive(pred) || removed(pred) || pred == pick ||
                pred == join || inArmRegion(pred) || entryAfter.computedAfter(pred, root)) {
                continue;
            }
            camel::runtime::appendWait(transaction, pred, root);
            entryAfter.reset();
        }
    }

    //  merge's value users read the taken result. Its control users ran after the whole
    // branch: they now wait for the result, for what the merge itself waited on, and for what the
    // PICK waited on (the result may come from outside the arm, so waiting on it alone could cut
    // them off from earlier effects).
    std::vector<gc_node_ref_t> joinCtrlUsers;
    for (gc_node_ref_t user : draft.waitUsersOf(join)) {
        if (!inSomeArm(user)) {
            joinCtrlUsers.push_back(user);
        }
    }
    std::vector<gc_node_ref_t> after{result};
    for (gc_node_ref_t pred : draft.waitInputsOf(join)) {
        after.push_back(pred);
    }
    after.insert(after.end(), pickPreds.begin(), pickPreds.end());
    // Its value users ran after the whole branch too. When the result comes from outside the
    // taken arm (a constant, an input), reading it does not order them after what the branch
    // waited on, so they wait on it explicitly (as replaceNode does for a replaced value).
    std::vector<gc_node_ref_t> joinValueUsers;
    for (auto group : {draft.normUsersOf(join), draft.withUsersOf(join)}) {
        for (gc_node_ref_t u : group) {
            if (!removed(u) && std::ranges::find(joinValueUsers, u) == joinValueUsers.end()) {
                joinValueUsers.push_back(u);
            }
        }
    }
    const bool resultInArm = std::ranges::find(regions[*arm], result) != regions[*arm].end();
    // The code that goes away was the last reader of an effect, or of a computation that may fault
    // (design principles 3.3, 11.1). What takes the branch's place in the value is a `GATE` reading
    // `v` whose sync predecessor is that node, rather than `v` itself, so the node keeps the use
    // that says it runs; an order edge it was left with would only order, and a branch folded away
    // may leave it with none at all (3.3 as amended). The reads counted are the merge's own: an arm
    // written as a name (`then a`) is read through the merge's `with` port, and the branch, the
    // merge and the arms that go away read nothing that this removal has to keep.
    const auto goingAway = [&](gc_node_ref_t n) { return n == join || n == pick || removed(n); };
    const gc_node_ref_t stood =
        camel::runtime::keepThroughValue(transaction, join, result, goingAway);
    if (stood != result) {
        // What follows the branch waits on the value it found there, and that value is now the node
        // that carries the effect's read.
        after.push_back(stood);
    }
    // The value that takes the branch's place is still the value the branch declared: a consumer
    // reads the merge's union, not only the narrower type of the arm that stayed. The arm's own
    // result may carry that union; when `keepThroughValue` put a GATE over it, the GATE is the
    // value consumers see and is the one retyped. A value computed outside the arm keeps its own
    // type: widening a parameter or a literal would state a type its producer does not have.
    if (joinType != nullptr && stood != kInvalidNodeRef) {
        const auto *const stoodHeader = draft.header(stood);
        if (stoodHeader != nullptr && (resultInArm || stoodHeader->kind == GCNodeKind::Gate)) {
            draft.setNodeDataType(stood, joinType);
        }
    }
    draft.replaceAllValueUses(join, stood);
    if (!resultInArm) {
        for (gc_node_ref_t user : joinValueUsers) {
            for (gc_node_ref_t pred : after) {
                if (pred != result && pred != stood && !removed(pred)) {
                    camel::runtime::appendWait(transaction, pred, user);
                }
            }
        }
    }
    for (gc_node_ref_t user : joinCtrlUsers) {
        for (gc_node_ref_t pred : after) {
            if (!removed(pred)) {
                camel::runtime::appendWait(transaction, pred, user);
            }
        }
    }
    if (draft.exitNode() == join) {
        draft.setExitNode(stood);
    }
    if (draft.outputNode() == join) {
        draft.setOutputNode(stood);
    }
    if (draft.returnNode() == join) {
        draft.setReturnNode(stood, draft.returnKind());
    }

    // 5.7: the branch's place in the block's chain is handed to the taken arm's chain tail --
    // the arm's code is the block's code once the branch is dissolved (eraseNode re-parents its
    // regions) -- and the arm's chain is entered from where the branch stood. Both ends are
    // written: waiting on the arm's value alone steps over the arm's code whenever that value is
    // not a statement of it, which is what the counterexample `opt_lambda_effect_lost` is (a `null`
    // arm value with a lambda call in the arm, whose effect stopped running). The call runs before
    // the erases so that eraseNode's own chain closing finds no successor left to close over.
    if (armTail != kInvalidNodeRef && draft.alive(armTail) && draft.alive(join)) {
        // The branch is one node, so it holds the place on both sides of the chain: what it waited
        // for (`branchChainPreds`, kept above, which the arm's chain head is entered from below)
        // and what waits on it. Only the second goes to the arm's tail; handing the first over as
        // well would make the statement before the branch the predecessor of two statements.
        // An arm that gives a value computed outside any chain (a constant, a parameter) has no
        // statement to hold the place: the place is then carried by a gate the handover writes, and
        // that gate waits for what the branch waited for. Clearing the branch's wait first would
        // leave the gate -- and the statement before the branch with it -- followed by nothing.
        if (camel::runtime::isChainStatement(draft, armTail)) {
            // Only the branch's place in the chain is given up; the waits it has on writes it
            // reads stay beside it (resources.cn.md 7).
            draft.setChainInputs(join, {});
        }
        draft.handChainPlaceTo(join, armTail, camel::runtime::PlaceHandover::DissolvedIntoIdsBlock);
    }
    // The joined chain's head stands where the branch stood: `handChainPlaceTo` gave the place to
    // the chain's tail, which already waits on the fragment before it, so the entry is written
    // here. The predecessor a head arrives with can be the branch itself -- the builder enters an
    // arm's chain from its PICK -- and the PICK is one of the nodes erased below, so that place is
    // not one the head keeps: the branch's own place, the one its tail was handed, takes that slot
    // instead.
    const auto erasedByBranch = [&](gc_node_ref_t n) {
        return n == pick || n == join || removed(n) ||
               std::ranges::find(entryGates, n) != entryGates.end();
    };
    if (armChainHead != kInvalidNodeRef && draft.alive(armChainHead)) {
        const bool entered = draft.waitsForAny(armChainHead, [&](gc_node_ref_t pred) {
            return !erasedByBranch(pred);
        });
        bool placed = entered;
        if (!entered) {
            for (gc_node_ref_t pred : branchChainPreds) {
                if (pred == armChainHead || pred == join || !draft.alive(pred) || removed(pred)) {
                    continue;
                }
                // The place the branch stood in is its predecessor's chain exit, and the branch is
                // that place's successor. A block's statements are one chain (5.3), and the chain a
                // place may continue is the one whose successor is gone: the branch is one of the
                // nodes erased below, so its successor slot is released before the arm's head takes
                // it. Without this the head is left unentered whenever the arm's code is the only
                // thing that keeps an effect of the arm reachable, and the effect stops running
                // (the exemplar `05_effect_order`).
                const gc_node_ref_t slot = pred;
                if (slot == kInvalidNodeRef || !draft.alive(slot) || removed(slot)) {
                    continue;
                }
                const std::vector<gc_node_ref_t> slotUsers(
                    draft.syncUsersOf(slot).begin(),
                    draft.syncUsersOf(slot).end());
                // A gate the call's other parameters wait behind stands beside the entry gate: it
                // is read only inside the arm, so it waits on the arm's first statement once the
                // arm is entered from the slot (a place has one successor that is not a gate).
                std::vector<gc_node_ref_t> carried;
                for (gc_node_ref_t user : slotUsers) {
                    if (!draft.alive(user)) {
                        continue;
                    }
                    if (erasedByBranch(user)) {
                        draft.setSyncInputs(user, {});
                        continue;
                    }
                    const auto *userHeader = draft.header(user);
                    if (userHeader == nullptr || userHeader->kind != GCNodeKind::Gate) {
                        continue;
                    }
                    // A gate that already waits for the arm's tail is where the code after the
                    // branch is written (the place handover gave it the tail): it follows the arm,
                    // and moving it behind the arm's head would put the code after the branch
                    // beside the arm's statements instead of after them. The arm's own head and
                    // tail are the arm's code, never a gate standing beside the entry: the tail
                    // gate can itself be where the place was handed -- it closes the arm's chain
                    // and hands the arm's value to the branch -- and the handover wrote the
                    // branch's predecessor onto it as a wait. Carrying that gate would cut the
                    // chain link from the statement before it and leave what follows the branch
                    // waiting on the arm's head instead of on its tail.
                    if (user == armChainTail || user == armTail || user == armChainHead ||
                        (armChainTail != kInvalidNodeRef &&
                         draft.waitsDirectlyFor(user, armChainTail))) {
                        continue;
                    }
                    // The gates this carries hold a value whose readers are all inside the arm; a
                    // gate with no reader at all holds no such value. It is where a chain place
                    // is kept (the join of an enclosing branch waits on this branch's predecessor
                    // and leads the statement after it), and carrying it would cut that chain
                    // link: the arm's head would follow the predecessor while the gate that leads
                    // out of the branch waited on the arm's head instead of on its tail.
                    const auto readers = draft.normUsersOf(user);
                    bool inside        = !readers.empty() && draft.withUsersOf(user).empty();
                    for (gc_node_ref_t reader : readers) {
                        inside = inside && (reader == pick || inArm(reader));
                    }
                    if (inside) {
                        carried.push_back(user);
                    }
                }
                for (gc_node_ref_t gate : carried) {
                    draft.setSyncInputs(gate, {});
                }
                chainTo(armChainHead, pred);
                for (gc_node_ref_t gate : carried) {
                    (void)camel::runtime::appendWait(transaction, armChainHead, gate);
                }
                placed = true;
                break;
            }
        }
        // The branch stood in no chain of its own: its place is the one derived from the edges it
        // waits on. The arm's chain takes that place, and the statement that place continued
        // follows the arm's tail instead -- the arm's code is the block's code now, so its
        // statements come before what is written after the branch (5.7).
        if (!placed) {
            gc_node_ref_t slot       = kInvalidNodeRef;
            const gc_node_ref_t heir = spliceHeir(&slot);
            if (heir != kInvalidNodeRef && armChainTail != kInvalidNodeRef &&
                draft.alive(armChainTail) && draft.alive(heir)) {
                // The heir's waits on writes it reads stay beside its new place (resources.cn.md
                // 7).
                draft.setChainInputs(heir, {});
                (void)draft.appendChainStatement(heir, armChainTail);
                chainTo(armChainHead, slot);
            } else {
                // The statement the branch ran after ends its chain (nothing follows it by a sync
                // edge): the arm's chain continues it, so the arm's statements keep their place
                // after it.
                for (gc_node_ref_t pred : pickPreds) {
                    if (!placeablePred(pred) || !carriesOrdering(draft, pred) ||
                        pred == armChainTail || inArm(pred)) {
                        continue;
                    }
                    bool open = true;
                    for (gc_node_ref_t user : draft.syncUsersOf(pred)) {
                        open = open && (user == pick || removed(user));
                    }
                    if (open) {
                        chainTo(armChainHead, pred);
                        break;
                    }
                }
            }
        }
    }

    // What the arms that go away read from outside themselves. A branch is used as a whole: it uses
    // every value its arms read from outside (design principles 3.1), so an effect written outside
    // the branch runs when the branch runs, whichever arm is taken (3.3). Dropping the arm must not
    // drop the effect with it (9.7); the nodes are read before the arms are erased, because the
    // reads are the only thing that names them.
    std::vector<gc_node_ref_t> outsideReads;
    {
        std::vector<gc_node_ref_t> work;
        for (size_t i = 0; i < regions.size(); ++i) {
            if (i == *arm) {
                continue;
            }
            for (gc_node_ref_t n : regions[i]) {
                for (auto group : {predecessorsAlong(
                         transaction,
                         n,
                         {camel::graph::EdgeKind::Data, camel::graph::EdgeKind::Sync})}) {
                    work.insert(work.end(), group.begin(), group.end());
                }
            }
        }
        // An arm's code is what its value reads, and an arm whose code is one value read from
        // outside (an arm written as a name: `if c then a else 0`) has no node of its own in the
        // region at all: the merge reads it through the with-port of that arm.
        const auto joinValues = draft.view().armResultsOf(pick);
        for (size_t i = 0; i < regions.size() && i < joinValues.size(); ++i) {
            if (i != *arm) {
                work.push_back(joinValues[i]);
            }
        }
        std::vector<bool> queued(draft.nodeSlotCount(), false);
        while (!work.empty()) {
            const gc_node_ref_t n = work.back();
            work.pop_back();
            if (n >= queued.size() || n == pick || n == join || !draft.alive(n) || queued[n]) {
                continue;
            }
            queued[n] = true;
            // What an arm reads is read through the arm's own code as well: the code goes away and
            // what it read from outside is what has to keep running.
            if (removed(n)) {
                for (auto group : {predecessorsAlong(
                         transaction,
                         n,
                         {camel::graph::EdgeKind::Data, camel::graph::EdgeKind::Sync})}) {
                    work.insert(work.end(), group.begin(), group.end());
                }
                continue;
            }
            outsideReads.push_back(n);
        }
    }

    // The statements the branch ordered, read before the join goes: what follows it in the block.
    const std::vector<gc_node_ref_t> branchOrdered(
        draft.orderUsersOf(join).begin(),
        draft.orderUsersOf(join).end());
    draft.eraseNode(pick);
    for (gc_node_ref_t n = 0; n < draft.nodeSlotCount(); ++n) {
        if (removed(n) && draft.header(n)) {
            draft.eraseNode(n);
        }
    }
    // What the branch ordered is ordered by what stands in its place
    // (`docs/design/evaluation/evaluation.cn.md` 7: an ordering is not lost when the node that
    // carried it goes). The branch held one place in its block's source order -- what was written
    // before it, then the arm it took, then what was written after it -- and the edge that said so
    // is the join's ORDER edge. The arm's code can be a value computed outside the region (the
    // effect a `let` before the branch produced), which no data edge orders against the statements
    // written after the branch, so dissolving the branch left two effects of one block free to run
    // in either order (`test/cases/opt/e9/rc02_seed9.cml`, `rc09_seed15.cml`). The place goes to
    // what stands in it: `stood` when it is a statement the branch's place keeps alive, and the
    // effects below that only the dropped arm used.
    //
    // The edge is written after the erases above: by then the arm's region is no longer an arm, and
    // an ordering between two statements of one block is what 4.6 allows (one that entered a live
    // arm is refused at commit).
    const auto *stoodHeader = stood == kInvalidNodeRef ? nullptr : draft.header(stood);
    if (stoodHeader != nullptr && stoodHeader->kind != GCNodeKind::Data &&
        stoodHeader->kind != GCNodeKind::Port) {
        std::vector<gc_node_ref_t> placeStations = branchOrdered;
        placeStations.push_back(stood);
        camel::runtime::EffectAfter placeAfter(draft, placeStations);
        for (gc_node_ref_t user : branchOrdered) {
            if (!draft.alive(user) || removed(user) || user == stood) {
                continue;
            }
            // Only between two nodes that are neither ahead of the other: a statement the place
            // already runs after needs nothing, and one the place runs after would close a cycle of
            // inputs.
            if (placeAfter.computedAfter(user, stood) || placeAfter.computedAfter(stood, user)) {
                continue;
            }
            camel::runtime::appendWait(transaction, stood, user);
            placeAfter.reset();
        }
    }
    // An effect among those reads that only the dropped arm used runs where the branch stood,
    // before the code that took its place: the branch used it, so it happens whether or not that
    // arm is taken, and it is the arm's code that runs when the arm is the taken one. The wait is
    // written on the first thing the surviving code runs -- the taken arm's chain head, or the node
    // that stands at the branch's place, or the effect the code after the branch reaches first.
    {
        std::vector<gc_node_ref_t> lost;
        for (gc_node_ref_t read : outsideReads) {
            if (!draft.alive(read)) {
                continue;
            }
            if (camel::runtime::carriesOrdering(draft, read)) {
                lost.push_back(read);
                continue;
            }
            for (gc_node_ref_t source : camel::runtime::orderedSources(transaction, read)) {
                if (std::ranges::find(lost, source) == lost.end()) {
                    lost.push_back(source);
                }
            }
        }
        std::vector<gc_node_ref_t> targets;
        const auto addTarget = [&](gc_node_ref_t n) {
            if (!draft.alive(n) || std::ranges::find(lost, n) != lost.end()) {
                return;
            }
            if (camel::runtime::carriesOrdering(draft, n)) {
                if (std::ranges::find(targets, n) == targets.end()) {
                    targets.push_back(n);
                }
                return;
            }
            for (gc_node_ref_t source : camel::runtime::orderedSources(transaction, n)) {
                if (source != n && std::ranges::find(lost, source) == lost.end() &&
                    std::ranges::find(targets, source) == targets.end()) {
                    targets.push_back(source);
                }
            }
        };
        if (armChainHead != kInvalidNodeRef) {
            addTarget(armChainHead);
        }
        addTarget(result);
        for (gc_node_ref_t user : joinValueUsers) {
            addTarget(user);
        }
        // The code written after the branch is what its place hands on to: an effect the branch ran
        // (or kept alive for the arm it did not take) is before it, not after it.
        for (gc_node_ref_t user : branchOrdered) {
            if (draft.alive(user) && !removed(user)) {
                addTarget(user);
            }
        }
        if (targets.empty()) {
            // Nothing after the branch carries an order (a branch folded to a constant nothing
            // reads): the wait goes on what reads the branch's place, so the effect still runs
            // where the branch stood.
            for (gc_node_ref_t user : joinValueUsers) {
                if (draft.alive(user) && std::ranges::find(lost, user) == lost.end() &&
                    std::ranges::find(targets, user) == targets.end()) {
                    targets.push_back(user);
                }
            }
            const auto *resultHeader = result == kInvalidNodeRef ? nullptr : draft.header(result);
            if (targets.empty() && resultHeader != nullptr &&
                resultHeader->kind != GCNodeKind::Data &&
                std::ranges::find(lost, result) == lost.end()) {
                targets.push_back(result);
            }
        }
        std::vector<gc_node_ref_t> effectStations = lost;
        effectStations.insert(effectStations.end(), targets.begin(), targets.end());
        camel::runtime::EffectAfter effectAfter(draft, effectStations);
        for (gc_node_ref_t source : lost) {
            for (gc_node_ref_t target : targets) {
                // The wait is written only between two nodes that are neither ahead of the other.
                // A place that reads the effect already runs after it -- it is the effect's own
                // argument, a gate the effect passes on, or the code the effect calls -- so there
                // is nothing to order there, and writing the edge would close a cycle of inputs.
                if (effectAfter.computedAfter(target, source) ||
                    effectAfter.computedAfter(source, target)) {
                    continue;
                }
                camel::runtime::appendWait(transaction, source, target);
                effectAfter.reset();
            }
        }
    }
    // Gates that waited only on the branch now wait on nothing; commit dissolves them.
    //
    // What is not done here: joining the block's fragments a second time, now that the arm's code
    // is code of this block. Reading the fragments of a block the arm was just merged into takes
    // the statements of a `var` that was captured and written in the same block for fragments of
    // one chain, and joining them reorders writes the capture rules keep apart (`var_capture`,
    // `captured_write_order`). The arm's fragments are joined above, where the block is still the
    // arm's own and the statements are the arm's.
    (void)eraseOrphanedChainGates(transaction);
    return true;
}

/// Replaces an element access on a constant tuple or struct by the element's value.
///
/// The body is the file's own; `camel::passes::opt::foldStaticAccess` (`static_access.h`) is the one
/// place another module reaches it, the way `immutableConstantKey` is reached below -- the rewrite
/// engine has to fold the read before a rule asks `is_constant`, and it has to be this fold, not a
/// second reading of what a static access is.
bool foldStaticAccessOnDraft(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, size_t constantBudget) {
    auto &draft        = transaction.edit();
    const auto sources = draft.normInputsOf(id);
    if (sources.empty()) {
        return false;
    }
    // The read is asked of `memberReadOf`, which answers an ACCS node and a `:op/access` call
    // alike and names the value it reads: one ordinary operand, with the place or the name as the
    // call's `with` argument (`__access_value__`, builtin/operators/struct.cpp). Asking for one
    // input's worth of a call said "not an access" about every read the front end writes, and a
    // call's payload bytes are its record, not a position. Measured on this tree the fold is
    // reached 39061 times, all of them ACCS nodes, so widening the reader changes nothing it folds
    // today.
    const auto read = camel::transforms::memberReadOf(draft, id);
    if (!read.has_value()) {
        return false;
    }
    const auto source  = staticValueOf(transaction, read->value);
    type::Type *result = draft.header(id)->dataType;
    if (!source || !source->second || !result || source->first == NullSlot) {
        return false;
    }
    slot_t value = NullSlot;
    if (read->kind == camel::runtime::MemberKind::TupleIndex &&
        source->second->code() == type::TypeCode::Tuple) {
        auto *tuple = camel::core::rtdata::fromSlot<::Tuple *>(source->first);
        if (read->place >= tuple->size()) {
            return false;
        }
        value = tuple->get<slot_t>(read->place);
    } else if (
        read->kind == camel::runtime::MemberKind::StructKey &&
        source->second->code() == type::TypeCode::Struct) {
        auto *object = camel::core::rtdata::fromSlot<::Struct *>(source->first);
        value        = object->get<slot_t>(read->key, source->second);
    } else {
        return false;
    }
    if (holdsNoValue(value, result)) {
        return false;
    }
    if (!fitsConstantBudget(value, result, constantBudget)) {
        return false; // the element is a value of its own, and one too large to hold
    }
    // The struct the field was read from is not kept once no live node reads it, so the field name
    // is the only trace of where the value came from; the constant is named by it, the way a
    // `let` names the value it binds, for a reader (the ONNX exporter) that names weights by field.
    // The field is the source value's; the folded constant's slot takes a count of its own.
    const gc_node_ref_t folded = draft.materializeBorrowedStaticValue(value, result);
    if (read->kind == camel::runtime::MemberKind::StructKey && !read->key.empty()) {
        draft.setNodeName(folded, camel::core::internSymbol(read->key));
    }
    replaceFoldResult(transaction, id, folded);
    return true;
}

/// Replaces a FILL whose template and values are all constants by the object it builds.
bool foldStaticFill(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id,
    std::deque<camel::core::mm::RootHandle> &roots, size_t constantBudget) {
    auto &draft        = transaction.edit();
    type::Type *result = draft.header(id)->dataType;
    const auto made    = camel::runtime::fillPayloadOf(draft, id);
    if (!made || !result || !type::isGCTraced(result->code())) {
        return false;
    }
    const auto source = staticValueOf(transaction, made->tmpl);
    if (!source || source->first == NullSlot) {
        return false;
    }
    std::vector<slot_t> values;
    for (gc_node_ref_t in : made->values) {
        const auto value = staticValueOf(transaction, in);
        if (!value) {
            return false;
        }
        values.push_back(value->first);
    }
    // The template carries the shape of the object the fill builds, and its own type is the one
    // that describes that shape, so its size is the size the constant would have. One above the
    // budget is not made at all: folding buys run time with compile-time memory, which a value
    // this large does not repay.
    if (!fitsConstantBudget(
            source->first,
            source->second ? source->second : result,
            constantBudget)) {
        return false;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(source->first)
                       ->clone(camel::core::mm::autoSpace(), result, false);
    // Keep the object alive until commit moves it into the graph's static area.
    roots.emplace_back(camel::core::mm::autoSpace(), object, result, "std::cxx::fold");
    camel::core::rtdata::writeRuntimeFillSlots(
        object,
        result,
        values.size(),
        [&made](size_t k) { return made->slotOf(k); },
        [&values](size_t k) { return values[k]; });
    replaceFoldResult(
        transaction,
        id,
        draft.materializeStaticValue(camel::core::rtdata::toSlot(object), result));
    return true;
}

/// Whether an integer slot read off a constant fits the signed 64-bit range the readers use.
std::optional<int64_t> integerSlotOf(slot_t value, camel::core::type::TypeCode code) {
    switch (code) {
    case camel::core::type::TypeCode::Int8:
        return camel::core::rtdata::fromSlot<int8_t>(value);
    case camel::core::type::TypeCode::Int16:
        return camel::core::rtdata::fromSlot<int16_t>(value);
    case camel::core::type::TypeCode::Int32:
        return camel::core::rtdata::fromSlot<int32_t>(value);
    case camel::core::type::TypeCode::Int64:
        return camel::core::rtdata::fromSlot<int64_t>(value);
    case camel::core::type::TypeCode::UInt8:
        return camel::core::rtdata::fromSlot<uint8_t>(value);
    case camel::core::type::TypeCode::UInt16:
        return camel::core::rtdata::fromSlot<uint16_t>(value);
    case camel::core::type::TypeCode::UInt32:
        return camel::core::rtdata::fromSlot<uint32_t>(value);
    case camel::core::type::TypeCode::UInt64: {
        const uint64_t wide = camel::core::rtdata::fromSlot<uint64_t>(value);
        if (wide > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return std::nullopt;
        }
        return static_cast<int64_t>(wide);
    }
    default:
        return std::nullopt;
    }
}

/// The item the reader asks of a runtime array literal: the sequence is a FILL over a constant
/// array template (the rounds' states, an array literal's elements), so the template states the
/// length and the values are the nodes to answer with. The reader is known by what it asks of the
/// sequence (`OperatorTable::sequenceUseOf`, `subscriptFormOf`), not by its name: an operator that
/// asks for the last item answers with the last value, one that asks for the count with a constant
/// count (or emptiness), one that takes an index with the value that index names. The values are
/// taken as the nodes they are, so a runtime array's items fold without being constant.
bool foldLiteralSequenceRead(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id,
    std::deque<camel::core::mm::RootHandle> &roots, size_t constantBudget) {
    (void)roots;
    auto &draft = transaction.edit();
    if (!isFoldable(transaction, id) || draft.withInputsOf(id).size() != 0) {
        return false;
    }
    const auto *body = reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data());
    if (body == nullptr || body->oper == camel::core::kNoOper) {
        return false;
    }
    const auto &table                    = camel::core::OperatorTable::instance();
    const camel::core::SequenceUse use   = table.sequenceUseOf(body->oper);
    const camel::ops::SubscriptForm form = table.subscriptFormOf(body->oper);
    const bool asksLast                  = use == camel::core::SequenceUse::Last;
    const bool asksCount                 = use == camel::core::SequenceUse::Count;
    const bool takesItem                 = form == camel::ops::SubscriptForm::Index;
    if ((!asksLast && !asksCount && !takesItem) ||
        (asksLast || asksCount) != (draft.normInputsOf(id).size() == 1) ||
        (takesItem && draft.normInputsOf(id).size() != 2)) {
        return false;
    }
    const auto norm     = draft.normInputsOf(id);
    const auto sequence = norm.front();
    const auto made     = camel::runtime::fillPayloadOf(draft, sequence);
    if (!made || made->fillKind != camel::runtime::GCFillKind::Array) {
        return false;
    }
    const auto source = staticValueOf(transaction, made->tmpl);
    if (!source) {
        return false;
    }
    const auto *tmpl = camel::core::rtdata::fromSlot<::Array *>(source->first);
    if (tmpl == nullptr || tmpl->rank() != 1) {
        return false;
    }
    const int64_t length = tmpl->dim(0);
    if (length < 0) {
        return false;
    }
    type::Type *resultType = draft.header(id)->dataType;
    if (resultType == nullptr) {
        return false;
    }
    if (asksCount) {
        const bool emptiness = resultType->code() == camel::core::type::TypeCode::Bool;
        if (!emptiness && !camel::core::type::isIntegerScalar(resultType->code())) {
            return false;
        }
        const slot_t result = emptiness ? camel::core::rtdata::toSlot<bool>(length == 0)
                                        : camel::core::rtdata::toSlot<int64_t>(length);
        if (!fitsConstantBudget(result, resultType, constantBudget)) {
            return false;
        }
        replaceFoldResult(transaction, id, draft.materializeStaticValue(result, resultType));
        return true;
    }
    int64_t at = 0;
    if (asksLast) {
        if (length == 0) {
            return false;
        }
        at = length - 1;
    } else {
        const auto index = staticValueOf(transaction, norm[1]);
        if (!index || index->second == nullptr) {
            return false;
        }
        const auto value = integerSlotOf(index->first, index->second->code());
        if (!value || *value < 0 || *value >= length) {
            return false;
        }
        at = *value;
    }
    for (size_t k = 0; k < made->values.size(); ++k) {
        if (static_cast<int64_t>(made->slotOf(k)) == at) {
            replaceFoldResult(transaction, id, made->values[k]);
            return true;
        }
    }
    return false;
}

/// A statement that lost its place in a chain, given one back.
///
/// A statement of a chain holds its place from both sides (`holdsChainPlace`, rewrite.h): the
/// statement written after it waits on it (`syncUsersOf`), and it waits on the one written before
/// (`syncInputsOf`). Folding takes nodes out of the chain by two routes -- `replaceNode` through
/// `replaceFoldResult`, and `eraseNode` for the arms of a pruned branch -- while the splice that
/// keeps the order (`closeChainOver`, src/kernel/runtime/draft.cpp) only fires when it can name a
/// predecessor that still stands, and silently keeps nothing when it cannot. The fold then reports
/// that it changed the graph, and the statement it took the place from is left with the
/// source-order edge alone, which carries no place (docs/design/evaluation/evaluation.cn.md 2).
/// That is how `test/cases/opt/e9/rc00_seed30.cml` ends with an `:io/println` that neither reads
/// its value nor stands in a chain, which `std::cxx::dce` reports as a defect of the compiler.
///
/// So a statement that carries the program's order (`carriesOrdering`) and has no place gets one:
/// the statement written after it -- the `ORDER` user, which is the source order the graph kept --
/// waits on it through the sync edge, with the control edge naming the same pair while the control
/// kind still exists. That is the place a chain head holds, which is what a statement whose
/// predecessor was folded is. A statement that kept a place is left alone, and so is one nothing is
/// written after: it is then the end of the chain, which is the end of the graph.
size_t placeLostStatements(camel::runtime::GraphTransaction &transaction) {
    // The question is asked of the read-only view first. Asking for the edit handle marks the
    // transaction as written, and a graph written by a pass is a graph the engine commits -- and
    // checks (`Runtime graph ... breaks its edge invariants`). A graph this function has nothing to
    // do in must be left as untouched as it was found (`resident_cpu_block.cml`).
    const auto &view = transaction.graph();
    std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> plan;
    for (gc_node_ref_t id = 0; id < view.nodeSlotCount(); ++id) {
        if (!view.alive(id) || view.header(id) == nullptr) {
            continue;
        }
        if (view.isInChain(id)) {
            continue; // it holds its place
        }
        if (!camel::runtime::carriesOrdering(view, id)) {
            continue; // a value, not a statement: it needs no place
        }
        const auto *idHeader = view.header(id);
        if (idHeader->kind == GCNodeKind::Loop || idHeader->kind == GCNodeKind::Each) {
            // What waits on a loop is inside one of its regions, not written after it. An each owns
            // regions the same way and gets the same answer for the same reason: this repair pairs
            // a statement with the statement written after it, and one of those successors of an
            // each is a statement of its body -- the place that link states is the region's, not
            // this function's to write.
            continue;
        }
        for (gc_node_ref_t next : view.orderUsersOf(id)) {
            if (next == id || !view.alive(next) || view.hasWaits(next)) {
                continue; // it already follows something in the chain
            }
            const auto *nextHeader = view.header(next);
            // Only a statement waits. A node that owns a region stands for what runs inside it, so
            // the place it holds is the region's, and a sync edge this repair ended on one would
            // state a link between a statement and a region owner rather than between two
            // statements of one block; a plain GATE takes its wait from the block or the region it
            // hands on. Which kinds own a region is the kind table's answer
            // (`ownsControlRegions`); this repair also refuses to end on a GATE, which owns none:
            // the repair hands the wait on through it rather than making it the statement that
            // waits, so the GATE is a rule of this repair and not a kind that owns a region.
            // `carriesOrdering` answers "yes" for all of them (the two sentences above), so it is
            // the second gate here: whether a sync edge may *end* on one is `canEndSyncEdge`'s
            // answer (`is_chain_statement` of a node that still owns a region), and a rewrite that
            // spliced a region away takes that answer with it -- this repair is not the writer that
            // decides.
            if (camel::runtime::ownsControlRegions(nextHeader->kind) ||
                nextHeader->kind == GCNodeKind::Gate ||
                !camel::runtime::carriesOrdering(view, next)) {
                continue;
            }
            // ... and both ends are statements whose running is the reason the place exists: a pure
            // computation needs no place, and giving one to it is what turned a read of a variable
            // into a node that waits on its branch (`used_arm_exit.cml`).
            if (camel::runtime::isPureOper(transaction, id) ||
                camel::runtime::isPureOper(transaction, next)) {
                continue;
            }
            // A chain joins two statements of one block (`sameSyncBlock`,
            // src/kernel/runtime/draft.cpp): an edge that crosses a block boundary is what the edge
            // invariants refuse (`sync edge
            // ... joins two blocks`), and a statement in another block takes its place in that
            // block's chain, not here (docs/design/graph-model/model.cn.md 5.2).
            if (!camel::runtime::sameSyncBlock(view, id, next)) {
                continue;
            }
            plan.emplace_back(id, next);
            break;
        }
    }
    if (plan.empty()) {
        return 0;
    }
    auto &draft = transaction.edit();
    for (const auto &[id, next] : plan) {
        if (!draft.alive(id) || !draft.alive(next)) {
            continue;
        }
        const gc_node_ref_t only[1] = {id};
        draft.setChainInputs(next, only);
    }
    return plan.size();
}
// ---------------------------------------------------------------- merging identical expressions

/// The identity of two expressions is `MergeKey` (rewrite.h), built by `mergeKeyOf` there, so that
/// the fold screen can admit the graphs this merge writes without a second copy of what it
/// compares. The nodes of one key, each a candidate a later node may be merged into.
using MergeSeen = std::map<MergeKey, std::vector<gc_node_ref_t>>;

/// Two identical expressions over an object that is changed in place are not one value: a write may
/// lie between them (`len(a)`, `a = a->append<4>`, `len(a)`). The object may be passed to the
/// writer under this node, or be the one a variable holds (`:var/get`), which every other reference
/// to the variable reaches. Neither expression is merged.
bool readsWrittenOrVariable(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
        for (gc_node_ref_t in : inputs) {
            const auto *h = draft.header(in);
            // A read of a cell is an operator that declares an access to a variable.
            if (isWrittenInPlace(draft, in) || (h && h->kind == GCNodeKind::Oper &&
                                                camel::core::OperatorTable::instance().touchesClass(
                                                    camel::runtime::operIdOf(transaction, in),
                                                    camel::core::sem::ResourceClass::Variable))) {
                return true;
            }
        }
    }
    return false;
}

/// Merges the pure expression `id` into an earlier one of the same key, or records it as a
/// candidate for the ones after it. Two expressions whose inputs differ only in the gates they pass
/// through compute one value: a gate forwards the value it reads and changes nothing else
/// (camel::runtime::ungated, camel/runtime/draft.h; docs/design/graph-model/model.cn.md 5.2, 5.3).
/// The gate keeps its place and its wait either way, so this merges the computation and leaves the
/// order it carried. The users of a merged node are put on `work`, so that a node is keyed again
/// after an operand of its became the node it now reads -- the sweep that merges a chain of
/// duplicates reaches its end instead of merging one level. True when `id` was merged.
bool mergeIntoEarlier(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id,
    const std::vector<std::vector<uint64_t>> &regions, MergeSeen &seen,
    std::deque<gc_node_ref_t> &work, size_t &merged) {
    auto &draft     = transaction.edit();
    MergeKey key = mergeKeyOf(draft, id, regions[id], camel::core::tag::permissionsOf(draft, id));
    std::vector<gc_node_ref_t> &candidates = seen[std::move(key)];
    if (camel::runtime::isReplaceable(transaction, id)) {
        for (gc_node_ref_t kept : candidates) {
            // A candidate may have been folded away since it was recorded (the fold stage keeps
            // the table across its visits): a node that is gone is not one to merge into.
            if (!draft.alive(kept) || camel::runtime::reaches(transaction, id, kept)) {
                continue;
            }
            const auto attrs = camel::core::attr::merge(draft.nodeAttrs(kept), draft.nodeAttrs(id));
            if (!attrs.has_value()) {
                continue;
            }
            std::vector<gc_node_ref_t> users;
            for (gc_node_ref_t user : draft.normUsersOf(id)) {
                users.push_back(user);
            }
            for (gc_node_ref_t user : draft.withUsersOf(id)) {
                users.push_back(user);
            }
            draft.setNodeAttrs(kept, *attrs);
            camel::runtime::replaceNode(transaction, id, kept);
            for (gc_node_ref_t user : users) {
                work.push_back(user);
            }
            ++merged;
            return true;
        }
    }
    candidates.push_back(id);
    return false;
}

size_t foldDraft(
    camel::runtime::GraphTransaction &transaction, camel::core::context::Context &ctx,
    std::deque<camel::core::mm::RootHandle> &roots, size_t constantBudget) {
    auto &draft   = transaction.edit();
    size_t folded = 0;
    // The worklist: every node slot is seeded once, and a fold puts back the nodes that read what
    // was folded, so a node is asked again only when something it reads changed. The graph order is
    // almost always a topological one, in which case the seed alone settles every node in one pass;
    // the push is what settles an order that is not (the Camel rule fold reaches the same fixpoint
    // by asking its rules again until a round changes nothing).
    std::deque<gc_node_ref_t> work;
    for (gc_node_ref_t seed = 0; seed < draft.nodeSlotCount(); ++seed) {
        work.push_back(seed);
    }
    const auto regions = armRegions(transaction);
    MergeSeen mergeSeen;
    // Puts the users of a node this visit folded back on the worklist, whatever the body did to
    // reach its `continue`: the users are read before the body edits, since replacing a node takes
    // its users with it.
    struct RequeueOnFold {
        std::deque<gc_node_ref_t> &work;
        const std::vector<gc_node_ref_t> users;
        const size_t &folded;
        const size_t before;
        ~RequeueOnFold() {
            if (folded != before) {
                for (gc_node_ref_t user : users) {
                    work.push_back(user);
                }
            }
        }
    };
    for (bool changed = true; changed;) {
        changed = false;
        while (!work.empty()) {
            const gc_node_ref_t id = work.front();
            work.pop_front();
            if (!draft.alive(id)) {
                continue;
            }
            std::vector<gc_node_ref_t> users;
            for (gc_node_ref_t user : draft.normUsersOf(id)) {
                users.push_back(user);
            }
            for (gc_node_ref_t user : draft.withUsersOf(id)) {
                users.push_back(user);
            }
            const RequeueOnFold requeue{work, std::move(users), folded, folded};
            // A branch whose condition is static is replaced by the taken arm.
            if (const auto *h = draft.header(id); h && h->kind == GCNodeKind::Pick) {
                if (pruneBranch(transaction, id)) {
                    ++folded;
                    changed = true;
                }
                continue;
            }
            // An element projected out of a tuple built in this graph is the value filled there;
            // an element of a constant tuple or struct is a constant. The four node kinds that
            // still spell these operators are asked by their shape
            // (`camel/execute/shaped_operators.h`).
            if (const auto *h = draft.header(id);
                h &&
                camel::runtime::nodeOperatorOf(draft, id) == camel::runtime::NodeOperator::Access &&
                isFoldable(transaction, id)) {
                const gc_node_ref_t value = camel::runtime::resolveTupleProjection(draft, id);
                if (value != id) {
                    replaceFoldResult(transaction, id, value);
                    ++folded;
                    changed = true;
                } else if (foldStaticAccessOnDraft(transaction, id, constantBudget)) {
                    ++folded;
                    changed = true;
                }
                continue;
            }
            // A tuple, struct or array built from constants is a constant.
            if (const auto *h = draft.header(id);
                h &&
                camel::runtime::nodeOperatorOf(draft, id) == camel::runtime::NodeOperator::Fill &&
                isFoldable(transaction, id)) {
                if (foldStaticFill(transaction, id, roots, constantBudget)) {
                    ++folded;
                    changed = true;
                }
                continue;
            }
            if (!camel::runtime::isPureOper(transaction, id)) {
                continue;
            }
            // A reader of a runtime array literal asks a question of a sequence whose length the
            // template states: the last item, the count or its emptiness, or a constant-index item.
            // What the operator asks is its declared sequence use and subscript form, so a reader
            // is known by its question, not by its name.
            if (foldLiteralSequenceRead(transaction, id, roots, constantBudget)) {
                ++folded;
                changed = true;
                continue;
            }
            // A pure operator that is its ordinary operand 0's value and touches no resource
            // (`OperatorTable::valueIdentity`: the public `tiles:upload` and `tiles:download`)
            // is a value identity. A constant's value lives on the host and is not moved
            // (docs/design/targets/gpu/values.cn.md 4), so a call over a constant becomes that
            // constant itself; running it would move the constant and leave the graph carrying
            // a device value as a constant. Only a constant operand is replaced: a call over a
            // changing value stays where it is, to move that value at the boundary it names.
            {
                const auto *foldBody =
                    reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data());
                const auto normInputs = draft.normInputsOf(id);
                if (foldBody != nullptr && foldBody->oper != camel::core::kNoOper &&
                    camel::core::OperatorTable::instance().valueIdentity(foldBody->oper) &&
                    normInputs.size() == 1 && draft.withInputsOf(id).empty() &&
                    isFoldable(transaction, id)) {
                    const auto operand = staticValueOf(transaction, normInputs.front());
                    const auto *out    = draft.header(id);
                    if (operand && operand->second && out && out->dataType &&
                        operand->second->equals(out->dataType) &&
                        fitsConstantBudget(operand->first, operand->second, constantBudget)) {
                        replaceFoldResult(transaction, id, normInputs.front());
                        ++folded;
                        changed = true;
                        continue;
                    }
                }
            }
            // An operator whose result is its holder's own storage, which the program may write
            // (`OperatorTable::freshResult`; `:struct/copy_arr` is the private copy a loop state
            // starts from), is not evaluated: a constant in its place is one value every run of the
            // graph shares, and the in-place append that follows would carry one run's elements
            // into the next (design principles 14.5: writing in place needs the value to be no one
            // else's). The fact is declared with the operator, and the Camel fold asks the same one
            // (`is_operation`, src/stdlib/opt.cml), so neither pass knows an operator by name.
            {
                const auto *foldBody =
                    reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data());
                if (foldBody != nullptr && foldBody->oper != camel::core::kNoOper &&
                    camel::core::OperatorTable::instance().freshResult(foldBody->oper)) {
                    continue;
                }
            }
            // A pass call (`std:opt`, `std:nvm`, ...) is not a constant expression: its
            // operator is the pass's own, so evaluating it here would run the pass over its
            // arguments in the middle of the optimizer's folding. The static-args view this
            // fold builds carries no operator identity either, which is the empty URI the pass
            // call operator's assertion names. The call stays as written, to run with the
            // program.
            {
                const auto *foldBody =
                    reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data());
                if (foldBody != nullptr && foldBody->oper != camel::core::kNoOper &&
                    ::passKernelOf(foldBody->oper) != nullptr) {
                    continue;
                }
            }
            // Two identical expressions fold to two constants, and a constant that is an object
            // (the shape a `tensor:shape` reads off a type) keeps its identity, so expressions
            // over the two would never be one expression again. An expression that is about to
            // fold is merged into an equal earlier one first, as the merge stage would have.
            if (id < regions.size() && isFoldable(transaction, id) &&
                !isWrittenInPlace(draft, id) && !readsWrittenOrVariable(transaction, id) &&
                mergeIntoEarlier(transaction, id, regions, mergeSeen, work, folded)) {
                changed = true;
                continue;
            }
            // A node that cannot be replaced (the head of a branch arm) is still evaluated, to
            // tell the user of a constant that faults where it is written.
            const bool foldable = isFoldable(transaction, id);
            auto with           = staticArgs(transaction, draft.withInputsOf(id));
            auto norm           = staticArgs(transaction, draft.normInputsOf(id));
            if (!with || !norm) {
                if (!foldable) {
                    continue;
                }
                // Not all arguments are constants, but their types may fix the result (e.g. the
                // shape of a tensor whose type carries it).
                if (foldFromTypes(transaction, id, roots, constantBudget)) {
                    ++folded;
                    changed = true;
                }
                continue;
            }
            const auto *body = reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data());
            operator_t op    = body->op;
            if (!op) {
                auto found = ctx.execMgr().find(std::string(body->uri()));
                if (!found) {
                    continue;
                }
                op = *found;
            }
            type::Type *resultType = draft.header(id)->dataType;
            with->setResultType(resultType);
            norm->setResultType(resultType);
            slot_t result = NullSlot;
            try {
                result = (*op)(*with, *norm, ctx);
            } catch (const camel::core::error::RuntimeFault &fault) {
                // A constant expression that can only fault (`1 / 0`) is not folded: it is
                // left as written, to fault with its position if the run reaches it, so the
                // program behaves the same with and without the pass. The user is told once,
                // where the expression is written (design principles 3.6).
                // `fail` is the exception: it states a fault on purpose, and the warning is for
                // the accident.
                if (body->oper != camel::core::constructedOperators().fail) {
                    raisePassWarning(
                        ctx,
                        camel::core::error::RuntimeDiag::ConstantExpressionFaults,
                        draft.nodeOrigin(id),
                        fault.what());
                }
                continue;
            } catch (...) {
                continue; // leave the failure to be reported when the program runs
            }
            if (!foldable) {
                continue;
            }
            if (holdsNoValue(result, resultType)) {
                // The lowering returned the zero slot for the case its tag does not select: no
                // constant goes where the type promises an object (see holdsNoValue).
                continue;
            }
            if (!fitsConstantBudget(result, resultType, constantBudget)) {
                // The value is above what the pass may materialize: the computation that builds
                // it stays in the graph (design principles 10.5). It is not truncated and not
                // refused -- the program means the same, only less folded.
                continue;
            }
            if (resultType && type::isGCTraced(resultType->code()) && result != NullSlot) {
                // Keep the value alive until commit moves it into the graph's static area.
                roots.emplace_back(
                    camel::core::mm::autoSpace(),
                    camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result),
                    resultType,
                    "std::cxx::fold");
            }
            const gc_node_ref_t value = draft.materializeStaticValue(result, resultType);
            replaceFoldResult(transaction, id, value);
            ++folded;
            changed = true;
        }
        // Constants can sharpen the types downstream (a reshape to a now constant shape), which
        // the type folders turn into further constants, and a sharpened type is a change no node's
        // visit announced: the next round is seeded with every slot again.
        if (changed) {
            (void)camel::runtime::reinferDraftTypes(draft);
            work.clear();
            for (gc_node_ref_t seed = 0; seed < draft.nodeSlotCount(); ++seed) {
                work.push_back(seed);
            }
        }
    }
    const size_t removed = eraseOrphanedChainGates(transaction);
    camel::runtime::resolvePlaceForks(transaction.edit());
    // The place repair only runs for a graph this round folded something in. A graph the pass's
    // screen skipped is a graph the pass promises not to write (`check_screens`), and a statement
    // with no place is a state folding makes here -- not a state the pass goes looking for in a
    // graph it did not fold.
    if (folded > 0 || removed > 0) {
        // Not counted as a fold: it gives a statement back the place a fold took from it, and a
        // count of its own would run another round of folding for a graph that has nothing left to
        // fold (that extra round reaches a place-check of its own, and a sync edge across two
        // blocks is what it finds -- `resident_cpu_block.cml`).
        (void)placeLostStatements(transaction);
    }
    return folded + removed;
}

// ---------------------------------------------------------------- cse

size_t cseDraft(camel::runtime::GraphTransaction &transaction) {
    auto &draft        = transaction.edit();
    const auto regions = armRegions(transaction);
    // The numeric permissions are part of the key: two otherwise identical operations granted
    // different permissions (design principles 8.5) may compute different bits, and merging
    // them would give one of them permissions it was not granted, or take some away. They are
    // not merged (docs/design/operators/permissions.cn.md 5).
    // The node attributes are not part of the key: each attribute's key says whether two
    // nodes that differ in it may become one and what the one keeps (attr::merge). The nodes
    // of one key, each a candidate a later node may be merged into.
    MergeSeen seen;
    size_t merged = 0;

    // Equal scalar constants are one value: merge their DATA nodes first, so expressions over
    // separately written literals (`n * 7` twice) become identical. GC-traced constants keep
    // their identity (objects may be compared by reference). staticValueOf() leaves out
    // constants that are written in place.
    std::map<std::tuple<type::Type *, slot_t, std::vector<uint64_t>>, gc_node_ref_t> constants;
    std::map<std::tuple<type::Type *, std::string, std::vector<uint64_t>>, gc_node_ref_t>
        stringConstants;
    // A returned constant is a value like any other: the return node names what it hands out,
    // it does not pin the constant copy, so an equal earlier constant may take its place.
    const auto constantReplaceable = [&](gc_node_ref_t id) {
        return camel::runtime::isReplaceable(transaction, id) || id == draft.returnNode();
    };
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        // A merge still closes its PICK and carries the condition and selected arm's effects.
        // A GATE that holds a place in a chain carries it. Neither is replaced by its value.
        if (const auto *h = draft.header(id);
            h && (draft.view().isBranchValue(id) || isSyncWaitingGate(transaction, id))) {
            continue;
        }
        const auto value = staticValueOf(transaction, id);
        if (!value || !value->second) {
            continue;
        }
        // A string is immutable and has no identity a program can observe, so two constants with
        // the same text are one value, like two integers: the field name of a member read
        // (`:op/access_key`) is one, and two reads of the same field of one value are one
        // expression only when the two names are one node.
        if (const auto key =
                camel::passes::generic::immutableConstantKey(value->second, value->first)) {
            auto [it, inserted] =
                stringConstants.try_emplace({value->second, *key, regions[id]}, id);
            if (!inserted && constantReplaceable(id) &&
                !camel::runtime::reaches(transaction, id, it->second)) {
                camel::runtime::replaceNode(transaction, id, it->second);
                ++merged;
            }
            continue;
        }
        if (type::isGCTraced(value->second->code())) {
            continue;
        }
        auto [it, inserted] = constants.try_emplace({value->second, value->first, regions[id]}, id);
        if (!inserted && constantReplaceable(id) &&
            !camel::runtime::reaches(transaction, id, it->second)) {
            camel::runtime::replaceNode(transaction, id, it->second);
            ++merged;
        }
    }

    std::deque<gc_node_ref_t> work;
    for (gc_node_ref_t seed = 0; seed < draft.nodeSlotCount(); ++seed) {
        work.push_back(seed);
    }
    while (!work.empty()) {
        const gc_node_ref_t id = work.front();
        work.pop_front();
        if (!draft.alive(id)) {
            continue;
        }
        if (!camel::runtime::isPureOper(transaction, id) || isWrittenInPlace(draft, id) ||
            readsWrittenOrVariable(transaction, id)) {
            continue;
        }
        (void)mergeIntoEarlier(transaction, id, regions, seen, work, merged);
    }
    return merged;
}

// ---------------------------------------------------------------- dce

/**
 * For a GATE with no users at all, check that erasing it loses no ordering: every node it
 * waits on is a pure value, or has another user through which it still reaches the exit.
 * Gates with control users do not need this check: replaceNode transfers their dependencies
 * to those users, including an effect whose only current successor is the gate. A wait is read in
 * either kind: a statement of a `sync` block is waited on through the sync edge, and one of those
 * would be reached by nothing once the gate goes unless it has a user of its own.
 */
bool gateInputsSurvive(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t gate) {
    const auto &draft = transaction.graph();
    for (const auto &inputs : std::views::single(draft.dependenciesOf(gate))) {
        for (gc_node_ref_t in : inputs) {
            if (camel::runtime::isValueOnly(transaction, in)) {
                continue;
            }
            size_t users = 0;
            for (auto group :
                 {draft.normUsersOf(in),
                  draft.withUsersOf(in),
                  draft.syncUsersOf(in)}) {
                for (gc_node_ref_t user : group) {
                    users += user != gate ? 1 : 0;
                }
            }
            if (users == 0) {
                return false;
            }
        }
    }
    return true;
}

/// With valuesOnly, only the nodes that are no more than their value: constants and pure
/// operations (also casts, copies, accesses and fills) that no node reads; gates and syncs stay.
size_t dceDraft(camel::runtime::GraphTransaction &transaction, bool valuesOnly = false) {
    auto &draft           = transaction.edit();
    size_t removed        = 0;
    for (bool changed = true; changed;) {
        changed = false;
        for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            // A GATE only forwards its value once its control inputs ran. When no node reads the
            // value it is a wait that also depends on a value, and it goes the same way: the
            // nodes that wait on it wait on what it waited on instead (its control inputs and
            // the ordered nodes its value came from). Keeping such a GATE because other nodes
            // wait on it kept its value alive for nothing: a closure that is only called
            // through a branch stayed read by the dead GATE, and the export could not split
            // that call across the branch. A GATE that nothing uses at all stays when it is the
            // only way something it waits on reaches the exit.
            const auto *h = draft.header(id);
            const bool isDeadGate =
                !valuesOnly && h && h->kind == GCNodeKind::Gate &&
                (!draft.waitUsersOf(id).empty() || gateInputsSurvive(transaction, id));
            if ((camel::runtime::isDeadWhenUnread(transaction, id) || isDeadGate) &&
                // A control region's result is read by its owner through the use relation, even
                // when the owner has no input port for it (a loop filter's test, a region JOIN's
                // segment): both user lists already name the owner, so only a value nothing reads
                // is left here. An annotation region's result is not required, so its unread value
                // is still dead.
                draft.normUsersOf(id).empty() && draft.withUsersOf(id).empty() &&
                camel::runtime::isReplaceable(transaction, id) &&
                !camel::runtime::removalStrandsAnObservedRun(transaction, id)) {
                // The statement that goes away may be the last reader of an effect, or of a
                // computation that may fault, written inside it (`println(5) - 1` read by nothing).
                // Its value is unread -- that is why it goes -- so there is no reader to hand the
                // node's wait to: what stands in its place is a `GATE` reading that node's own
                // value, and the gate takes the place the statement had in the chain, with the node
                // as its sync predecessor. The node then keeps the use that says it runs, instead
                // of being reached only by the order of the chain that passed through the
                // statement (design principles 3.3 as amended, 9.7).
                if (!draft.syncUsersOf(id).empty()) {
                    bool handed = true;
                    if (h->kind == GCNodeKind::Gate && draft.soleWaitOf(id) != kInvalidNodeRef) {
                        handed = draft.handChainPlaceTo(id, draft.soleWaitOf(id));
                    } else if (
                        h->kind == GCNodeKind::Gate &&
                        camel::runtime::waitsHoldItsLastReads(transaction, id)) {
                        // The waits already hold every last read of the gate's value and are
                        // handed to the nodes that take its place: a keeper would only make
                        // another unread GATE with the same waits (`waitsHoldItsLastReads`).
                    } else {
                        const gc_node_ref_t stood =
                            camel::runtime::keepThroughValue(transaction, id, kInvalidNodeRef);
                        if (stood != kInvalidNodeRef) {
                            handed = draft.handChainPlaceTo(id, stood);
                        }
                    }
                    // The statements that would take the place have none: the gate is the fork
                    // that keeps the ordering from closing on itself, so it stays.
                    if (!handed) {
                        continue;
                    }
                }
                camel::runtime::replaceNode(transaction, id, kInvalidNodeRef);
                ++removed;
                noteSweepRemoval(h ? h->kind : camel::runtime::GCNodeKind::Dead);
                changed = true;
            }
        }
    }
    return removed;
}

} // namespace

namespace camel::passes::opt {

/// The static-access fold, exported for a pass that must see the constant before it matches
/// (`static_access.h`). The body stays the file's own (`foldStaticAccessOnDraft`) and this is the one
/// place another module reaches it -- the same shape `immutableConstantKey` has below: not a second
/// copy, an entry.
bool foldStaticAccess(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, size_t constantBudget) {
    return foldStaticAccessOnDraft(transaction, id, constantBudget);
}

} // namespace camel::passes::opt

namespace camel::passes::generic {

std::optional<std::string> immutableConstantKey(const camel::core::type::Type *ty, slot_t value) {
    if (ty == nullptr || ty->code() != type::TypeCode::String) {
        return std::nullopt;
    }
    const auto *text = camel::core::rtdata::fromSlot<::String *>(value);
    return text == nullptr ? std::nullopt : std::optional<std::string>(text->toString());
}

/// The type-folder fold (rewrite.h): a pure operator whose argument types fix its result is that
/// constant. It lives here, outside the file's own namespace, because two drivers reach it -- the
/// `std::cxx::fold` stage below (`foldDraft`) and `foldTypedOperators` -- and a second copy of it
/// would be a second answer to the same question.
bool foldFromTypes(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id,
    std::deque<camel::core::mm::RootHandle> &roots, size_t constantBudget) {
    auto &draft = transaction.edit();
    const auto *folder = camel::core::OperatorTable::instance().typeFolder(
        camel::runtime::operIdOf(transaction, id));
    type::Type *resultType = draft.header(id)->dataType;
    // The arguments as the operator's kernel reads them (with-arguments after the ordinary ones
    // when it takes them so); an operator with other with-arguments is not folded.
    const camel::runtime::KernelArguments arguments = camel::runtime::kernelArgumentsOf(draft, id);
    if (!folder || !resultType || !arguments.with.empty()) {
        return false;
    }
    std::vector<type::Type *> types;
    std::vector<type::StaticArg> statics;
    for (gc_node_ref_t in : arguments.norm) {
        const auto *h = draft.header(in);
        if (!h || !h->dataType) {
            return false;
        }
        types.push_back(h->dataType);
        const auto value = staticValueOf(transaction, in);
        statics.push_back(value ? std::optional<slot_t>(value->first) : std::nullopt);
    }
    const auto result = (*folder)(types, statics, camel::core::mm::autoSpace());
    if (!result || holdsNoValue(*result, resultType)) {
        return false;
    }
    if (!fitsConstantBudget(*result, resultType, constantBudget)) {
        return false; // the value is above the budget: the computation that builds it stays
    }
    if (type::isGCTraced(resultType->code()) && *result != NullSlot) {
        // Keep the value alive until commit moves it into the graph's static area.
        roots.emplace_back(
            camel::core::mm::autoSpace(),
            camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(*result),
            resultType,
            "std::cxx::fold");
    }
    replaceFoldResult(transaction, id, draft.materializeStaticValue(*result, resultType));
    return true;
}

} // namespace camel::passes::generic

const Function *ConstantFoldPass::apply(const camel::runtime::Program *program, std::ostream &) {
    std::deque<camel::core::mm::RootHandle> roots;
    return passResultFunction(rewriteReachableGraphs(
        context_,
        program,
        "std::cxx::fold",
        [&](camel::runtime::GraphTransaction &transaction) {
            return foldDraft(transaction, *context_, roots, constantBudgetBytes_);
        },
        nullptr,
        nullptr,
        mayFold));
}

const camel::runtime::Program *foldTypedOperators(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    size_t constantBudgetBytes) {
    // The values the fold materializes are rooted for the whole call, so they are alive when each
    // graph's commit moves them into its static area.
    std::deque<camel::core::mm::RootHandle> roots;
    return rewriteReachableGraphs(
        context,
        program,
        "std::cxx::fold",
        [&](camel::runtime::GraphTransaction &transaction) {
            auto &draft   = transaction.edit();
            size_t folded = 0;
            for (bool changed = true; changed;) {
                changed = false;
                for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                    const auto *h = draft.header(id);
                    // The node must be one whose value may be replaced where it stands: a branch
                    // arm's head or a statement of a chain keeps its place, and `foldDraft` asks
                    // the same question of the same nodes.
                    if (!h || h->kind != GCNodeKind::Oper ||
                        !camel::runtime::isPureOper(transaction, id) ||
                        !isFoldable(transaction, id)) {
                        continue;
                    }
                    if (foldFromTypes(transaction, id, roots, constantBudgetBytes)) {
                        ++folded;
                        changed = true;
                    }
                }
                // A folded shape sharpens the type of what reads it (a reshape to a now constant
                // shape), and that type is what its own folder reads: the stage goes round again,
                // as `foldDraft` does after any fold.
                if (changed) {
                    (void)camel::runtime::reinferDraftTypes(draft);
                }
            }
            return folded;
        },
        nullptr,
        nullptr,
        mayFold);
}

const Function *
CommonSubexpressionPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(rewriteReachableGraphs(
        context_,
        program,
        "std::cxx::cse",
        cseDraft,
        nullptr,
        nullptr,
        mayMerge));
}

const Function *DeadCodePass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(rewriteReachableGraphs(
        context_,
        program,
        "std::cxx::dce",
        [&](camel::runtime::GraphTransaction &transaction) {
            return dceDraft(transaction, valuesOnly_);
        },
        nullptr,
        nullptr,
        mayRemoveDead));
}

const Function *OrderReductionPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(rewriteReachableGraphs(
        context_,
        program,
        "std::cxx::order",
        [](camel::runtime::GraphTransaction &transaction) {
            return camel::runtime::reduceOrderDependencies(transaction);
        },
        nullptr,
        nullptr,
        mayReduceOrder));
}

const camel::runtime::Program *simplifyGraph(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const OptimizeRewriteConfig &baseConfig, std::ostream &os, size_t maxRounds,
    GraphIRPass *caller) {
    // One growth budget for all rounds: each round unrolls a recursion with constant arguments
    // one level further, so a budget per round would only be reached after maxRounds of them.
    size_t growthSpent           = 0;
    OptimizeRewriteConfig config = baseConfig;
    if (!config.growthSpentNodes) {
        config.growthSpentNodes = &growthSpent;
    }
    RewriteMemo memo;
    /// The contents of every graph `p` reaches, by name (see graphContentHash). Two graphs of one
    /// name -- a graph and a newer version of it are one name -- are one entry, sorted, so a name
    /// that appears twice is compared as a set. A graph's revision is part of the reading: a round
    /// that changes a reference table entry (a call's callee, a by-name reference) without
    /// changing a node record or an edge still changed that graph, and the warning names a graph
    /// the round changed, not a graph whose nodes differ.
    const auto graphContentsOf = [&](const camel::runtime::Program *p) {
        std::map<std::string, std::vector<std::pair<uint64_t, uint64_t>>> contents;
        camel::runtime::RuntimeGraphDraftSession session(context, p);
        for (auto *graph : session.collectReachableRuntimeGraphs()) {
            contents[graph->name()].emplace_back(graphContentHash(*graph), graph->revision());
        }
        for (auto &entry : contents) {
            std::sort(entry.second.begin(), entry.second.end());
        }
        return contents;
    };
    /// The graphs whose contents differ between the two readings. A name the later reading has and
    /// the earlier one does not is a graph the round added.
    const auto graphsChangedBy = [](const auto &before, const auto &after) {
        std::vector<std::string> changed;
        for (const auto &entry : after) {
            const auto found = before.find(entry.first);
            if (found == before.end() || found->second != entry.second) {
                changed.push_back(entry.first);
            }
        }
        return changed;
    };
    std::vector<std::string> stoppedShort;
    const auto finish = [&](const camel::runtime::Program *result) {
        return rewriteReachableGraphs(
            context,
            result,
            "std::cxx::order",
            [](camel::runtime::GraphTransaction &transaction) {
                return camel::runtime::reduceOrderDependencies(transaction);
            },
            nullptr,
            &memo,
            mayReduceOrder,
            config.checkScreens);
    };
    for (size_t round = 0; round < maxRounds; ++round) {
        const bool lastRound = round + 1 == maxRounds;
        // What the last round changes is what the message about a bound reached says, so its
        // contents are taken before the round (a round is every stage below, and the graphs a
        // stage adds -- a specialization of a call -- are graphs the round changed).
        std::map<std::string, std::vector<std::pair<uint64_t, uint64_t>>> contentsBefore;
        if (lastRound) {
            contentsBefore = graphContentsOf(program);
        }
        bool optChanged = false;
        // The record the round's inliner made, and in it the call it left because the growth budget
        // is spent (if it left one). The engine hands the record back (`applyOptimizeRewritePass`,
        // camel/passes/opt/inline/engine.h), so the round asks the run it just made rather than a
        // value a later pass has to keep fresh on the context; the same record is the pass fact
        // onnx::export_model reads. `InlineDecline::GrowthBudget` is the reason the engine only
        // gives a call it would otherwise have inlined (the owner cap and the strategy are asked
        // first, engine.cpp), so a round that changed nothing while one of these was left did not
        // reach a fixed point -- it reached the budget. The two do not print the same sentence
        // (`std::opt: fixpoint after N round(s)` is for a settled optimizer only), so a spent
        // budget is not read as one.
        std::shared_ptr<const InlineReport> inlineReport;
        program = applyOptimizeRewritePass(context, program, config, &optChanged, &inlineReport);
        const InlineDeclined *leftForBudget =
            inlineReport != nullptr ? inlineReport->firstLeftFor(InlineDecline::GrowthBudget)
                                    : nullptr;
        // The fusion stage is the library pass (`opt::fuse`, stdlib/opt.cml): the C++ optimizer has
        // no second implementation of it. It runs after inlining has put a stream producer and its
        // consumer in one graph and before folding, so the rest of the round reads the fused graph;
        // its change joins the counts below that decide whether the round reached a fixed point.
        // A program with no stream construct has nothing fusion can join: the pass is not run, so
        // it neither opens `view`/`edit` over ordinary loops nor loads the library modules whose
        // tensor tangent space would change the operators a gradient is built with.
        size_t fused            = 0;
        bool hasStreamConstruct = false;
        for (const camel::runtime::GCGraph *graph : program->graphs()) {
            if (camel::runtime::firstStreamConstruct(*graph).found()) {
                hasStreamConstruct = true;
                break;
            }
        }
        if (hasStreamConstruct) {
            PassRunResult fusion = applyRegisteredPass(program, "opt::fuse", context, os, caller);
            if (fusion.program == nullptr) {
                return nullptr;
            }
            program = fusion.program;
            // The program is what this pass goes on with; the function value the step handed on
            // with it is not the answer, so the reference the result carried comes back here.
            fusion.releaseFunction();
            if (fusion.changed) {
                ++fused;
            }
        }
        std::deque<camel::core::mm::RootHandle> roots;
        size_t folded = 0, merged = 0, simplified = 0, removed = 0;
        program = rewriteReachableGraphs(
            context,
            program,
            "std::cxx::fold",
            [&](camel::runtime::GraphTransaction &transaction) {
                return foldDraft(transaction, *context, roots, config.constantBudgetBytes);
            },
            &folded,
            &memo,
            mayFold,
            config.checkScreens);
        program = rewriteReachableGraphs(
            context,
            program,
            "std::cxx::cse",
            cseDraft,
            &merged,
            &memo,
            mayMerge,
            config.checkScreens);
        // The algebraic stage is the pass itself: std::cxx::algebra is the rules library's
        // `rules::simplify` (`rules::simplify strict=true` for safe_fp), so the laws are written
        // once, in stdlib/rules.cml. std::opt orders it after fold, as the library's corpus
        // measurements assume.
        const std::string algebraPass =
            config.safeFloatingPoint ? "std::cxx::algebra safe_fp=true" : "std::cxx::algebra";
        PassRunResult algebra = applyRegisteredPass(program, algebraPass, context, os, caller);
        if (algebra.program == nullptr) {
            return nullptr;
        }
        program = algebra.program;
        // The program is what this pass goes on with; the function value the step handed on with
        // it is not the answer, so the reference the result carried comes back here.
        algebra.releaseFunction();
        if (algebra.changed) {
            ++simplified;
        }
        program = rewriteReachableGraphs(
            context,
            program,
            "std::cxx::dce",
            [](camel::runtime::GraphTransaction &transaction) { return dceDraft(transaction); },
            &removed,
            &memo,
            mayRemoveDead,
            config.checkScreens);
        if (!optChanged && fused == 0 && folded == 0 && merged == 0 && simplified == 0 &&
            removed == 0) {
            // A round that leaves every count at zero is the end of the pass only when nothing was
            // left undone. A call the inliner left for the growth budget is something left undone,
            // and the budget is the reason the round changed nothing: reporting that as a fixed
            // point was the silence this reads instead. The pass
            // still stops -- the budget is the caller's to raise -- and ends with the program as it
            // stands, exactly as the fixed point does; what changes is the sentence and that the
            // spent budget is now a warning the default log level prints.
            if (leftForBudget != nullptr) {
                const std::string stopped = std::format(
                    "the growth_budget of {} node(s) is reached and round {} changed nothing "
                    "-- inlining '{}' into '{}' would copy {} node(s), which does not fit what "
                    "is left of it",
                    config.growthBudget.nodes,
                    round + 1,
                    leftForBudget->callee,
                    leftForBudget->caller,
                    leftForBudget->calleeNodes);
                // The warning is a pass diagnostic where there is a context to carry one, at the
                // call the round left (`InlineDeclined::origin`): the reader's question is which
                // call, and where it is written, and a warning that names a call yet carries no
                // position is unreadable beside the refusal it explains (onnx::export_model's,
                // which points at the function). With no context there is no place for it, and the
                // sentence still goes to the log rather than the round being reported as a fixed
                // point it did not reach.
                if (context != nullptr) {
                    raisePassWarning(
                        *context,
                        camel::core::error::RuntimeDiag::OptimizationStoppedShort,
                        leftForBudget->origin,
                        stopped);
                } else {
                    CAMEL_LOG_WARN_S("Opt", "std::opt: {}", stopped);
                }
                return finish(program);
            }
            CAMEL_LOG_INFO_S("Opt", "std::opt: fixpoint after {} round(s)", round + 1);
            return finish(program);
        }
        if (lastRound) {
            stoppedShort = graphsChangedBy(contentsBefore, graphContentsOf(program));
        }
    }
    // Every round keeps the program's meaning, so the result is right; what the user cannot see
    // without this is that the optimization stopped in the middle of its work. The bound is not a
    // fault of the program (a recursion whose depth is not static is a legal program), so this is
    // a warning and the run continues with the program as it stands -- but a warning on the log
    // channel is invisible at the default log level, which is why it is a diagnostic: the pass
    // driver hands it to the place the compiler's other warnings go (`raisePassWarning`,
    // src/kernel/execute/pass.cpp; the JIT's message is the shape it follows). `stoppedShort` names
    // the graphs the last round changed, which is the question the user asks ("which function?"),
    // and the entry wrapper is left out: `__root__` is where the run starts, not a function of the
    // program, so naming it says nothing about what did not settle.
    //
    // Once `main` is inlined into it, though, the entry wrapper is the only graph left holding
    // that function's body, and the last round changes it for `main`'s sake. The environment table
    // still names the entry function, and its graph shares the entry origin the compiler recorded
    // for the wrapper (`buildEntryCall`): the wrapper then speaks for that function, and the
    // warning names it rather than dropping the only changed graph.
    std::string entryFunction;
    if (context != nullptr && program != nullptr) {
        const auto source = context->sourceContext();
        if (source != nullptr && program->envTables() != nullptr) {
            const auto entryOrigin = source->debugMap().entryOrigin();
            if (entryOrigin != camel::source::kInvalidOriginId) {
                for (const auto &table : program->envTables()->all()) {
                    for (const auto &entry : table->entries()) {
                        if (entry.graph != nullptr &&
                            source->debugMap().graphOrigin(entry.graph->id()) == entryOrigin) {
                            entryFunction = entry.key.qualifiedName;
                            break;
                        }
                    }
                    if (!entryFunction.empty()) {
                        break;
                    }
                }
            }
        }
    }
    std::vector<std::string> settled;
    for (const std::string &graph : stoppedShort) {
        std::string name = graph;
        if (name == "__root__") {
            if (entryFunction.empty()) {
                continue;
            }
            name = entryFunction;
        }
        if (std::find(settled.begin(), settled.end(), name) == settled.end()) {
            settled.push_back(std::move(name));
        }
    }
    std::string where;
    for (size_t i = 0; i < settled.size(); ++i) {
        if (i == 4) {
            where += std::format(" and {} more graph(s)", settled.size() - i);
            break;
        }
        if (i != 0) {
            where += ", ";
        }
        where += "'" + settled[i] + "'";
    }
    if (where.empty()) {
        where = "no graph";
    }
    raisePassWarning(
        *context,
        camel::core::error::RuntimeDiag::OptimizationStoppedShort,
        camel::source::kInvalidOriginId,
        std::format("all {} round(s) changed the program, the last changed {}", maxRounds, where));
    return finish(program);
}

using camel::execute::constantBudgetOf;
using camel::execute::makePass;

CAMEL_PASS_KERNEL(
    constantFoldKernel, "std:cxx::fold",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<ConstantFoldPass>(ctx, constantBudgetOf(args));
    },
    true);

CAMEL_PASS_KERNEL(
    commonSubexpressionKernel, "std:cxx::cse", makePass<CommonSubexpressionPass>(), true);

CAMEL_PASS_KERNEL(
    deadCodeKernel, "std:cxx::dce",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<DeadCodePass>(ctx, args.getBool("values_only"));
    },
    true);

CAMEL_PASS_KERNEL(orderReductionKernel, "std:cxx::order", makePass<OrderReductionPass>(), true);
