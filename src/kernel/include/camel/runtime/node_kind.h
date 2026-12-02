// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which kind a node is and which node a reference names: the vocabulary the questions `graph.h` and
 * `graph_placement.h` are asked in. `GCNodeKind` states the graph model's kinds (docs/design/
 * graph-model, section 3.5) and a `gc_node_ref_t` names one node of a frozen graph by its index.
 *
 * These declarations live here rather than in `camel/runtime/graph.h` so a header that only names a
 * kind or a node id -- a table of node ids, a function that hands one on, a question asked about a
 * kind -- does not have to hold the frozen graph's layout. `graph.h` includes this header, so a
 * reader of the graph still gets the kinds; what it does not get is the reverse: this header knows
 * nothing of `GCGraph`.
 */

#pragma once

#include <cstdint>

namespace camel::runtime {

using gc_node_ref_t = uint32_t;
using gc_slot_idx_t = int32_t;
using gc_data_idx_t = gc_slot_idx_t;
using gc_off_t      = uint32_t;
using gc_cnt_t      = uint32_t;

constexpr gc_node_ref_t kInvalidNodeRef = static_cast<gc_node_ref_t>(-1);
constexpr gc_off_t kInvalidOffset       = static_cast<gc_off_t>(-1);

// The kinds of node. The numeric values are part of the graph model (docs/design/graph-model,
// section 3.5) and must not be renumbered.
enum class GCNodeKind : uint8_t {
    Data = 0,
    Port = 1,
    // 2 was the CAST node and 3 the COPY node, deleted: a conversion is a call of `:op/cast` and a
    // copy a call of `:op/copy`, the operators `lib/std/prelude.cml` declares for them (plan 2.3).
    // The numbers are not reused -- an encoded kind is a byte of the graph's format -- and a graph
    // that still holds them is the graph an older build wrote.
    // 4 was the FILL node, deleted: a construction of an aggregate is a call of `:op/fill`, and a
    // closure is a BIND. The number is not reused.
    // 5 was the ACCS node, deleted: a member read is a call of `:op/access` (by place) or
    // `:op/access_key` (by name), the operators `lib/std/prelude.cml` declares for them, the member
    // being the call's `with` argument. The number is not reused.
    Brch = 6,
    // 7 was the merge node, merged into BRCH: a branch is one node that owns its arms and whose
    // value is the value of the arm taken. The number is not reused -- an encoded kind is a byte of
    // the graph's format -- and a graph that still holds it is the graph an older build wrote.
    Call = 8,
    // Binds the context arguments of a function: the node names its target graph in its payload (a
    // GCFuncRef, as a FUNC names its callee) and its context inputs are the values the target's
    // captured ports take, in the order of its closure tuple. Its value is the function.
    Bind = 9,
    Func = 10,
    Oper = 11,
    // 12 was the SYNC node, deleted: a statement's place in its `sync` block is a sync edge, and
    // the node it would need is not part of the model (docs/design/effects/edges.cn.md 5.3).
    Gate = 13,
    // 14 was the DREF node, the front end's placeholder for a name not settled yet. It is the
    // builder's own marker now (compile/gir/draft_graph_builder.h) and no graph or draft holds a
    // node of that kind; the number is not reused.
    // A loop (design principles 3.10; docs/design/graph-model 3.5, the LOOP card):
    // Norm inputs the array (For, ForWhile) then the k first values of the state; With inputs
    // the results of its two regions and the round port; Ctrl inputs ordering. Its condition
    // and body are regions of this graph (GCRegionKind::LoopCond and LoopBody) whose ports are
    // the state (see camel/runtime/loop.h). Its value is the
    // last state: the value when k = 1, the k-tuple when k > 1. A producer may also give it s
    // collection slots (payload collectionCount): the body then returns (state…, v…) each round
    // and the value is (state…, array…), the arrays holding the v of every round (see
    // camel/runtime/loop.h). Consumers read it through camel/runtime/loop.h (LoopView).
    Loop = 15,
    // A repetition whose rounds have no order against each other: the node and its body region.
    // Norm inputs are the
    // iteration space: one or more equally long collections (an array or a range; the length rule
    // is the one `zip` uses). With inputs are the value the body region yields for the round. Ctrl
    // inputs are ordering. Its body is a region of this graph (GCRegionKind::EachBody) whose ports
    // are the round's elements and its index, and when a comprehension wrote an `if` it has a
    // condition region too (GCRegionKind::EachCond) whose ports are the same two and whose result
    // decides whether the round's result is kept; the payload (`GCEachRef` in
    // camel/runtime/graph.h) says how the rounds' results join: by position (`map` --
    // `[e for x in xs]`), kept by position where the round's condition holds (`[e for x in xs if
    // c]`, of which `filter` is the case `e = x`). The kind is the one place "the rounds are
    // independent" stands on the graph: nothing may be ordered by which round ran first, so a write
    // to a shared resource in the body leaves two accesses with no order and the commit refuses it
    // (camel/runtime/resources.cpp, `orderIncomplete`).
    Each = 16,
    // The place of a node a rewrite removed. A graph keeps the NodeIds of the version it came
    // from, so a removed node leaves a record with this kind and no inputs, which every
    // consumer that walks the nodes skips (GCGraph::nodes() does); ids are not reused. A
    // graph without removed nodes has none.
    Dead = 255,
};

} // namespace camel::runtime