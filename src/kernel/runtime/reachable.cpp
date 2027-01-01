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
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"

#include "camel/core/mm/gen.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/env_table.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <queue>
#include <set>
#include <string>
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

std::vector<const Program *>
collectReachableClosurePrograms(const Program &program, GCGraph *root) {
    std::vector<const Program *> closures;
    std::unordered_set<const Program *> seen;
    std::queue<const Program *> pending;
    const auto &context = program.context();
    if (context == nullptr || root == nullptr) {
        return closures;
    }
    const auto record = [&](Function *function) {
        const Program *closure = closureProgramFor(*context, function);
        if (closure == nullptr || closure == &program || !seen.insert(closure).second) {
            return;
        }
        closures.push_back(closure);
        pending.push(closure);
    };
    const auto scan = [&](const Program &owner, GCGraph *walkRoot) {
        for (GCGraph *graph : collectReachableGraphs(owner, walkRoot)) {
            if (graph == nullptr) {
                continue;
            }
            for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
                const GCNode *node = *it;
                if (node == nullptr) {
                    continue;
                }
                if (node->kind == GCNodeKind::Bind) {
                    // A bound function value has no static slot to read: the target graph the BIND
                    // names and the table the target has in this program are the pair its closure
                    // program is made for. The value a run builds for the bind carries that pair;
                    // its captures are not part of the closure program.
                    const GCGraph *target = graph->calleeGraphOf(it.ref());
                    if (target == nullptr) {
                        const camel::core::SymId name = graph->calleeNameOf(it.ref());
                        if (name != camel::core::kEmptySym) {
                            target = owner.calleeOfName(enclosingTableOf(owner, graph), name);
                        }
                    }
                    if (target == nullptr) {
                        continue;
                    }
                    const EnvTable *table = enclosingTableOf(owner, target);
                    if (table == nullptr) {
                        continue;
                    }
                    Function *function = Function::create(
                        const_cast<GCGraph *>(target),
                        camel::core::type::TupleType::create(),
                        camel::core::mm::autoSpace(),
                        table);
                    camel::core::mm::RootHandle functionRoot(
                        camel::core::mm::autoSpace(),
                        function,
                        nullptr,
                        "camel.runtime.closure.precompile");
                    record(function);
                    continue;
                }
                if (node->kind != GCNodeKind::Data || graph->staticArea() == nullptr) {
                    continue;
                }
                if (!graph->staticFunctionGraphOf(it.ref()).hasGraph()) {
                    continue;
                }
                // `staticFunctionGraphOf` accepted the node: a static slot of function type holding
                // a value that names a graph this graph records as a static reference.
                auto *value = camel::core::rtdata::fromSlot<Function *>(
                    graph->staticArea()->get<slot_t>(static_cast<size_t>(-node->dataIndex)));
                if (value == nullptr) {
                    continue;
                }
                record(value);
            }
        }
    };
    scan(program, root);
    while (!pending.empty()) {
        const Program *closure = pending.front();
        pending.pop();
        scan(*closure, closure->root());
    }
    return closures;
}

std::vector<GCGraph *> collectReachableGraphs(const Program &program, GCGraph *root) {
    std::vector<GCGraph *> graphs;
    forEachReachableGraph(program, root, [&](GCGraph *graph) { graphs.push_back(graph); });
    return graphs;
}

const EnvTable *enclosingTableOf(const Program &program, const GCGraph *graph) {
    // A graph's table is derived from the program's table set and the graphs: the table that owns
    // the graph as an entry, else the table of the graph that holds it through its outer chain,
    // and the program's root table for the root and for a graph no table names. The program keeps
    // no graph-to-table record of its own: the set's entries and the root table's value are the
    // record, and the set indexes its entry graphs' tables when it is built.
    return program.enclosingTable(graph);
}

