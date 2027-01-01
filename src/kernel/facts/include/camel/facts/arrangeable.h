// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `core.arrangeable`: whether a node is freely arrangeable (design principles 3.1, 3.4) -- pure,
 * with no effect outside the program, unable to fault where it is written, and known to terminate.
 * Such a node may be moved out of a loop body or an arm, left out of a `sync` chain, dropped when
 * a rewrite stops reading it, and left without an order edge after an inline. A node that fails
 * any of the four terms keeps the place the program wrote it in.
 *
 * The four terms are one value, and the conjunction that reads them is `Arrangeable::all()`, in
 * this kind's own file: a reader that ANDs the four itself is a second statement of the answer,
 * which is the defect this kind exists to remove.
 *
 * The terms are judged **per node**, not by the function the node is written in: an OPER node is
 * known to terminate wherever it stands, a `for` over a counted space (an array, an interval, or
 * several sequences with a counted component) is, and a `while` and a call to a recursive function
 * are not. A `for` over a stream is neither known to end nor unable to fault: pulling its element
 * runs the producer's body here. So a pure operator inside a recursive function's body is freely
 * arrangeable, and the recursive call beside it is not; that is the whole reason the termination
 * term is read at the node instead of at its enclosing graph.
 *
 * Where each term is read: the first three from the operator record of the node's operator
 * (`camel/ops/operator_record.h`: `pure` is the empty `uses` clause, `external` is the reach it
 * states, `panic` is the fault fact), and from the graph the node runs when it runs one of this
 * graph's own regions (a branch's arms, a loop's regions); the termination term from the node's
 * own form (`camel/core/loop_kind.h`) and, for a loop, from its iteration space and the fault a
 * pulled stream brings (`camel/facts/loop_effect.h`, `loopFormEffect` -- the same reading the
 * effect walk takes), never from what encloses it. A `Func` node (a direct call) is answered by
 * its declaration and the facts of the callee's body: the walk reads the callee's graph through
 * `GraphAccess::callee`, ANDs its nodes' terms, and states a body that reaches itself as "may not
 * end"; the call node's own `pure` and `noExternalEffect` terms also read the callee's signature,
 * whose writes clear `pure` and whose reach outside the program, captures or open type clear
 * `noExternalEffect` -- what a caller knows of the call's writes and outside reach is the promise
 * the declaration makes, held whatever the body says. A `Call` node (a call through a function
 * value, whose target the program names only at run time) is the one node this kind does not
 * answer for, and so is a call to a cache-hit declaration placeholder whose body and facts this
 * store does not hold. The fifth term is asked of the value: the node's own reads (its clause and
 * its function slots' clauses, or for a call the callee's declaration) against the writes of
 * every other node of this graph (their clauses, the callee declarations of their calls, a call
 * through a value as every resource).
 *
 * The fault term has one exception, and it is the node's and not the operator's: a **conversion**
 * fails or does not fail by the pair of types it converts between (`runtime::castMayFault`), and
 * the operator's record can only say the half that is true of every cast -- that a cast may fault.
 * So at an OPER node whose operator is a conversion, `nodeArrangeable` asks the kernel's one reader
 * of that pair (`runtime::nodeMayFault`) instead of the record, and this answer is the node's and
 * not the operator's. `operatorArrangeable` takes no pair and therefore reports the operator's
 * half: it is the answer for "a reader that has only an operator", and a caller that has the node
 * asks `nodeArrangeable`.
 *
 * The record is the only statement of the first three, and every entrance writes into it: a
 * built-in operator's declaration is copied there when the module loads
 * (`operator_table.h#declareSemantics`), and a Camel declaration states it directly.
 * A clause nobody stated reads as design principles 3.3 says it does -- reading and writing every
 * resource -- rather than as a second answer derived from the table.
 *
 * A GATE is the one node the four terms are not the answer for, and it is answered `not freely
 * arrangeable` whatever its terms are: a gate exists to carry an order, whether it carries one is
 * not one of the four terms, and the reader that decides a placement asks
 * `nodeIsFreelyArrangeable` below, which refuses every gate for that reason. A
 * caller that reads a gate's four terms as "it may be moved" is reading the one node this fact
 * declines to speak for.
 */

#pragma once

#include "camel/facts/facts.h"

namespace camel::facts {

/// The four terms of design principles 3.4 at one node. `all()` is the conjunction -- the answer
/// to "may a pass arrange this node anywhere?".
struct Arrangeable {
    /// The node writes nothing: no variable cell, no object, no resource outside the program.
    bool pure = false;
    /// Nothing outside the program sees it run (design principles 3.3: `external`).
    bool noExternalEffect = false;
    /// Running it cannot raise a fault where the program wrote it (design principles 3.6).
    bool cannotFault = false;
    /// Running it is known to end (design principles 3.4, 4.3).
    bool terminates = false;
    /// Its accesses name no resource that a write in this value reaches: a read of a resource no
    /// node of the same graph writes still holds, a read of one another node writes does not. This
    /// is the scope the value gives and not the operator table: a program with a reader and no
    /// writer has no conflict, while a program with both does. Both sides are the declaration-level
    /// resources the clauses and declarations name (class, and an ambient or foreign name); a
    /// writer's access is its clause's write, or for a call its callee's declaration; a call
    /// through a function value writes every resource, and a declaration that states nothing reads
    /// and writes every resource. This is the footprint bit and not the promise: the promise
    /// (`pure`, `operator_record.h`) says the clause declared no write, and a clause can declare no
    /// write while reading a resource another node writes.
    bool noAccessToWrittenResource = false;

