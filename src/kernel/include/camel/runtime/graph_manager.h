// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph manager of a context (`GCGraphManager`): the Programs, graph versions and
 * environment tables the graph space frees, and the floor of its collection.
 */

#pragma once

#include "camel/runtime/freed_graph_watch.h"
#include "camel/runtime/graph.h"

namespace camel::runtime {

/// The Programs, graph versions and environment tables of a context (program.cpp). All live in the
/// graph space and are freed when nothing reaches them: a graph version when no live Program or
/// function value holds it, a Program when no root, no function value and no Program that copies it
/// names it, a table when no Program's transition index and no function value carries it.
///
/// What roots a Program: being the entry program of the context, a program a caller tracks as
/// detached (trackDetached), a program an explicit holder keeps (a handle of a published program,
/// an edit session, a C++ holder through ProgramHold, a call entered through it: pin and
/// rootForRun), and a program the pipeline made and has not yet settled (reserve ... settle). The
/// explicit holders are counted in the manager's rooted set: two holders of one program each say
/// so, and the program is a root until the last one lets go. Everything else is reached from those:
/// a Program traces its graphs and its two table indices, a graph its static values, a function
/// value its Program, its graph and its environment table, a table the graphs its entries name and
/// the tables its imports name.
///
/// A function value is also a root of the graph space by itself: without being traced from a root,
/// a value whose holders exceed the references the graph constant pools and the values those pools
/// reach is held outside the pool (`collectExternalFunctionRoots`) and roots the Program, graph and
/// table it reaches. That is the count-mode root rule; the whole rule is decided at one place only,
/// in the graph-space root tracer.
///
/// Two collections free what is unreached, and both mark through the heap, so that a function
/// value of a Program keeps it. Between passes (nothing runs) collect() has the heap marked
/// without sweeping it (GenerationalAllocatorWithGC::collectGraphSpace). While a program runs
/// the collector of run-time values does it with a major collection (sweepMarked). The manager
/// frees the Programs and graphs nothing marked, and the environment tables no Program or value
/// carries.
/// The floor of the graph-space collection (`--gc graph_mb <megabytes>`, default 64): the graph
/// space asks for a major collection when it holds this much more than it did after the last
/// one. Chosen by the command line before the first program exists; a manager made later reads
/// it. The size after the last collection replaces it once it is larger.
void setGraphCollectionFloorBytes(size_t bytes);

class GCGraphManager {
  public:
    GCGraphManager();
    ~GCGraphManager();

    /// A new, empty Program of the graph space, owned by the manager; the caller binds its graphs
    /// (Program::bind) while it builds them. A program reserved between runs is a root of the
    /// manager until settle(), when the pass is over.
    Program *reserve();
    /// A new, empty Program for the closure of one function value. It is not rooted by the
    /// manager: the graph version that is the closure's root reaches it through
    /// `GCGraph::updateRefs`, so it lives and dies with that version, not with a pass.
    Program *reserveClosure();
    /// Installs `program` as the entry program the module's load made: it is the first and only
    /// one, rooted for the life of the manager; a commit hands its caller a new program and does
    /// not replace this one.
    void adoptEntry(const Program *program);
    /// The entry program, nullptr when there is none.
    const Program *entry() const;

    /// Drops the entry program (and the manager's root of it).
    void clear();

