// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// One loop over the graphs every reader walks.
///
/// `GraphView::nodes()` is the face's own loop over `contains` -- "writing it once is the whole
/// point of the face" -- and `inputs(ref, PortGroup)` is the one answer for a node's input groups.
/// What a reader still wrote for itself was putting the two together: the node, its kind, and the
/// two lists of values it reads. That is what this header hands out, once, so that a printer, a
/// scheduler and a debugger walk a graph the same way.
///
/// A frozen graph and a draft both answer it. Both are `Graph`s (`graph.h#Graph`: "an opaque
/// identity, one way back to the view, and nothing else"), and `view()` is the one face a graph is
/// read through, so a reader that takes a `Graph` reaches the representation it was given and does
/// not learn a second one.
///
/// What is *not* here is as deliberate:
///   * which graphs a program reaches. That is the runtime program's question
///     (`camel::runtime::collectReachableGraphs`, `runtime/reachable.h`); a draft's sub-graphs and
///     dependencies are the language's relation and are found by the builder that holds them, not
///     by a walk over graphs.
///   * the order a graph's nodes run in. That is the execution plan's (`GCGraph::execPlan`,
///     design principles 13), and a draft has no plan.

#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"

#include <span>

namespace camel::graph {

/// One node, as a walk hands it out: its reference, its kind, and the two lists of values it reads
/// -- the ordinary arguments, and the context (`with`) ones.
struct NodeView {
    NodeRef ref   = kNoNode;
    NodeKind kind = NodeKind::Data;
    std::span<const NodeRef> normInputs;
    std::span<const NodeRef> withInputs;
};

/// Visit every node of `graph` in the face's order (NodeRef order), with the facts above.
template <class Visit> void forEachNode(const Graph &graph, Visit &&visit) {
    const GraphView &view = graph.view();
    for (const NodeRef ref : view.nodes()) {
        visit(
            NodeView{
                ref,
                view.kindOf(ref),
                view.inputs(ref, PortGroup::Normal),
                view.inputs(ref, PortGroup::Context)});
    }
}

} // namespace camel::graph