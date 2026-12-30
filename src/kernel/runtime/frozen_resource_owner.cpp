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
#include "camel/runtime/draft.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/program.h"
#include "resource_resolution.h"

namespace camel::runtime {

ResourceOwner makeFrozenResourceOwner(const Program &program) {
    ResourceOwner owner;
    owner.callee = [&program](
                       const camel::graph::Graph &graph,
                       gc_node_ref_t node) -> const camel::graph::Graph * {
        if (const auto *draft = dynamic_cast<const GraphDraft *>(&graph)) {
            return draft->calleeGraphOf(node);
        }
        const GCGraph *frozen = dynamic_cast<const GCGraph *>(&graph);
        if (frozen == nullptr) {
            return nullptr;
        }
        return program.calleeOf(program.enclosingTable(frozen), *frozen, node);
    };
    owner.functionTarget = [&program](
                               const camel::graph::Graph &graph,
                               gc_node_ref_t node) -> const camel::graph::Graph * {
        const camel::graph::GraphView &view = graph.view();
        const gc_node_ref_t value           = resource_detail::valueBehindGatesOfView(view, node);
        if (value == kInvalidNodeRef) {
            return nullptr;
        }
        if (view.kindOf(value) == camel::graph::NodeKind::Bind) {
            if (const auto *draft = dynamic_cast<const GraphDraft *>(&graph)) {
                return draft->calleeGraphOf(value);
            }
            const GCGraph *frozen = dynamic_cast<const GCGraph *>(&graph);
            if (frozen == nullptr) {
                return nullptr;
            }
            return program.calleeOf(program.enclosingTable(frozen), *frozen, value);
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
