// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * In-place writes on a graph draft.
 *
 * A node is not always a single value. An argument passed to a `var` parameter is written by
 * the callee. For a function and for the assignment operators (`:op/assn*`) the argument is a
 * variable: a cell (TupleType::cell), which the callee stores into.
 * For any other operator it is the object the operator changes in place (an in-place sort, an
 * append). The graph expresses this only through the callee's signature and the control edges
 * that order later readers after the writer. A rewrite that treats such a node as one value
 * (forwarding what was filled into it, merging two reads of it, replacing it by a constant)
 * changes the program, so rewrites ask here first.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/draft_fwd.h"

#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::runtime {

/**
 * The function type the overload of operator `uri` has for arguments of these types, when the
 * values of constant arguments are left out of the question (they only refine the result type);
 * nullptr when the operator is unknown or rejects the types.
 *
 * Asking a resolver builds a new function type in the permanent space every time, and that
 * space never releases. Rewrites ask the same question over and over (is this argument a var
 * parameter, what does this operator return), so the answer is kept per (operator, argument
 * types): types are permanent objects, their addresses identify them for good, and a repeated
 * question allocates nothing.
 */
camel::core::type::FunctionType *operatorOverloadType(
    const std::shared_ptr<camel::core::context::Context> &context, std::string_view uri,
    const camel::core::type::type_vec_t &with, const camel::core::type::type_vec_t &norm);

/**
 * True when the value `id` holds may be written in place: it is passed to a `var` parameter,
 * directly or through GATEs. A GATE has no slot of its own, so writing it writes the value it
 * forwards, and a GATE over a written value is written too.
 */
bool isWrittenInPlace(const GraphDraft &draft, gc_node_ref_t id);

/**
 * The dead-write judgement of effect_liveness.h, asked of the draft a pass is rewriting: whether a
 * root of the graph holds the write (the value it leaves, or the place it writes into), and whether
 * the write is a dead write at all. It is declared here, and implemented next to
 * `isWrittenInPlace`, because that header is the one that names the draft: the two sides of a
 * commit answer the same question with one implementation, so a rule admitted on the draft and the
 * check made on the graph cannot disagree (design principles 11.1).
 */
bool writeIsRooted(const GraphDraft &draft, gc_node_ref_t ref);
bool deadWrite(const GraphDraft &draft, gc_node_ref_t ref);
bool deadWriteOnceUnread(const GraphDraft &draft, gc_node_ref_t ref);

/**
 * isWrittenInPlace for every node of a draft at once: the written slots are computed once, so a
 * pass that asks about many nodes does not walk the users of each. A snapshot: valid while the
 * pass adds no writer and no alias, as a rewrite of unwritten pure nodes does not.
 */
class WrittenSlots {
  public:
    explicit WrittenSlots(const GraphTransaction &transaction);
    bool operator()(gc_node_ref_t id) const { return id < written_.size() && written_[id]; }

  private:
    std::vector<bool> written_;
};

/**
 * The same answer, kept as a draft changes: a write is an edge from the user that writes an
 * argument to the value the argument names, so the index counts those edges per value and a
 * query is a lookup. `WrittenSlots` above answers the whole graph in one walk, which is right
 * for a frozen graph (asked once per revision) and wrong for an open draft: a pass that asks
 * `is_written_slot` once per node per round pays a whole-graph walk for every question.
 *
 * The draft tells the index what it changed (`noteUser` for a node whose body or inputs were
 * written, `noteErased` for a node that went). A GATE names no value of its own -- it forwards
 * its first normal input's -- so the value a write lands in is found by following the gate chain
 * at both ends: when a contribution is recorded and when the question is asked.
 */
class WrittenSlotsIndex {
  public:
    /// Whether the value `id` holds may be written in place: the answer `isWrittenInPlace` gives.
    bool isWritten(const GraphDraft &draft, gc_node_ref_t id);

    /// The contributions of `user` are dropped and written again from its current inputs.
    void noteUser(const GraphDraft &draft, gc_node_ref_t user);
    /// `id` is gone: what it wrote is no longer written, and nothing is written through it.
    void noteErased(gc_node_ref_t id);
    /// A gate appeared or went: which value a write lands in is not known without a walk.
    void noteGateChanged() { stale_ = true; }

    /// The whole graph, once: the first question, and the first one after a gate changed.
    void rebuild(const GraphDraft &draft);

  private:
    void forget(gc_node_ref_t user);
    std::unordered_map<gc_node_ref_t, uint32_t> writtenBy_;
    std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> writes_;
    bool stale_ = true;
};

} // namespace camel::runtime
