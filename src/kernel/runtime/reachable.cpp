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
#include <set>
#include <tuple>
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

const EnvTable *enclosingTableOf(const Program &program, const GCGraph *graph) {
    // A graph a transform made names no module of its own: it takes the table of the graph that
    // holds it. Walk out through the graphs that contain it; a module table is its home at the
    // first graph the program maps to one, and the program's root table answers at the root. A
    // graph no table reaches has no table; no default is guessed for it.
    const GCGraph *current = graph;
    for (size_t depth = 0; current != nullptr && depth < 1024; ++depth) {
        if (const EnvTable *table = program.tableForGraph(current); table != nullptr) {
            return table;
        }
        if (current == program.root()) {
            return program.rootTable();
        }
        const GraphId outer = current->outerGraphId();
        if (!isValid(outer) || outer == current->id()) {
            break;
        }
        const GCGraph *parent = program.graph(outer);
        if (parent == nullptr || parent == current) {
            break;
        }
        current = parent;
    }
    return nullptr;
}

const EnvTable *tableReachedByGraph(const Program &program, const GCGraph *graph) {
    if (graph == nullptr) {
        return nullptr;
    }
    if (const EnvTable *table = enclosingTableOf(program, graph); table != nullptr) {
        return table;
    }
    // A lift's primal is no business of this lookup: the value's closure walk reaches it from the
    // value's own tables and gives it that table (`walkFunctionGraphs`), so no graph is taken out
    // of the program by a lineage id here.
    // A transform's graph copies a direct call by name; the table that owns the named entry is
    // the table the call resolves in.
    const EnvTableSet *tables = program.envTables();
    if (tables != nullptr && graph->hasNodePayload()) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const camel::core::SymId name = graph->calleeNameOf(it.ref());
            if (name == camel::core::kEmptySym) {
                continue;
            }
            if (const EnvTable *table = tables->tableForEntry(camel::core::symbolText(name));
                table != nullptr) {
                return table;
            }
        }
    }
    return nullptr;
}

const EnvTable *closureRootTable(const Function &function, const Program *owner) {
    if (const EnvTable *table = function.envTable(); table != nullptr) {
        return table;
    }
    if (owner == nullptr) {
        return nullptr;
    }
    return tableReachedByGraph(*owner, function.graph());
}

