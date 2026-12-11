// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// The walk a graph printer shares: which graphs a program prints, and the order a graph that runs
/// prints its nodes in. The node itself -- its kind and the two lists of values it reads -- is the
/// graph face's (`camel/graph/walk.h`), which a draft answers as well as a frozen graph; what is
/// added here is the two questions only a runtime program can answer.
///
/// `dot`, `tns`, the JSON export and the taskflow dump each carried their own loop over
/// `collectReachableGraphs`, so a change to what is printed had to be made in several places and
/// could be made in one of them only.

#include "camel/graph/walk.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"

#include <vector>

namespace camel::passes::trans::walk {

using camel::graph::forEachNode;
using camel::graph::NodeView;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::Program;

/// Every graph reachable from `root`, in the order the program's graphs are printed. The step from
/// a runtime program to its graphs is the runtime's (`runtime/reachable.h`), and this is where a
/// printer asks it.
inline std::vector<GCGraph *> reachableGraphs(const Program &program, GCGraph *root) {
    return camel::runtime::collectReachableGraphs(program, root);
}

/// Visit a graph's nodes in the execution order the plan gave it. A unit that prints what runs
/// reads that order; a unit that prints what the graph holds reads `forEachNode`. Only a frozen
/// graph has a plan, so this entry stays on it: a draft has none, and asking it for one is not a
/// missing overload but a missing question.
template <class Visit> void forEachNodeInExecutionOrder(GCGraph &graph, Visit &&visit) {
    const camel::graph::GraphView &view = graph.view();
    for (gc_node_ref_t ref : graph.execPlan().topo) {
        if (graph.node(ref) != nullptr) {
            visit(
                NodeView{
                    ref,
                    view.kindOf(ref),
                    view.inputs(ref, camel::graph::PortGroup::Normal),
                    view.inputs(ref, camel::graph::PortGroup::Context)});
        }
    }
}

} // namespace camel::passes::trans::walk