    /// Keeps a private program alive until releaseDetached(): a function being exported, a pass's
    /// private program, or a program a commit returned to a caller that does not install it. Each
    /// program tracked here is a root of the manager.
    void trackDetached(const Program *program);
    /// Lets go of the tracked detached programs (and of the manager's roots of them).
    void releaseDetached();
    /// Ends the rooting the manager took of the programs reserved since the last settle: from here
    /// they live as long as a holder holds them. `keep`, the program the pipeline hands on, stays
    /// rooted by the manager until the next settle.
    void settle(const Program *keep = nullptr);
    /// Roots `program` while a call that was entered through it runs (and lets go of it).
    void rootForRun(const Program *program);
    void unrootForRun(const Program *program);
    /// While programs run, the explicit collection is off: the heap may hold their function
    /// values, which only the collector of run-time values sees.
    void enterRun() {
        std::lock_guard lock(mutex_);
        ++running_;
    }
    void leaveRun() {
        std::lock_guard lock(mutex_);
        --running_;
    }
    /// Frees a graph no program holds (a commit's encoding it did not need).
    void release(GCGraph *graph);
    /// The newest published (finished) program that holds this graph, nullptr when none does. A
    /// version a commit left unchanged is held by the program before it too, and names the graphs
    /// it calls by id: what it calls is what the program it is read in holds. This answers for a
    /// view of the latest program (a dump, the debugger); whoever runs or rewrites a graph has the
    /// program it was given.
    ///
    /// `graph` is the graph as a value, not a representation: the question is "which program holds
    /// this graph", and the answer is found by the identity the caller names (`Program::holds`), so
    /// a reader holding a `const graph::Graph *` -- the callee of a call, the anchor of a fact, the
    /// root a pass was handed -- asks once and does not learn which representation it has.
    ///
    /// A program not yet published does not take part: `reserve` registers it with the collector,
    /// and `publish` is what makes it an answer to this question, once its tables, graphs and root
    /// are complete. A draft therefore names no program, and a graph in both a committed program
    /// and an active draft answers the committed one.
    const Program *programOf(const camel::graph::Graph &graph) const;
    /// Makes a finished program an answer to `programOf` and `forEachProgram`. It is called once,
    /// when the program's tables, graphs and root are complete; after that the program is only
    /// read. A program that has not been published is still traced and swept (it was registered by
    /// `reserve`), but no reader finds it through the manager's query list.
    void publish(const Program *program);
    /// Makes a finished, read-only program readable to the facts store: an encoded transform
    /// group's program or a closure program. It is not committed and does not enter `programOf`.
    /// Facts about its graphs (their callees, sequence use, program summaries) must resolve in the
    /// program that holds them. A session's working copy is never marked. A program a pass runs
    /// on is marked for the length of the pass and forgotten when the pass is over
    /// (`forgetFactsProgram`); the registry of facts-visible programs has the same length before
    /// and after a pass.
    void noteFactsProgram(const Program *program);
    /// Takes the facts-readable mark back: the program is finished as a source of facts. The
    /// sweep frees it once nothing holds it.
    void forgetFactsProgram(const Program *program);
    /// The program a fact resolves for `graph`: the newest published program, encoded group or
    /// closure program that holds it. A draft or a session's working copy is skipped, so a
    /// committed graph copied into one still answers its committed program. When `valueTable` is
    /// given, the manager records the program that attached the table's set
    /// (`ProgramEnvTables::setEnvTables`, `programOfEnvTable`): two program versions can hold the
    /// same graph while only the value's own program carries the table it was made with, so that
    /// owner answers when it is facts-visible and holds the graph -- a published program, a closure
    /// program, or the program a pass runs on while it runs. The row records the owner's
    /// registration number, so a program the manager freed names none; the graph-only answer below
    /// stands when the owner is not facts-visible, does not hold the graph, or is gone. The
    /// graph-only answer is the newest holder the manager indexed for that graph when the program
    /// became readable (`publish`, `noteFactsProgram`), in the order the programs became readable;
    /// no list of programs is walked for it. A graph the manager never indexed has no holder to
    /// name.
    const Program *
    programForFacts(const camel::graph::Graph &graph, const EnvTable *valueTable = nullptr) const;
    /// Visits every published program the manager holds, newest first, under one hold of the graph
    /// space's lock. `programOf` answers "which program holds this graph" for a caller that has the
    /// graph as a value; a reader that has only a face of it -- a `GraphView` from a dump or from
    /// the debugger -- asks the same question by handing each program to `Program::holds`, and
    /// this is how it reaches them. A callback and no container: a program is freed by the sweep,
    /// so a list handed out would be a list of pointers the caller cannot keep.
    template <typename Visit> void forEachProgram(Visit &&visit) const {
        std::lock_guard lock(mutex_);
        for (auto program = queryable_.rbegin(); program != queryable_.rend(); ++program) {
            visit(static_cast<const Program &>(**program));
        }
    }
    /// Keeps a program whose holder keeps it outside the heap alive: the definition graphs of
    /// operators, for as long as the context (camel/runtime/definitions.h), a handle of a published
    /// program (stdlib/graph/handle.h), and every program a C++ holder keeps across a safepoint,
    /// through the handle that says so (camel/runtime/program_hold.h#ProgramHold). A holder that is
    /// not in the heap is a holder the collector cannot see, so the holder says so here; `unpin` is
    /// what says it is done, and the next sweep frees the program if nothing else reaches it.
    ///
    /// A pin is one root of the manager's rooted set, counted per program: two holders of one
    /// program (a session's committed program and the context's own root) do not take each other's
    /// root away. `unpin` gives one root back; the program stays a root while any holder has one.
    ///
    /// This is not a nicety: a program the collector does not reach is a program whose graphs it
    /// does not trace, and a collection that falls in that window moves the values their static
    /// areas hold and leaves the old addresses in the slots. Measured under --gc-check poison on
    /// the two `modules.nn` cases: a reserved-but-unrooted draft group is a report, not a pass.
    void pin(const Program *program);
    /// The holder is done: one root of the program is given back. Frees nothing itself -- the
    /// sweep that follows does, so a pin/unpin pair inside one collection window never leaves a
    /// hole.
    void unpin(const Program *program);

