// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Draft-editing helpers shared by the generic optimization passes.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/operator_table.h"
#include "camel/graph/graph_view.h"
#include "camel/passes/opt/rewrite.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"

#include <algorithm>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::passes::generic {

using camel::runtime::gc_node_ref_t;

/// `MergeKey` and the declaration of `mergeKeyOf` are the module's public header
/// (`camel/passes/opt/rewrite.h`); the definition of the template is here, where the walk it opens
/// is.

namespace merge_key_detail {

/// The value a gate forwards: the node it reads, past the gates that only forward -- a gate
/// forwards the value it reads and changes nothing else (`camel/runtime/draft.h`). Asked of the
/// view, so a draft and a frozen graph answer through one walk.
inline gc_node_ref_t ungated(const camel::graph::Graph &graph, gc_node_ref_t ref) {
    const camel::graph::GraphView &view = graph.view();
    for (size_t budget = 128; budget; --budget) {
        if (!view.contains(ref) || view.kindOf(ref) != camel::graph::NodeKind::Gate) {
            return ref;
        }
        const auto inputs = view.inputs(ref, camel::graph::PortGroup::Normal);
        if (inputs.size() != 1) {
            return ref;
        }
        ref = inputs.front();
    }
    return ref;
}

inline camel::core::type::Type *dataTypeOf(const camel::graph::Graph &graph, gc_node_ref_t id) {
    const auto &view = graph.view();
    return view.contains(id) ? const_cast<camel::core::type::Type *>(view.typeOf(id)) : nullptr;
}

inline camel::core::type::Type *dataTypeOf(const camel::runtime::GCGraph &graph, gc_node_ref_t id) {
    const auto *node = graph.node(id);
    return node != nullptr ? node->dataType() : nullptr;
}

inline std::string_view operUriOf(const camel::graph::Graph &graph, gc_node_ref_t id) {
    const auto &view = graph.view();
    if (!view.contains(id) || view.kindOf(id) != camel::graph::NodeKind::Oper) {
        return {};
    }
    const camel::core::OperId oper = view.operatorOf(id);
    return oper == camel::core::kNoOper ? std::string_view{}
                                        : camel::core::OperatorTable::instance().uri(oper);
}

inline std::string_view operUriOf(const camel::runtime::GCGraph &graph, gc_node_ref_t id) {
    const auto *body = graph.nodeBodyAs<camel::runtime::GCOperBody>(id);
    return body != nullptr ? body->uri() : std::string_view{};
}

} // namespace merge_key_detail

/// The merge key of node `id` in `graph`, built the same way whether `graph` is the draft the merge
/// edits or the frozen graph a screen reads: one construction of the key, so that the passes and
/// the screens that must admit their rewrites cannot drift apart (the fold screen admits a graph
/// holding two expressions of one key, and `mergeIntoEarlier` merges exactly those).
template <class Graph>
MergeKey mergeKeyOf(
    const Graph &graph, gc_node_ref_t id, std::vector<uint64_t> region,
    const camel::core::sem::PermissionMask permissions) {
    const auto norm = graph.normInputsOf(id);
    const auto with = graph.withInputsOf(id);
    std::vector<gc_node_ref_t> normKey;
    std::vector<gc_node_ref_t> withKey;
    normKey.reserve(norm.size());
    withKey.reserve(with.size());
    for (gc_node_ref_t in : norm) {
        normKey.push_back(merge_key_detail::ungated(graph, in));
    }
    for (gc_node_ref_t in : with) {
        withKey.push_back(merge_key_detail::ungated(graph, in));
    }
    return MergeKey{
        std::string(merge_key_detail::operUriOf(graph, id)),
        merge_key_detail::dataTypeOf(graph, id),
        std::move(normKey),
        std::move(withKey),
        std::move(region),
        static_cast<uint8_t>(permissions)};
}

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

/// The integer neutral elements (x + 0, 0 + x, x - 0, x * 1, 1 * x), the implementation of
/// `std::cxx::algebra neutral_only=true`. The algebraic laws themselves are the rules library's
/// (`rules::simplify`, registered as `std::cxx::algebra`); this residual exists only because the
/// library has no neutral-only mode, and does nothing without `neutralOnly`.
size_t algebraDraft(
    camel::runtime::GraphTransaction &transaction, bool safeFp = false, bool neutralOnly = false);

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

/**
 * Replaces a pure operator by the constant its argument types fix, through the operator the core
 * registered a type folder for (`OperatorTable::typeFolder`), and returns whether a value was
 * written. `tensor:shape`, `tensor:numel` and `tensor:dim` are the three today
 * (`modules/tensor/ops/layout_ops.cpp#shapeFold`, `gradient_ops.cpp`): their result is a fact of
 * the argument's type, so no observation of a value decides it.
 *
 * The fold is the same one wherever it runs, and it runs in two places for two reasons:
 * `foldDraft` (the `std::cxx::fold` stage) reaches it for a node whose arguments are not all
 * constants, and `foldTypedOperators` (generic.h) offers every operator of a program to it on its
 * own, for a pass that reads a graph structurally before it rewrites it. The second caller exists
 * because what the fold decides can be the difference between a graph a consumer accepts and one
 * it refuses -- `tiles::compile` cuts a `#on(tiles::gpu(0))` scope into segments, and a `shape`
 * operator inside one is an operator no device program exists for, while the constant folded here
 * is a value the segment reads.
 *
 * `roots` keeps a value the fold materializes alive until the commit moves it into the graph's
 * static area; it must outlive the transaction's commit, which is why it is the caller's.
 * `constantBudget` bounds the bytes of constant this may write.
 */
