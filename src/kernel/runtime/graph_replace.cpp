// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The judgements a rewrite makes about the node it is about to replace or erase, and the
 * replacement itself (camel/runtime/graph_replace.h). They are facts of the graph model -- which
 * nodes anchor a graph, which running is observed, which ordering a removal must hand on -- so they
 * are stated once here, in the kernel, and every rewrite asks the same questions: the C++ passes
 * and the graph module's edit operators alike.
 */

#include "camel/runtime/graph_replace.h"

#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/intern.h"
#include "camel/facts/arrangeable.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/control.h"
#include "camel/runtime/cycle.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/node_operator.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <functional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace camel::runtime {
std::string_view operUriOf(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    const auto *h     = draft.header(id);
    if (!h || h->kind != GCNodeKind::Oper) {
        return {};
    }
    return reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data())->uri();
}

camel::core::OperId
operIdOf(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    const auto *h     = draft.header(id);
    if (!h || h->kind != GCNodeKind::Oper) {
        return camel::core::kNoOper;
    }
    return reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data())->oper;
}

/// Whether the pass may treat a call of the operator as a value of its own: fold it, move it,
/// merge it with an identical call or drop it. An operator that must run where the program writes
/// it is not one, whatever its effect (a rule's value and an `analysis` are pure and unfoldable).
bool isPureOper(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    const auto *h     = draft.header(id);
    if (!h || h->kind != GCNodeKind::Oper) {
        return false;
    }
    const auto *body = reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data());
    return camel::core::OperatorTable::instance().mayBeRecomputed(body->oper);
}

bool isValueOnly(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    const auto *h     = draft.header(id);
    if (!h) {
        return false;
    }
    if (!draft.alive(id)) {
        // A place taken out holds no kind: the view answers `Data` for it, and this question is
        // about the nodes the rewrite still runs.
        return false;
    }
    // A conversion, a copy, a construction and a member read are values for nothing but their
    // reader, and they are asked by their shape (`camel/execute/shaped_operators.h`), not by the
    // four node kinds that still spell them. Being arrangeable is not enough to drop one: a node
    // that is a statement of a chain must run where the program wrote it, and dropping it drops
    // that running. The chain question is asked in one place for every kind of node
    // (`runtime::isChainStatement`), the same answer the seal keeps, so the sweep cannot read the
    // two questions two ways.
    const auto operation = camel::runtime::nodeOperatorOf(draft, id);
    if (operation == camel::runtime::NodeOperator::Fill ||
        operation == camel::runtime::NodeOperator::Access) {
        return camel::facts::nodeIsFreelyArrangeable(draft, id) &&
               !camel::runtime::isChainStatement(draft, id);
    }
    switch (draft.view().kindOf(id)) {
    case camel::graph::NodeKind::Data:
        return h->dataIndex < 0;
    case camel::graph::NodeKind::Bind:
        // A closure is a value for nothing but its reader.
        return camel::facts::nodeIsFreelyArrangeable(draft, id) &&
               !camel::runtime::isChainStatement(draft, id);
    case camel::graph::NodeKind::Oper:
        // The operator's own two answers: a pass may arrange it (`core.arrangeable`) and it may be
        // computed ahead of time (`OperatorTable::mayBeRecomputed`). An unfoldable, infallible
        // operator is arrangeable and still not a value -- a `sync` chain orders it, so it is a
        // statement, and this answers the same `false` for it that the chain does. A passive
        // observation is the exception to "the chain says it": it carries no order and is still not
        // recomputable, so its value may not be dropped or merged; ask `mayBeRecomputed` itself.
        return isPureOper(transaction, id) && camel::facts::nodeIsFreelyArrangeable(draft, id) &&
               !camel::runtime::isChainStatement(draft, id);
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Func:
    case camel::graph::NodeKind::Call:
    case camel::graph::NodeKind::Pick:
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
    case camel::graph::NodeKind::Gate:
        return false;
    }
    return false;
}

