// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/runtime/program_fwd.h"
#include "graph.h"

#include <functional>
#include <utility>
#include <vector>

class Function;

namespace camel::runtime {

/*
 * Runtime graph closure traversal is the canonical reachability API for
 * runtime-facing passes. Scheduling, dumping, linking, and debugging should
 * enumerate GCGraph identity directly (the references of a graph are read in a Program) instead of
 * rediscovering closure through compile-time GIR ownership edges.
 */
std::vector<GCGraph *> collectReachableGraphs(const Program &program, GCGraph *root);
/// The graphs reachable from the root of `program`.
std::vector<GCGraph *> collectReachableGraphs(const Program &program);
/// The closure programs of the function values `program` reaches from `root`, one per graph
/// version and environment table pair, in discovery order. A function value held by a reachable
/// graph runs in its own closure program: a static function constant carries the graph and the
/// table it was made with, and a BIND node names a target graph whose value is made with the
/// table the target has in the program whose bytecode runs the bind. A run-time call through such
/// a value asks `closureProgramFor` for the program of the graph version and that table; a
/// precompiling scheduler asks this for those programs and compiles their graphs with the entry
/// program's, because bytecode is per program and the entry program's entries do not answer for a
/// function value's program. The walk also visits the graphs of the closure programs it finds, so
/// a function value inside one of them is a function value the entry reaches too. Closure programs
/// are built on first ask; the caller holds the entry program and its context. A graph a run
/// creates later, such as a gradient graph built on the first call, is not reached here.
std::vector<const Program *> collectReachableClosurePrograms(const Program &program, GCGraph *root);
/// The table a graph's by-name calls resolve in: the table that owns the graph as an entry, else
/// the table of the graph that holds it, up to the program's root table. A graph no table reaches
/// has none; no default table is guessed for it.
const EnvTable *enclosingTableOf(const Program &program, const GCGraph *graph);
/// The same derivation, checked for the internal invariant that the program has a table for the
/// graph: a graph a caller holds and reads names in is an internal error when no table answers for
/// it. The one derivation is `Program::enclosingTable`; this name is the answer every value a
/// transform or an engine makes over a graph asks, and it observes that invariant at the call.
const EnvTable *holderTableOf(const Program &program, const GCGraph *graph);
/// The graphs a function value reaches through the graph it holds and the environment table it
/// carries: the graph's references and by-name callees, every graph an entry of that table (or of
/// a table it imports) names, and the references of those graphs. The walk uses the table that
/// owns a graph for the graph's names; a graph no table names resolves in the table it was reached
/// with. This is the whole-program closure of a function value, taken from its graph and its
/// tables; a by-name call resolves in the table the graph was reached with, and a primal a lifted
/// graph names is reached from the value's own tables. A caller that holds the program the value's
/// graph belongs to passes it to the overload taking `owner`, which also seeds the program's whole
/// table set and resolves a call that names a graph id there.
std::vector<GCGraph *> collectReachableGraphs(const Function &function);
/// The same closure walk with the program the value's graph belongs to passed explicitly: the walk
/// seeds the owner's whole table set and reads its by-name calls there without asking the value for
/// its program. `owner` may be null when the caller has none; the value's own table then seeds the
/// walk.
std::vector<GCGraph *> collectReachableGraphs(const Function &function, const Program *owner);
/// The same walk of `collectReachableGraphs(const Function &)`, for a caller that holds the graph
/// and the table a value's names resolve in and no function value of its own: `root` is the graph
/// the value is of, `table` the table it carries (null for a value that carries none), and
/// `program` the program that owns the graph (the table a graph's names fall back to, and the
/// program's own resolution of its by-name calls). A caller that names an adoption of a program
/// reads it by this walk.
std::vector<GCGraph *>
collectReachableGraphs(const Program &program, GCGraph *root, const EnvTable *table);
/// The graphs a reader of the function value meets: the graph it holds, its references, its rule
/// graphs and the by-name callees, each name resolved in the table that owns the graph or in the
/// table the graph was reached with. Unlike `collectReachableGraphs(const Function &)` the walk
/// takes no graph merely because a table names it: a graph no call reaches is not walked. The
/// value is not asked for a program; its own table seeds the walk.
std::vector<GCGraph *> collectUsedGraphs(const Function &function);
/// The same used closure with the program the value's graph belongs to passed explicitly: the
/// walk seeds the program's whole table set as `collectReachableGraphs(const Function &, const
/// Program *)` does. `owner` may be null when the caller has none.
std::vector<GCGraph *> collectUsedGraphs(const Function &function, const Program *owner);
/// The graphs `collectReachableGraphs(const Function &, const Program *)` visits, each paired with
/// the table its by-name calls resolve in: the table that owns the graph as an entry, else the
/// table the graph was reached with. The value's graph comes first; a graph no table answers for
/// has a null table. `owner` is passed explicitly instead of being read from the function value.
std::vector<std::pair<GCGraph *, const EnvTable *>>
reachableGraphTables(const Function &function, const Program *owner);
/// The same walk for a caller that holds the graph and the table a value's names resolve in and
/// no function value of its own: the graphs are those of `collectReachableGraphs(program, root,
/// table)`, each paired with the table its names resolve in, for the program to record when it
/// takes them in.
std::vector<std::pair<GCGraph *, const EnvTable *>>
reachableGraphTables(const Program &program, GCGraph *root, const EnvTable *table);
/// The graph a call node of `graph` names, resolved the way the function value resolves its names:
/// a by-value reference holds its graph, and a by-name one is looked up in the table that owns
/// `graph` among the value's tables, or in the table the value's graph was reached with. Null when
/// the node names no graph, the name is not bound, or `graph` is no graph the value reaches (a
/// graph outside its closure has no table to ask). The value is not asked for a program; its own
/// table seeds the walk.
GCGraph *calleeOf(const Function &function, const GCGraph &graph, gc_node_ref_t ref);
/// The same with the program the value's graph belongs to passed explicitly: a call that names a
/// graph id the program holds is resolved to that graph, and the program's whole table set seeds
/// the walk. `owner` may be null when the caller has none.
GCGraph *
calleeOf(const Function &function, const Program *owner, const GCGraph &graph, gc_node_ref_t ref);

/// Whether two graph function values are the same function: they hold the same graph, and every
/// name a graph reachable from it calls by name resolves to the same graph on both sides. The walk
/// is the used part of `collectReachableGraphs(const Function &)`: the graph, its references, its
/// rule graphs and the by-name callees, each name resolved in the table that owns the graph or in
/// the table the graph was reached with. Bindings the reachable graphs do not use take no part.
bool sameUsedBindings(const Function &left, const Function &right);

/// A number that changes when the revision of `root` or of any graph reachable from it does
/// (a hash of `root`'s id and their (GraphId, revision) pairs in the order of the ids): what a fact or a cache
/// about `root` and everything it refers to is stamped with.
uint64_t closureRevision(const Program &program, GCGraph *root);

void forEachReachableGraph(
    const Program &program, GCGraph *root, const std::function<void(GCGraph *)> &visitor);

} // namespace camel::runtime