    /// Registers an environment table set and its tables with the graph-space sweep: a set a
    /// Program attaches (`ProgramEnvTables::setEnvTables`) is noted here, so the sweep can free the
    /// tables and the set nothing marks. The attaching program is recorded as the owner of the set,
    /// of its root table and of each of its tables: the tables name no program themselves, and this
    /// record is how a value's table names the program it was made in (`programForFacts`). The
    /// program's root table is the table its entry value reads its names in: the graph of the
    /// program's root is no entry of a module table, so the root table is recorded with the set
    /// rather than looked up among the others.
    void
    noteEnvTableSet(const EnvTableSet *tables, const EnvTable *rootTable, const Program *program);
    /// The table set the program `program` attached (`ProgramEnvTables::setEnvTables`), or nullptr
    /// when it attached none or has been freed. This is the one record a Program reads its table
    /// set from.
    const EnvTableSet *envTableSetOf(const Program *program) const;
    /// The root table recorded for `program` with its table set, or nullptr.
    const EnvTable *envTableRootOf(const Program *program) const;
    /// Drops the table-set record of `program`: called when the program takes another program's
    /// place (an assigned copy attaches its own tables) or is freed.
    void forgetEnvTableAttachment(const Program *program);
    /// Traces the table set and root table `program` attached, as the program's own trace: the
    /// program holds no pointer to them itself, so this is called from `Program::updateRefs` and
    /// is how a program that no explicit root names (a closure program a graph version traces)
    /// keeps its tables alive. A program that attached none is left alone.
    void traceAttachedTables(
        const Program *program, const camel::core::rtdata::Object::RefRelocator &relocate);
    /// The program that attached `tables` (`ProgramEnvTables::setEnvTables`), or nullptr when no
    /// program the manager keeps did. A set belongs to one program; the row records the program's
    /// registration number, so a program freed since the attach (the set outlives it) is not
    /// returned, and the caller gets nullptr rather than whatever object now sits at its address.
    const Program *envTableSetOwner(const EnvTableSet *tables) const;
    /// The program that attached the set `table` is in, or nullptr when no program the manager
    /// keeps did. The table names no program of its own; the row records the program's
    /// registration number, so a program freed since the attach is not returned.
    const Program *programOfEnvTable(const EnvTable *table) const;

    /// The graph-space roots this manager owns: every program it roots (the entry program, the
    /// detached and provisional lists, the programs an explicit holder pinned), the environment
    /// tables a rooted Program reaches, and the function values held outside the graph pools
    /// (`collectExternalFunctionRoots`), with the closure they reach. The context registers this
    /// as its root tracer with the allocator (context.cpp). Both memory modes mark them: a value
    /// that is dead but not swept yet keeps its program one more cycle, and the next sweep frees
    /// both. The external-root rule is evaluated here, once per graph-space collection.
    void markRootPrograms(const camel::core::rtdata::Object::RefRelocator &relocate) const;

