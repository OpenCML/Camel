// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program-to-owner boundary: the one place a frozen Program answers how its graphs are keyed
 * and versioned. The resource queries downstream take the owner and read only graph content.
 */

#include "camel/runtime/frozen_resource_owner.h"

#include "camel/core/rtdata/func.h"
#include "camel/core/type/base.h"
#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/program.h"
#include "resource_resolution.h"

namespace camel::runtime {

ResourceOwner makeFrozenResourceOwner(const Program &program) {
    ResourceOwner owner;
    // The callee this owner answers for a node of `graph`: the view reads the graph's own store (a
    // draft resolves its callee through the program it was decoded from, a frozen graph names the
    // version its reference table holds), and the program answers what the view leaves to an
    // owner -- a by-name reference, an entry of the table the program keeps for the graph.
    const auto calleeOf = [&program](
                              const camel::graph::Graph &graph,
                              gc_node_ref_t ref) -> const camel::graph::Graph * {
        const camel::graph::Graph *callee = graph.view().calleeGraphOf(ref);
        // A frozen graph's reference table names its callee whether or not this program holds that
        // version; the owner hands out a frozen graph's callee only for a graph the program holds
        // (`Program::holds`, the rule `Program::calleeOf` states). A draft is no graph the program
        // holds either, and its callee is its own.
        if (callee != nullptr && !program.holds(graph) && !graphIsDraft(graph)) {
            callee = nullptr;
        }
        // A frozen graph's by-name reference is the program's to resolve on the graph handle; a
        // draft is no graph the program holds, so that answer is null for it.
        return callee != nullptr ? callee
                                 : program.calleeOf(program.enclosingTable(graph), graph, ref);
    };
    owner.callee         = calleeOf;
    owner.functionTarget = [&program, calleeOf](
                               const camel::graph::Graph &graph,
                               gc_node_ref_t node) -> const camel::graph::Graph * {
        const camel::graph::GraphView &view = graph.view();
        const gc_node_ref_t value           = resource_detail::valueBehindGatesOfView(view, node);
        if (value == kInvalidNodeRef) {
            return nullptr;
        }
        if (view.kindOf(value) == camel::graph::NodeKind::Bind) {
            return calleeOf(graph, value);
        }
        if (const ::Function *fn = resource_detail::staticFunctionOf(graph, value)) {
            return fn->graph();
        }
        return nullptr;
    };
    owner.graphOfView =
        [&program](const camel::graph::GraphView &view) -> const camel::graph::Graph * {
        for (GCGraph *graph : program.graphs()) {
            if (graph != nullptr && &graph->view() == &view) {
                return graph;
            }
        }
        return nullptr;
    };
    owner.root   = [&program]() -> const GCGraph   *{ return program.root(); };
    owner.graphs = [&program]() -> std::vector<const GCGraph *> {
        std::vector<const GCGraph *> graphs;
        for (GCGraph *graph : program.graphs()) {
            if (graph != nullptr) {
                graphs.push_back(graph);
            }
        }
        return graphs;
    };
    owner.graph      = [&program](GraphId id) -> const GCGraph      *{ return program.graph(id); };
    owner.holds      = [&program](const GCGraph &graph) { return program.holds(graph); };
    owner.references = [&program](const GCGraph &graph) -> std::vector<const GCGraph *> {
        std::vector<const GCGraph *> references;
        program.traceGraphs(graph, [&](GCGraph *next) {
            if (next != nullptr) {
                references.push_back(next);
            }
        });
        return references;
    };
    return owner;
}

ResourceOwner frozenResourceOwner(const Program &program) {
    return makeFrozenResourceOwner(program);
}

const ::camel::graph::Graph *functionValueTarget(
    const Program &program, const ::camel::graph::Graph &graph, std::uint32_t node) {
    // A function value the program names statically: a function constant, a closure built by a
    // BIND, a gate over one. A parameter, a call's result or a value a back end made names no
    // graph here, and the fact that asks for its targets reports it unknown rather than guessing.
    const ResourceOwner owner = frozenResourceOwner(program);
    const auto target         = owner.functionTarget
                                    ? owner.functionTarget(graph, static_cast<gc_node_ref_t>(node))
                                    : nullptr;
    return target;
}

} // namespace camel::runtime