bool isDeadWhenUnread(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    if (isValueOnly(transaction, id)) {
        return true;
    }
    // A closure definition nothing can call is a value nobody uses, not a statement (design
    // principles 3.1): the sweep may take it like a pure computation, and taking it is what leaves
    // the cells it captured with no reader at all (9.7).
    if (camel::runtime::isUnreadClosure(draft, id)) {
        return true;
    }
    return camel::runtime::isUnanchoredPure(draft, id);
}

bool isReplaceable(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    // The entry node is only a marker (erasing it resets it, and encoding then derives it from
    // the first node), so it does not pin a node; inlining often leaves it on a dead value.
    return id != draft.exitNode() && id != draft.outputNode() && id != draft.returnNode();
}

bool reaches(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t from, gc_node_ref_t to) {
    const auto &draft = transaction.graph();
    std::vector<bool> seen(draft.nodeSlotCount(), false);
    std::vector<gc_node_ref_t> work{from};
    while (!work.empty()) {
        const gc_node_ref_t n = work.back();
        work.pop_back();
        if (n == to) {
            return true;
        }
        if (seen[n]) {
            continue;
        }
        seen[n] = true;
        for (auto users : {draft.normUsersOf(n), draft.withUsersOf(n), draft.syncUsersOf(n)}) {
            work.insert(work.end(), users.begin(), users.end());
        }
    }
    return false;
}

bool readsNoWrittenSlot(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    std::vector<gc_node_ref_t> work{id};
    std::vector<bool> seen(draft.nodeSlotCount(), false);
    while (!work.empty()) {
        const gc_node_ref_t at = work.back();
        work.pop_back();
        if (at >= seen.size() || seen[at] || draft.header(at) == nullptr) {
            continue;
        }
        seen[at] = true;
        // A node written in place is not one value: the slot holds what each write put there, so a
        // computation that reads it is the value of one read, not of the graph.
        if (camel::runtime::isWrittenInPlace(draft, at)) {
            return false;
        }
        // The walk follows what the value is computed from: the node's own inputs, and the waits
        // that order them, because a node on the way may read the written slot itself.
        for (const auto &inputs : std::views::single(draft.dependenciesOf(at))) {
            work.insert(work.end(), inputs.begin(), inputs.end());
        }
    }
    return true;
}

std::vector<gc_node_ref_t>
orderedSources(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    std::vector<gc_node_ref_t> sources, work;
    std::vector<bool> seen(draft.nodeSlotCount(), false);
    for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
        work.insert(work.end(), inputs.begin(), inputs.end());
    }
    while (!work.empty()) {
        const gc_node_ref_t n = work.back();
        work.pop_back();
        if (n >= seen.size() || seen[n] || !draft.header(n)) {
            continue;
        }
        seen[n] = true;
        if (carriesOrdering(draft, n)) {
            sources.push_back(n);
            continue;
        }
        // A pure node on a chain (a statement after an effect) runs after what its chain
        // predecessor runs after as well: the control inputs of the chain as it was written, and
        // the sync predecessor of the chain of a `sync` block.
        for (const auto &inputs : std::views::single(draft.dependenciesOf(n))) {
            work.insert(work.end(), inputs.begin(), inputs.end());
        }
    }
    return sources;
}

/// Whether the node's running is something the program observes, apart from its value being read:
/// an operator with an effect or one that may fault (design principles 3.4's predicate, asked with
/// the shapes of the types so that an elementwise operator over fixed shapes is a computation that
/// cannot fail), a conversion that can fail, or a call -- the callee may do either.
///
/// An arm, a join, a gate, a loop or a function value is structure, and removing the last read of
/// one removes no running of its own: the read a branch hands on is its arms' running, not the
/// branch's.
///
/// It asks through the transaction, the way `orderedSources` does, and names no draft type: the
/// draft is on its way out, and every question here reaches it through `transaction.graph()` rather
/// than by naming it.
bool isObservedRun(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft  = transaction.graph();
    const auto *header = draft.header(id);
    if (header == nullptr || !draft.alive(id)) {
        return false;
    }
    switch (draft.view().kindOf(id)) {
    case camel::graph::NodeKind::Oper:
        return !camel::facts::nodeIsFreelyArrangeable(draft, id);
    case camel::graph::NodeKind::Call:
    case camel::graph::NodeKind::Func:
        return true;
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Bind:
    case camel::graph::NodeKind::Pick:
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
    case camel::graph::NodeKind::Gate:
        return false;
    }
    return false;
}