namespace {

/// Walks the graphs a function value reaches from `root`. A table the value reaches gives the
/// home table of each graph it names; with `wholeTable` every graph a reached table names is a
/// seed of the walk (the whole-program closure), without it only the graphs the calls from `root`
/// reach are walked (the used closure). A lifted graph's primal is one of the graphs a reached
/// table names, taken from that table by the lineage id. The walk also answers, for every graph
/// it visited, the table that graph's by-name calls resolve in: the table that owns the graph as
/// an entry, else the table the graph was reached with.
struct FunctionGraphWalk {
    std::vector<GCGraph *> graphs;
    std::unordered_map<const GCGraph *, const EnvTable *> home;
};

FunctionGraphWalk walkFunctionGraphs(
    const Program *program, GCGraph *root, const EnvTable *envTable, bool wholeTable) {
    // The table the walk reads the value's names in: the one the value carries, else the table its
    // graph's names reach (what `closureRootTable` answers for a function value).
    const EnvTable *rootTable =
        envTable != nullptr ? envTable
                            : (program != nullptr ? tableReachedByGraph(*program, root) : nullptr);

    // Every table the value reaches: its own module's table and the tables that one imports. A
    // table keeps the graphs its entries name, so those graphs are part of the value's closure
    // even when no call from its own graph reaches them.
    std::vector<const EnvTable *> tables;
    std::unordered_set<const EnvTable *> seenTables;
    // The graph each table the value reaches names under its id: a primal a lifted graph names is
    // found here, from the value's own tables, and its table is the table that names it. No
    // lineage source is taken out of a program by id.
    std::unordered_map<GraphId, std::pair<GCGraph *, const EnvTable *>> named;
    const auto addTable = [&](const EnvTable *table) {
        if (table != nullptr && seenTables.insert(table).second) {
            tables.push_back(table);
            for (const EnvEntry &entry : table->entries()) {
                if (entry.graph != nullptr) {
                    named.emplace(entry.graph->id(), std::make_pair(entry.graph, table));
                }
            }
        }
    };
    addTable(rootTable);
    for (size_t i = 0; i < tables.size(); ++i) {
        for (const auto &[name, imported] : tables[i]->imports()) {
            (void)name;
            addTable(imported);
        }
    }
    // A graph a transform rewrote can call a name its module did not import before (an inlined
    // body from another module), and a value made in one program can name a graph of another of
    // that program's tables. The whole closure is the program's whole table set, not only the
    // root table's import tree: seed every table the owning program holds, so a generated graph's
    // direct callee is in the closure the direct call resolves against.
    if (wholeTable) {
        if (const Program *owner = program; owner != nullptr && owner->envTables() != nullptr) {
            for (const EnvTable *table : owner->envTables()->all()) {
                addTable(table);
            }
        }
    }

    // The table a graph's by-name calls resolve in: the table that owns the graph as an entry, or
    // the table the graph was reached with -- a graph a transform made has no entry and reads the
    // names of the function value it was made for.
    std::unordered_map<const GCGraph *, const EnvTable *> tableOf;
    std::vector<std::pair<GCGraph *, const EnvTable *>> pending;
    for (const EnvTable *table : tables) {
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph != nullptr && tableOf.emplace(entry.graph, table).second &&
                wholeTable) {
                pending.emplace_back(entry.graph, table);
            }
        }
    }
    if (rootTable != nullptr) {
        tableOf[root] = rootTable;
    }
    pending.emplace_back(root, rootTable);

    FunctionGraphWalk answer;
    std::unordered_set<const GCGraph *> seen;
    while (!pending.empty()) {
        const auto [graph, reachedWith] = pending.back();
        pending.pop_back();
        if (graph == nullptr || !seen.insert(graph).second) {
            continue;
        }
        answer.graphs.push_back(graph);
        const auto homeIt    = tableOf.find(graph);
        const EnvTable *home = homeIt != tableOf.end() ? homeIt->second : reachedWith;
        if (home == nullptr) {
            const Program *owner = program;
            if (owner != nullptr) {
                home = tableReachedByGraph(*owner, graph);
            }
            if (home != nullptr) {
                addTable(home);
            }
        }
        answer.home.emplace(graph, home);
        const auto add = [&](GCGraph *next) {
            if (next != nullptr) {
                pending.emplace_back(next, home);
            }
        };
        const auto refs = graph->refs();
        for (size_t i = 0; i < refs.size(); ++i) {
            GCGraph *next = refs[i];
            // A by-value reference with no role to an implementation body is an ordinary nested
            // entry: the program's own reachability walk does not read through it, and the used
            // closure of a function value does not either.
            if (!wholeTable && next != nullptr && graph->refRoles(i) == 0 && next->isImplBody()) {
                continue;
            }
            add(next);
        }
        for (GCGraph *next : graph->ruleGraphs()) {
            add(next);
        }
        // A lifted graph names the primal it was lifted from, and that source is part of the
        // value's closure: a transform that reads the lift's lineage (the lift of a transpose)
        // must reach the graph the lineage names from the value's own tables. The source is the
        // graph a table of the value names under that id, and its table is the table that names
        // it; a source no table of the value names is no graph of the value's closure and is not
        // pulled in from a program by id.
        for (const GraphId lineage : graph->lineageRefs()) {
            const auto source = named.find(lineage);
            if (source == named.end()) {
                continue;
            }
            GCGraph *next         = source->second.first;
            const EnvTable *table = source->second.second;
            if (tableOf.emplace(next, table).second) {
                pending.emplace_back(next, table);
            } else {
                add(next);
            }
        }
        if (graph->hasNodePayload()) {
            const Program *owner = program;
            for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
                const camel::core::SymId name = graph->calleeNameOf(it.ref());
                if (name == camel::core::kEmptySym) {
                    continue;
                }
                const std::string_view text = camel::core::symbolText(name);
                GCGraph *callee             = nullptr;
                // The plan names a direct call's target by graph id and reads the name only to
                // resolve it. A generated callee (a vmap batch, a rewritten body) need not be a
                // table entry, so the id the node names holds first. When the program holds the
                // graph, the program's own resolution knows the table the call was built against
                // (and calleeOfName selects the table that owns a key the home table misses); the
                // table the value reached the graph with is the backstop for a foreign graph.
                if (owner != nullptr) {
                    const GraphId targetId = graph->calleeIdOf(it.ref());
                    if (targetId != kInvalidGraphId) {
                        callee = owner->graph(targetId);
                    }
                    if (callee == nullptr && owner->holds(*graph)) {
                        callee = owner->calleeOf(home, *graph, it.ref());
                    }
                }
                if (callee == nullptr && home != nullptr) {
                    if (const EnvEntry *entry = home->lookup(text)) {
                        callee = entry->graph;
                    }
                }
                add(callee);
            }
        }
    }
    return answer;
}

} // namespace

