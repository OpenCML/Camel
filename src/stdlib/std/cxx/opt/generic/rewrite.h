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
#include "camel/runtime/graph_replace.h"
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

/// The integer neutral elements (x + 0, 0 + x, x - 0, x * 1, 1 * x), the implementation of
/// `std::cxx::algebra neutral_only=true`. The algebraic laws themselves are the rules library's
/// (`rules::simplify`, registered as `std::cxx::algebra`); this residual exists only because the
/// library has no neutral-only mode, and does nothing without `neutralOnly`.
size_t algebraDraft(
    camel::runtime::GraphTransaction &transaction, bool safeFp = false, bool neutralOnly = false);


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

/// The sweep counted by the kind of node it took: what says an extension to the kinds it takes is
/// doing work, and how much (`test::deadwrite` prints it, so a plan can assert it).
void noteSweepRemoval(camel::runtime::GCNodeKind kind);
size_t sweepRemovalsOf(camel::runtime::GCNodeKind kind);
void resetSweepRemovals();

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