namespace {

/// Whether the last read of `id` going out takes away a running the program observes: its own
/// (`isObservedRun`), or -- for a `GATE` that waits -- the running of the statements written before
/// it in the chain.
///
/// A chain is reached from its end, so the last read of the gate that ends it is the last read of
/// every write the chain carries: nothing else names those statements. `orderedSources` stops at
/// the gate (it is the first node that carries ordering) and `isObservedRun` says a gate's own
/// running is nothing, which is true of the gate and false of the chain behind it. Without this
/// walk a fold that replaces such a gate's only reader leaves the gate standing and unread: the
/// write it waited for leaves the graph's reach and stops running. The shape is a call whose result
/// the fold computes away after the callee is inlined -- the `println` in the callee then stands in
/// a `sync` chain nothing reads, and the graph's exit reads the folded constant instead.
bool carriesObservedRunning(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, size_t maxWork = 8192) {
    if (isObservedRun(transaction, id)) {
        return true;
    }
    const auto &draft  = transaction.graph();
    const auto *header = draft.header(id);
    if (header != nullptr && header->kind == camel::runtime::GCNodeKind::Pick) {
        // A branch runs what it reads: its selector and the values its arms hand on. One of them
        // that may fault or has an effect is a running the branch takes with it when it goes, even
        // where every arm gives a constant.
        std::vector<gc_node_ref_t> reach(
            draft.normInputsOf(id).begin(),
            draft.normInputsOf(id).end());
        std::vector<bool> reached(draft.nodeSlotCount(), false);
        while (!reach.empty() && maxWork > 0) {
            const gc_node_ref_t n = reach.back();
            reach.pop_back();
            if (n >= reached.size() || reached[n] || draft.header(n) == nullptr) {
                continue;
            }
            reached[n] = true;
            --maxWork;
            if (isObservedRun(transaction, n)) {
                return true;
            }
            for (auto group : {draft.normInputsOf(n), draft.withInputsOf(n)}) {
                reach.insert(reach.end(), group.begin(), group.end());
            }
        }
        return false;
    }
    if (header == nullptr || header->kind != camel::runtime::GCNodeKind::Gate) {
        return false;
    }
    // Only the wait is followed: a value edge orders nothing, which is why the chain of a `sync`
    // block is written through the sync edge (`docs/design/graph-model/model.cn.md` 5.2).
    return draft.anyWaitAncestor(
        id,
        [&](gc_node_ref_t n) { return isObservedRun(transaction, n); },
        maxWork);
}

/// The nodes `removed` reads whose last read removing it takes: the nodes that carry ordering
/// (an effect, a call, a computation that may fault) that its value is computed from, that nothing
/// else reads. Reads by a node `alsoGoing` names do not count: they are about to go away as well
/// (a dissolved branch and its join, the code of an arm that is not taken).
///
/// `places` names the statements `removed` follows in its block's chain (`keepThroughValue`'s
/// chain place): a statement the chain ends at is read by nothing else, so removing it takes that
/// read too, and the value its readers take is what keeps the statement before it running.
std::vector<gc_node_ref_t> lastReadsGoingOut(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t removed,
    const std::function<bool(gc_node_ref_t)> &alsoGoing, std::span<const gc_node_ref_t> places) {
    const auto &draft = transaction.graph();
    std::vector<gc_node_ref_t> lastRead;
    std::vector<gc_node_ref_t> sources = orderedSources(transaction, removed);
    sources.insert(sources.end(), places.begin(), places.end());
    for (gc_node_ref_t source : sources) {
        if (!draft.alive(source) || (alsoGoing && alsoGoing(source)) ||
            !carriesObservedRunning(transaction, source)) {
            continue;
        }
        bool readElsewhere = false;
        for (auto group :
             {draft.normUsersOf(source), draft.withUsersOf(source), draft.syncUsersOf(source)}) {
            for (gc_node_ref_t user : group) {
                if (user == source || user == removed) {
                    continue;
                }
                readElsewhere = readElsewhere || !alsoGoing || !alsoGoing(user);
            }
        }
        if (!readElsewhere) {
            lastRead.push_back(source);
        }
    }
    // Source order is creation order: the effects of one expression are made in the order they are
    // written, and they run in that order.
    std::sort(lastRead.begin(), lastRead.end());
    lastRead.erase(std::unique(lastRead.begin(), lastRead.end()), lastRead.end());
    return lastRead;
}

} // namespace

