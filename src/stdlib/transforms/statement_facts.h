// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a transform that rewrites a frozen graph asks about statements: whether a function holds
 * one, and whether a node waits for one. A rewrite that edits a graph in place reads the frozen
 * graph alone and asks these without the split's reading tools.
 */

#pragma once

#include "camel/core/operator_names.h"
#include "camel/facts/arrangeable.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph.h"

namespace camel::transforms {

namespace rt = camel::runtime;

/// Whether the node waits for a statement: an order or sync edge.
inline bool waitsOnAStatement(const rt::GCGraph &graph, rt::gc_node_ref_t ref) {
    return !graph.view().predecessors(ref, camel::graph::EdgeKind::Order).empty() ||
           !graph.view().predecessors(ref, camel::graph::EdgeKind::Sync).empty();
}

/// Whether the function holds a statement: a node with an effect of the program's own
/// (`camel::facts::nodeIsStatement`). The order and sync edges an inline writes on a node that may
/// fault, and the gates that carry them, order a fault and are not statements, so they do not
/// count. A fold is as effectful as the function it folds, which the rewrite asks of that
/// function. A call is answered by the wait it carries, because what it runs is another graph's.
inline bool holdsAStatement(const rt::GCGraph &graph) {
    for (rt::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const rt::GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == rt::GCNodeKind::Gate ||
            node->kind == rt::GCNodeKind::Dead) {
            continue;
        }
        // A branch or a loop stands for what runs in its regions, and those nodes are nodes of this
        // graph and are read one by one: asked as a whole, a branch whose arm makes a call would
        // be answered by the call, which the fact declines for.
        if (rt::nodeStandsForItsRegion(graph, ref)) {
            continue;
        }
        if (node->kind == rt::GCNodeKind::Call || node->kind == rt::GCNodeKind::Func) {
            if (waitsOnAStatement(graph, ref)) {
                return true;
            }
            continue;
        }
        // A fold is as effectful as the function it folds, which is asked of that function
        // (`reduceLoopOf`) and not of the operator that hands the function on.
        if (node->kind == rt::GCNodeKind::Oper &&
            graph.nodeBodyAs<rt::GCOperBody>(ref)->uri() == camel::core::uri::ReduceArr) {
            continue;
        }
        if (camel::facts::nodeIsStatement(graph.view(), ref)) {
            return true;
        }
    }
    return false;
}

} // namespace camel::transforms
