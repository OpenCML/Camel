// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The kinds a stored graph names: the kind of a node in its payload (`GCNodeKind`) and the kind of
 * a region (`GCRegionKind`).
 *
 * They are stated in the graph layer because that is the layer both readings of a graph are named
 * in: the view's kinds (`graph_view.h`) are the reading every reader shares, and these are what the
 * payload stores of it. The tables that pair the two (`node_kind_table.h`, `region_kind_table.h`)
 * are facts of this layer, while the payload that holds a stored kind and the facts that answer
 * about it (`camel/runtime/graph.h`, `camel/graph/node_kind.h`) sit above it and reach these
 * names downwards.
 *
 * The namespace stays `camel::runtime`: these are the payload's names, and every reader of a frozen
 * graph already spells them that way.
 */

#pragma once

#include <cstdint>

namespace camel::runtime {

// The kinds of node. The numeric values are part of the graph model
// (docs/design/graph-model/model.cn.md, section 4.1) and must not be renumbered.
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
    Pick = 6,
    // 7 was the merge node, merged into PICK: a branch is one node that owns its arms and whose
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
    // the node it would need is not part of the model (docs/design/graph-model/model.cn.md 5.3).
    Gate = 13,
    // 14 was the DREF node, the front end's placeholder for a name not settled yet. It is the
    // builder's own marker now (compile/gir/draft_graph_builder.h) and no graph or draft holds a
    // node of that kind; the number is not reused.
    // A loop (design principles 4.3; docs/design/graph-model/model.cn.md 4.1, the LOOP card):
    // Norm inputs the array (For, ForWhile) then the k first values of the state; With inputs
    // the results of its two regions and the round port; its order predecessors carry
    // ordering. Its condition
    // and body are regions of this graph (GCRegionKind::LoopCond and LoopBody) whose ports are
    // the state (see camel/runtime/loop.h). Without collection slots its value is the
    // last state: the value when k = 1, the k-tuple when k > 1. The front end, or a producer,
    // may give it s collection slots (payload collectionCount): the body then returns (state…,
    // v…) each round and the value is (state…, array…), the arrays holding the v of every round
    // (see camel/runtime/loop.h). Consumers read it through camel/runtime/loop.h (LoopView).
    Loop = 15,
    // A repetition whose rounds have no order against each other: the node and its body region.
    // Norm inputs are the
    // iteration space: one or more equally long collections (an array or a range; the length rule
    // is the one `zip` uses). With inputs are the value the body region yields for the round. Its
    // order predecessors carry ordering. Its body is a region of this graph
    // (GCRegionKind::EachBody) whose ports are the round's elements and its index, and when a
    // comprehension wrote an `if` it has a condition region too (GCRegionKind::EachCond) whose
    // ports are the same two and whose result decides whether the round's result is kept; the
    // payload (`GCEachRef` in camel/runtime/graph.h) says how the rounds' results join: by position
    // (`map` --
    // `[e for x in xs]`), kept by position where the round's condition holds (`[e for x in xs if
    // c]`, of which `filter` is the case `e = x`). The kind is the one place "the rounds are
    // independent" stands on the graph: nothing may be ordered by which round ran first, so a write
    // to a shared resource in the body leaves two accesses with no order and the commit refuses it
    // (camel/runtime/resources.cpp, `orderIncomplete`).
    Each = 16,
    // A literal that hands out a stream by joining its written pieces and its spread segments in
    // one order: it owns the segment regions, in that order, and each segment's exit is one value
    // or one run. Its value is the stream those segments make. The JOIN node carries no payload
    // and no input of its own; what its segments read from outside is what the recipe captures.
    Join = 17,
    // The place of a node a rewrite removed. A graph keeps the NodeIds of the version it came
    // from, so a removed node leaves a record with this kind and no inputs, which every
    // consumer that walks the nodes skips (GCGraph::nodes() does); ids are not reused. A
    // graph without removed nodes has none.
    Dead = 255,
};

/// What a region is (docs/design/graph-model/model.cn.md 6). A control region is executed, or not,
/// as a whole, with the node that owns it; an annotation region only records where nodes came from.
/// Region 0 is the function body; the table of a graph that has no other region is empty. An Atomic
/// region is an annotation like Block and Inline -- it changes no order and its nodes run with the
/// region around it -- that also says which resources the block takes as one step
/// (runtime/atomic_region.h).
enum class GCRegionKind : uint8_t {
    Root        = 0,
    Arm         = 1,   // an arm of a PICK node (owner), `index` the arm
    LoopCond    = 2,   // the condition of a LOOP node (owner)
    LoopBody    = 3,   // the body of a LOOP node (owner)
    Inline      = 4,   // the body of a function inlined here: inlineOf, called at callSite
    Block       = 5,   // a block that carries tags or a decorator
    EachBody    = 6,   // the body of an EACH node (owner): one round of it
    EachCond    = 7,   // the condition of an EACH node (owner): the `if` of a comprehension
    Atomic      = 8,   // an `atomic` block: an annotation region whose ports are the locks it takes
    JoinSegment = 9,   // one segment of a JOIN node (owner); `index` is the segment's position
    LoopFilter  = 10,  // the `if` filter of a LOOP node (owner): one round's keep decision
    EachKey     = 11,  // the key of one source of a keyed EACH (owner): the round's grouping value
    Dead        = 255, // the place of a region a rewrite removed (ids are not reused)
};

} // namespace camel::runtime