bool holdsChainPlace(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    return draft.isInChain(id);
}
gc_node_ref_t keepThroughValue(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t removed, gc_node_ref_t value,
    const std::function<bool(gc_node_ref_t)> &alsoGoing, std::span<const gc_node_ref_t> places) {
    auto &draft = transaction.edit();
    // A value that is invalid is the removal with nothing in its place: the node going away is read
    // by no one, so there is no reader to hand the node's own wait to, and the keeper reads that
    // node's value -- it is the statement that reads it and stands where the node stood.
    const bool carried = value != kInvalidNodeRef;
    if (carried && !draft.alive(value)) {
        return value;
    }
    const auto lastRead = lastReadsGoingOut(transaction, removed, alsoGoing, places);
    if (lastRead.empty()) {
        return value;
    }
    // A node the value itself is computed from keeps a read through it: the readers of the value
    // read that node on the way, so the removal takes no read of it.
    std::vector<gc_node_ref_t> goingOut;
    for (gc_node_ref_t source : lastRead) {
        if (!carried) {
            goingOut.push_back(source);
        } else if (source != value && !reaches(transaction, source, value)) {
            goingOut.push_back(source);
        }
    }
    if (goingOut.empty()) {
        return value;
    }
    gc_node_ref_t kept = value;
    // The node stands where the removed node stood: it is body of the same block, so it is written
    // into the same region and not into whichever one the draft last inserted into.
    const uint32_t region   = draft.nodeRegion(removed);
    const uint32_t insertAt = draft.insertRegion();
    if (region != insertAt) {
        draft.setInsertRegion(region);
    }
    // What stands in the value is a `GATE` (design principles 3.3,
    // docs/design/graph-model/model.cn.md 5.3): one data port reading the value that was there, and
    // one sync predecessor naming the node whose running the removal would otherwise take away -- a
    // sync edge carries "used", so the effect still runs, while the other readers of the value are
    // neither pushed behind a chain nor pulled alive by one. No order edge (it only orders, F2) and
    // no keeper operator of its own: a second mechanism for the same thing is what 2.3 rules out.
    for (gc_node_ref_t source : goingOut) {
        const gc_node_ref_t passed = carried ? kept : source;
        const auto *header         = draft.header(passed);
        if (header == nullptr || header->dataType == nullptr) {
            break;
        }
        const gc_node_ref_t node = draft.addGateNode(header->dataType, header->dataIndex);
        if (node == kInvalidNodeRef) {
            break;
        }
        const gc_node_ref_t input[1] = {passed};
        draft.setNormInputs(node, input);
        // A chain place is the statement the removed node followed: the removed node is still its
        // follower until it is erased below, so the keeper waits on it through a GATE's wait
        // (`appendWait`) and not by taking the place in the chain (`setSyncPredecessor`), which a
        // chain that ends at the removed node has no successor to hand on. The erasure leaves the
        // keeper its only reader.
        const bool holdsPlace = std::ranges::find(places, source) != places.end();
        const bool waited =
            holdsPlace ? draft.appendWait(node, source) : draft.setSyncPredecessor(node, source);
        if (!waited) {
            // The node already stands in the chain of a `sync` block: its place keeps it running,
            // so there is no read to take away and nothing to keep. Leave the value as it was.
            draft.eraseNode(node);
            break;
        }
        // Diagnostics on the value the keeper passes on point where the effect was written: the
        // node the readers see is the one that took its place in the value.
        if (draft.nodeOrigin(node) == 0) {
            draft.setNodeOrigin(node, draft.nodeOrigin(source));
        }
        kept = node;
    }
    if (region != insertAt) {
        draft.setInsertRegion(insertAt);
    }
    return kept;
}

