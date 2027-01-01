// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The runtime-program registry of a Context (context.h): which published program answers for a
 * graph, which finished programs the facts store may read, which are pinned for a holder outside
 * the heap, and the newest-first visit over the published ones. They are the reading side of the
 * context's graph space and change with the facts and publish protocol while the context's own
 * interface is stable; a unit that asks or marks a runtime program includes this header. The
 * manager and the cached state stay in Context: this class is a handle on one context.
 */
#pragma once

#include <functional>

namespace camel::graph {
class Graph;
}

namespace camel::runtime {
class EnvTable;
class Program;
} // namespace camel::runtime

namespace camel::core::context {
class Context;

/// A handle on the runtime-program registry of one context (see the file note above). The
/// context itself is the object being read or marked: the marks are made while a program is
/// finished, and the readings may come from any unit that holds the context or only its table.
class ContextRuntimeFacts {
  public:
    explicit ContextRuntimeFacts(const Context &context)
        : context_(const_cast<Context *>(&context)) {}

    /// The newest published (finished) program of the context that holds this graph (see
    /// GCGraphManager::programOf), nullptr when none does. The graph is named by its identity,
    /// not by a representation: a reader holding a `const graph::Graph *` -- a callee, a fact's
    /// anchor, a pass's root -- asks here without knowing which representation it has, and a
    /// draft answers nullptr. A graph in both a committed program and an active draft answers the
    /// committed one; `makeProgram` publishes a finished runtime satellite the same way.
    const camel::runtime::Program *programOfRuntimeGraph(const camel::graph::Graph &graph) const;
    /// The program the facts store resolves a graph in: like `programOfRuntimeGraph`, and also a
    /// finished, read-only encoded transform group's program or closure program that is not
    /// committed. A draft and a session's working copy are not answers; a graph a working copy
    /// shares with a committed program still answers the committed one. When the value's own table
    /// (`Function::envTable`) is given, a program whose tables hold that very table is preferred:
    /// every program owns its own table set, so the table answers the program the value was made
    /// in -- a published program first, then a facts-visible one (a closure, the program a pass
    /// runs on while it runs). Without such a program the graph-only answer is used; and when no
    /// program holds the graph, a runtime graph's closure program is built for the pair (its graph
    /// and table) and is the answer, so a value whose program is gone -- a transform's value over a
    /// graph its group's program no longer keeps -- still reads its names (`closureProgramFor`).
    /// `buildClosure` is false for the lookup a closure build itself makes, which must not build a
    /// second closure for the pair it is building.
    const camel::runtime::Program *programOfRuntimeGraphForFacts(
        const camel::graph::Graph &graph, const camel::runtime::EnvTable *valueTable = nullptr,
        bool buildClosure = true) const;
    /// The program that attached the environment table set `valueTable` is in
    /// (`ProgramEnvTables::setEnvTables`), or nullptr when no program did or it has been freed. A
    /// table names no program of its own: the graph manager records the program that attached its
    /// set, and this is the reader for a caller holding the table only (the table a definition
    /// library was built with, a value's table).
    const camel::runtime::Program *
    programOfEnvTable(const camel::runtime::EnvTable *valueTable) const;
    /// Marks a finished, read-only program (an encoded transform group's or a closure's) readable
    /// to the facts store (see GCGraphManager::noteFactsProgram); it is not published.
    void noteFactsRuntimeProgram(const camel::runtime::Program *program);
    /// Takes the facts-readable mark back when the program is finished as a source of facts (see
    /// GCGraphManager::forgetFactsProgram): a pass registers its closure program and forgets it
    /// when the pass is over, so the facts-visible registry has the same length before and after.
    void forgetFactsRuntimeProgram(const camel::runtime::Program *program);
    /// Makes a finished program an answer to `programOfRuntimeGraph` and
    /// `forEachRuntimeProgram`; see GCGraphManager::publish. A program is published once, when
    /// its tables, graphs and root are complete, and is read-only from then on.
    void publishRuntimeProgram(const camel::runtime::Program *program);
    /// Visits every published program the context's graph space holds, newest first (see
    /// GCGraphManager::forEachProgram). A reader that holds a graph only as a `GraphView` -- the
    /// debugger, a dump -- finds the program that holds it here. Nothing is returned: the sweep
    /// frees a program, so the visit is the whole answer.
    void
    forEachRuntimeProgram(const std::function<void(const camel::runtime::Program &)> &visit) const;
    /// See GCGraphManager::pin: programs the core keeps for the context's lifetime (the
    /// definition graphs of operators) and programs a holder keeps outside the heap for as long
    /// as it holds them (a draft group's, see camel/runtime/draft_session.h#GraphDraftGroup).
    void pinRuntimeProgram(const camel::runtime::Program *program);
    /// See GCGraphManager::unpin: the holder is done with a program it pinned.
    void unpinRuntimeProgram(const camel::runtime::Program *program);

  private:
    Context *context_;
};

/// Makes `program` the answer `programOfRuntimeGraphForFacts` gives for the graphs it holds while
/// this object lives -- the checks of a program being committed or of a transform group being
/// encoded read the program they are checking, not the published version it replaces. Scoped and
/// RAII: a failed check or an aborted commit withdraws the resolution with the stack. The program
/// is not published and is not marked facts-visible for other readers.
class ScopedFactsProgram {
  public:
    explicit ScopedFactsProgram(const camel::runtime::Program *program);
    ~ScopedFactsProgram();
    ScopedFactsProgram(const ScopedFactsProgram &)            = delete;
    ScopedFactsProgram &operator=(const ScopedFactsProgram &) = delete;

  private:
    const camel::runtime::Program *previous_;
};

} // namespace camel::core::context
