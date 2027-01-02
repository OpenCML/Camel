// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The judgements a graph transaction makes about the place a node stands in before it is replaced
 * or erased, and the replacement itself.
 *
 * A node that anchors a graph (its exit, output or return) is not deleted by a replace: the graph
 * hands out its value, and a replace re-points that read. A removal hands the last reads of nodes
 * that carry ordering -- a call, an effect, a gate that waits -- on through a `GATE` rather than
 * leaving them leaning on an order edge. Those rules are facts of the graph model, so they are
 * stated once, in the kernel, and every rewrite asks the same questions: a pass written in C++ and
 * the graph module's edit operators alike.
 */

#pragma once

#include "camel/core/operator_table.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"

#include <cstddef>
#include <functional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

namespace camel::runtime {
/// URI of an OPER node, or an empty view for other nodes. For messages: passes recognise an
/// operator by operIdOf.
std::string_view operUriOf(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// The operator an OPER node calls (camel/core/operator_table.h), or kNoOper for other nodes.
camel::core::OperId operIdOf(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// True for an OPER node a pass may compute ahead of time or merge with an identical call: its
/// operator is pure and foldable. Whether the node may also be dropped, moved or reordered is a
/// different question, which only `core.arrangeable` (camel/facts/arrangeable.h) answers.
bool isPureOper(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/**
 * Whether the node's running is something the program observes, apart from its value being read: an
 * operator with an effect or one that may fault (design principles 3.4's predicate, asked with the
 * shapes of the types so that an elementwise operator over fixed shapes is a computation that
 * cannot fail), a conversion that can fail, or a call -- the callee may do either.
 *
 * An arm, a join, a gate, a loop or a function value is structure, and removing the last read of
 * one removes no running of its own: the read a branch hands on is its arms' running, not the
 * branch's. A removal that takes the last use of an observed run hands it to a `GATE` (3.3).
 */
bool isObservedRun(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// True unless `id` anchors the graph (exit, output, return, or a branch-arm head/tail).
bool isReplaceable(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// True when `to` is reachable from `from` along value or control edges (to is downstream).
bool reaches(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t from, gc_node_ref_t to);

/// Replaces node `id` by `replacement` (or just removes it when `replacement` is invalid, which
/// requires `id` to have no value users) and erases it. Ordering is preserved: every user of `id`,
/// value or control, inherits `id`'s control predecessors, because a pure node on a control chain
/// still orders its dependents after the effects before it, and the ordered nodes `id`'s value was
/// computed from (calls, effects, gates that wait), because reading a value orders code after its
/// producer and a constant replacing it would not. This cannot create a cycle (predecessors run
/// before `id`, which runs before its users). The caller must ensure `replacement` is not
/// downstream of `id` (see reaches()).
///
/// `takesPlace` says `replacement` was made to stand for `id` (an `At` with a `standsFor`): it
/// takes `id`'s place in its block's chain, the order edges written at it, what waits on it and the
/// graph's names for it in this same step (`takeStatementPlace`, `replaceCompletionRefs`), so the
/// caller hands nothing on and the place is not closed over `id`. A replacement that stands for
/// nothing (`false`) leaves the place to be closed over `id` by the erasure.
void replaceNode(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, gc_node_ref_t replacement,
    bool takesPlace = false);

/// True for nodes whose only observable result is their value, so that a pass may arrange them
/// anywhere: static DATA and the COPY/ACCS/FILL/CAST/OPER nodes that are freely schedulable (pure
/// and unable to fault).
bool isValueOnly(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// True for an unread node that may be removed: a value-only node, or a pure computation that
/// may fault and sits on no chain -- nothing waits for it and it waits for nothing -- which never
/// ran (design principles 3.1: a node runs if and only if this run uses it). A pure node that may
/// fault and is on a `sync` chain stays: its fault is observable (3.4).
bool isDeadWhenUnread(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/**
 * The ordered nodes `id`'s value is computed from: walking up its value inputs, and the control
 * inputs of pure nodes on the way, the first nodes that carry ordering (calls, branches,
 * effects, gates that wait). Code reading `id` runs after them because of the data dependency
 * alone, which replacing `id` by a constant, or inlining a call that ignores an argument,
 * removes.
 */
std::vector<gc_node_ref_t>
orderedSources(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/**
 * True when nothing the value of `id` is computed from reads a slot the program writes: walking up
 * its value inputs -- and the waits of the nodes on the way, which is what orders a computation
 * inside a `sync` block -- the walk meets no node written in place. Replacing such a computation by
 * one value gives every reader the value of a single read of that slot.
 */
bool readsNoWrittenSlot(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/**
 * The value that stands for what a rewrite removes: `value`, with the nodes whose last read the
 * removal takes hung on a `GATE` on the way (design principles 3.3).
 *
 * A pass that removes the last use of a node whose running is observed -- an effect, or a
 * computation that may fault -- may not leave it leaning on an order edge: an order edge only
 * orders, it keeps nothing alive (3.3 as amended, 9.7). It hands that use to a `GATE` instead: one
 * data port reading the value that was there, one sync predecessor naming that node, the value
 * passed through unchanged (docs/design/graph-model/model.cn.md 5.3). A sync edge carries "used",
 * so the node still runs, while the other readers of the value are neither pushed behind a chain
 * nor pulled alive by one. Written back to source, it is a `sync` block.
 *
 * `removed` is the node whose going takes the reads; `alsoGoing` names nodes whose reads do not
 * count because they go away too (a dissolved branch and its join, the code of an arm that is not
 * taken). `places` names the statements the removed node followed in its block's chain -- its
 * chain place -- for the node no statement follows: the chain ends where it stood, so the statement
 * before it is a last read the removal takes as well. The keeper waits for it through a `GATE`'s
 * wait, not by taking the place (the removed node is still its follower), and the erasure leaves
 * the keeper its only reader. Returns `value` itself when no read goes out with the removal.
 *
 * This is reached, and it is not a corner only a test can build: `std::opt` over the three cases in
 * test/cases/opt/effects -- branch_keeps_outer_effect, dce_effect_under_pure_arithmetic,
 * fold_keeps_arm_effect -- draws keepers for each of them. Where
 * a `sync` block gives the effect a place in its chain the other mechanism below takes over instead
 * -- the inherited waits and the chain place of a dissolved branch -- and the cases that guard that
 * mechanism are in test/plans/feat/opt/unused_value_chain.plan.toml (`unused_effect_chain` and
 * `unused_effect_chain_param`: with the inherited waits switched off, twelve of them go red, and
 * the cases one would expect to guard it, in test/plans/feat/opt/effects_kept.plan.toml, stay
 * green).
 *
 * With `value` invalid the removal leaves nothing in the value -- the node is read by no one, which
 * is why it goes -- and the gate reads that node's own value: it is then the statement that reads
 * the node, and the caller hands it the place the removed node stood in (`handChainPlaceTo`). The
 * last node built is returned, or the invalid ref when nothing goes out.
 *
 * When this is reached: `replaceNode` calls it for a node with no sync user. A node with a
 * statement after it in the chain is not this case: the block hands its place on to the last
 * reader instead (the block below in `replaceNode`, `handChainPlaceTo`), which is what keeps 3.3
 * true for every graph the builder writes. A node with a statement before it and none after it is
 * still this case: its chain place is passed in `places` so the statement before the chain's end
 * keeps the read the fold takes. The shape this answers is measured and not hypothetical:
 * `std::opt` over test/cases/opt/effects/dce_effect_under_pure_arithmetic.cml draws it. Without
 * the gate, the commit refuses the graph -- "effect node 1 ('std:io/println') with neither a read
 * of its value nor a place in its chain".
 */
gc_node_ref_t keepThroughValue(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t removed, gc_node_ref_t value,
    const std::function<bool(gc_node_ref_t)> &alsoGoing = {},
    std::span<const gc_node_ref_t> places               = {});

/**
 * True when removing `removed` would take the last read of a node that runs for its effect and
 * stands on that read alone: no chain place of its own, and no other node reading it.
 *
 * Such a node is in the graph and in no chain once the read goes, which the pass boundary refuses
 * as an internal error (`execute/pass.cpp`, `effectCredentialViolation`): the shape is a
 * `let (xs, _) = timed(f, 0)`, where the span nobody reads is the clock's only reader. A removal
 * that meets one is not taken: the reader stays, and the clock keeps the read that says it runs
 * (design principles 3.3). The Camel side's `opt::dce` keeps the reader the same way
 * (`last_read_of_a_running`, src/stdlib/opt.cml).
 *
 * Whether a node "runs for its effect" is asked here and not through `isObservedRun`: that one
 * answers whether a pass may place the node elsewhere, and widening it would move nodes on every
 * path that decides by it (`keepThroughValue`'s GATE, `orderedSources`).
 */
bool removalStrandsAnObservedRun(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t removed);

/**
 * True when a GATE's waits hand every last read of its value to the nodes that take its place:
 * the gate is unread and its users are statements or waiters, and each node its value came from
 * whose last read this removal takes is a GATE or a chain statement the gate already waits on in
 * the same block. Erasing the gate then closes the chain over those waits (`closeChainOver`), so
 * the sources keep a user that says they run and no keeper GATE is needed for them.
 *
 * Writing a keeper for them was a loop: the keeper took the gate's place waiting on the source,
 * the gate's other waits were added to it (`handChainPlaceTo`), and the next pass found another
 * unread GATE with several waits and repeated it. The shape is a branch arm's inlined result
 * gate waiting on the arm's statement and on the value GATE that statement waits for.
 */
bool waitsHoldItsLastReads(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/**
 * True when `id` stands in a block's chain: one judgement of what a place in a chain is, asked by
 * the fold and by the constant merge, and written once.
 *
 * A statement holds its place from either side: it is written after the one before it
 * (`syncInputsOf`) and it is what the statement after it is written after (`syncUsersOf`). Reading
 * one side only is what went wrong twice, in two different rewrites. A GATE at the head of a chain
 * has no predecessor, so a rule that asked only whether the gate waits merged it into the constant
 * it forwarded; a `:str/format` in the middle of a chain is not a gate, so a rule that asked only
 * about gates replaced it by the constant it computed. Either way a statement stood where a value
 * then was, and the statement after it kept a control wait only -- which orders and does not run
 * (docs/design/evaluation/evaluation.cn.md 2, 4; design principles 3.1, 7.7).
 * `test/cases/compile/surface/dropped_value_statement.cml` draws the first shape.
 */
bool holdsChainPlace(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// Whether `node` is computed after `wanted`: whether what `node` reads -- its value, `with`,
/// control and sync inputs, walked back through the nodes on the way -- reaches `wanted`. An edge
/// that ordered `wanted` after such a node would put the graph on a cycle of inputs, which the seal
/// check refuses (docs/design/graph-model/storage.cn.md 4), so a wait may only be written on a node
/// that does not read what waits.
inline bool isComputedAfter(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t node, gc_node_ref_t wanted,
    size_t maxWork = 8192) {
    const auto &draft = transaction.graph();
    if (node == wanted || wanted == camel::runtime::kInvalidNodeRef) {
        return true;
    }
    std::vector<gc_node_ref_t> work;
    std::vector<bool> seen(draft.nodeSlotCount(), false);
    for (const auto &group : std::views::single(draft.dependenciesOf(node))) {
        work.insert(work.end(), group.begin(), group.end());
    }
    while (!work.empty() && maxWork > 0) {
        const gc_node_ref_t n = work.back();
        work.pop_back();
        if (n == wanted) {
            return true;
        }
        if (n >= seen.size() || seen[n] || draft.header(n) == nullptr) {
            continue;
        }
        seen[n] = true;
        for (const auto &group : std::views::single(draft.dependenciesOf(n))) {
            for (gc_node_ref_t input : group) {
                --maxWork;
                work.push_back(input);
            }
        }
    }
    return false;
}

/// Hand a wait a removed node carried through a `sync` block's chain to a consumer, in the kind it
/// had. Written only where the chain can take it: the predecessor is a statement exit or a chain
/// head, the consumer is a statement entry or the block's value, and the link cannot fork.
/// Returns whether the wait was written; a caller that gets `false` keeps its conservative
/// fallback.
inline bool handOverSyncWait(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t pred, gc_node_ref_t user) {
    auto &draft = transaction.edit();
    if (!draft.alive(pred) || !draft.alive(user) || pred == user) {
        return false;
    }
    const auto *predHeader = draft.header(pred);
    const auto *userHeader = draft.header(user);
    if (predHeader == nullptr || userHeader == nullptr) {
        return false;
    }
    const bool entryCanFollow =
        camel::runtime::isChainStatement(draft, user) ||
        (!draft.view().isBranchValue(user) && draft.syncUsersOf(user).empty() &&
         camel::runtime::isBlockValue(draft, user));
    const bool exitCanPrecede = camel::runtime::isChainStatement(draft, pred) ||
                                (!draft.view().isBranchValue(pred) && !draft.hasWaits(pred));
    if (!entryCanFollow || !exitCanPrecede || draft.hasWaits(user) ||
        !draft.syncUsersOf(pred).empty() || draft.nodeRegion(pred) != draft.nodeRegion(user)) {
        return false;
    }
    const gc_node_ref_t only[1] = {pred};
    draft.setSyncInputs(user, only);
    return true;
}

} // namespace camel::runtime