namespace {

/// Whether the node's running is one a removal may not quietly take: an effect. Asked through
/// `nodeRunsForItsEffect` (`camel/facts/arrangeable.h`), the kernel fact layer's one answer to this
/// question, so the Camel sweep (`graph::runs_for_its_effect`, `opt.cml`) asks the same one and
/// the two cannot disagree. The operator's own effect (`Undeclared` is read as effectful, design
/// principles 3.3) and "a pass may not compute it ahead of time" are that fact's terms; a pure
/// operator a pass may not fold (a rule's value, an `analysis`) is left out, and a call or a
/// function value is one whatever its callee does; a kind that owns regions is one when its
/// regions hold a statement. The answer is not `isObservedRun`: that one says whether a pass may
/// place the node elsewhere, and a node with an effect answers yes to it (`time:now` is nobody's
/// reason to stay put) while its running is still the clock being read.
bool runsForItsEffect(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t source) {
    const auto &draft = transaction.graph();
    if (draft.header(source) == nullptr) {
        return false;
    }
    return camel::facts::nodeRunsForItsEffect(draft.view(), source, operIdOf(transaction, source));
}

} // namespace

bool removalStrandsAnObservedRun(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t removed) {
    const auto &draft = transaction.graph();
    if (!draft.alive(removed)) {
        return false;
    }
    for (gc_node_ref_t source : orderedSources(transaction, removed)) {
        // A source that stands in a chain place of its own keeps running without the read: what
        // this removal takes is a use, not the running.
        if (!draft.alive(source) || !runsForItsEffect(transaction, source) ||
            holdsChainPlace(transaction, source)) {
            continue;
        }
        bool readElsewhere = false;
        for (auto group :
             {draft.normUsersOf(source), draft.withUsersOf(source), draft.syncUsersOf(source)}) {
            for (gc_node_ref_t user : group) {
                readElsewhere = readElsewhere || (user != source && user != removed);
            }
        }
        if (!readElsewhere) {
            return true;
        }
    }
    return false;
}

bool waitsHoldItsLastReads(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft                             = transaction.graph();
    const camel::runtime::DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind != GCNodeKind::Gate || !draft.alive(id)) {
        return false;
    }
    // Only a node that takes the gate's place in the block's chain receives the waits: a reader
    // whose sync edge is a wait on the gate's write keeps its own place (resources.cn.md 7).
    const auto placeTaker = [&](gc_node_ref_t user) {
        const camel::runtime::DraftNodeHeader *userHeader = draft.header(user);
        return userHeader != nullptr && draft.alive(user) &&
               (userHeader->kind == GCNodeKind::Gate || draft.isChainFollowerOf(id, user));
    };
    bool takesPlace = false;
    for (gc_node_ref_t user : draft.syncUsersOf(id)) {
        takesPlace = takesPlace || placeTaker(user);
    }
    if (!takesPlace) {
        return false;
    }
    for (gc_node_ref_t source : orderedSources(transaction, id)) {
        if (!draft.alive(source) || !camel::runtime::carriesOrdering(draft, source)) {
            continue;
        }
        bool readElsewhere = false;
        for (auto group :
             {draft.normUsersOf(source), draft.withUsersOf(source), draft.syncUsersOf(source)}) {
            for (gc_node_ref_t user : group) {
                readElsewhere = readElsewhere || (user != id && user != source);
            }
        }
        if (readElsewhere) {
            continue;
        }
        const camel::runtime::DraftNodeHeader *sourceHeader = draft.header(source);
        if (sourceHeader == nullptr || (sourceHeader->kind != GCNodeKind::Gate &&
                                        !camel::runtime::isChainStatement(draft, source))) {
            return false;
        }
        if (!draft.waitsDirectlyFor(id, source)) {
            return false;
        }
        for (gc_node_ref_t user : draft.syncUsersOf(id)) {
            if (placeTaker(user) && !camel::runtime::sameSyncBlock(draft, source, user)) {
                return false;
            }
        }
    }
    return true;
}

