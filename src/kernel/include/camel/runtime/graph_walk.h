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
#include "camel/runtime/reachable.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace camel::runtime {

using camel::graph::forEachNode;
using camel::graph::NodeView;

/// The graph a function value of `node` names statically (a function constant, a BIND closure, a
/// GATE over one): a function value the graph holds and runs. Defined in runtime/resources.cpp.
const camel::graph::Graph *
functionValueTarget(const Program &program, const camel::graph::Graph &graph, std::uint32_t node);

/// Every graph reachable from `root`, in the order the program's graphs are printed. The step from
/// a runtime program to its graphs is the runtime's (`runtime/reachable.h`), and this is where a
/// printer asks it.
inline std::vector<GCGraph *> reachableGraphs(const Program &program, GCGraph *root) {
    return collectReachableGraphs(program, root);
}

/// Calls `visitor` for every graph a live node of `graph` uses: a call's callee (direct or through
/// a function value) and the graph a function value the node holds names (a function constant, a
/// BIND closure, a GATE over one). A reference table entry no live node uses is a declaration the
/// graph or its module keeps but does not run, and it is not visited. A live node is a node of
/// `GCGraph::nodes()` (a Dead node is not one). The `#impl` rule is `Program::traceGraphs`': a
/// nested role-0 entry is not a node use; a call to the body or a function value naming it is.
///
/// A live node that holds a function value holds every graph inside that value, the closure a
/// transform's value carries included: its body, a function value in a tuple, array or struct it
/// captured, a closure within a closure, at any depth. The graph's reference table records them
/// (`kGraphRefStatic`), read by the one recursion that asks a value which function values it holds
/// (`collectStaticGraphRefs`, the same table `Program::traceGraphs` walks), so this walk follows
/// that table for the value-held graphs instead of walking closures a second way.
///
/// The module root's table is the exception a caller may leave out: the compiler fills it with the
/// static refs of every graph in the program (`src/compile/src/gir/program.cpp`), not only with
/// the values the root's own nodes hold, and a commit re-encodes the root from its live static
/// slots. A walk that follows the root's table into graphs no live node of the root uses is
/// therefore not the same set after the commit. `valueHeldRefs = false` leaves that table out; the
/// root's live nodes and the value-held graphs they reach are still followed.
template <class Visit>
void forEachRunTarget(
    const Program &program, const GCGraph &graph, Visit &&visitor, bool valueHeldRefs = true,
    bool currentFunctionVersions = true) {
    const EnvTable *table = program.tableForGraph(graph);
    std::unordered_set<const GCGraph *> seen;
    const auto note = [&](const GCGraph *target) {
        if (target == nullptr || target == &graph || !seen.insert(target).second) {
            return;
        }
        visitor(const_cast<GCGraph *>(target));
    };
    if (valueHeldRefs) {
        for (GCGraph *held : graph.staticGraphRefs()) {
            note(held);
        }
    }
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        note(program.calleeOf(table, graph, ref));
        const GCGraph *target = dynamic_cast<const GCGraph *>(
            functionValueTarget(program, graph, static_cast<std::uint32_t>(ref)));
        // A function constant still names the version its value was made with while the program
        // holds the next one: a saturation commits the next version with its writings before their
        // extraction, and the value's target is rebound when a version is executable again. A
        // read-only walk asks for the version the program holds, so a dump and the extraction both
        // see the graph the saturation wrote; the saturation itself walks the carried values and
        // asks for `currentFunctionVersions = false`.
        if (currentFunctionVersions && target != nullptr) {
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
/// `moduleRootValueHeldRefs = false` leaves out the module root's own value-held table (the
/// compiler's collection of every graph's static refs, see `forEachRunTarget`), while every graph
/// the root's live nodes reach keeps its table. A rewrite that runs in one pass and extracts in
/// the next asks for that form: the two walks must name the same graphs before and after the
/// saturation commit re-encodes the root. `currentFunctionVersions = true` (the default for a
/// read-only walk) also reads a function constant's body at the version this program holds: a
/// saturation commit has the next version while the value names the last executable one, so an
/// extraction after a saturation and a dump both ask for that form. A saturation itself walks the
/// carried values and passes `false`.
inline std::vector<GCGraph *> runGraphs(
    const Program &program, GCGraph *root, bool moduleRootValueHeldRefs = true,
    bool currentFunctionVersions = true) {
    std::vector<GCGraph *> graphs;
    if (!root) {
        return graphs;
    }
    std::unordered_set<GCGraph *> visited;
    graphs.push_back(root);
    visited.insert(root);
    for (size_t i = 0; i < graphs.size(); ++i) {
        const bool valueHeldRefs = moduleRootValueHeldRefs || graphs[i] != program.root();
        forEachRunTarget(
            program,
            *graphs[i],
            [&](GCGraph *next) {
                if (visited.insert(next).second) {
                    graphs.push_back(next);
                }
            },
            valueHeldRefs,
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