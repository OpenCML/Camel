// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program-to-owner boundary: the one place a frozen Program answers how its graphs are keyed
 * and versioned. The resource queries downstream take the owner and read only graph content.
 */

#include "camel/runtime/frozen_resource_owner.h"

#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/base.h"
#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "resource_resolution.h"

#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace camel::runtime {

namespace core = camel::core;

struct FootprintCache {
    std::mutex mutex;
    /// (closure revision, declaration epoch) -> footprint of a finished walk.
    std::map<std::pair<uint64_t, uint64_t>, GraphFootprint> entries;
};

FootprintCache &footprintCache() {
    static FootprintCache cache;
    return cache;
}

std::optional<GraphFootprint>
cachedFootprint(const Program &program, const GCGraph *graph, uint64_t epoch) {
    FootprintCache &cache = footprintCache();
    std::lock_guard lock(cache.mutex);
    if (auto it =
            cache.entries.find({closureRevision(program, const_cast<GCGraph *>(graph)), epoch});
        it != cache.entries.end()) {
        return it->second;
    }
    return std::nullopt;
}

ResourceOwner makeFrozenResourceOwner(const Program &program) {
    const uint64_t epoch = core::OperatorTable::instance().declarationEpoch();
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
        return program.calleeOf(program.tableForGraph(frozen), *frozen, node);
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
            return program.calleeOf(program.tableForGraph(frozen), *frozen, value);
        }
        if (const ::Function *fn = resource_detail::staticFunctionOf(graph, value)) {
            if (const auto *target = fn->graph(); target != nullptr && program.holds(*target))
                return target;
        }
        return nullptr;
    };
    owner.closureRevision = [&program](const camel::graph::Graph &graph) -> uint64_t {
        if (const auto *draft = dynamic_cast<const GraphDraft *>(&graph)) {
            const GCGraph *frozen = program.graph(draft->id());
            if (frozen == nullptr) {
                return graphRevision(graph);
            }
            uint64_t revision = graphRevision(graph);
            revision ^= closureRevision(program, const_cast<GCGraph *>(frozen)) +
                        0x9e3779b97f4a7c15ULL + (revision << 6) + (revision >> 2);
            return revision;
        }
        const GCGraph *frozen = dynamic_cast<const GCGraph *>(&graph);
        if (frozen == nullptr) {
            return graphRevision(graph);
        }
        return closureRevision(program, const_cast<GCGraph *>(frozen));
    };
    owner.cachedFootprint =
        [&program, epoch](const camel::graph::Graph &graph) -> std::optional<GraphFootprint> {
        const GCGraph *frozen = dynamic_cast<const GCGraph *>(&graph);
        if (frozen == nullptr) {
            return std::nullopt;
        }
        return cachedFootprint(program, frozen, epoch);
    };
    owner.cacheFootprint = [&program,
                            epoch](const camel::graph::Graph &graph, GraphFootprint footprint) {
        const GCGraph *frozen = dynamic_cast<const GCGraph *>(&graph);
        if (frozen == nullptr) {
            return;
        }
        FootprintCache &cache = footprintCache();
        std::lock_guard lock(cache.mutex);
        cache.entries.insert_or_assign(
            {closureRevision(program, const_cast<GCGraph *>(frozen)), epoch},
            std::move(footprint));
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