    /// The conjunction: what every reader of this fact asks.
    bool all() const {
        return pure && noExternalEffect && cannotFault && terminates && noAccessToWrittenResource;
    }
    bool operator==(const Arrangeable &) const = default;
};

/// The id of the kind `core.arrangeable`, registered the first time it is asked for.
KindId arrangeableKind();

/// `core.arrangeable` at an OPER node of `oper`: the four terms with the termination one answered
/// by the node's form (an operator node computes a value and hands it on). A reader that has only
/// an operator -- the chain predicate of a graph, a listing -- asks this, and gets the operator's
/// answer: for a conversion that is the record's half ("a cast may fault"), because the pair of
/// types the conversion is about is the node's and not the operator's. A reader that has the node
/// asks `nodeArrangeable` below, which reads that pair (file comment).
Arrangeable operatorArrangeable(camel::ops::OperId oper);

/// `core.arrangeable` at any node of `graph`'s view. A branch stands for what runs inside it: its
/// terms are the conjunction over the nodes of its arms. A loop's are that conjunction over its
/// regions together with the two bits its own form and its iteration space add
/// (`camel/facts/loop_effect.h`, `loopFormEffect`): a `for` over a stream is kept for the fault
/// pulling its element may raise and for the end nobody promised, a `while` for the end nobody
/// promised. A `Func` node is the conjunction over the nodes of the callee's body, read through
/// the owner's `GraphAccess::callee`, with the call node's own fifth term (the callee's
/// declaration reads a resource this value writes) beside it; a body that reaches itself through
/// its calls states the one term that fails, "may not end". A `Call` node -- a call through a
/// function value, whose target the program names only at run time -- and a call to a cache-hit
/// placeholder whose facts this store does not hold are declined: all five terms false, "it does
/// not answer for this node". The graph-level entry `nodeIsFreelyArrangeable` asks this through
/// the store `graph` belongs to, so a pass and the builder read one answer.
Arrangeable nodeArrangeable(const graph::GraphView &view, NodeId node, ReadLog &log);

/// Whether running `node` is a run the program observes for its effect: an operator that writes an
/// effect a pass may not compute ahead of time, a call or a function value, or a node whose own
/// regions hold a statement (a loop's body, a branch's arm, an each's round). A value, a port, a
/// binding and a gate run nothing of their own. This is not a kind list: the operator's record
/// answers for an operator, and for every other kind the fact layer's statement reading
/// (`nodeIsStatement`, itself `core.arrangeable`'s effect terms over the node's regions) answers,
/// so a kind added later is covered by the region walk. The C++ sweep asks it of the source whose
/// last reader is going (`runsForItsEffect`, lib/std/cxx/opt/generic/rewrite.cpp), and
/// `graph::runs_for_its_effect` hands the same answer to the passes written in Camel: one
/// definition, so the two cannot disagree. A node that may fault is asked separately
/// (`nodeMayFault`), because a value nobody reads may still be the last read that keeps a faulting
/// computation in the program.
bool nodeRunsForItsEffect(const graph::GraphView &view, NodeId node, camel::ops::OperId oper);

/// The question a placement decision asks: may a pass drop, move, merge or reorder this node, and
/// is it one that needs no order edge after an inline? The answer is `core.arrangeable`'s
/// conjunction at `node`, read out of the store that holds `graph` -- so every pass on either side
/// of the boundary asks one implementation, in the fact layer, and the answer is kept as the fact
/// about this version of the graph rather than recomputed per caller.
///
/// It is deliberately not a second predicate over a kind and an operator: an OPER node's four terms
/// are the operator's record's, a construction's and an access's are what the node does, a loop's
/// own terms are its form's and its iteration space's (`loopFormEffect`), and a branch's are the
/// conjunction over its arms -- a caller holding
/// only a kind and an operator cannot answer three of those, which is why a caller holding a graph
/// asks this and a caller holding only an operator asks `operatorArrangeable`.
///
/// False for a graph no store holds: an answer nobody kept is not one a pass may act on, and a node
/// this kind declines for (a call through a function value, a call whose callee's body and facts
/// the store does not hold, a gate) is not freely arrangeable either.
bool nodeIsFreelyArrangeable(const graph::Graph &graph, NodeId node);

/// Whether `node` is a statement of the program rather than a computation: it writes something,
/// is seen from outside, or reads a resource something writes. A fault and a possible
/// non-termination are not statements (design principles 3.4, 3.6): an order edge an inline writes
/// on a node that may fault keeps the fault where the program wrote it, and says nothing about an
/// effect. A node this fact declines for -- a call through a function value, a gate -- is not
/// answered here: false. The view has no owner, so a direct call is not answered here either: the
/// reader that holds the graph asks `nodeIsFreelyArrangeable`.
bool nodeIsStatement(const graph::GraphView &view, NodeId node);

/// The four terms as one line: "freely arrangeable", or what fails.
std::string toString(const Arrangeable &arrangeable);

} // namespace camel::facts