std::vector<GCGraph *> collectReachableGraphs(const Function &function) {
    GCGraph *root = function.graph();
    if (root == nullptr) {
        return {};
    }
    return walkFunctionGraphs(nullptr, root, function.envTable(), true).graphs;
}

std::vector<GCGraph *> collectReachableGraphs(const Function &function, const Program *owner) {
    GCGraph *root = function.graph();
    if (root == nullptr) {
        return {};
    }
    return walkFunctionGraphs(owner, root, function.envTable(), true).graphs;
}

std::vector<GCGraph *>
collectReachableGraphs(const Program &program, GCGraph *root, const EnvTable *table) {
    // What the function-value walk reads: the program (the lineage owner and the table a graph's
    // names fall back to), the graph the value is of, and the table the value carries.
    if (root == nullptr) {
        return {};
    }
    return walkFunctionGraphs(&program, root, table, true).graphs;
}

std::vector<GCGraph *> collectUsedGraphs(const Function &function, const Program *owner) {
    GCGraph *root = function.graph();
    if (root == nullptr) {
        return {};
    }
    return walkFunctionGraphs(owner, root, function.envTable(), false).graphs;
}

std::vector<GCGraph *> collectUsedGraphs(const Function &function) {
    return collectUsedGraphs(function, nullptr);
}

std::vector<std::pair<GCGraph *, const EnvTable *>>
reachableGraphTables(const Function &function, const Program *owner) {
    std::vector<std::pair<GCGraph *, const EnvTable *>> tables;
    GCGraph *root = function.graph();
    if (root == nullptr) {
        return tables;
    }
    const FunctionGraphWalk walk = walkFunctionGraphs(owner, root, function.envTable(), true);
    tables.reserve(walk.graphs.size());
    for (GCGraph *graph : walk.graphs) {
        const auto home = walk.home.find(graph);
        tables.emplace_back(graph, home != walk.home.end() ? home->second : nullptr);
    }
    return tables;
}

GCGraph *
calleeOf(const Function &function, const Program *owner, const GCGraph &graph, gc_node_ref_t ref) {
    const camel::core::SymId name = graph.calleeNameOf(ref);
    if (name == camel::core::kEmptySym) {
        return const_cast<GCGraph *>(graph.calleeGraphOf(ref));
    }
    GCGraph *root = function.graph();
    if (root == nullptr) {
        return nullptr;
    }
    // The table is the one the graph's names resolve in: the whole closure says which table owns
    // the graph, or which table it was reached with. A graph the value does not reach is no graph
    // of the value, and no table of its answers for it. The program the value's graph belongs to,
    // when the caller names one, seeds the closure with every table it holds and answers a call
    // that names a graph id in it.
    const FunctionGraphWalk walk = walkFunctionGraphs(owner, root, function.envTable(), true);
    const auto found             = walk.home.find(&graph);
    if (found == walk.home.end() || found->second == nullptr) {
        return nullptr;
    }
    const EnvEntry *entry = found->second->lookup(camel::core::symbolText(name));
    return entry != nullptr ? entry->graph : nullptr;
}

GCGraph *calleeOf(const Function &function, const GCGraph &graph, gc_node_ref_t ref) {
    return calleeOf(function, nullptr, graph, ref);
}