void replaceNode(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, gc_node_ref_t replacement,
    bool takesPlace) {
    auto &draft     = transaction.edit();
    const auto copy = [](std::span<const gc_node_ref_t> refs) {
        return std::vector<gc_node_ref_t>(refs.begin(), refs.end());
    };
    // Users keep running after what `id` ran after: its control predecessors, the statement it was
    // written after in its `sync` block, and the ordered nodes its value came from (a use of a
    // value implies its producer's ordering; a constant replacing it does not carry that).
    auto preds = draft.waitsToInheritFrom(id);
    for (gc_node_ref_t source : orderedSources(transaction, id)) {
        if (std::ranges::find(preds, source) == preds.end()) {
            preds.push_back(source);
        }
    }
    preds = camel::runtime::waitFrontier(transaction, preds);
    std::vector<gc_node_ref_t> users;
    for (auto group : {draft.normUsersOf(id), draft.withUsersOf(id)}) {
        for (gc_node_ref_t u : group) {
            if (std::ranges::find(users, u) == users.end()) {
                users.push_back(u);
            }
        }
    }
    // The statements written directly after the removed one keep their place in the chain: the
    // chain is an ordering of its own (docs/design/evaluation/evaluation.cn.md 2), so a successor
    // follows what the removed node followed rather than only being ordered by it. eraseNode closes
    // the chain over the removed node, with the control edge naming the same pair beside the sync
    // edge; this only has to know which users are already this node's successors in the chain.
    const auto syncUsers = copy(draft.syncUsersOf(id));
    // The statement the removed node stood after in its chain: a consumer that takes that place
    // follows it in the sync kind (`handOverSyncWait`). A wait the removed node carried on a write
    // (resources.cn.md 7) is not a place, and is handed on as a wait (`appendWait`), never as a
    // chain link.
    const auto chainPlace = draft.chainPredecessorsOf(id);
    // A replacement made to stand for this node takes its place in the same step: the place in its
    // block's chain, the order edges written at it, what waits on it and the graph's names for it
    // (`takeStatementPlace`, `replaceCompletionRefs`). What waits on it runs after it by that place
    // then, and the graph names it where it named the old node, so nothing below hands the place on
    // a second time or keeps a place for the node that goes.
    const bool handed = takesPlace && replacement != kInvalidNodeRef;
    if (handed) {
        draft.takeStatementPlace(id, replacement);
        draft.replaceCompletionRefs(id, replacement);
    }
    // The wait the removed node carried for its successor, when the chain does not hand one on.
    // A branch is not one of them: what waits on a PICK is in one of its arms, and the successor
    // standing where the removed node stood keeps its own arm (src/kernel/runtime/branch_arms.cpp).
    // The wait is read in either kind: a node of a `sync` block waits through the sync edge as well
    // as through the control edge beside it, and the successor has to keep that wait whichever kind
    // named it (docs/design/evaluation/evaluation.cn.md 2).
    //
    // The statements the removed node's value was computed from belong to that wait too. Reading a
    // value runs its producer (docs/design/evaluation/evaluation.cn.md 1), so an effect that the
    // removed node read ran exactly where the removed node did; a successor that keeps only the
    // waits would let it stop running when the value it fed goes. That is the whole shape of `let r
    // = (println(5)
    // + println(6)) - 1` with `r` unread: the sum is the block's value, the block's GATE waits on
    // it, and the prints are reached only through the sum. The GATE is the end of the chain, not an
    // unused node, and dropping the sum must leave it waiting on the prints themselves.
    if (replacement != kInvalidNodeRef) {
        // The value this node's readers take is the replacement, with every node whose last read
        // this removal takes hung on a `GATE` on the way (design principles 3.3): the readers' use
        // is what keeps an effect, or a computation that may fault, running, and an order edge is
        // not one (3.3 as amended, 9.7). A statement of a `sync` block is not this case: the
        // block's chain hands it a place below, and that path is left as it is.
        //
        // The chain place is a last read too when no statement follows the node: the chain ends
        // where the node stood, so the statement before it has no successor to hand its place to,
        // and the value the removed node's readers take is what keeps it running. A pure
        // computation reading that value waits for nothing (`GraphDraft::appendWait`), so the read
        // goes through a keeper on the value (`keepThroughValue`), as a last read the value was
        // computed from does. `keepThroughValue`'s own callers keep their places by other means:
        // a branch hands its place to the taken arm's tail (`handChainPlaceTo`).
        std::vector<gc_node_ref_t> keepPlace;
        const camel::runtime::DraftNodeHeader *removedHeader = draft.header(id);
        if (!handed && syncUsers.empty() && removedHeader != nullptr &&
            removedHeader->kind != GCNodeKind::Gate &&
            camel::runtime::isChainStatement(draft, id)) {
            keepPlace = chainPlace;
        }
        const gc_node_ref_t stood =
            (!handed && syncUsers.empty())
                ? keepThroughValue(transaction, id, replacement, {}, keepPlace)
                : replacement;
        draft.replaceAllValueUses(id, stood);
        // A value computed elsewhere (a constant, a forwarded input) now stands for this node's
        // source: diagnostics on it point where the replaced node came from.
        if (draft.nodeOrigin(stood) == 0) {
            draft.setNodeOrigin(stood, draft.nodeOrigin(id));
        }
        // A graph names the node its result comes from, and that name is a value use like any
        // other: when the removed node was the one named, the node that stands for its value takes
        // the name. `eraseNode` clears a name that points at a node it removes
        // (src/kernel/runtime/draft.cpp#eraseNode), so a caller that replaces the node the
        // program returns leaves the graph with no result at all -- which is what a graph that runs
        // but cannot be drawn looked like: `std::nvm` ran it, `std::jgir` named a node the document
        // did not hold, and `std::gir` stopped at "Runtime graph exit node is missing"
        // (src/stdlib/std/gir/dot/graphviz.cpp#dumpGraph).
        if (draft.exitNode() == id) {
            draft.setExitNode(stood);
        }
        if (draft.outputNode() == id) {
            draft.setOutputNode(stood);
        }
        if (draft.returnNode() == id) {
            draft.setReturnNode(stood, draft.returnKind());
        }
    }
    // A replacement that took the place already carries the waits: a reader runs after it by its
    // value edge and after what it runs after, so nothing is written for the readers here.
    if (!handed) {
        for (gc_node_ref_t user : users) {
            if (std::ranges::find(syncUsers, user) != syncUsers.end()) {
                // Its place in the chain orders it, and eraseNode writes the edge that says so.
                continue;
            }
            for (gc_node_ref_t pred : preds) {
                // A place in the chain is handed on in that kind: the consumer that is a statement
                // of the block follows the same predecessor through a sync edge. A wait on a write
                // is a wait for the consumer too, and `appendWait` writes it as a sync edge exactly
                // when the consumer reads that write.
                if (std::ranges::find(chainPlace, pred) != chainPlace.end() &&
                    handOverSyncWait(transaction, pred, user)) {
                    continue;
                }
                camel::runtime::appendWait(transaction, pred, user);
            }
        }
    }
    // An effect this node was the last reader of keeps running where the node stood (design
    // principles 3.4, 11.1): the statements of a `sync` block happen where they are written, and
    // the effect is inside one of them whatever layer of its expression it is at. `println(5) - 1`
    // written as a statement prints `5` whether or not anything reads the difference, so removing
    // the unread difference may not remove the print with it. The effect takes the statement's
    // place in the chain -- what follows the statement follows the effect (5.7's handover, the same
    // one a splice uses) -- rather than being left reached by nothing when the chain closes over
    // the node.
    if (!handed && !draft.syncUsersOf(id).empty() && !waitsHoldItsLastReads(transaction, id)) {
        std::vector<gc_node_ref_t> lastRead;
        for (gc_node_ref_t source : orderedSources(transaction, id)) {
            if (!camel::runtime::carriesOrdering(draft, source)) {
                continue;
            }
            bool readElsewhere = false;
            for (auto group :
                 {draft.normUsersOf(source),
                  draft.withUsersOf(source),
                  draft.syncUsersOf(source)}) {
                for (gc_node_ref_t user : group) {
                    readElsewhere = readElsewhere || (user != id && user != source);
                }
            }
            if (!readElsewhere) {
                lastRead.push_back(source);
            }
        }
        // Source order is creation order: the effects of one expression are made in the order they
        // are written, and they run in that order.
        std::sort(lastRead.begin(), lastRead.end());
        lastRead.erase(std::unique(lastRead.begin(), lastRead.end()), lastRead.end());
        const std::vector<gc_node_ref_t> chainPreds = draft.chainPredecessorsOf(id);
        const auto chainTo                          = [&](gc_node_ref_t user, gc_node_ref_t pred) {
            // Only the place in the chain is rewritten; the waits on writes the user reads stay
            // beside it (resources.cn.md 7).
            draft.setChainInputs(user, {});
            return draft.appendChainStatement(user, pred);
        };
        for (size_t i = 1; i < lastRead.size(); ++i) {
            // An effect written inside another one's argument is computed after it; chaining it the
            // other way would close a cycle of inputs.
            if (isComputedAfter(transaction, lastRead[i - 1], lastRead[i]) ||
                isComputedAfter(transaction, lastRead[i], lastRead[i - 1])) {
                continue;
            }
            const gc_node_ref_t exit = chainTo(lastRead[i], lastRead[i - 1]);
            if (exit != kInvalidNodeRef) {
                lastRead[i - 1] = exit;
            }
        }
        if (!lastRead.empty()) {
            draft.handChainPlaceTo(id, lastRead.back());
            // What the node ran after is what the effects taking its place run after. An order
            // predecessor is what the node was written after when it has no chain link to name it
            // (a node that follows a statement has that statement for its predecessor; a node
            // written after an effect is ordered after it), and the place the handover gives is
            // only the node's own. The chain that closes over the node would leave the order edge
            // behind (`eraseNode`), and with it the write it ordered.
            for (gc_node_ref_t pred : draft.orderedAfterOf(id)) {
                if (pred == id || pred == lastRead.back() || !draft.alive(pred)) {
                    continue;
                }
                camel::runtime::appendWait(transaction, pred, lastRead.back());
            }
            // An expression with several effects in it is a chain of them, and what the statement
            // was written after is what the first of them is written after: the place was handed to
            // the last one above.
            if (lastRead.size() > 1 && draft.alive(lastRead.front()) &&
                !draft.hasWaits(lastRead.front())) {
                for (gc_node_ref_t pred : chainPreds) {
                    if (pred != lastRead.front() && draft.alive(pred)) {
                        chainTo(lastRead.front(), pred);
                        break;
                    }
                }
            }
        }
    }
    draft.eraseNode(id);
}

} // namespace camel::runtime
