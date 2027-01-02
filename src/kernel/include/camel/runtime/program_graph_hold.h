// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph-hold operations of a Program (program.h): binding a graph into the program's table
 * and the ownership flags a binding sets, making the program a satellite, and making it hold the
 * closure of a function value. They live beside the Program class and not in it because they
 * change with the commit and session protocol while the program's lookup interface is stable; a
 * unit that binds, pins or holds a closure includes this header, and the state itself stays in
 * Program (its id table, ownership flags, manager and context): this class is a handle on one
 * program.
 */
#pragma once

#include "camel/core/graph_id.h"

#include <vector>

class Function;

namespace camel::core::context {
class Context;
}

namespace camel::runtime {

class GCGraph;
class Program;

/// The graph-hold operations of one program. Every call acts on the program this handle was made
/// over; the program's other interface (the table's lookups, its context and its environment
/// tables) is on `Program`.
class ProgramGraphHold {
  public:
    /// A handle is made over the program a caller is building or reading; the operations that
    /// write the program are only reached while it is built, and those that only read take a
    /// `const Program` without making it writable here.
    explicit ProgramGraphHold(const Program &program) : program_(const_cast<Program *>(&program)) {}

    /// Every graph `root` reaches through the walk above. `traceGraphs` is the walk an ordinary
    /// pass takes and it skips the nested entry that leads to the body of an `#impl` function; a
    /// program that holds such a body holds what the body refers to (design principles 8.8), so
    /// the question "what does this graph hold" is asked with this walk.
    std::vector<GCGraph *> heldGraphs(GCGraph *root) const;
    /// Every graph the program keeps: what its entry and its declarations reach (`holders`).
    /// A declaration is a root -- the module declares the function, so the graph is part of the
    /// program whether or not anything calls it, and a rewrite that walks the last caller out of it
    /// leaves it in the program. Only deleting the declaration takes it away.
    std::vector<GCGraph *> keptGraphs() const;
    /// One explicit root of this program, for a holder the collector cannot see through the heap
    /// (a handle of a published program). `pinHolder` adds one root in the graph manager's rooted
    /// set and `unpinHolder` gives it back; a program is a graph-space root while any holder keeps
    /// one. A copy is a different program and starts with none.
    void pinHolder() const;
    void unpinHolder() const;
    /// Binds `graph` as one the satellite adds. A graph this program adds is one it made, and that
    /// record is set on the graph itself (`GCGraph::madeByPass`): a session that adopts the graph
    /// hands it on with the record, so a pass that adopts a graph another program made is not
    /// refused for a graph it did not introduce. `bind` records nothing -- the encoder of a library
    /// or definition program uses it -- which is what keeps a real adoption refused and named.
    void bindOwn(GraphId id, GCGraph *graph);
    /// Binds `graph` as one the satellite takes in rather than inherits: a graph it adopted from
    /// another program, or one a session encoded for it. It is not a version the base had, so
    /// handing it on to a third program is as safe as handing on one it adds -- and that is what
    /// carries a chain of programs (a cut of a cut, a gradient of a gradient) the whole way down.
    /// A program that is not a satellite owns everything it holds already, and taking a graph in
    /// must not turn it into one that owns only part of its table. `made` says the graph is the
    /// pass's own edit (the record the graph carries, see `GCGraph::madeByPass`): it is set on the
    /// graph, so the program that takes it in holds it as made too.
    void bindTaken(GraphId id, GCGraph *graph, bool made = false);
    /// Takes `graph` in unless the table already holds a version under its id: a version already
    /// held keeps its place. `made` means what it does in `bindTaken`.
    void bindTakenIfMissing(GCGraph *graph, bool made = false);
    /// Binds `graph` when the table has no version under its id, and returns the version the
    /// table holds then (the one it already held, or `graph`); `bound` says whether this call
    /// bound it. A null `graph` binds nothing and answers nullptr.
    GCGraph *bindIfMissing(GCGraph *graph, bool *bound = nullptr);
    /// Makes the program a satellite of what it holds.
    void makeSatellite();
    /// Construction; see the file comment. The id is the graph's allocated GraphId; a graph is
    /// never bound under GraphId::Invalid (0), which is not a key, in any build.
    void bind(GraphId id, GCGraph *graph);
    /// Gives up a construction that failed half way (the encoder ran out of memory or a check
    /// refused the graphs): the program holds no graph afterwards. Every graph it had was built
    /// and is already noted by the manager, so the collector frees the ones nothing else holds;
    /// memory the encoder allocated and never built was never in the table, and the encoder gives
    /// it back itself.
    void abandonConstruction();

    /// Whether the commit that produced this program recorded made graphs at all. A graph a commit
    /// made carries the record on itself (`GCGraph::madeByPass`): it is the graph value a pass may
    /// find in the table it hands back beside the ones the program it was given held. This bit
    /// says a commit was in a position to know: a program that no commit produced has no record,
    /// and a reader that needs `made` must say it cannot see rather than take `produced - given`
    /// for it -- that difference would make "nothing was introduced" true by construction
    /// (src/kernel/execute/pass.cpp, `introducedGraphsViolation`). The graph's flag moves with the
    /// graph value, so the copy this commit encoded carries it and the graph is made in the program
    /// that holds it.
    ///
    /// The flag is set by the graph space only: `bindOwn` (a satellite program adds the graph),
    /// `bindTaken(..., made)` (a session adopted a graph a program that made it declared made) and
    /// a session's note for a graph it encoded itself (`RuntimeGraphDraftSession::adoptGraph`).
    /// `bind` sets none of them: a library or definition program is encoded with `bind`, so it
    /// declares no made graph and adopting its graphs is still the violation the boundary names.
    bool hasMadeRecord() const;
    /// Called by the commit that produces this program once it has encoded its graphs.
    void recordMadeCommit();

    /// Makes this a satellite over the closure of a function value: the value's graph is the
    /// root, every graph the value reaches through its graph and its table is held, and the tables
    /// its names resolve in are indexed by graph. The closure is determined by the pair (graph
    /// version, environment): its tables are rebuilt from the value's own table and what that
    /// table imports (`copyEnvTableClosure`), keeping each table's environment number, and every
    /// graph it holds is reached from that pair. A
    /// graph the value reaches through a by-name call resolves in the table that owns it as an
    /// entry, else in the table it was reached with; a primal a lifted graph names is taken from
    /// the value's own tables (reachable.cpp, walkFunctionGraphs). No program the value might
    /// have been made in is read, held or pinned, and this program holds the versions it reaches
    /// and takes none in. A value made over the closure carries the closure's table and belongs
    /// to the closure.
    void holdClosureOf(const Function &function);

  private:
    Program *program_;
};

/// The closure program of `function`: the program whose root is the value's graph and whose
/// tables are the closure of its environment table. The program is determined by the pair (graph
/// version, environment): the graph's revision and the environment number its table states, which
/// copies keep, so values whose tables were built by different programs share the program. It is
/// built once by the first ask for that pair and is kept by the graph version itself, which traces
/// it and frees it with the version. `function` is updated to where the collector put the value
/// while the closure was built.
const Program *closureProgramFor(camel::core::context::Context &context, Function *&function);

} // namespace camel::runtime
