// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// The walk the graph printers share: which graphs a program prints, in which order a graph's nodes
/// are printed, and which links an edge stands for. A printer decides only what a node and a link
/// look like in its own format. The reachability, the node order and the link set are read here, so
/// two printers cannot disagree about what "every node of the graph" means or number the same link
/// differently.
///
/// `dot`, `tns` and the JSON export each carried their own loop over `collectReachableGraphs`, over
/// the node list and over the two input lists, so a change to what is printed had to be made three
/// times and could be made in one place only.

#include "camel/graph/graph_view.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"

#include <cstdint>
#include <span>
#include <vector>

namespace camel::passes::trans::walk {

using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::Program;

/// One node with the facts every printer asks about it: its kind from the view, and its two input
/// lists. The kind is the view's, not the record's, so a place the view does not name prints the
/// way it printed before.
struct NodeView {
    gc_node_ref_t ref           = camel::runtime::kInvalidNodeRef;
    const GCNode *node          = nullptr;
    camel::graph::NodeKind kind = camel::graph::NodeKind::Data;
    std::span<const gc_node_ref_t> normInputs;
    std::span<const gc_node_ref_t> withInputs;
};

/// Every graph reachable from `root`, in the order the program's graphs are printed.
inline std::vector<GCGraph *> reachableGraphs(const Program &program, GCGraph *root) {
    return camel::runtime::collectReachableGraphs(program, root);
}

/// Visit a graph's nodes in the graph's own order, skipping a place that has no record.
template <class Visit> void forEachNode(GCGraph &graph, Visit &&visit) {
    const auto view = [&graph](gc_node_ref_t ref, const GCNode *node) {
        return NodeView{
            ref,
            node,
            graph.view().kindOf(ref),
            graph.normInputsOf(ref),
            graph.withInputsOf(ref)};
    };
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        if (const GCNode *node = *it; node != nullptr) {
            visit(view(it.ref(), node));
        }
    }
}

/// Visit a graph's nodes in the execution order the plan gave it. A unit that prints what runs
/// reads that order; a unit that prints what the graph holds reads `forEachNode`.
template <class Visit> void forEachNodeInExecutionOrder(GCGraph &graph, Visit &&visit) {
    const auto view = [&graph](gc_node_ref_t ref, const GCNode *node) {
        return NodeView{
            ref,
            node,
            graph.view().kindOf(ref),
            graph.normInputsOf(ref),
            graph.withInputsOf(ref)};
    };
    for (gc_node_ref_t ref : graph.execPlan().topo) {
        if (const GCNode *node = graph.node(ref); node != nullptr) {
            visit(view(ref, node));
        }
    }
}

} // namespace camel::passes::trans::walk
