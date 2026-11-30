// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"

#include <span>

namespace camel::runtime {

/// Replaces a statement, or the statements of an outlined region, by the node `call` a rewrite
/// wrote in its place, and moves the *order* onto it (docs/design/effects/edges.cn.md 4):
///
///   - the sync and the order kinds: each replaced node hands its statement place to `call`
///     (`GraphDraft::takeStatementPlace`), which is what makes the host statements written around
///     the replacement keep their order against it;
///   - the control kind: a statement the replaced node ordered names it in its control inputs, so
///     that name becomes `call`; and a control predecessor written outside the replaced set becomes
///     one of the call's control inputs.
///
/// What a replaced node's *value* was is not this operation's business: a caller that routes the
/// values calls `replaceValueUsesOnto`. Both passes that replace a call with an operator call
/// (`tiles::compile` for a region, `jit::compile` for one call) do their edges here, so the rule
/// has one implementation rather than two that drift.
void moveStatementPlaceOnto(
    GraphTransaction &txn, const GCGraph &graph, std::span<const gc_node_ref_t> replaced,
    gc_node_ref_t call);

/// Points everything that read `replaced` at `call`: the value uses of the graph, and the three
/// exits a graph has of its own (its output, its exit and its return), so a replaced node that was
/// one of them is not left as a reference to a node the draft no longer holds.
void replaceValueUsesOnto(GraphTransaction &txn, gc_node_ref_t replaced, gc_node_ref_t call);

} // namespace camel::runtime