    /// A value held outside the graph constant pools that is a root of the graph space, with the
    /// type it is reached at (a container's `updateRefs` needs the layout it is traced with).
    struct ExternalRoot {
        const camel::core::rtdata::Object *object = nullptr;
        const camel::core::type::Type *type       = nullptr;
    };
    /// The values held outside the graph constant pools, under the one root rule of the graph
    /// space (docs/design/graph-model/storage.cn.md §7): walking from every graph's
    /// constant pool along the objects' own `updateRefs`, counting each reference edge a pool or a
    /// value the pools reach makes to a value, a candidate -- a value the pools reach, or any live
    /// function value of the counted heap -- is a root when its holders exceed the references the
    /// pools and the values they reach make to it. A Program, a graph and a table are not count
    /// candidates: they are rooted by their roots' reach and by the transitional indices a Program
    /// and a function value trace. The caller holds `mutex_`.
    std::vector<ExternalRoot> collectExternalValueRoots() const;

    /// Frees the Programs and graph versions nothing reaches, marking from the roots and the
    /// heap. Does nothing while a program runs.
    void collect();
    /// The collector of run-time values has marked what it reaches: frees the marked-not Programs
    /// and graph versions.
    void sweepMarked();

    /// Called by Program::bind for a program the manager owns, for a graph that is already built
    /// -- a graph's own id is written by its constructor, and `id` is the identity it is bound
    /// under. The manager books it so it frees it when nothing holds it, and tells the facts store
    /// its identity.
    void noteGraph(GCGraph *graph, GraphId id);
    /// Called for a graph a rewrite encoded but has not bound into a program: a graph version a
    /// session makes on the way (a specialization) is used by the drafts of the session before a
    /// commit binds it, or not at all. The collector knows it from here on, but does not free it
    /// until the pass settles, so that the session's work table can still reach it; a graph no
    /// program binds by then is freed like any other.
    void noteUnbound(GCGraph *graph);

    /// The store the facts of this manager's graphs are held in (camel/facts/facts.h): the context
    /// gives it here when it makes the manager, one store for the whole context, and every graph
    /// that enters the books is told to it -- a graph bound into a program, or one a rewrite
    /// encoded and has not bound yet. Null for a manager no context gave a store to, and then a
    /// graph announces its end (a no-op) to nobody.
    void setFactsStore(camel::facts::Store *store) { factsStore_ = store; }

    /// A watch over the graphs this manager frees (`FreedGraphWatch`). It ends with its holder.
    std::unique_ptr<FreedGraphWatch> watchFreedGraphs();

  private:
    friend class FreedGraphWatch;
    friend class Program;
    void unwatch(FreedGraphWatch *watch);
    std::vector<FreedGraphWatch *> watches_;
    /// A graph taken out of every manager table under `mutex_`; it is destroyed after that lock is
    /// given up.
    struct DetachedGraph {
        GCGraph *graph;
    };
    DetachedGraph detachGraphLocked(GCGraph *graph);
    static void freeDetachedGraph(DetachedGraph detached);
    void freeGraph(GCGraph *graph);
    static void freeProgram(Program *program);

