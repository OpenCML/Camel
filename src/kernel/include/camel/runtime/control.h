// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Bounded analysis of the waits a rewrite carries, and the transitive reduction over ORDER edges.
 */

#pragma once

#include "camel/runtime/draft.h"
#include "camel/runtime/graph_txn.h"

namespace camel::runtime {

/// Proves an existing path of sync and order edges from predecessor to user, without crossing
/// BRCH/JOIN. Exhausting maxWork means "not proven", so callers must retain the edge.
bool hasWaitPath(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t predecessor,
    gc_node_ref_t user, size_t maxWork = 64);

/// Retains a sufficient frontier of predecessors before a rewrite transfers their ordering.
/// Uses one shared search budget for the entire list and preserves uncertain dependencies.
std::vector<gc_node_ref_t> waitFrontier(
    const camel::runtime::GraphTransaction &transaction, std::span<const gc_node_ref_t> inputs,
    size_t maxWork = 128);

/// Makes `user` wait for `predecessor` unless the wait is already implied: a direct value input,
/// or a path of sync and order edges (bounded search). Keeps explicit argument ordering on
/// FUNC/CALL for later splicing. What is written is `GraphDraft::appendWait`: a sync edge on a
/// GATE, an order edge on any other node.
bool appendWait(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t predecessor, gc_node_ref_t user,
    size_t maxWork = 32);

/// The transitive reduction over ORDER edges: an order edge A -> C goes away when a path of order
/// edges or of one `sync` block's chain already orders the two ends, which is exactly what "when
/// both run the predecessor runs first" makes redundant (docs/design/effects/edges.cn.md 5.4).
/// Sync edges are left alone: a `sync` block's statements are one chain, they carry no redundancy,
/// and a chain link also carries "used". Data and context edges are not read: the order they hold
/// is one a pass may still rewrite, so an order edge they would cover is kept. A proof walks only
/// nodes of the region that holds the edge, because an ordering never leaves its region. Work is
/// bounded by maxWork; zero disables analysis.
size_t reduceOrderDependencies(camel::runtime::GraphTransaction &transaction, size_t maxWork = 250000);

/// The same reduction read with every edge that orders, for a reader that compares programs and
/// not graphs: a `sync` or an `order` edge goes away when a path of at least two data, sync,
/// order or control edges already orders its two ends inside the region that holds it. That is
/// the order a document keeps, because two programs are equivalent by the order that no other
/// path implies (docs/technical/gir-interchange.md, "Canonical documents"); a graph a pass edits
/// keeps the reading above. Sync edges are candidates here too: a chain link whose predecessor a
/// data path already reaches says nothing the path does not. The walk and its budget are the ones
/// `reduceOrderDependencies` makes; work is bounded by maxWork, and zero disables analysis.
size_t reduceDocumentOrdering(camel::runtime::GraphTransaction &transaction, size_t maxWork = 250000);

} // namespace camel::runtime
