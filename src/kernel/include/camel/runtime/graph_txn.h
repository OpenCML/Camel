// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The transaction a graph is built or edited in.
 *
 * A graph is not owned by whoever fills it: its editable form belongs to a transaction, and the
 * transaction is the handle to it. The front end opens one when it starts a graph and builds in
 * it (createCompileGraph); a rewrite opens one on a version it is about to change. Where the
 * storage lives and how a committed graph is laid out can then change behind this handle alone,
 * without every consumer of a graph changing with it.
 */

#pragma once

#include "camel/runtime/draft.h"

#include <functional>
#include <memory>
#include <span>

namespace camel::runtime {

/// Where a node is made: the region it stands in and the source origin it carries.
struct At {
    uint32_t region = 0;
    uint64_t origin = 0;
};

/// The round of a loop being built: the place its nodes stand in and the two values it is handed.
struct LoopRound {
    At at;
    /// The element: a port of the body region reading one element of the collection, in order.
    gc_node_ref_t element = kInvalidNodeRef;
    /// The state the round starts from: a port of the body region carrying the state the last round
    /// handed on, and the initial value in the first round.
    gc_node_ref_t state = kInvalidNodeRef;
};

class GraphTransaction {
  public:
    /// A transaction on a new graph with identity `id`, built by whoever holds it.
    static std::unique_ptr<GraphTransaction> open(GraphId id, camel::core::type::FunctionType *funcType = nullptr);

    /// A transaction on `graph`, a version of `program`: the graph's editable form is decoded from
    /// it and stands for it while the transaction is open.
    static std::unique_ptr<GraphTransaction> decode(const Program &program, const GCGraph *graph);

    /// A transaction over a draft that already has an owner. It owns nothing: the draft outlives
    /// it or this dangles. It is opened where a draft exists but its owner is not a transaction at
    /// hand (the writings a caller builds from a draft alone), so that everything reading a draft
    /// still reads it through a transaction.
    static std::unique_ptr<GraphTransaction> borrow(GraphDraft &draft);

    GraphTransaction(const GraphTransaction &)            = delete;
    GraphTransaction &operator=(const GraphTransaction &) = delete;

    /// The graph being built or edited. The storage is the transaction's; the reference stays valid
    /// while the transaction lives, and every edit of the graph goes through it.
    GraphDraft &edit() { return graph_ != nullptr ? *graph_ : *borrowed_; }
    /// The graph as it stands: read-only, for a consumer that only inspects it.
    const GraphDraft &graph() const { return graph_ != nullptr ? *graph_ : *borrowed_; }
    /// The identity the graph carries (camel/core/graph_id.h). The id is decided when the
    /// transaction is opened, not later. Kept inline: a member this small defined out of line is
    /// absent from the shared library unless it is exported, and every module built against the
    /// inline form then fails to load with an undefined symbol.
    GraphId id() const { return graph().id(); }

    /// The place the node `node` of this graph holds: the region it stands in and the source origin
    /// it carries. A node made at that place stands in the same region with the same origin.
    At at(gc_node_ref_t node) const;

    /// Builds a loop over a collection, the state carried through the round `round`: the elements
    /// of `sequence` in order from the first, the state starting at `initial` and the value the
    /// loop ends at being the state after the last round. The node stands at `at`, its type is the
    /// type of `initial`, and `round` builds the round in the body region it is handed, answering
    /// the state the next round starts from. A value of `kInvalidNodeRef` says the construction was
    /// refused: a sequence that is not a collection, or a round that answered no value.
    ///
    /// The loop is the shape the graph model states (camel/runtime/loop.h): a `FOR` over the
    /// collection's elements, its body region owning the element and state ports and yielding the
    /// round's state, its `with` input the round port the backend advances.
    gc_node_ref_t loop(
        const At &at, gc_node_ref_t sequence, gc_node_ref_t initial,
        const std::function<gc_node_ref_t(const LoopRound &round)> &round);

    /// Builds a call of the graph `callee` at `at`: a direct `FUNC` node, its value the callee's
    /// result, its normal inputs `args` (the callee's parameters by position) and its `with` inputs
    /// `with` (the callee's context parameters). A value of `kInvalidNodeRef` says the construction
    /// was refused: an unknown callee, or a number of arguments the callee does not take.
    gc_node_ref_t call(
        const At &at, GraphId callee, std::span<const gc_node_ref_t> args,
        std::span<const gc_node_ref_t> with = {});

    /// Replaces the node `from` by `to`, which computes what `from` did: every reader of `from`
    /// reads `to`, what `from` waited for is handed on, and `from` is taken out of the graph. A
    /// node that anchors the graph (its exit, output or return) is not taken out: the name it holds
    /// moves to `to` and the anchored node stays for `erase` to ask about. Refused (false) when
    /// `to` is `from` itself or is computed from it, or when `from` belongs to no graph this
    /// transaction holds.
    bool replace(gc_node_ref_t from, gc_node_ref_t to);

    /// Takes the node `node` out of the graph: refused (false) when the graph anchors it (an exit,
    /// an output, a return) or its value is still read, and when it belongs to no graph this
    /// transaction holds. What it waited for, and the place it held in its block's chain, are
    /// handed on to those its removal leaves carrying them.
    bool erase(gc_node_ref_t node);

    /// Splices the direct call `call` where it stands: the callee's graph is brought into the
    /// region the call is in, its parameters bound to the arguments, and the node the callee's
    /// value became is answered. A call of the graph being edited, a call of a graph that turns
    /// faults into errors, and a call of a callee no lowering can expand are refused: the answer is
    /// `kInvalidNodeRef` and the call stands.
    gc_node_ref_t inlineCall(gc_node_ref_t call);

  private:
    explicit GraphTransaction(std::unique_ptr<GraphDraft> graph) : graph_(std::move(graph)) {}
    explicit GraphTransaction(GraphDraft &draft) : borrowed_(&draft) {}

    std::unique_ptr<GraphDraft> graph_;
    /// Set instead of `graph_` when the draft belongs to someone else: then this transaction only
    /// names it.
    GraphDraft *borrowed_ = nullptr;
};

} // namespace camel::runtime