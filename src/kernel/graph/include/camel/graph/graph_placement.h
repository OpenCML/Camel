// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The placement questions a pass asks about a node before it drops, moves, merges or reorders it:
 * can running it fault (`nodeMayFault`), is it a statement of a chain
 * (`graph::is_chain_statement`), does it carry no order edge (`takesNoOrderFrom`), and the two
 * answers those are built on (`castMayFault`, `shapesAreFixed`). Every pass asks them, on both
 * sides of the boundary -- the C++ passes read the names here, the passes written in Camel read the
 * module `graph`'s builtins, which hand their answer over -- and they ask nothing else.
 *
 * They are declared here rather than in `camel/runtime/graph.h` so that a change to this family
 * recompiles the TUs that ask the questions, not every TU that holds the graph's layout. This
 * header names only a node's kind and id (`node_kind.h`), an operator id (`oper_id.h`), an
 * operation's shape (`oper_shape.h`) and a type the caller supplies; `GCGraph` is named by
 * reference and is not defined here, which is why a caller of the graph-ref overloads includes
 * `graph.h` as before.
 *
 * The four terms taken together -- may the node be dropped, moved, merged or left without an order
 * edge -- are not stated here: they are the fact layer's `core.arrangeable`
 * (`camel/facts/arrangeable.h`, `nodeIsFreelyArrangeable`), which reads these answers as its terms.
 * The header lives in the graph layer with the kinds it names; its namespace stays `camel::runtime`
 * until a later rename (docs/technical/12_namespace_convention.md).
 */

#pragma once

#include "camel/core/oper_id.h"
#include "camel/core/oper_shape.h"
#include "camel/graph/node_kind.h"

#include <optional>

namespace camel::core::type {
class Type;
}