bool foldFromTypes(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id,
    std::deque<camel::core::mm::RootHandle> &roots, size_t constantBudget);

/// True for nodes whose only observable result is their value, so that a pass may arrange them
/// anywhere: static DATA and the COPY/ACCS/FILL/CAST/OPER nodes that are freely schedulable (pure
/// and unable to fault).
bool isValueOnly(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// True for an unread node that may be removed: a value-only node, or a pure computation that
/// may fault and sits on no chain -- nothing waits for it and it waits for nothing -- which never
/// ran (design principles 3.1: a node runs if and only if this run uses it). A pure node that may
/// fault and is on a `sync` chain stays: its fault is observable (3.4).
bool isDeadWhenUnread(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// The sweep counted by the kind of node it took: what says an extension to the kinds it takes is
/// doing work, and how much (`test::deadwrite` prints it, so a plan can assert it).
void noteSweepRemoval(camel::runtime::GCNodeKind kind);
size_t sweepRemovalsOf(camel::runtime::GCNodeKind kind);
void resetSweepRemovals();

/// `isReplaceable`, `reaches` and `replaceNode` are declared in the module's public header
/// (`camel/passes/opt/rewrite.h`), with the reasoning behind each, and defined in this module.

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

/// Removes chain GATEs left with no value user, no sync successor, and no block result.
size_t eraseOrphanedChainGates(camel::runtime::GraphTransaction &transaction);

/**
 * The graphs the passes of one run found nothing to rewrite in. What a pass of this file does to
 * a graph depends on that graph alone (its nodes, constants and types; not the graphs it calls),
 * so a graph a pass left alone is left alone again by the same pass for as long as that content
 * is the same, whichever graph object holds it. Rounds of the integrated optimizer ask each pass
 * about every graph, and most graphs stop changing after the first round.
 */
class RewriteMemo {
  public:
    bool leftAlone(std::string_view passName, const camel::runtime::GCGraph *graph) const;
    void remember(std::string_view passName, const camel::runtime::GCGraph *graph);

  private:
    std::unordered_map<std::string, std::unordered_set<uint64_t>> contentsByPass_;
};

/**
 * The hash a `RewriteMemo` remembers about a graph: everything a pass of this file may look at
 * (its nodes, constants, types, ports, regions, writings and signature), and nothing about where
 * the graph object lives. Two reads of the same content answer the same value, so a caller that
 * takes it before and after a round of passes learns which graphs the round changed -- the
 * question `std::opt` answers to name the function it stopped short in. 0 for a graph with nothing
 * to hash.
 */
uint64_t graphContentHash(const camel::runtime::GCGraph &graph);

/**
 * Whether the pass named may rewrite something in a graph, read from the frozen graph. The contract
 * is a superset, not an approximation: the screen answers true whenever any fact its pass reads is
 * present, so false means the pass would find nothing, while true only means it might. A condition
 * that is merely nearby -- one the pass does not read, or one read differently -- is a defect of
 * the screen, and `check_screens` is the test that reports it. Opening a draft of a graph costs
 * more than looking at it, and most graphs have nothing for a given pass; that is what the screens
 * buy, and it is bought with a superset of the pass's facts rather than with a shorter list.
 */
/// What makes two constants of a value type with no identity one value: the text of a string, the
/// elements of an array of scalars. A program cannot tell two such objects apart, so the merge of
/// two nodes that hold them is the merge of two integers; any other GC-traced value is an object
/// whose identity may matter, and has no key. The key is empty for a value that has none.
std::optional<std::string> immutableConstantKey(const camel::core::type::Type *type, slot_t value);

bool mayFold(const camel::runtime::GCGraph &graph);
bool mayMerge(const camel::runtime::GCGraph &graph);
bool mayAlgebra(const camel::runtime::GCGraph &graph);
bool mayRemoveDead(const camel::runtime::GCGraph &graph);
bool mayReduceOrder(const camel::runtime::GCGraph &graph);

/**
 * Runs `rewrite` on the draft of every graph reachable from the root of `program` and commits
 * when anything changed. `rewrite` returns the number of rewrites it made (their total is stored
 * in `rewrites` when given). Returns the program to continue with. A graph for which
 * `mayRewrite` is given and false, or which the `memo` knows the pass to have left alone, is not
 * given to `rewrite`; with `checkScreens` it is, and a rewrite there is an error (a screen that
 * is too strict).
 */
const camel::runtime::Program *rewriteReachableGraphs(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    std::string_view passName,
    const std::function<size_t(camel::runtime::GraphTransaction &)> &rewrite,
    size_t *rewrites = nullptr, RewriteMemo *memo = nullptr,
    bool (*mayRewrite)(const camel::runtime::GCGraph &) = nullptr, bool checkScreens = false);

} // namespace camel::passes::generic
