// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The chain-place readings of a graph, over the one face both representations share.
 *
 * A node's place in a `sync` block's chain, the block its statements belong to, the gate whose
 * value never leaves its block, and the data path an order edge would repeat are questions about
 * the graph, not about the representation that stores it. The rule for "is this a chain statement"
 * and the reader that follows a direct call into the body it names live here: the frozen graph,
 * a draft, the builder's screens and the commit checks read the same answer through the public
 * entry points in `graph_placement.h`, `runtime/draft.h` and `graph.h`.
 *
 * The callee of a direct call is resolved by the caller: a frozen graph resolves it in its
 * `Program`, and a draft resolves it through the program's fact store (`GraphAccess::callee`),
 * which while the builder builds answers from the drafts' owners. The reader below reads only the
 * shared view and the graph's stored kinds; the resolver is the one piece each representation
 * still supplies.
 */

#pragma once

#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <vector>

namespace camel::facts {

/// The callee of a direct call node, resolved in the representation that holds the call. Null when
/// the callee cannot be seen; the chain walk reads that as "carries the chain".
using ChainCalleeOf = std::function<const graph::Graph *(const graph::Graph &, graph::NodeRef)>;

/// Whether the sync edge `pred -> user` is a wait beside the chain (resources.cn.md 7; an inlined
/// body's effect waiting on the statement before the call, docs/design/evaluation/evaluation.cn.md
/// 4), resolved in the representation that holds the graph by the one reading of a wait
/// (`readsWaitOnWrite`). The chain link is every other sync edge: a wait is not a statement
/// following the writer, and it is what lets several sync predecessors meet.
using ChainWaitOf = std::function<bool(const graph::Graph &, graph::NodeRef, graph::NodeRef)>;

/// Whether a callee body is freely arranged according to the record its owner keeps (a unit's
/// record: a cache hit's record answers `freelyArranged`). Null when no record answers for the
/// body, and the walk then follows the body as before; the record never overrides a body the walk
/// holds.
using RecordedFreeOf = std::function<std::optional<bool>(const graph::Graph &)>;

/// The region a node's statements belong to: its own, looking through the regions a splice put
/// around code that came from another function (`RegionKind::Inline`). That code is the code of
/// the block it was moved into (docs/design/evaluation/evaluation.cn.md 4).
graph::RegionId statementRegionOf(const graph::GraphView &view, graph::NodeRef node);

/// Whether `node` or anything reading it (through a normal or a context port) is the value of the
/// block `node` is a statement of: the graph's exit for the body (and any other node the caller
/// names as a value of the body, which a draft keeps as its output and return nodes), the result
/// of a region otherwise.
bool reachesBlockValue(
    const graph::GraphView &view, graph::NodeRef node,
    std::initializer_list<graph::NodeRef> bodyValues = {});

/// Whether GATE `node` waits for statements, nothing is written after it, and neither it nor
/// anything that reads it is the value of a block.
bool isOrphanedChainGate(const graph::GraphView &view, graph::NodeRef node);

/// Whether `node` stands for a control region it owns: a branch, a loop or an each whose arm or
/// part runs as a whole with its owner (docs/design/graph-model/model.cn.md 5.2).
bool standsForItsRegion(const graph::GraphView &view, graph::NodeRef node);

/// The chain-place answer for `node`, following a direct call through `callee`. A node that does
/// not exist in `graph` is not a statement.
bool isChainStatement(
    const graph::Graph &graph, graph::NodeRef node, const ChainCalleeOf &callee,
    const RecordedFreeOf &recorded = {});

/// Whether the body of `graph` holds no chain statement: the answer for a body, node by node
/// (`isChainStatement` is the node's answer, and a branch or a gate that stands for its region is
/// not a statement of the body -- `ChainStatementWalk`, camel/graph/graph_placement.h). A direct
/// call is followed through `callee`: a callee the resolver does not name, or one whose body is not
/// ready (a resolver that answers null for it), carries the chain, and a body that reaches itself
/// is not free. This is the fact a unit's record keeps as `freelyArranged`, so a caller body lays
/// the same graph whether the callee was built in this run or loaded from the cache.
bool graphIsFreelyArranged(
    const graph::Graph &graph, const ChainCalleeOf &callee, const RecordedFreeOf &recorded = {});

/// Whether `node` is a value a block hands on: the graph's exit, one of `bodyValues`, or the
/// result of a region.
bool isBlockValue(
    const graph::GraphView &view, graph::NodeRef node,
    std::initializer_list<graph::NodeRef> bodyValues = {});

/// Whether `node` occupies a place in a chain: it has a statement after it, or it is a statement
/// that waits on the chain (a GATE is not one of those: it waits so that a value can be handed on,
/// and is itself the chain's value). The statement after it is a chain link; a sync edge that is a
/// wait beside the chain (`wait`: a read's wait on a write, or an inlined body's effect waiting on
/// the statement before the call) is not followed by a statement, so a write whose only sync users
/// are reads that wait on it is no place a chain goes on from.
bool occupiesChainPlace(
    const graph::Graph &graph, graph::NodeRef node, const ChainCalleeOf &callee,
    const ChainWaitOf &wait = ChainWaitOf{});

/// Whether the declarations of `a` and `b` belong to the same block.
bool sameSyncBlock(const graph::GraphView &view, graph::NodeRef a, graph::NodeRef b);

/// Whether the sync edge `pred -> user` is a wait written *beside* the block's chain: `user` is
/// code an inline splice moved into the block (inside an `Inline` region) and `pred` is code of
/// the block around it. The splice writes such a wait for the body's effects, may-fault nodes and
/// region owners so that a fault in the statement before the call still stops them (evaluation 4);
/// it is not a link of the block's chain (a read's wait on the write it reads is another such
/// wait, which needs the resources and is read where they are known). The checker, the place
/// resolver and the optimizer's branch fold all have to tell these waits from chain links.
bool inlinedBodyWait(const graph::GraphView &view, graph::NodeRef pred, graph::NodeRef user);

/// Whether `lhs` and `rhs` pass a value directly to each other.
bool hasDirectDataDependency(const graph::GraphView &view, graph::NodeRef lhs, graph::NodeRef rhs);

/// Whether `from` already reaches `to` over data edges, directly or through the nodes between
/// them: `to` reads what `from` produced, so it is computed after it, and an order edge that only
/// says "after" says nothing new. This is the transitive form of `hasDirectDataDependency`.
bool dataPathReaches(const graph::GraphView &view, graph::NodeRef from, graph::NodeRef to);

} // namespace camel::facts