namespace camel::runtime {

class GCGraph;
class Program;

/// Whether converting a value of type `source` to `target` when a CAST runs can fail: every
/// conversion the type does not call safe checks the value (an array's shape, a number's range).
bool castMayFault(const camel::core::type::Type *target, const camel::core::type::Type *source);

/// The fault half of the arrangeable question, on its own: whether running a node of this kind can
/// raise a fault (`castMayFault`, `OperatorTraits::mayFault`; design principles 3.9) where it is
/// written. It is the fact that decides whether a statement nobody reads may still be dropped, so
/// the C++ sweep reads it here and `graph::may_fault` (modules/graph) hands the same answer to the
/// passes written in Camel: one definition, so the two cannot disagree. A node whose operator
/// nobody declared is not known never to fault, and neither is a kind this header does not know
/// (a call, a loop, a gate).
///
/// It is **not** the answer to whether a pass may drop or move a node: that is `core.arrangeable`
/// in the fact layer (`camel/facts/arrangeable.h`, `nodeIsFreelyArrangeable`), which states the
/// four terms of design principles 3.4 together. This function is one term of them, kept because
/// the sweep asks it about a node it is not otherwise reading.
bool nodeMayFault(
    GCNodeKind kind, camel::core::OperId oper, const camel::core::type::Type *castTarget = nullptr,
    const camel::core::type::Type *castSource = nullptr, bool fixedShapes = false);

/// Whether a type states its shape in full: not an array, or an array of fixed rank whose
/// extents are all constants.
bool shapesAreFixed(const camel::core::type::Type *type);

/// Whether a node of this kind is a statement of a chain: an operator that has an effect or may
/// fault, a cast whose conversion may fail, a CALL, a PICK or LOOP that owns a control region, or a
/// GATE. A merge is not an independent statement. A pure, infallible operator or cast is not one
/// either; `core.arrangeable` answers the separate question of whether a pass may move it.
/// `standsForRegion` is `nodeStandsForItsRegion` where the caller has a graph.
///
/// A direct FUNC call (`CarriesOrder::Callee`) is the one kind whose answer is its callee's: this
/// overload has only the kind and answers `true`, and a reader that holds the graph or the draft
/// asks the overload below (or `isChainStatement(const GraphDraft&, ...)`), which follows the
/// graph the call names.
namespace graph {
bool is_chain_statement(
    GCNodeKind kind, camel::core::OperId oper, const camel::core::type::Type *castTarget = nullptr,
    const camel::core::type::Type *castSource = nullptr, bool standsForRegion = false);
} // namespace graph

inline bool isChainStatement(
    GCNodeKind kind, camel::core::OperId oper, const camel::core::type::Type *castTarget = nullptr,
    const camel::core::type::Type *castSource = nullptr, bool standsForRegion = false) {
    return graph::is_chain_statement(kind, oper, castTarget, castSource, standsForRegion);
}

/// The shared rule for a direct call and the body it runs, read by both readers of a graph -- the
/// kernel's (`graph.cpp`) and the compiler's (`EffectAnalysis`): a `sync` block's chain carries a
/// call by what the call runs (design principles 3.4), so a call is judged by the facts its callee
/// holds. A callee whose declaration names an effect, whose body holds a chain statement, or whose
/// body is unfinished or reached a second time in one walk (a recursion may go deeper than the
/// depth limit and so counts as able to fault) carries the chain; a call of a body that holds none
/// is one of the computations a pass arranges freely. A callee the reader cannot see carries the
/// chain too: nothing says its body is free.
///
/// `Reader` says what the walk needs of one representation: `Body` is the graph whose body is
/// walked and `Node` a node of it; `calleeOf(body, node)` is the graph a direct call names (null
/// when the reader has none), `calleeIsReady(callee)` whether that body is finished,
/// `calleeDeclaresEffect(callee)` whether its declaration names an effect, `bodyNodes(body)` the
/// body's live nodes, `kindOf(body, node)` the node's kind and `operatorIsChain(body, node)` the
/// record's own answer for an operator; `freelyArrangedOf`, `setFreelyArranged`, `enterActive` and
/// `leaveActive` are the memo and the recursion set -- the compiler keeps them beside its effect
/// analysis (`CompilerChainReader`, `effect_analysis.cpp`), the reader of a graph read through its
/// view (`ChainPlaceReader`, `facts/chain_place.cpp`) keeps them for the length of one walk.
///
/// What is the same in both readers is the node rule, read from the table's two columns and from no
/// switch of kinds: a direct call is asked the question again; a call through a value and a loop
/// carry the chain; an operator is the fact layer's answer; a kind that adds no effect of its own
/// carries the chain only where it owns a region other than a branch's arms (an each, a join); a
/// branch, a gate, a value and a binding hold nothing.
///
/// Two questions are not one, and the difference is the caveat this rule lives with: whether *a
/// body* holds a chain statement -- this walk, node by node, where a branch and a gate do not count
/// because their arms are nodes of the same body and are walked as they come -- and whether *a
/// node* occupies a chain place (`is_chain_statement` and `carriesOrdering`, where a branch that
/// stands for its region does). The two are answered from the same table and stay apart on purpose;
/// a ticket that unifies them would be a change of meaning and not a cleanup.
template <typename Reader> class ChainStatementWalk {
  public:
    using Body = typename Reader::Body;
    using Node = typename Reader::Node;

    explicit ChainStatementWalk(Reader &reader) : reader_(reader) {}

    /// Whether a direct call (`node`, of the body `body`) carries the chain: the graph it names is
    /// `calleeOf(body, node)`.
    bool directCallCarriesChain(Body body, Node node) {
        return callOfCalleeCarriesChain(reader_.calleeOf(body, node));
    }

    /// The rule `directCallCarriesChain` applies once the callee is found. A reader that resolved
    /// the callee itself (a draft, through its `Program`) asks this.
    bool callOfCalleeCarriesChain(Body callee) {
        if (callee == nullptr) {
            return true; // not readable: nothing says the body is free
        }
        if (reader_.calleeDeclaresEffect(callee)) {
            return true; // the declaration is the whole truth a call site reads
        }
        // The fact a reader already holds is asked before whether the body is finished here: a
        // unit read back from the cache pre-seeds the fact its body gave, and a caller body has to
        // lay the same graph whether that body was built in this run or loaded. A callee with no
        // fact and no finished body is answered conservative by `calleeIsFreelyArranged`.
        return !calleeIsFreelyArranged(callee);
    }

    /// Whether the body of `callee` holds no chain statement: finished, not reached a second time
    /// in this walk (a recursion), and its nodes not one `bodyHoldsNoChainStatement` calls a
    /// statement.
    bool calleeIsFreelyArranged(Body callee) {
        const std::optional<bool> known = reader_.freelyArrangedOf(callee);
        if (known.has_value()) {
            return *known;
        }
        if (!reader_.calleeIsReady(callee) || !reader_.enterActive(callee)) {
            return false;
        }
        const bool free = bodyHoldsNoChainStatement(callee);
        reader_.leaveActive(callee);
        reader_.setFreelyArranged(callee, free);
        return free;
    }

    /// Whether a body holds no chain statement, node by node: `effect` says which reader a node is
    /// asked by, `ownedRegions` which region owners count (see the class comment).
    bool bodyHoldsNoChainStatement(Body body) {
        for (const Node node : reader_.bodyNodes(body)) {
            const KindFacts facts = kindFactsOf(reader_.kindOf(body, node));
            switch (facts.effect) {
            case EffectContribution::Callee:
                if (directCallCarriesChain(body, node)) {
                    return false;
                }
                break;
            case EffectContribution::Call:
                // A call through a function value: the graph it runs is not known here, and
                // nothing says that graph cannot fault or reach a resource.
                return false;
            case EffectContribution::Loop:
                // A loop may run longer than the depth limit and may fault: nothing says it does
                // not, so a body holding one is not arranged freely.
                return false;
            case EffectContribution::Operator:
                if (reader_.operatorIsChain(body, node)) {
                    return false;
                }
                break;
            case EffectContribution::None:
                // An each and a join stand on the outside for what runs inside them; a branch
                // (`Arms`), a gate and a value hold nothing of their own -- a branch's arms are
                // nodes of this body and are walked as they come.
                if (facts.ownedRegions != OwnedRegions::None &&
                    facts.ownedRegions != OwnedRegions::Arms) {
                    return false;
                }
                break;
            }
        }
        return true;
    }

  private:
    Reader &reader_;
};

/// `nodeMayFault` of a node of a graph, read the way the other graph questions read their operands
/// and types: an OPER node's operator from its payload, a cast's two types from its input.
bool nodeMayFault(const GCGraph &graph, gc_node_ref_t ref);

/// `graph::is_chain_statement` of a node of a graph: the statement question asked with the graph
/// that says whether the node stands for its region. `graph.h` keeps the chain's shape (its exit,
/// and whether it can hand the chain on). A direct FUNC call follows the callee the `Program` holds
/// (`Program::calleeOf`); with no `Program`, or a callee the program does not hold, it answers
/// `true` -- nothing says the body is free. `program` is the program the graph's ids resolve in.
namespace graph {
bool is_chain_statement(const GCGraph &graph, gc_node_ref_t ref, const Program *program = nullptr);
} // namespace graph

inline bool
isChainStatement(const GCGraph &graph, gc_node_ref_t ref, const Program *program = nullptr) {
    return graph::is_chain_statement(graph, ref, program);
}

/// Whether the node `id` carries no order edge: its operation does not take its operand as its
/// type (a conversion that may fault keeps the place it was written in), a pass may arrange it
/// freely, and it does not stand for a control region it owns (an order that reaches a node of the
/// region is written on the owner). `reads` gives the three answers for the representation it
/// reads -- `shape`, `freelyArrangeable`, `standsForItsRegion` -- and the caller keeps what its own
/// representation adds: a draft has erased places, which take no order edge and are not this
/// question's.
template <typename Reads> bool takesNoOrderFrom(const Reads &reads, gc_node_ref_t id) {
    return !camel::ops::takesItsOperandAsItsType(reads.shape(id)) && reads.freelyArrangeable(id) &&
           !reads.standsForItsRegion(id);
}

} // namespace camel::runtime