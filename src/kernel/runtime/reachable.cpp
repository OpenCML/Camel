// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Canonical runtime graph closure traversal.
 *
 * Runtime passes must traverse the materialized GCGraph closure rather than
 * re-discovering reachability from compile-time GIR ownership edges. The
 * compile graph remains available as metadata on each runtime graph, but the
 * closure itself is owned and defined by the runtime graph layer.
 */

#include "camel/runtime/reachable.h"

#include "camel/core/rtdata/func.h"
#include "camel/core/symbol.h"

#include <algorithm>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {

void forEachReachableGraph(
    const Program &program, GCGraph *root, const std::function<void(GCGraph *)> &visitor) {
    if (!root) {
        return;
    }

    std::queue<GCGraph *> worklist;
    std::unordered_set<GCGraph *> visited;
    worklist.push(root);

    while (!worklist.empty()) {
        auto *graph = worklist.front();
        worklist.pop();
        if (!graph || !visited.insert(graph).second) {
            continue;
        }

        visitor(graph);
        program.traceGraphs(*graph, [&](GCGraph *next) { worklist.push(next); });
    }
}

uint64_t closureRevision(const Program &program, GCGraph *root) {
    std::vector<GCGraph *> graphs = collectReachableGraphs(program, root);
    std::sort(graphs.begin(), graphs.end(), [](const GCGraph *a, const GCGraph *b) {
        return toValue(a->id()) < toValue(b->id());
    });
    uint64_t h = 0xcbf29ce484222325ULL;
    const auto mix = [&h](uint64_t v) { h = (h ^ v) * 0x100000001b3ULL; };
    mix(toValue(root->id()));
    for (const auto *graph : graphs) {
        mix(toValue(graph->id()));
        mix(graph->revision());
    }
    return h;
}

std::vector<GCGraph *> collectReachableGraphs(const Program &program) {
    return collectReachableGraphs(program, program.root());
}

std::vector<GCGraph *> collectReachableGraphs(const Program &program, GCGraph *root) {
    std::vector<GCGraph *> graphs;
    forEachReachableGraph(program, root, [&](GCGraph *graph) { graphs.push_back(graph); });
    return graphs;
}

std::vector<GCGraph *> collectReachableGraphs(const Function &function) {
    GCGraph *root = function.graph();
    if (root == nullptr) {
        return {};
    }
    const EnvTable *rootTable = function.envTable();

    // Every table the value reaches: its own module's table and the tables that one imports. A
    // table keeps the graphs its entries name, so those graphs are part of the value's closure
    // even when no call from its own graph reaches them.
    std::vector<const EnvTable *> tables;
    std::unordered_set<const EnvTable *> seenTables;
    const auto addTable = [&](const EnvTable *table) {
        if (table != nullptr && seenTables.insert(table).second) {
            tables.push_back(table);
        }
    };
    addTable(rootTable);
    for (size_t i = 0; i < tables.size(); ++i) {
        for (const auto &[name, imported] : tables[i]->imports()) {
            (void)name;
            addTable(imported);
        }
    }

    // The table a graph's by-name calls resolve in: the table that owns the graph as an entry, or
    // the table the graph was reached with -- a graph a transform made has no entry and reads the
    // names of the function value it was made for.
    std::unordered_map<const GCGraph *, const EnvTable *> tableOf;
    std::vector<std::pair<GCGraph *, const EnvTable *>> pending;
    for (const EnvTable *table : tables) {
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph != nullptr && tableOf.emplace(entry.graph, table).second) {
                pending.emplace_back(entry.graph, table);
            }
        }
    }
    if (rootTable != nullptr) {
        tableOf[root] = rootTable;
    }
    pending.emplace_back(root, rootTable);

    std::vector<GCGraph *> graphs;
    std::unordered_set<const GCGraph *> seen;
    while (!pending.empty()) {
        const auto [graph, reachedWith] = pending.back();
        pending.pop_back();
        if (graph == nullptr || !seen.insert(graph).second) {
            continue;
        }
        graphs.push_back(graph);
        const auto homeIt    = tableOf.find(graph);
        const EnvTable *home = homeIt != tableOf.end() ? homeIt->second : reachedWith;
        const auto add       = [&](GCGraph *next) {
            if (next != nullptr) {
                pending.emplace_back(next, home);
            }
        };
        for (GCGraph *next : graph->refs()) {
            add(next);
        }
        for (GCGraph *next : graph->ruleGraphs()) {
            add(next);
        }
        if (home != nullptr && graph->hasNodePayload()) {
            for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
                const camel::core::SymId name = graph->calleeNameOf(it.ref());
                if (name == camel::core::kEmptySym) {
                    continue;
                }
                if (const EnvEntry *entry = home->lookup(camel::core::symbolText(name))) {
                    add(entry->graph);
                }
            }
        }
    }
    return graphs;
}

} // namespace camel::runtime
