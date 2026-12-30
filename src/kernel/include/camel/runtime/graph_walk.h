// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// The walk a graph printer shares: which graphs a program prints, and the order a graph that runs
/// prints its nodes in. The node itself -- its kind and the two lists of values it reads -- is the
/// graph face's (`camel/graph/walk.h`), which a draft answers as well as a frozen graph; what is
/// added here is the two questions only a runtime program can answer.
///
/// It lives beside `reachable.h` and `exec_plan.h` because both questions are theirs: the step from
/// a program to its graphs, and the order a graph's nodes run in. A printer reaching a graph face
/// is a printer reading a graph; a printer reaching a *pass* would be a printer depending on a
/// pass, and which graph a program prints is not a pass's decision.

#include "camel/graph/walk.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace camel::runtime {

using camel::graph::forEachNode;
using camel::graph::NodeView;

/// Every graph reachable from `root`, in the order the program's graphs are printed. The step from
/// a runtime program to its graphs is the runtime's (`runtime/reachable.h`), and this is where a
/// printer asks it.
inline std::vector<GCGraph *> reachableGraphs(const Program &program, GCGraph *root) {
    return collectReachableGraphs(program, root);
}

/// Calls `visitor` for every graph a live node of `graph` uses: the run question over the one
/// listing, `graphEdges` in program.h (kEdgeStatic, kEdgeCall, kEdgeCallValue, kEdgeFunctionValue).
/// A reference entry no live node uses is a declaration kept but not run.
template <class Visit>
void forEachRunTarget(
    const Program &program, const GCGraph &graph, Visit &&visitor,
    bool currentFunctionVersions = true) {
    std::unordered_set<const GCGraph *> seen;
    const auto note = [&](const GCGraph *target) {
        if (target == nullptr || target == &graph || !seen.insert(target).second) {
            return;
        }
        visitor(const_cast<GCGraph *>(target));
    };
    for (const GraphEdge &edge : graphEdges(&program, graph, {kEdgeStatic})) {
        note(edge.target);
    }
    for (const GraphEdge &edge :
         graphEdges(&program, graph, {kEdgeCall, kEdgeCallValue, kEdgeFunctionValue})) {
        const GCGraph *target = edge.target;
        // A function constant still names its own version while the program holds the next one.
        if (edge.kind == kEdgeFunctionValue && currentFunctionVersions) {
            if (const GCGraph *current = program.versionOf(*target); current != nullptr) {
                target = current;
            }
        }
        note(target);
    }
}

/// Every graph the entry of `program` runs, from `root`: `root`, then each graph a live node of a
/// graph already in the walk uses, in the order they are first used (`forEachRunTarget`). This is
/// the read-only view of a program as it runs, for counts and dumps; a program still keeps its
/// declarations (`Program::keptGraphs`) even when no node uses them.
///
/// `currentFunctionVersions = true` (the default for a read-only walk) also reads a function
/// constant's body at the version this program holds: a saturation commit has the next version
/// while the value names the last executable one, so an extraction after a saturation and a dump
/// both ask for that form. A saturation itself walks the carried values and passes `false`.
inline std::vector<GCGraph *>
runGraphs(const Program &program, GCGraph *root, bool currentFunctionVersions = true) {
    std::vector<GCGraph *> graphs;
    if (!root) {
        return graphs;
    }
    std::unordered_set<GCGraph *> visited;
    graphs.push_back(root);
    visited.insert(root);
    for (size_t i = 0; i < graphs.size(); ++i) {
        forEachRunTarget(
            program,
            *graphs[i],
            [&](GCGraph *next) {
                if (visited.insert(next).second) {
                    graphs.push_back(next);
                }
            },
            currentFunctionVersions);
    }
    return graphs;
}

/// Visit a graph's nodes in the execution order the plan gave it. A unit that prints what runs
/// reads that order; a unit that prints what the graph holds reads `forEachNode`. Only a frozen
/// graph has a plan, so this entry stays on it: a draft has none, and asking it for one is not a
/// missing overload but a missing question.
template <class Visit> void forEachNodeInExecutionOrder(GCGraph &graph, Visit &&visit) {
    const camel::graph::GraphView &view = graph.view();
    const auto plan                     = graph.execPlan();
    for (gc_node_ref_t ref : plan->topo) {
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

} // namespace camel::runtime