    mutable std::recursive_mutex mutex_;
    std::vector<Program *> programs_;
    /// A program's registration number, given once when it enters `programs_` and never given
    /// again. Rows that can outlive the program -- the environment-table owner rows and the
    /// holder rows -- record the number, and a lookup through `programById_` finds the program
    /// only while the manager still keeps it. A freed program's number leaves both maps at the
    /// sweep that frees it, so a row that names it resolves to nothing, never to whatever object
    /// now sits at its old address.
    std::uint64_t nextProgramId_ = 1;
    std::unordered_map<const Program *, std::uint64_t> programIdOf_;
    std::unordered_map<std::uint64_t, const Program *> programById_;
    /// How many programs are marked facts-visible (`noteFactsProgram`): a pass registers its
    /// closure program and forgets it when the pass is over, so the count returns to what it was.
    size_t factsPrograms_ = 0;
    /// The programs `publish` made queryable, oldest first. `programs_` is what the collector
    /// traces and sweeps; this list is what a reader asks, and a program enters it only once its
    /// tables, graphs and root are complete. The sweep removes a dead program from both.
    std::vector<const Program *> queryable_;
    std::unordered_set<GCGraph *> graphs_;
    /// Graphs a rewrite encoded and did not bind yet (noteUnbound): the sweep leaves them alone
    /// until the pass settles, then they are freed unless a program holds them.
    std::unordered_set<GCGraph *> unbound_;
    const Program *entry_ = nullptr;
    /// The context's fact store (see setFactsStore). Not owned: the context outlives its manager.
    camel::facts::Store *factsStore_ = nullptr;
    /// The programs the manager itself roots: trackDetached takes one and releaseDetached gives it
    /// back.
    std::vector<const Program *> detached_;
    /// The programs the manager roots as reserved until settle(): reserve() takes one while a
    /// pipeline builds them, settle() gives back all but the one the pipeline hands on.
    std::vector<const Program *> provisional_;
    /// The explicit roots of the programs that are not in a list above: a handle of a published
    /// program, a holder through ProgramHold, a call entered through the program (rootForRun).
    /// Counted per program, so two holders of one program each say so and the program stays a root
    /// until the last one lets go.
    std::unordered_map<const Program *, uint32_t> rooted_;
    /// The environment tables and table sets a Program attached (noteEnvTableSet): the graph-space
    /// sweep frees the ones nothing marks. The owner maps record the registration number of the
    /// program that attached each set and table, not its address: a table names no program, and a
    /// value's table names the program it was made in through this record (`programForFacts`). A
    /// row stays while the set or table is alive; a number the manager no longer keeps a program
    /// for is a program that is gone, never whatever object now sits at its old address.
    std::unordered_set<const EnvTableSet *> envTableSets_;
    std::unordered_set<const EnvTable *> envTables_;
    std::unordered_map<const EnvTableSet *, std::uint64_t> envTableSetOwners_;
    std::unordered_map<const EnvTable *, std::uint64_t> envTableOwners_;
    /// The table set and root table each program attached: what `Program::envTables` and
    /// `Program::rootTable` read (one-line forwards to these rows). The set and its tables are
    /// graph-space objects; while the program is rooted (it is in `programs_`) the manager marks
    /// the set and its root table here, because a Program holds no table pointer of its own.
    mutable std::unordered_map<const Program *, const EnvTableSet *> envTableSetOfProgram_;
    mutable std::unordered_map<const Program *, const EnvTable *> envTableRootOfProgram_;
    /// Adds `program` to `queryable_` once; the caller holds `mutex_`.
    void publishLocked(const Program *program);
    /// The graphs that became readable (published or facts-visible) and the registration numbers
    /// of the programs that hold them, oldest first: what a graph-only `programForFacts` asks
    /// instead of walking `programs_`. A program enters it once when it becomes readable; its
    /// number is taken out when it is forgotten, and the sweep that frees it releases its number,
    /// so the read drops the entries that name no live program, while the row is in hand. The
    /// entry records that the program held the graph when it became readable, and a reader still
    /// checks `holds` against the graph it was asked about.
    mutable std::unordered_map<const GCGraph *, std::vector<std::uint64_t>> graphHolders_;
    /// Records `program` as a holder of every graph it holds, once; the caller holds `mutex_`.
    void indexHoldersLocked(const Program *program);
    /// Takes `program` out of every holder row; the caller holds `mutex_`.
    void unindexHoldersLocked(const Program *program);
    /// Gives `program` its registration number; the caller holds `mutex_` and put it in
    /// `programs_`.
    std::uint64_t registerProgramLocked(const Program *program);
    /// The program the number names while the manager still keeps it, or nullptr; the caller
    /// holds `mutex_`.
    const Program *liveProgramLocked(std::uint64_t id) const;
    bool isRootedLocked(const Program *program) const;
    /// Frees an environment table set or table nothing marked: the destructor runs and the graph
    /// space gives the memory back.
    static void freeEnvTableSet(const EnvTableSet *tables);
    static void freeEnvTable(const EnvTable *table);
    int running_ = 0;
    /// The graph space is collected when it holds this much more than it did after the last
    /// collection (the floor, or its size then).
    size_t liveBytes_       = 0;
    size_t collectionFloor_ = size_t{64} << 20;
    void noteGrowth();
    void collectIfGrown();
    void noteSwept();
    /// Profile builds only: who holds the graphs a sweep leaves alive. Counted per root the manager
    /// keeps (the entry program, its detached and provisional holds) and for what no such root
    /// reaches, which only the heap or a graph hold does (a function value, a handle, a fact).
    void reportLiveVersionHolders() const;
};

} // namespace camel::runtime