namespace {

/// The tables a function value's names resolve in and the table that owns each graph they name.
struct ValueTables {
    std::vector<const EnvTable *> tables;
    std::unordered_map<const GCGraph *, const EnvTable *> home;
};

ValueTables valueTables(const Function &function) {
    ValueTables answer;
    std::unordered_set<const EnvTable *> seen;
    const auto addTable = [&](const EnvTable *table) {
        if (table != nullptr && seen.insert(table).second) {
            answer.tables.push_back(table);
        }
    };
    addTable(function.envTable());
    for (size_t i = 0; i < answer.tables.size(); ++i) {
        for (const auto &[name, imported] : answer.tables[i]->imports()) {
            (void)name;
            addTable(imported);
        }
    }
    for (const EnvTable *table : answer.tables) {
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph != nullptr) {
                answer.home.emplace(entry.graph, table);
            }
        }
    }
    return answer;
}

const EnvTable *
homeOf(const ValueTables &tables, const GCGraph *graph, const EnvTable *reachedWith) {
    const auto found = tables.home.find(graph);
    return found != tables.home.end() ? found->second : reachedWith;
}

} // namespace

bool sameUsedBindings(const Function &left, const Function &right) {
    GCGraph *leftRoot  = left.graph();
    GCGraph *rightRoot = right.graph();
    if (leftRoot != rightRoot) {
        return false;
    }
    if (leftRoot == nullptr || left.envTable() == right.envTable()) {
        return true;
    }
    const ValueTables leftTables  = valueTables(left);
    const ValueTables rightTables = valueTables(right);
    struct Step {
        GCGraph *leftGraph;
        const EnvTable *leftReachedWith;
        GCGraph *rightGraph;
        const EnvTable *rightReachedWith;
    };
    std::vector<Step> pending;
    pending.push_back({leftRoot, left.envTable(), rightRoot, right.envTable()});
    std::set<std::tuple<const GCGraph *, const EnvTable *, const EnvTable *>> seen;
    while (!pending.empty()) {
        const Step step = pending.back();
        pending.pop_back();
        if (step.leftGraph == nullptr || step.rightGraph == nullptr) {
            if (step.leftGraph != step.rightGraph) {
                return false;
            }
            continue;
        }
        if (step.leftGraph != step.rightGraph) {
            return false;
        }
        const EnvTable *leftHome  = homeOf(leftTables, step.leftGraph, step.leftReachedWith);
        const EnvTable *rightHome = homeOf(rightTables, step.rightGraph, step.rightReachedWith);
        if (!seen.insert({step.leftGraph, leftHome, rightHome}).second) {
            continue;
        }
        // A name resolves in the table that owns the graph, or in the table the graph was reached
        // with; the two values are the same function only when every name they use resolves to the
        // same graph. A name neither table maps is no part of the comparison.
        if (leftHome != rightHome && step.leftGraph->hasNodePayload()) {
            for (auto it = step.leftGraph->nodes().begin(); it != step.leftGraph->nodes().end();
                 ++it) {
                const camel::core::SymId name = step.leftGraph->calleeNameOf(it.ref());
                if (name == camel::core::kEmptySym) {
                    continue;
                }
                const auto resolve = [&](const EnvTable *home) -> GCGraph * {
                    if (home == nullptr) {
                        return nullptr;
                    }
                    const EnvEntry *entry = home->lookup(camel::core::symbolText(name));
                    return entry != nullptr ? entry->graph : nullptr;
                };
                GCGraph *leftCallee  = resolve(leftHome);
                GCGraph *rightCallee = resolve(rightHome);
                if (leftCallee != rightCallee) {
                    return false;
                }
                if (leftCallee != nullptr) {
                    pending.push_back({leftCallee, leftHome, rightCallee, rightHome});
                }
            }
        }
        const auto refs = step.leftGraph->refs();
        for (size_t i = 0; i < refs.size(); ++i) {
            GCGraph *next = refs[i];
            if (next == nullptr || (step.leftGraph->refRoles(i) == 0 && next->isImplBody())) {
                continue;
            }
            pending.push_back({next, leftHome, next, rightHome});
        }
        for (GCGraph *next : step.leftGraph->ruleGraphs()) {
            pending.push_back({next, leftHome, next, rightHome});
        }
    }
    return true;
}

} // namespace camel::runtime