const EnvTable *holderTableOf(const Program &program, const GCGraph *graph) {
    GUARD(graph != nullptr, "Internal error: the table of no graph was asked for.");
    const EnvTable *table = program.enclosingTable(graph);
    GUARD(
        table != nullptr,
        std::format(
            "Internal error: graph '{}' (#{}) has no table in the program that holds it; the "
            "program attaches no table set its names resolve in.",
            graph->name(),
            toValue(graph->id())));
    return table;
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
    // The table the walk reads the value's names in: the one the value carries. No program table
    // is guessed for a value that carries none.
    const EnvTable *rootTable = envTable;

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
                home = enclosingTableOf(*owner, graph);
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
        // The reference table's by-value entries only: its names are read below, in the table the
        // graph reads its names in (this walk's home), not in the program's root table that
        // `graphEdges(program, ...)` would resolve them in.
        for (const GraphEdge &edge :
             graphEdges(nullptr, *graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
            // An entry to an implementation body is not read through unless the whole table is.
            if (wholeTable || edge.roles != 0 || !edge.target->isImplBody()) {
                add(edge.target);
            }
        }
        for (const GraphEdge &edge : graphEdges(nullptr, *graph, {kEdgeStatic, kEdgeRule})) {
            if ((edge.roles & kGraphRefRule) != 0) {
                add(edge.target);
            }
        }
        // A lifted graph names its primal; only a table of the value names it, with that table.
        const auto resolveLineage = [&](const GCGraph &from, auto &&emit) {
            for (const GraphId lineage : from.lineageRefs()) {
                const auto source = named.find(lineage);
                if (source != named.end()) {
                    emit(source->second.first);
                }
            }
        };
        for (const GraphEdge &edge :
             graphEdges(program, *graph, {kEdgeLineage}, nullptr, resolveLineage)) {
            const auto source     = named.find(edge.target->id());
            const EnvTable *table = source != named.end() ? source->second.second : home;
            if (tableOf.emplace(edge.target, table).second) {
                pending.emplace_back(edge.target, table);
            } else {
                add(edge.target);
            }
        }
        // The graph id comes first (a generated callee need not be a table entry), then the tables.
        const auto resolveCall = [&](const GCGraph &from, gc_node_ref_t ref) -> GCGraph * {
            const std::string_view text = camel::core::symbolText(from.calleeNameOf(ref));
            GCGraph *callee             = nullptr;
            if (program != nullptr) {
                const GraphId targetId = from.calleeIdOf(ref);
                if (targetId != kInvalidGraphId) {
                    callee = program->graph(targetId);
                }
                if (callee == nullptr && program->holds(from)) {
                    callee = program->calleeOf(home, from, ref);
                }
            }
            if (callee == nullptr && home != nullptr) {
                if (const EnvEntry *entry = home->lookup(text)) {
                    callee = entry->graph;
                }
            }
            return callee;
        };
        for (const GraphEdge &edge :
             graphEdges(program, *graph, {kEdgeCall, kEdgeCallValue}, resolveCall)) {
            add(edge.target);
        }
        // Every name the graph reads is resolved in that same table: a call by name (which the
        // call loop above also resolves, with the graph id a by-value call carries) and a function
        // value the static area holds by name, which is no node's callee. One traversal answers
        // both, so a by-name function value is reached like a by-name call.
        graph->forEachNamedReference([&](const camel::core::SymId name) {
            if (home == nullptr) {
                return;
            }
            if (const EnvEntry *entry = home->lookup(camel::core::symbolText(name))) {
                add(entry->graph);
            }
        });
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

std::vector<std::pair<GCGraph *, const EnvTable *>>
reachableGraphTables(const Program &program, GCGraph *root, const EnvTable *table) {
    std::vector<std::pair<GCGraph *, const EnvTable *>> tables;
    if (root == nullptr) {
        return tables;
    }
    const FunctionGraphWalk walk = walkFunctionGraphs(&program, root, table, true);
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
        // Same function only when every name used resolves to the same graph in both tables: a
        // call by name and a function value the static area holds by name both count, through the
        // one traversal that lists the names a graph reads (`GCGraph::forEachNamedReference`).
        bool nameMismatch = false;
        if (leftHome != rightHome) {
            step.leftGraph->forEachNamedReference([&](const camel::core::SymId name) {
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
                    nameMismatch = true;
                    return;
                }
                if (leftCallee != nullptr) {
                    pending.push_back({leftCallee, leftHome, leftCallee, rightHome});
                }
            });
        }
        if (nameMismatch) {
            return false;
        }
        for (const GraphEdge &edge :
             graphEdges(nullptr, *step.leftGraph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
            if (edge.roles != 0 || !edge.target->isImplBody()) {
                pending.push_back({edge.target, leftHome, edge.target, rightHome});
            }
        }
        for (const GraphEdge &edge :
             graphEdges(nullptr, *step.leftGraph, {kEdgeStatic, kEdgeRule})) {
            if ((edge.roles & kGraphRefRule) != 0) {
                pending.push_back({edge.target, leftHome, edge.target, rightHome});
            }
        }
    }
    return true;
}

} // namespace camel::runtime
