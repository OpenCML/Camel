// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph manager: the Programs of a context and the graph versions they hold, both objects
 * of the graph space, freed when nothing reaches them.
 *
 * Roots: the installed program, the detached programs a back end runs, the pinned programs of
 * the operator definitions, the programs the pipeline made since the last settle(), and the
 * programs running calls were entered through. A Program traces its graphs and the program it
 * copies; a graph traces its static values; a function value traces its Program. A graph
 * version is freed when no live Program holds it, a Program when nothing reaches it.
 *
 * Two collections run the same sweep over different reachability. collect() runs between
 * passes, from the roots, over the Programs and the static values of the graphs it reaches;
 * the function values of the heap are not looked at, which is right while no program runs (a
 * pass does not keep a function value of a replaced program). While a program runs the
 * collector of run-time values marks, through the heap, what it reaches (the Programs and
 * graphs among it), and sweepMarked() frees the rest.
 */

#include "camel/runtime/program.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"
#include "closure_programs.h"
#include "runtime/graph_build.h" // GCGraphDebugRecord, which freeGraph deletes

#include "camel/core/context/context.h"
#include "camel/core/mm.h"

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/composite.h"
#include "camel/facts/facts.h"
#include "camel/profile/build_mode.h"
#include "camel/profile/profile.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>
#include <optional>
#include <unordered_set>
#include <utility>

namespace camel::runtime {

namespace {

std::atomic<std::uint64_t> &environmentTableEpochCell() {
    static std::atomic<std::uint64_t> epoch{1};
    return epoch;
}

} // namespace

std::uint64_t environmentTableEpoch() {
    return environmentTableEpochCell().load(std::memory_order_acquire);
}

void noteEnvironmentTablesChanged() {
    environmentTableEpochCell().fetch_add(1, std::memory_order_release);
}

namespace mm = camel::core::mm;
using camel::core::rtdata::Object;
using camel::core::rtdata::RefTraceInfo;

camel::core::rtdata::Object *Program::clone(
    camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type, bool deep) const {
    (void)allocator;
    (void)type;
    (void)deep;
    throw std::logic_error("A Program is not cloned.");
}

void Program::print(std::ostream &os, const camel::core::type::Type *type) const {
    (void)type;
    os << "Program(graphs=" << count_ << ")";
}

const EnvTable *Program::enclosingTable(const GCGraph *graph) const {
    // A graph's table is the table that owns it as an entry, else the table of the graph that
    // holds it through its outer chain, and the program's root table answers for the root and for
    // every graph the tables do not name (a graph a transform or the compile side made to read
    // names where its caller reads them). No graph-to-table index is kept: the entries of the
    // tables and the root table recorded with the set are the whole record.
    const EnvTableSet *tables = envTables();
    if (tables == nullptr) {
        return nullptr;
    }
    const auto ownerOfEntry = [tables](const GCGraph *candidate) -> const EnvTable * {
        if (candidate == nullptr || !candidate->hasNodePayload()) {
            return nullptr;
        }
        for (const EnvTable *table : tables->all()) {
            if (table == nullptr) {
                continue;
            }
            for (const EnvEntry &entry : table->entries()) {
                if (entry.graph == candidate) {
                    return table;
                }
            }
        }
        return nullptr;
    };
    const GCGraph *current = graph;
    for (size_t depth = 0; current != nullptr && depth < 1024; ++depth) {
        if (const EnvTable *table = ownerOfEntry(current)) {
            return table;
        }
        if (current == root_) {
            return rootTable();
        }
        const GraphId outer = current->outerGraphId();
        if (!isValid(outer) || outer == current->id()) {
            break;
        }
        const GCGraph *parent = this->graph(outer);
        if (parent == nullptr || parent == current) {
            break;
        }
        current = parent;
    }
    return rootTable();
}

void Program::updateRefs(
    const camel::core::rtdata::Object::RefRelocator &relocate,
    const camel::core::type::Type *type) {
    for (GCGraph *&graph : byId_) {
        if (graph != nullptr) {
            relocate(
                static_cast<Object *>(graph),
                nullptr,
                RefTraceInfo{
                    .owner     = this,
                    .ownerType = type,
                    .slotType  = nullptr,
                    .ownerKind = "Program",
                    .slotName  = "graph",
                });
        }
    }
    // The table set and the root table this program attached are graph-space objects, recorded
    // with the manager rather than held by the program; they live while the program is traced.
    // This is the trace a closure program has: a graph version traces its closure programs
    // (`GCGraph::updateRefs`), and no explicit root names the closure program, so its set is
    // reached from the program itself -- otherwise the sweep would free the tables the closure
    // reads its names in while the closure program is still alive.
    if (manager_ != nullptr) {
        manager_->traceAttachedTables(this, relocate);
    }
}

void Program::pinHolder() const {
    if (manager_ != nullptr) {
        manager_->pin(this);
    }
}

void Program::unpinHolder() const {
    if (manager_ != nullptr) {
        manager_->unpin(this);
    }
}

void Program::note(GCGraph *graph, GraphId id) { manager_->noteGraph(graph, id); }

void Program::noteAll() {
    for (size_t index = 0; index < byId_.size(); ++index) {
        if (byId_[index] != nullptr) {
            manager_->noteGraph(byId_[index], static_cast<GraphId>(index));
        }
    }
}

FreedGraphWatch::~FreedGraphWatch() {
    if (manager_ != nullptr) {
        manager_->unwatch(this);
    }
}

void FreedGraphWatch::noteFreed(const GCGraph *graph) {
    std::lock_guard lock(mutex_);
    freed_.push_back(graph);
    pending_.store(true, std::memory_order_release);
}

std::vector<const GCGraph *> FreedGraphWatch::take() {
    std::lock_guard lock(mutex_);
    return std::exchange(freed_, {});
}

void FreedGraphWatch::settled() {
    std::lock_guard lock(mutex_);
    pending_.store(!freed_.empty(), std::memory_order_release);
}

std::unique_ptr<FreedGraphWatch> GCGraphManager::watchFreedGraphs() {
    std::lock_guard lock(mutex_);
    std::unique_ptr<FreedGraphWatch> watch(new FreedGraphWatch(*this));
    watches_.push_back(watch.get());
    return watch;
}

void GCGraphManager::unwatch(FreedGraphWatch *watch) {
    std::lock_guard lock(mutex_);
    std::erase(watches_, watch);
}

GCGraphManager::DetachedGraph GCGraphManager::detachGraphLocked(GCGraph *graph) {
    // A graph leaves every table of the manager here, under mutex_, and is only destroyed after
    // the lock is given up: ~GCGraph tells the facts store (Store::graphGone), and a reader that
    // holds the store's lock may call back into programOf, which takes mutex_. The store's lock
    // is therefore taken outside the manager's, the same rule noteGraph already follows.
    for (FreedGraphWatch *watch : watches_) {
        watch->noteFreed(graph);
    }
    graphs_.erase(graph);
    unbound_.erase(graph);
    // The graph object is gone: its holder row goes with it. A row lives as long as the graph it
    // is keyed by, so a later graph at the same address never finds an older row.
    graphHolders_.erase(graph);
    return DetachedGraph{graph};
}

void GCGraphManager::freeDetachedGraph(DetachedGraph detached) {
    GCGraph *graph = detached.graph;
    delete graph->debug_;
    graph->releaseNodeChunks();
    graph->~GCGraph();
    mm::graphSpace().freeRecorded(graph);
}

void GCGraphManager::freeGraph(GCGraph *graph) {
    const DetachedGraph detached = detachGraphLocked(graph);
    freeDetachedGraph(detached);
}

void GCGraphManager::freeProgram(Program *program) {
    program->~Program();
    mm::graphSpace().free(program, sizeof(Program));
}

void Program::holdClosureOf(const Function &function) {
    GCGraph *root = function.graph();
    if (root == nullptr) {
        return;
    }
    const EnvTable *rootTable = function.envTable();
    GUARD(
        rootTable != nullptr,
        std::format(
            "Internal error: function value over graph '{}' (#{}) carries no environment table; "
            "every function value is born carrying the table of the graph that holds it.",
            root->name(),
            toValue(root->id())));
    makeSatellite();
    // The closure is determined by the pair (graph version, table): the table the value carries
    // and the tables it imports decide every name it resolves and every graph it reaches. Every
    // graph's table is derived from the tables themselves (`enclosingTable`), the root from the
    // value it was built over.
    const std::vector<std::pair<GCGraph *, const EnvTable *>> reachable =
        reachableGraphTables(function, nullptr);
    mm::NoCollectionScope noCollection;
    EnvTableSet *tables = copyEnvTableClosure(rootTable);
    if (tables == nullptr) {
        throw std::runtime_error("the closure program's environment tables could not be rebuilt");
    }
    const EnvTable *mappedRoot = tables->table(rootTable->moduleKey());
    GUARD(
        mappedRoot != nullptr,
        std::format(
            "Internal error: the closure program '{}' does not hold the table '{}' its root value "
            "carries.",
            root->name(),
            rootTable->moduleKey()));
    setEnvTables(tables, mappedRoot);
    for (const auto &[version, home] : reachable) {
        (void)home;
        if (version == nullptr) {
            continue;
        }
        // A closure holds the versions its walk actually reached: a call's reference names the
        // version it runs, and Program::calleeOf answers only for the graph the closure holds
        // under that id. An older version a whole-table entry mentions under the same id must not
        // replace the first one the walk reached from the function value.
        if (version != root && graph(version->id()) != nullptr) {
            continue;
        }
        bind(version->id(), version);
    }
    // The root's version wins under its own id: a whole-table closure can reach an older version
    // of the root's graph through a table entry (a function a commit made keeps the id of the
    // function it was opened on), and a reader of this closure must see the value's own graph.
    bind(root->id(), root);
    setRoot(root);
}

void Program::adoptEnvironmentTables(const Program &other) {
    GUARD(!queryable_, "A published program is read-only; its tables cannot be adopted.");
    const EnvTableSet *otherTables = other.envTables();
    if (otherTables == nullptr) {
        if (manager_ != nullptr) {
            manager_->forgetEnvTableAttachment(this);
        }
        return;
    }
    // A table set belongs to one program, so the adopting program takes a set of its own: the
    // same modules, entries and import links. Its root table is the adopting program's root
    // graph's table: the table of the other program's root table, mapped into the new set.
    // No collection may run between the rebuild and the attach, or the fresh set would be swept
    // before anything holds it.
    mm::NoCollectionScope noCollection;
    EnvTableSet *own = copyEnvTableSet(*otherTables);
    if (own == nullptr) {
        throw std::runtime_error(
            "the adopted environment tables could not be rebuilt for the adopting program");
    }
    const EnvTable *otherRoot = other.rootTable();
    const EnvTable *ownRoot   = otherRoot != nullptr ? own->table(otherRoot->moduleKey()) : nullptr;
    setEnvTables(own, ownRoot);
}

Program *ClosurePrograms::find(const EnvTable *table) const {
    std::lock_guard lock(*mutex_);
    for (const Entry &entry : entries_) {
        if (entry.table == table) {
            return entry.program;
        }
    }
    return nullptr;
}

void ClosurePrograms::add(const EnvTable *table, Program *program) {
    std::lock_guard lock(*mutex_);
    entries_.push_back(Entry{table, program});
}

void ClosurePrograms::trace(
    const camel::core::rtdata::Object::RefRelocator &relocate, const camel::core::type::Type *type,
    const GCGraph &graph) {
    std::lock_guard lock(*mutex_);
    for (size_t i = 0; i < entries_.size(); ++i) {
        Entry &entry = entries_[i];
        if (entry.table != nullptr &&
            mm::graphSpace().isAllocated(const_cast<EnvTable *>(entry.table))) {
            entry.table = static_cast<const EnvTable *>(relocate(
                const_cast<EnvTable *>(entry.table),
                nullptr,
                camel::core::rtdata::RefTraceInfo{
                    .owner     = const_cast<GCGraph *>(&graph),
                    .ownerType = type,
                    .slotType  = nullptr,
                    .ownerKind = "GCGraph",
                    .slotName  = "closureTable",
                    .slotIndex = i,
                }));
        }
        if (entry.program != nullptr &&
            mm::graphSpace().isAllocated(static_cast<Object *>(entry.program))) {
            entry.program = static_cast<Program *>(relocate(
                static_cast<Object *>(entry.program),
                nullptr,
                camel::core::rtdata::RefTraceInfo{
                    .owner     = const_cast<GCGraph *>(&graph),
                    .ownerType = type,
                    .slotType  = nullptr,
                    .ownerKind = "GCGraph",
                    .slotName  = "closureProgram",
                    .slotIndex = i,
                }));
        }
    }
}

ClosureProgramCache::ClosureProgramCache(GCGraphManager &manager)
    : watch_(manager.watchFreedGraphs()) {}

ClosureProgramCache::~ClosureProgramCache() = default;

void ClosureProgramCache::forgetFreedLocked() {
    if (watch_ == nullptr || !watch_->pending()) {
        return;
    }
    for (const GCGraph *graph : watch_->take()) {
        graphs_.erase(graph);
    }
    watch_->settled();
}

ClosurePrograms *ClosureProgramCache::bucketLocked(const GCGraph *graph, bool create) {
    auto found = graphs_.find(graph);
    if (found != graphs_.end()) {
        return found->second.get();
    }
    if (!create) {
        return nullptr;
    }
    auto bucket          = std::make_unique<ClosurePrograms>(&mutex_);
    ClosurePrograms *raw = bucket.get();
    graphs_.emplace(graph, std::move(bucket));
    const_cast<GCGraph *>(graph)->installClosurePrograms(raw);
    return raw;
}

Program *ClosureProgramCache::find(const GCGraph *graph, const EnvTable *table) {
    std::lock_guard lock(mutex_);
    forgetFreedLocked();
    ClosurePrograms *closures = bucketLocked(graph, false);
    return closures != nullptr ? closures->find(table) : nullptr;
}

void ClosureProgramCache::add(const GCGraph *graph, const EnvTable *table, Program *program) {
    std::lock_guard lock(mutex_);
    forgetFreedLocked();
    ClosurePrograms *closures = bucketLocked(graph, true);
    closures->add(table, program);
}

const Program *closureProgramFor(camel::core::context::Context &context, Function *&function) {
    if (function == nullptr) {
        return nullptr;
    }
    GCGraph *root = function->graph();
    if (root == nullptr) {
        return nullptr;
    }
    const EnvTable *table = function->envTable();
    GUARD(
        table != nullptr,
        std::format(
            "Internal error: function value over graph '{}' (#{}) carries no environment table; "
            "a closure program is determined by the graph version and the table the value carries.",
            root->name(),
            toValue(root->id())));
    ClosureProgramCache &cache = context.closureProgramCache();
    if (Program *found = cache.find(root, table)) {
        return found;
    }
    // The pair has no closure program yet: root the value across the build (the collector may
    // move it), then build the one program for (this graph version, this table). A second caller
    // for the same pair finds it above or under the fill lock and does not build another.
    camel::core::mm::RootHandle functionRoot(
        camel::core::mm::autoSpace(),
        function,
        nullptr,
        "camel.runtime.closure");
    std::lock_guard fill(cache.fillMutex());
    if (Program *found = cache.find(root, table)) {
        function = functionRoot.getAs<Function>();
        return found;
    }
    Program *closure = context.reserveClosureProgram();
    ProgramHold hold(context, closure);
    closure->holdClosureOf(*functionRoot.getAs<Function>());
    // The closure program is finished and read-only, and it is not committed: a fact about one
    // of its graphs still resolves in it (facts-only visibility, not `programOf`).
    context.noteFactsRuntimeProgram(closure);
    cache.add(root, table, closure);
    function = functionRoot.getAs<Function>();
    return closure;
}

const Program *makeProgram(
    camel::core::context::Context &context, const Program *base, std::span<GCGraph *const> graphs) {
    Program *program = context.reserveProgram();
    if (base != nullptr) {
        *program = *base;
        // The satellite holds the base program's graphs and is the program a reader gets back for
        // them. A graph with its direct call written by name resolves it through the tables of the
        // load that made it; the satellite shares those immutable tables, as a working copy does.
        program->adoptEnvironmentTables(*base);
    }
    program->makeSatellite();
    // The program is of this context, and says so: a draft's rewrite types its nodes through the
    // rules of the context that holds them.
    program->setContext(context.handle());
    for (auto *graph : graphs) {
        program->bindOwn(graph->id(), graph);
    }
    if (!graphs.empty()) {
        program->setRoot(graphs.front());
    }
    // A graph this satellite is made over that the base program did not hold reads its names in
    // the base program's root table: it is a new entry of that program, and the root is what holds
    // it. A graph the base already holds is an entry of one of that program's tables, and
    // `enclosingTable` derives its table from those tables; a graph no table reaches (the root,
    // or one made in the root table) reads in the root table. The satellite keeps no table
    // record of its own.
    // Its root and (copied) environment tables are complete: from here a reader that has only a
    // graph as a value finds this program. Nothing writes it after this point.
    context.publishRuntimeProgram(program);
    return program;
}

bool valueBelongsToProgram(const Program &program, const Function &value) {
    const EnvTable *table              = value.envTable();
    const GCStaticFunctionTarget named = staticFunctionTargetOf(value);
    // A value carrying a table names its program by the program that attached the table's set
    // (or, for a table not attached yet, by the graph version the program holds). A value with no
    // table yet names only its graph: it is this program's own when the program holds a version
    // of that graph under the number the value names -- a module function's value made before the
    // tables were attached, a closure value over a graph that is no module entry, or a value made
    // while a cached body was still a placeholder. A transform's value names a graph number this
    // program does not hold and keeps belonging to the program its graph was made in, even while
    // this program adopts a graph of the same identity.
    const bool programHasVersion = named.graph != nullptr && program.graph(named.id) != nullptr;
    const Program *owner         = program.environmentTableOwner(table);
    const bool own = table != nullptr ? (owner != nullptr ? owner == &program : programHasVersion)
                                      : programHasVersion;
    return own;
}

namespace {

/// Refuses two holders giving one graph different environment tables whose by-name calls resolve to
/// different targets, naming the graph and both holders. When every by-name call resolves to the
/// same target under both tables the graph keeps the later offer.
void checkTwoTableCollision(
    Program &program, const GCGraph *graph, const EnvTable *kept, const EnvTable *offered,
    const GCGraph *keptHolder, const GCGraph *holder) {
    if (graph == nullptr || kept == nullptr || offered == nullptr || kept == offered) {
        return;
    }
    const auto label = [](const GCGraph *value) {
        return value == nullptr ? std::string("<none>")
                                : value->name() + "#" + std::to_string(toValue(value->id()));
    };
    size_t differ = 0;
    if (graph->hasNodePayload()) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const auto name = graph->calleeNameOf(it.ref());
            if (name == camel::core::kEmptySym) {
                continue;
            }
            if (program.calleeOfName(kept, name) != program.calleeOfName(offered, name)) {
                ++differ;
            }
        }
    }
    GUARD(
        differ == 0,
        "Runtime graph '" + label(graph) + "' is reached with two module tables: '" +
            kept->moduleKey() + "' held by '" + label(keptHolder) + "' and '" +
            offered->moduleKey() + "' held by '" + label(holder) +
            "', and its by-name calls resolve to different targets under them");
}

/// Rebinds the function values `slot` holds, and the ones they capture, to the graphs `program`
/// holds. `visited` keeps a value read once: a closure can reach itself and a constant can be
/// shared by two slots. `enclosingTable` is the table the graph holding `slot` resolves its names
/// in: a function value over a graph that is no module-table entry (a lambda, a graph a transform
/// built beside its caller) has no table of its own from the graph index, and its names resolve in
/// the table of the graph it was written in. The graph the value names joins `graphTables` and
/// `pending` so the rebind carries that same table into its slots and on to the values they hold.
void rebindFunctionValuesInSlot(
    Program &program, camel::core::type::Type *type, slot_t slot,
    std::unordered_set<const camel::core::rtdata::Object *> &visited,
    const EnvTable *enclosingTable,
    std::unordered_map<const GCGraph *, const EnvTable *> &graphTables,
    std::unordered_map<const GCGraph *, const GCGraph *> &tableHolders,
    std::vector<GCGraph *> &pending, const std::unordered_set<const GCGraph *> &allowed,
    const std::unordered_set<const GCGraph *> &processed, const GCGraph *holder,
    const Program *previous,
    const std::unordered_set<const ::Function *> *freshFunctions = nullptr) {
    using namespace camel::core;
    if (type == nullptr || slot == NullSlot || !shouldTraverseStaticSlotType(type)) {
        return;
    }
    auto *object = rtdata::fromSlot<rtdata::Object *>(slot);
    if (object == nullptr || !visited.insert(object).second) {
        return;
    }
    switch (type->code()) {
    case type::TypeCode::Function: {
        auto *function = rtdata::fromSlot<::Function *>(slot);
        if (function == nullptr) {
            return;
        }
        const GCStaticFunctionTarget named = staticFunctionTargetOf(*function);
        // A value made in this program follows it when the program holds a graph under the
        // number the value names; that graph is the value's version of it (a commit's new
        // version, a cached body that replaced the placeholder the value was made with), so
        // the number, not the object, says which graph the value means. A value a commit
        // cloned over the graph version the commit encoded is this commit's own and follows
        // the program the commit produces, whatever table the copy carried before the version
        // was bound. A value the commit kept on the program it came from follows this program
        // only where the graph holding it already names its graph in its reference table: the
        // commit keeps that reference alive, and a value the graph never referred to (a
        // transform's value made over another program) is not turned into a reference of it.
        // The value's table says which program made it: its table set is attached to one program,
        // and the manager records which one attached it, so that program is the maker. An
        // unattached table names this program's own graph when the program holds that version. A
        // value with no table yet names only its graph: it is this program's own when the program
        // holds a version under its number, and takes its table from the graph holding it when the
        // program's tables name none for it (a closure graph); a transform's value names a graph
        // number this program does not hold and keeps the program its graph was made in.
        // The root graph holds the program's entry value; it is the root's own value, not a
        // transform's, and it follows the program the commit produced by the root graph that
        // holds it, even when the root names its graph only at the entry call. The root walked
        // here is the one the commit started from: the program's own root is bound after this
        // encode.
        const GCGraph *rootGraph   = previous != nullptr ? previous->root() : program.root();
        const bool rootEntry       = holder != nullptr && holder == rootGraph;
        const EnvTable *valueTable = function->envTable();
        const Program *valueOwner  = program.environmentTableOwner(valueTable);
        const bool heldByProgram = named.graph != nullptr && program.graph(named.id) == named.graph;
        const bool clonedByCommit = freshFunctions != nullptr && freshFunctions->contains(function);
        // A value follows the program's graph under the number it names: the version this
        // program holds may be a fresh copy of the graph the value names (a commit's new
        // version, a cached body that replaced the placeholder the value was made with), so the
        // number, not the object, says which graph the value means. A value whose table says
        // another program made it keeps that program's graph; only a value with no table yet
        // and a graph version this program holds under its number is this program's own.
        const bool programHasVersion = named.graph != nullptr && program.graph(named.id) != nullptr;
        const bool ownValue =
            programHasVersion &&
            (clonedByCommit ||
             (valueOwner != nullptr ? valueOwner == &program
                                    : (valueTable != nullptr ? heldByProgram : true)));
        const bool previousValue =
            previous != nullptr && named.graph != nullptr &&
            (valueOwner != nullptr ? valueOwner == previous
                                   : previous->graph(named.id) == named.graph);
        const bool follows =
            ownValue || rootEntry ||
            (previousValue && holder != nullptr &&
             std::any_of(holder->refs().begin(), holder->refs().end(), [&](const GCGraph *ref) {
                 return ref != nullptr && ref->id() == named.id;
             }));
        if (named.graph != nullptr && follows) {
            if (GCGraph *version = program.graph(named.id); version != nullptr) {
                // The value holds the table of the version it names: a load that attached the
                // tables after the values were made binds them here, and a commit that encoded a
                // new version binds the fresh values to the new version's table. A version that
                // is not a module graph (a graph the value brought with it) has no indexed
                // table, so the value keeps the table of the module it was already bound to;
                // that table is this program's remapped table for the same module.
                const EnvTable *table = program.enclosingTable(version);
                if (table == nullptr && function->envTable() != nullptr &&
                    program.envTables() != nullptr) {
                    table = program.envTables()->table(function->envTable()->moduleKey());
                }
                // The graph the value names takes the table the graph holding it resolves its
                // names in: this is the holder's table, carried down with the value. A value no
                // table reaches is refused below rather than given a default.
                if (table == nullptr) {
                    table = enclosingTable;
                }
                // The tables are attached after a cached body's graphs are installed; until then
                // there is no table to bind and the value keeps the one it carried. Once a table
                // set exists, a value no table reaches is refused rather than given a default.
                const auto label = [](const GCGraph *graph) {
                    return graph == nullptr
                               ? std::string("<none>")
                               : graph->name() + "#" + std::to_string(toValue(graph->id()));
                };
                GUARD(
                    table != nullptr || program.envTables() == nullptr,
                    "Runtime function value in graph '" + label(holder) + "' names graph '" +
                        label(version) +
                        "', which no table reaches: a value a transform made takes the table of "
                        "the graph that holds it, and this graph is held by none");
                // A root graph is no entry of the module table, so a value rebound to the
                // program's root carries the program's root table rather than keeping the table
                // it was cloned with, which named the graph versions before the commit.
                const camel::runtime::EnvTable *boundTable =
                    table != nullptr ? table
                                     : (version == program.root() ? program.rootTable() : nullptr);
                function->rebind(version, boundTable);
                if (table != nullptr && allowed.contains(version) && !processed.contains(version)) {
                    auto [it, inserted] = graphTables.emplace(version, table);
                    if (!inserted) {
                        if (it->second != table) {
                            const auto kept = tableHolders.find(version);
                            checkTwoTableCollision(
                                program,
                                version,
                                it->second,
                                table,
                                kept != tableHolders.end() ? kept->second : nullptr,
                                holder);
                            it->second            = table;
                            tableHolders[version] = holder;
                        }
                    } else {
                        tableHolders.emplace(version, holder);
                        pending.push_back(version);
                    }
                }
            }
        }
        // A value made before its program had tables can name a graph of another program: a rule
        // argument's condition is a function of an instance the entry program holds, while the
        // value sits in the rule instance's own program. Such a value takes the table that names
        // the graph it names, from this program's tables when one of them names it, else the table
        // of the graph that holds it. The graph it names is not this program's to rebind.
        if (function->envTable() == nullptr && named.graph != nullptr &&
            enclosingTable != nullptr) {
            const EnvTable *table = nullptr;
            if (program.envTables() != nullptr) {
                for (const EnvTable *candidate : program.envTables()->all()) {
                    if (candidate == nullptr) {
                        continue;
                    }
                    for (const EnvEntry &entry : candidate->entries()) {
                        if (entry.graph == named.graph ||
                            (entry.graph != nullptr && entry.graph->id() == named.graph->id())) {
                            table = candidate;
                            break;
                        }
                    }
                    if (table != nullptr) {
                        break;
                    }
                }
                if (table != nullptr) {
                    if (const EnvTable *own = program.envTables()->table(table->moduleKey())) {
                        table = own;
                    }
                }
            }
            if (table == nullptr) {
                table = enclosingTable;
            }
            if (table != nullptr) {
                function->bindEnvTable(table);
            }
        }
        ::Tuple *closure                   = function->tuple();
        const type::TupleType *closureType = function->closureType();
        const EnvTable *closureTable =
            function->envTable() != nullptr ? function->envTable() : enclosingTable;
        for (size_t i = 0; closure != nullptr && closureType != nullptr &&
                           i < closureType->size() && i < closure->size();
             ++i) {
            rebindFunctionValuesInSlot(
                program,
                closureType->typeAt(i),
                closure->get<slot_t>(i),
                visited,
                closureTable,
                graphTables,
                tableHolders,
                pending,
                allowed,
                processed,
                holder,
                previous,
                freshFunctions);
        }
        return;
    }
    case type::TypeCode::Tuple: {
        auto *tuple     = rtdata::fromSlot<::Tuple *>(slot);
        auto *tupleType = static_cast<type::TupleType *>(type);
        if (tuple == nullptr) {
            return;
        }
        for (size_t i = 0; i < tupleType->size() && i < tuple->size(); ++i) {
            rebindFunctionValuesInSlot(
                program,
                tupleType->typeAt(i),
                tuple->get<slot_t>(i),
                visited,
                enclosingTable,
                graphTables,
                tableHolders,
                pending,
                allowed,
                processed,
                holder,
                previous,
                freshFunctions);
        }
        return;
    }
    case type::TypeCode::Array: {
        auto *array     = rtdata::fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<type::ArrayType *>(type);
        if (array == nullptr) {
            return;
        }
        for (size_t i = 0; i < array->numel(); ++i) {
            rebindFunctionValuesInSlot(
                program,
                arrayType->elemType(),
                array->get<slot_t>(i),
                visited,
                enclosingTable,
                graphTables,
                tableHolders,
                pending,
                allowed,
                processed,
                holder,
                previous,
                freshFunctions);
        }
        return;
    }
    case type::TypeCode::Struct: {
        auto *st         = rtdata::fromSlot<::Struct *>(slot);
        auto *structType = static_cast<type::StructType *>(type);
        if (st == nullptr) {
            return;
        }
        for (size_t i = 0; i < structType->size() && i < st->size(); ++i) {
            rebindFunctionValuesInSlot(
                program,
                structType->typeAt(i),
                st->get<slot_t>(i),
                visited,
                enclosingTable,
                graphTables,
                tableHolders,
                pending,
                allowed,
                processed,
                holder,
                previous,
                freshFunctions);
        }
        return;
    }
    default:
        if (const auto *coll = type::asCollectionType(type)) {
            rtdata::table::forEachSlot(
                rtdata::fromSlot<rtdata::Table *>(slot),
                coll,
                [&](slot_t inner, type::Type *innerType) {
                    rebindFunctionValuesInSlot(
                        program,
                        innerType,
                        inner,
                        visited,
                        enclosingTable,
                        graphTables,
                        tableHolders,
                        pending,
                        allowed,
                        processed,
                        holder,
                        previous,
                        freshFunctions);
                });
        }
        return;
    }
}

} // namespace

void rebindProgramFunctionValues(
    Program &program, std::span<GCGraph *const> graphs, const Program *previous,
    const std::unordered_set<const ::Function *> *freshFunctions) {
    std::unordered_set<const camel::core::rtdata::Object *> visited;
    std::unordered_set<const GCGraph *> allowed;
    for (GCGraph *graph : graphs) {
        if (graph != nullptr) {
            allowed.insert(graph);
        }
    }
    // The table a graph resolves its names in is carried from the graph that holds it into the
    // graph its function values name, and on to the values those graphs hold: a graph a transform
    // made has no module entry of its own. A graph no table reaches has none; no default is
    // guessed for it.
    std::unordered_map<const GCGraph *, const EnvTable *> graphTables;
    std::unordered_map<const GCGraph *, const GCGraph *> tableHolders;
    std::vector<GCGraph *> pending;
    std::unordered_set<const GCGraph *> processed;
    const auto offer = [&](GCGraph *graph, const EnvTable *table, const GCGraph *holder) {
        if (graph == nullptr || table == nullptr || !allowed.contains(graph) ||
            processed.contains(graph)) {
            return;
        }
        // The table of a graph is derived from the program's tables (`enclosingTable`); the walk
        // only confirms it, it does not choose or replace it.
        auto [it, inserted] = graphTables.emplace(graph, table);
        if (!inserted) {
            if (it->second != table) {
                const auto kept = tableHolders.find(graph);
                checkTwoTableCollision(
                    program,
                    graph,
                    it->second,
                    table,
                    kept != tableHolders.end() ? kept->second : nullptr,
                    holder);
            }
        } else {
            tableHolders.emplace(graph, holder);
            pending.push_back(graph);
        }
    };
    const auto propagate = [&](GCGraph *graph, const EnvTable *home) {
        const auto push = [&](GCGraph *next) {
            if (next == nullptr || !allowed.contains(next) || processed.contains(next)) {
                return;
            }
            const EnvTable *table = program.enclosingTable(next);
            offer(next, table, graph);
        };
        for (GCGraph *next : graph->refs()) {
            push(next);
        }
        for (GCGraph *next : graph->ruleGraphs()) {
            push(next);
        }
        // A lifted graph names the source it was made from; that source reads its names in the
        // table the program's id index names for the id, and it is one of the program's own
        // graphs, offered from the list this walk was handed. No graph is taken out of the
        // program by a lineage id here: the value's closure walk (reachable.cpp#walkFunctionGraphs)
        // is the one reader that resolves a lineage id to a graph and a table.
        for (const GraphId lineage : graph->lineageRefs()) {
            for (GCGraph *next : graphs) {
                if (next != nullptr && next->id() == lineage) {
                    push(next);
                    break;
                }
            }
        }
    };
    const auto processGraph = [&](GCGraph *graph) {
        const auto tableIt   = graphTables.find(graph);
        const EnvTable *home = tableIt != graphTables.end() ? tableIt->second : nullptr;
        const camel::core::type::TupleType *staticType = graph->staticDataType();
        const auto slots                               = graph->staticSlots();
        if (staticType != nullptr) {
            // Slot 0 is the reserved place and is never read.
            for (size_t i = 1; i < slots.size() && i < staticType->size(); ++i) {
                rebindFunctionValuesInSlot(
                    program,
                    staticType->typeAt(i),
                    slots[i],
                    visited,
                    home,
                    graphTables,
                    tableHolders,
                    pending,
                    allowed,
                    processed,
                    graph,
                    previous,
                    freshFunctions);
            }
        }
        propagate(graph, home);
    };
    const auto drain = [&]() {
        while (!pending.empty()) {
            GCGraph *graph = pending.back();
            pending.pop_back();
            if (graph == nullptr || !allowed.contains(graph) || !processed.insert(graph).second) {
                continue;
            }
            processGraph(graph);
        }
    };
    // A graph that owns a module table starts the walk; every graph of the program takes the
    // table `enclosingTable` derives for it.
    for (GCGraph *graph : graphs) {
        if (graph == nullptr) {
            continue;
        }
        offer(graph, program.enclosingTable(graph), graph);
    }
    // The root graph is no module-table entry: its names resolve in the program's root table,
    // and a value the root holds over a graph no module table names (the entry function value
    // over its generated graph, a rewrite's fresh graph) takes that table from the root. The
    // root this walk was handed is the version the previous program's root names by id (a
    // commit's fresh root) or the program's own root (a load that attached the tables after its
    // values were made).
    const GCGraph *rootVersion = nullptr;
    if (previous != nullptr && previous->root() != nullptr) {
        for (GCGraph *graph : graphs) {
            if (graph != nullptr && graph->id() == previous->root()->id()) {
                rootVersion = graph;
                break;
            }
        }
    } else if (program.root() != nullptr) {
        rootVersion = program.root();
    }
    if (rootVersion != nullptr) {
        // The root's home is the table the program's tables name for it now: the tables were
        // rebuilt for this program before the walk, and the previous program's table resolves
        // its by-name calls to the versions before the commit. The previous table stands in
        // only while the program holds no table set at all (a cached body loaded before its
        // tables are attached).
        const EnvTable *rootHome = program.rootTable();
        if (rootHome == nullptr && previous != nullptr && previous->rootTable() != nullptr &&
            program.envTables() != nullptr) {
            rootHome = program.envTables()->table(previous->rootTable()->moduleKey());
        }
        if (rootHome == nullptr && previous != nullptr) {
            rootHome = previous->rootTable();
        }
        if (rootHome != nullptr) {
            offer(const_cast<GCGraph *>(rootVersion), rootHome, rootVersion);
        }
    }
    drain();
    // What no holder reaches is walked as it is: values that carry their own module table still
    // bind; a value over a graph no table reaches is refused rather than given a default table.
    for (GCGraph *graph : graphs) {
        if (graph == nullptr || processed.contains(graph)) {
            continue;
        }
        if (!allowed.contains(graph) || !processed.insert(graph).second) {
            continue;
        }
        processGraph(graph);
    }
    drain();
}

void rebindProgramFunctionValues(Program &program) {
    const std::vector<GCGraph *> graphs = program.graphs();
    rebindProgramFunctionValues(program, std::span<GCGraph *const>(graphs.data(), graphs.size()));
}

void rebindProgramGraphRefs(Program &program) {
    for (GCGraph *graph : program.graphs()) {
        if (graph == nullptr) {
            continue;
        }
        const auto refs = graph->refs();
        for (size_t i = 0; i < refs.size(); ++i) {
            GCGraph *target = refs[i];
            // A by-name entry holds no graph here, and a target the space no longer holds cannot
            // say which graph it named: both are left as they are.
            if (target == nullptr || !mm::graphSpace().isAllocated(target)) {
                continue;
            }
            GCGraph *version = program.graph(target->id());
            if (version != nullptr && version != target) {
                GCGraphBuildAccess::bindReference(graph, i, version);
            }
        }
    }
}

void GCGraphManager::noteGraph(GCGraph *graph, GraphId id) {
    {
        std::lock_guard lock(mutex_);
        graphs_.insert(graph);
        unbound_.erase(graph);
        mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    }
    // The context's store is told about every graph it will be asked about, here rather than by
    // each reader: a graph belongs to the store of the context that made it (facts.h). The
    // store's own lock is taken outside the manager's: a reader holding the store may ask this
    // manager which program holds a graph (`programOf`), and taking the two in the other order
    // here would deadlock with it.
    if (factsStore_ != nullptr && graph != nullptr) {
        camel::facts::holdGraph(*factsStore_, *graph, toValue(id));
    }
}

void Program::abandonConstruction() {
    // Every graph the program held was built and is already in the manager's books, so the table
    // is all there is to give up: nothing reaches the graphs through the program from here on,
    // and the collector frees the ones nothing else holds. The encoder's own unbound memory was
    // never put in a table, and the encoder gives it back itself. This is a construction failure
    // of an unpublished program, so it is not in the manager's query list and no reader of
    // `programOf` can see the table it clears; the collector traces the program with the mutators
    // stopped, so no manager lock is needed here.
    GUARD(!queryable_, "A published program is read-only; its construction cannot be abandoned.");
    byId_.clear();
    own_.clear();
    count_ = 0;
    root_  = nullptr;
    ++version_;
}

void GCGraphManager::noteUnbound(GCGraph *graph) {
    {
        std::lock_guard lock(mutex_);
        graphs_.insert(graph);
        unbound_.insert(graph);
        mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    }
    // A rewrite's encoded graph is read by the passes that follow before any program binds it, so
    // it is told to the store here, as a bound one is (see noteGraph); the store's lock is taken
    // outside the manager's for the same lock-order reason.
    if (factsStore_ != nullptr && graph != nullptr) {
        camel::facts::holdGraph(*factsStore_, *graph, toValue(graph->id()));
    }
}

void GCGraphManager::release(GCGraph *graph) { freeGraph(graph); }

const Program *GCGraphManager::programOf(const camel::graph::Graph &graph) const {
    std::lock_guard lock(mutex_);
    for (auto program = queryable_.rbegin(); program != queryable_.rend(); ++program) {
        // The identity the caller names, not an id read off a representation: a value no published
        // program holds -- a draft, a graph of another context -- answers nullptr, which is the
        // answer "no program holds it" and not a program chosen by a number or an address.
        if ((*program)->holds(graph)) {
            return *program;
        }
    }
    return nullptr;
}

const Program *GCGraphManager::programForFacts(
    const camel::graph::Graph &graph, const EnvTable *valueTable) const {
    std::lock_guard lock(mutex_);
    const auto visible = [](const Program *program) {
        // An encoded transform group or a closure program is finished and read-only, and a fact
        // about one of its graphs must read that program; it is deliberately not in `queryable_`.
        // A session's working copy carries neither mark, so a graph it copies still answers the
        // committed program.
        return program->factsVisible_ || program->queryable_;
    };
    if (valueTable != nullptr) {
        // Two program versions can hold the same graph value. The table the value carries says
        // which table set it was made in, and a table set is attached to one program
        // (`Program::setEnvTables`); the manager records the program that attached it, and that is
        // the program the value was made in -- a closure program for the values made over it, the
        // program a pass runs on while the pass runs -- while a newer program that copied the
        // tables is only another holder of the graph. An owner that is a facts-visible program and
        // holds the graph answers; otherwise the graph-only answer below stands. A table can
        // outlive the program that attached it (a value is no longer a root of its program), so
        // the owner is asked only while the space still holds it: a freed program's fields are no
        // answer.
        const auto recorded  = envTableOwners_.find(valueTable);
        const Program *owner = recorded != envTableOwners_.end() ? recorded->second : nullptr;
        if (owner != nullptr &&
            camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(owner)) &&
            visible(owner) && owner->holds(graph)) {
            return owner;
        }
    }
    // The graph-only answer: the newest program that became readable while holding the graph
    // (`graphHolders_`, filled in `publishLocked` and `noteFactsProgram`). The row is ordered by
    // the moment a program became readable, so its last entry is the answer unless that program
    // has since been forgotten or freed; nothing walks the programs the manager keeps.
    const auto *runtime = dynamic_cast<const GCGraph *>(&graph);
    if (runtime == nullptr) {
        return nullptr;
    }
    const auto holders = graphHolders_.find(runtime);
    if (holders == graphHolders_.end()) {
        return nullptr;
    }
    std::vector<const Program *> &row = holders->second;
    // A program the sweep freed is no answer and never will be: its entries leave the row here,
    // each once, so a row only holds programs that may still answer.
    const auto freed = [](const Program *program) {
        return program == nullptr ||
               !camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(program));
    };
    while (!row.empty() && freed(row.back())) {
        row.pop_back();
    }
    for (auto holder = row.rbegin(); holder != row.rend(); ++holder) {
        const Program *program = *holder;
        if (freed(program) || !visible(program) || !program->holds(graph)) {
            continue;
        }
        return program;
    }
    return nullptr;
}

void GCGraphManager::indexHoldersLocked(const Program *program) {
    if (program == nullptr) {
        return;
    }
    for (GCGraph *graph : program->graphs()) {
        if (graph == nullptr) {
            continue;
        }
        std::vector<const Program *> &holders = graphHolders_[graph];
        // A program becomes readable once (publish and noteFactsProgram both index it); the row
        // is in the order programs became readable, so a repeat is the entry already at its end.
        if (holders.empty() || holders.back() != program) {
            holders.push_back(program);
        }
    }
}

void GCGraphManager::unindexHoldersLocked(const Program *program) {
    if (program == nullptr) {
        return;
    }
    for (GCGraph *graph : program->graphs()) {
        if (graph == nullptr) {
            continue;
        }
        const auto row = graphHolders_.find(graph);
        if (row == graphHolders_.end()) {
            continue;
        }
        std::erase_if(row->second, [&](const Program *holder) { return holder == program; });
        if (row->second.empty()) {
            graphHolders_.erase(row);
        }
    }
}

namespace {
// A published program is read-only and any task may run its graphs; the static area of each graph
// is therefore handed to other tasks as one share. That area holds the pool's constants and the
// values a compiled unit made (a rule's constant closure, a lifted value), whose count the pool
// does not own; every frame of the graph borrows the area, so the whole area is shared, not only
// the constants the pool releases. The mark is due under both collectors: a value's count header is
// changed under the mark-sweep collector as well as under the count mode, and a thread running one
// frame of a graph meets another running another frame of it on that header. Do it at every
// publication entry, before the manager takes its lock, over every graph the program holds. Values
// that are not counted or are shared already cost a skip; the filter is the graph's own
// static-area walk.
void sharePublishedStatics(const Program *program) {
    if (program == nullptr) {
        return;
    }
    for (GCGraph *graph : program->graphs()) {
        if (graph == nullptr) {
            continue;
        }
        graph->forEachStaticValue(
            [](camel::core::rtdata::Object *object, const camel::core::type::Type *type) {
                camel::core::rtdata::markSharedTree(object, type);
            });
    }
}
} // namespace

void GCGraphManager::publishLocked(const Program *program) {
    if (program == nullptr) {
        return;
    }
    Program *published = const_cast<Program *>(program);
    if (published->queryable_) {
        return;
    }
    published->queryable_ = true;
    queryable_.push_back(program);
    indexHoldersLocked(program);
    // A finished program is a program version a reader can answer from: its tables can bind a
    // name an older version's graph calls differently from the version before it. The plan a
    // frame borrowed under the older bindings is not the plan under these.
    noteEnvironmentTablesChanged();
}

void GCGraphManager::publish(const Program *program) {
    sharePublishedStatics(program);
    std::lock_guard lock(mutex_);
    publishLocked(program);
}

void GCGraphManager::noteFactsProgram(const Program *program) {
    if (program == nullptr) {
        return;
    }
    sharePublishedStatics(program);
    std::lock_guard lock(mutex_);
    Program *marked = const_cast<Program *>(program);
    if (!marked->factsVisible_) {
        marked->factsVisible_ = true;
        ++factsPrograms_;
        indexHoldersLocked(marked);
    }
}

void GCGraphManager::forgetFactsProgram(const Program *program) {
    if (program == nullptr) {
        return;
    }
    std::lock_guard lock(mutex_);
    Program *marked = const_cast<Program *>(program);
    if (marked->factsVisible_) {
        marked->factsVisible_ = false;
        --factsPrograms_;
        unindexHoldersLocked(marked);
        // The program is no longer an answer a graph-only read resolves through, so a graph it
        // was the newest holder of answers from its older holders again.
        noteEnvironmentTablesChanged();
    }
}

Program *GCGraphManager::reserve() {
    mm::NoCollectionScope noCollection;
    Program *program = nullptr;
    {
        std::lock_guard lock(mutex_);
        void *mem = mm::graphSpace().alloc(sizeof(Program), alignof(Program));
        if (mem == nullptr) {
            throw std::bad_alloc();
        }
        program           = new (mem) Program();
        program->manager_ = this;
        programs_.push_back(program);
        // A program made while a program runs is reached by the function value made for it; one
        // made by the pipeline is rooted by the manager until the pass is over (settle).
        if (running_ == 0) {
            provisional_.push_back(program);
        }
    }
    // Outside the lock: the collector takes its own lock first and ours in the sweep.
    noteGrowth();
    return program;
}

Program *GCGraphManager::reserveClosure() {
    mm::NoCollectionScope noCollection;
    Program *program = nullptr;
    {
        std::lock_guard lock(mutex_);
        void *mem = mm::graphSpace().alloc(sizeof(Program), alignof(Program));
        if (mem == nullptr) {
            throw std::bad_alloc();
        }
        program                  = new (mem) Program();
        program->manager_        = this;
        program->closureProgram_ = true;
        programs_.push_back(program);
    }
    noteGrowth();
    return program;
}

namespace {
// --gc graph_mb: read by every manager made after the option is applied (default 64 MB).
std::atomic<size_t> graphCollectionFloorBytes{size_t{64} << 20};
} // namespace

void setGraphCollectionFloorBytes(size_t bytes) {
    graphCollectionFloorBytes.store(bytes, std::memory_order_release);
}

GCGraphManager::GCGraphManager() {
    // How much the graph space may hold before the first collection asks for itself
    // (afterwards: as much again as it held after the last one).
    collectionFloor_ = graphCollectionFloorBytes.load(std::memory_order_acquire);
}

void GCGraphManager::collectIfGrown() {
    // The graph space holds what the last collection left and what was made since: collecting
    // costs a walk over the static values of every live graph, so it waits until the space has
    // grown by a quarter (and a MB).
    const size_t used = mm::graphSpace().usage().usedBytes;
    if (used > liveBytes_ + std::max(liveBytes_ / 4, size_t{1} << 20)) {
        collect();
    }
}

void GCGraphManager::noteGrowth() {
    if (mm::graphSpace().usage().usedBytes > liveBytes_ + std::max(liveBytes_, collectionFloor_)) {
        mm::autoSpace().requestMajorCollection("graph space budget");
    }
}

void GCGraphManager::noteSwept() { liveBytes_ = mm::graphSpace().usage().usedBytes; }

void GCGraphManager::adoptEntry(const Program *program) {
    sharePublishedStatics(program);
    {
        std::lock_guard lock(mutex_);
        // The new entry is a root before the old one is let go: a collection between the two steps
        // would otherwise see neither rooted. The entry program's tables and root are complete
        // when the load adopts it, so it is published in the same step.
        entry_ = program;
        publishLocked(program);
    }
    collectIfGrown();
}

const Program *GCGraphManager::entry() const {
    std::lock_guard lock(mutex_);
    return entry_;
}

void GCGraphManager::clear() {
    {
        std::lock_guard lock(mutex_);
        entry_ = nullptr;
        unbound_.clear();
    }
    collect();
}

void GCGraphManager::trackDetached(const Program *program) {
    std::lock_guard lock(mutex_);
    if (program && std::find(detached_.begin(), detached_.end(), program) == detached_.end()) {
        detached_.push_back(program);
    }
}

void GCGraphManager::releaseDetached() {
    {
        std::lock_guard lock(mutex_);
        detached_.clear();
    }
    collectIfGrown();
}

void GCGraphManager::pin(const Program *program) {
    if (program != nullptr) {
        std::lock_guard lock(mutex_);
        ++rooted_[program];
    }
}

void GCGraphManager::unpin(const Program *program) {
    if (program != nullptr) {
        std::lock_guard lock(mutex_);
        const auto found = rooted_.find(program);
        ASSERT(found != rooted_.end(), "A program root was given back that was never taken.");
        if (found == rooted_.end()) {
            return;
        }
        if (--found->second == 0) {
            rooted_.erase(found);
        }
    }
}

ProgramHold::ProgramHold(camel::core::context::Context &context, const Program *program)
    : context_(&context), program_(const_cast<Program *>(program)) {
    if (program_ != nullptr) {
        context_->pinRuntimeProgram(program_);
    }
}

ProgramHold::~ProgramHold() { reset(); }

ProgramHold::ProgramHold(ProgramHold &&other) noexcept
    : context_(std::exchange(other.context_, nullptr)),
      program_(std::exchange(other.program_, nullptr)) {}

ProgramHold &ProgramHold::operator=(ProgramHold &&other) noexcept {
    if (this != &other) {
        reset();
        context_ = std::exchange(other.context_, nullptr);
        program_ = std::exchange(other.program_, nullptr);
    }
    return *this;
}

void ProgramHold::reset() {
    if (program_ != nullptr) {
        if (context_ != nullptr) {
            context_->unpinRuntimeProgram(program_);
        }
        program_ = nullptr;
    }
    context_ = nullptr;
}

ProgramRunScope::ProgramRunScope(camel::core::context::Context &context, const Program *program)
    : context_(&context), hold_(context, program) {
    // Rooted first, collection off second: a collection may be requested from another thread at
    // any moment, and the window is only safe once both are in place.
    context_->enterRun();
}

ProgramRunScope::~ProgramRunScope() {
    context_->leaveRun();
    // The pin goes next, on the way out of `hold_`: from here the program lives as long as
    // something reaches it.
}

void GCGraphManager::settle(const Program *keep) {
    {
        std::lock_guard lock(mutex_);
        if (provisional_.empty() && keep == nullptr && unbound_.empty()) {
            return;
        }
        // `keep`, the program the pass handed on, is the one thing that must stay; every other
        // reservation the manager rooted is let go here. The graphs a rewrite encoded and its
        // commit did not bind belong to the pass that made them; from here they live only if a
        // program holds them.
        provisional_.clear();
        if (keep != nullptr && keep != entry_) {
            provisional_.push_back(keep);
        }
        unbound_.clear();
    }
    collectIfGrown();
}

void GCGraphManager::rootForRun(const Program *program) { pin(program); }

void GCGraphManager::unrootForRun(const Program *program) { unpin(program); }

namespace {

bool isValueObject(const Object *object) {
    return object != nullptr && !mm::graphSpace().isAllocated(const_cast<Object *>(object));
}

} // namespace

void GCGraphManager::noteEnvTableSet(
    const EnvTableSet *tables, const EnvTable *rootTable, const Program *program) {
    if (tables == nullptr) {
        return;
    }
    std::lock_guard lock(mutex_);
    envTableSets_.insert(tables);
    envTableSetOwners_[tables] = program;
    envTableSetOfProgram_[program] = tables;
    if (rootTable != nullptr) {
        envTableRootOfProgram_[program] = rootTable;
    } else {
        envTableRootOfProgram_.erase(program);
    }
    for (const EnvTable *table : tables->all()) {
        if (table != nullptr) {
            envTables_.insert(table);
            envTableOwners_[table] = program;
        }
    }
}

const EnvTableSet *GCGraphManager::envTableSetOf(const Program *program) const {
    if (program == nullptr) {
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const auto found = envTableSetOfProgram_.find(program);
    return found != envTableSetOfProgram_.end() ? found->second : nullptr;
}

const EnvTable *GCGraphManager::envTableRootOf(const Program *program) const {
    if (program == nullptr) {
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const auto found = envTableRootOfProgram_.find(program);
    return found != envTableRootOfProgram_.end() ? found->second : nullptr;
}

void GCGraphManager::forgetEnvTableAttachment(const Program *program) {
    if (program == nullptr) {
        return;
    }
    std::lock_guard lock(mutex_);
    envTableSetOfProgram_.erase(program);
    envTableRootOfProgram_.erase(program);
}

void GCGraphManager::traceAttachedTables(
    const Program *program, const camel::core::rtdata::Object::RefRelocator &relocate) {
    if (program == nullptr) {
        return;
    }
    std::lock_guard lock(mutex_);
    const auto attached = envTableSetOfProgram_.find(program);
    if (attached == envTableSetOfProgram_.end() || attached->second == nullptr) {
        return;
    }
    if (!mm::graphSpace().isAllocated(const_cast<EnvTableSet *>(attached->second))) {
        return;
    }
    // The set is marked with the program, and the program root table with it: a function value
    // keeps the table it carries through its own trace, and the set a program attached is kept
    // by the program's trace (this call is that one, for a program no explicit root names too).
    const EnvTableSet *moved       = static_cast<const EnvTableSet *>(relocate(
        const_cast<EnvTableSet *>(attached->second),
        nullptr,
        camel::core::rtdata::RefTraceInfo{
            .owner     = nullptr,
            .ownerType = nullptr,
            .slotType  = nullptr,
            .ownerKind = "EnvTableRoot",
            .slotName  = "tables",
        }));
    envTableSetOfProgram_[program] = moved;
    if (const auto root = envTableRootOfProgram_.find(program);
        root != envTableRootOfProgram_.end() && root->second != nullptr &&
        mm::graphSpace().isAllocated(const_cast<EnvTable *>(root->second))) {
        root->second = static_cast<const EnvTable *>(relocate(
            const_cast<EnvTable *>(root->second),
            nullptr,
            camel::core::rtdata::RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = nullptr,
                .ownerKind = "EnvTableRoot",
                .slotName  = "rootTable",
            }));
    }
}

const Program *GCGraphManager::envTableSetOwner(const EnvTableSet *tables) const {
    if (tables == nullptr) {
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const auto owner = envTableSetOwners_.find(tables);
    return owner != envTableSetOwners_.end() ? owner->second : nullptr;
}

const Program *GCGraphManager::programOfEnvTable(const EnvTable *table) const {
    if (table == nullptr) {
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const auto owner = envTableOwners_.find(table);
    return owner != envTableOwners_.end() ? owner->second : nullptr;
}

const Program *Program::environmentTableOwner(const EnvTable *table) const {
    return manager_ != nullptr ? manager_->programOfEnvTable(table) : nullptr;
}

std::vector<GCGraphManager::ExternalRoot> GCGraphManager::collectExternalValueRoots() const {
    // The one root rule of the graph space (docs/design/graph-model/storage.cn.md §7;
    // docs/design/graph-model/storage.cn.md 7, the root section): walk from every graph's
    // constant pool along the objects' own `updateRefs`; every edge a pool or a value the pools
    // reach makes
    // to a value is an internal reference. A value the pools reach -- or a live function value of
    // the counted heap -- whose holders exceed the internal references is held from outside the
    // pools and is a root; the caller marks the closure it reaches (values, graphs, tables).
    //
    // Only values are expanded. A graph-space object a value names (its Program, graph and table)
    // is not a source of further values except through a graph's static area, and every graph's
    // static area is read once below as a pool; expanding a graph again would count its pool
    // edges twice.
    std::unordered_map<const Object *, uint32_t> internal;
    std::unordered_map<const Object *, const camel::core::type::Type *> reachedTypes;
    std::unordered_set<const Object *> reached;
    std::unordered_set<const Object *> expanded;
    std::vector<Object *> worklist;

    const auto note = [&](Object *target, const camel::core::type::Type *targetType) {
        if (!isValueObject(target)) {
            return;
        }
        ++internal[target];
        reached.insert(target);
        if (targetType != nullptr) {
            reachedTypes.try_emplace(target, targetType);
        }
        if (expanded.insert(target).second) {
            worklist.push_back(target);
        }
    };
    const Object::RefRelocator record = [&note](
                                            Object *ref,
                                            const camel::core::type::Type *refType,
                                            const camel::core::rtdata::RefTraceInfo &) -> Object * {
        if (ref != nullptr) {
            note(ref, refType);
        }
        return ref;
    };

    for (GCGraph *graph : graphs_) {
        const camel::core::type::TupleType *staticType =
            graph != nullptr ? graph->staticDataType() : nullptr;
        if (staticType == nullptr || graph->staticArea() == nullptr) {
            continue;
        }
        graph->staticArea()->updateRefs(record, staticType);
    }
    while (!worklist.empty()) {
        Object *current = worklist.back();
        worklist.pop_back();
        const auto type = reachedTypes.find(current);
        current->updateRefs(record, type != reachedTypes.end() ? type->second : nullptr);
    }

    // Candidates: every value the pools reach and every live function value of the counted heap
    // (the walk the count-mismatch check uses: the elder and the large-object space). A value a
    // frame or a root handle holds is no candidate by itself: its holder shows in its count.
    std::vector<Object *> candidates;
    std::unordered_set<const Object *> candidateSeen;
    for (const Object *value : reached) {
        candidates.push_back(const_cast<Object *>(value));
        candidateSeen.insert(value);
    }
    mm::autoSpace().forEachLiveValueUnlocked([&](Object *object) {
        if (object != nullptr && object->kind() == camel::core::rtdata::ValueKind::Function &&
            candidateSeen.insert(object).second) {
            candidates.push_back(object);
        }
    });

    std::vector<ExternalRoot> roots;
    for (Object *candidate : candidates) {
        const int32_t count    = candidate->count();
        const uint64_t holders = count < 0 ? static_cast<uint64_t>(-static_cast<int64_t>(count))
                                           : static_cast<uint64_t>(count);
        const auto found       = internal.find(candidate);
        const uint64_t inside  = found != internal.end() ? found->second : 0;
        if (holders <= inside) {
            continue;
        }
        const auto type = reachedTypes.find(candidate);
        roots.push_back(
            ExternalRoot{candidate, type != reachedTypes.end() ? type->second : nullptr});
    }
    return roots;
}

bool GCGraphManager::isRootedLocked(const Program *program) const {
    if (program == nullptr) {
        return false;
    }
    if (program == entry_ || rooted_.contains(program)) {
        return true;
    }
    return std::find(detached_.begin(), detached_.end(), program) != detached_.end() ||
           std::find(provisional_.begin(), provisional_.end(), program) != provisional_.end();
}

void GCGraphManager::markRootPrograms(
    const camel::core::rtdata::Object::RefRelocator &relocate) const {
    std::lock_guard lock(mutex_);
    for (const Program *program : programs_) {
        if (!isRootedLocked(program)) {
            continue;
        }
        relocate(
            const_cast<Program *>(program),
            nullptr,
            camel::core::rtdata::RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = nullptr,
                .ownerKind = "ProgramRoot",
                .slotName  = "program",
            });
        // The table set and the root table the program attached are traced by the Program's own
        // trace (`Program::updateRefs` -> `traceAttachedTables`), as its graphs are: the
        // attachment record reaches a program the manager roots, and a program only a graph
        // version traces (a closure program) keeps its tables the same way.
    }
    // The function values held outside the graph constant pools are a root only in count mode: a
    // value is not traced there, so the counts are what tells a holder outside the pools from a
    // reference the pools make. Under mark-sweep the heap trace already reaches every value a
    // frame, a root handle or a heap container holds, and the counts cannot tell a holder inside a
    // heap container (a closure tuple, an array, a memo) from a root: enumerating the candidates
    // there roots every live function value some heap object holds, including ones only a dead
    // container reaches, and keeps each one's Program and graphs alive. The closure of a count-mode
    // root includes values, and the Program trace keeps the Program, its graphs and the table set
    // the program attached. The ordinary explicit roots above stay on their own
    // path: in count mode an explicit Program root still does not trace the static function values
    // its graphs hold.
    if (camel::core::mm::collectorMode() == camel::core::mm::CollectorMode::Count) {
        for (const ExternalRoot &root : collectExternalValueRoots()) {
            mm::autoSpace().markValueClosure(const_cast<Object *>(root.object), root.type);
        }
    }
}

void GCGraphManager::collect() {
    {
        std::lock_guard lock(mutex_);
        if (running_ > 0) {
            return;
        }
    }
    // The collector marks through the heap too: a function value of a program keeps it.
    mm::autoSpace().collectGraphSpace();
}

void GCGraphManager::reportLiveVersionHolders() const {
    const auto marked = [](const void *object) {
        return reinterpret_cast<const rtdata::Object *>(object)->marked();
    };
    const auto graphsOf = [](std::span<const Program *const> programs) {
        std::unordered_set<const GCGraph *> graphs;
        for (const Program *program : programs) {
            if (program != nullptr) {
                for (GCGraph *graph : program->graphs()) {
                    graphs.insert(graph);
                }
            }
        }
        return graphs;
    };
    const std::vector<const Program *> entry = {entry_};
    std::unordered_set<const GCGraph *> rooted;
    const auto line = [&](const char *name, const std::vector<const Program *> &list) {
        const auto graphs = graphsOf(list);
        std::cerr << " " << name << "_programs=" << list.size() << " " << name
                  << "_graphs=" << graphs.size();
        rooted.insert(graphs.begin(), graphs.end());
    };
    std::cerr << "[camel] live-version-holders:";
    line("entry", entry);
    line("detached", detached_);
    line("provisional", provisional_);
    // A program an explicit holder pinned and that none of the manager's own lists names: a
    // handle of a published program, a C++ holder, a call entered through it.
    std::vector<const Program *> held;
    std::unordered_set<const Program *> listed;
    for (const auto *list : {&entry, &detached_, &provisional_}) {
        listed.insert(list->begin(), list->end());
    }
    for (const Program *program : programs_) {
        if (rooted_.contains(program) && !listed.contains(program)) {
            held.push_back(program);
        }
    }
    line("held", held);
    // The function values held outside the graph constant pools are roots only in count mode:
    // the same rule markRootPrograms applies (collectExternalValueRoots). Under mark-sweep the
    // heap trace reaches every value a frame, a root handle or a heap container holds, and the
    // counts cannot tell a holder inside a heap container from a root; listing those candidates
    // as external roots would report heap-held values as roots and attribute their graphs and
    // bindings to external holders. The report therefore counts external roots where the root
    // rule counts them, and nowhere else.
    std::vector<ExternalRoot> externalRoots;
    if (camel::core::mm::collectorMode() == camel::core::mm::CollectorMode::Count) {
        externalRoots = collectExternalValueRoots();
    }
    // A counted root is reported by what it keeps: the function value, the graph it names, and
    // the table binding it carries (with the graphs that binding names). The report does not ask
    // which Program the value names; S5 removes that member.
    std::vector<const ::Function *> externalFunctions;
    std::unordered_set<const GCGraph *> externalGraphs;
    std::unordered_set<const EnvTable *> externalTables;
    std::vector<const EnvTable *> pendingTables;
    const auto noteTable = [&](const EnvTable *table) {
        if (table == nullptr ||
            !camel::core::mm::graphSpace().isAllocated(const_cast<EnvTable *>(table)) ||
            !externalTables.insert(table).second) {
            return;
        }
        pendingTables.push_back(table);
    };
    for (const ExternalRoot &root : externalRoots) {
        if (root.object == nullptr ||
            root.object->kind() != camel::core::rtdata::ValueKind::Function) {
            continue;
        }
        const auto *function = static_cast<const ::Function *>(root.object);
        externalFunctions.push_back(function);
        if (GCGraph *graph = function->graph();
            graph != nullptr && camel::core::mm::graphSpace().isAllocated(graph)) {
            externalGraphs.insert(graph);
        }
        noteTable(function->envTable());
    }
    while (!pendingTables.empty()) {
        const EnvTable *table = pendingTables.back();
        pendingTables.pop_back();
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph != nullptr && camel::core::mm::graphSpace().isAllocated(entry.graph)) {
                externalGraphs.insert(entry.graph);
            }
        }
        for (const auto &[key, imported] : table->imports()) {
            (void)key;
            noteTable(imported);
        }
    }
    rooted.insert(externalGraphs.begin(), externalGraphs.end());
    std::cerr << " external_functions=" << externalFunctions.size()
              << " external_graphs=" << externalGraphs.size()
              << " external_tables=" << externalTables.size();
    size_t markedGraphs               = 0;
    size_t markedProgramsOutsideRoots = 0;
    size_t heldByHeapOnly             = 0;
    for (const GCGraph *graph : graphs_) {
        if (marked(graph)) {
            ++markedGraphs;
            if (!rooted.contains(graph)) {
                ++heldByHeapOnly;
            }
        }
    }
    std::unordered_set<const Program *> rootedPrograms = listed;
    rootedPrograms.insert(held.begin(), held.end());
    for (const Program *program : programs_) {
        if (marked(program) && !rootedPrograms.contains(program)) {
            ++markedProgramsOutsideRoots;
        }
    }
    std::cerr << " rooted_graphs=" << rooted.size() << " marked_graphs=" << markedGraphs
              << " marked_graphs_outside_roots=" << heldByHeapOnly
              << " marked_programs_outside_roots=" << markedProgramsOutsideRoots
              << " external_values=" << externalRoots.size() << " programs=" << programs_.size()
              << "\n";
}

void GCGraphManager::sweepMarked() {
    const auto started = std::chrono::steady_clock::now();
    const auto marked  = [](const void *object) {
        return reinterpret_cast<const rtdata::Object *>(object)->marked();
    };
    std::vector<DetachedGraph> detached;
    std::vector<Program *> deadPrograms;
    std::vector<const EnvTableSet *> deadTableSets;
    std::vector<const EnvTable *> deadTables;
    {
        std::lock_guard lock(mutex_);
        for (Program *program : programs_) {
            if (!marked(program)) {
                deadPrograms.push_back(program);
            }
        }
        std::vector<GCGraph *> deadGraphs;
        for (auto *graph : graphs_) {
            // A graph a rewrite encoded and no program bound yet is only reachable from the
            // session that encoded it: it is freed once that pass is over (settle).
            if (unbound_.contains(graph)) {
                continue;
            }
            if (!marked(graph)) {
                deadGraphs.push_back(graph);
            }
        }
        // The environment tables and table sets a Program attached: a table is kept by a function
        // value that carries it (through the table's entry graphs and imports), and a set is kept
        // by the program that attached it. The manager marks a program's set while the program is
        // in its lists; a set whose program is being freed in this sweep is freed with it, even
        // though the mark reached the set. What nothing marked is freed.
        const std::unordered_set<Program *> deadProgramSet(
            deadPrograms.begin(),
            deadPrograms.end());
        for (const EnvTableSet *tables : envTableSets_) {
            const auto owner      = envTableSetOwners_.find(tables);
            const bool ownerDying = owner != envTableSetOwners_.end() &&
                                    deadProgramSet.contains(const_cast<Program *>(owner->second));
            if (!marked(tables) || ownerDying) {
                deadTableSets.push_back(tables);
            }
        }
        for (const EnvTable *table : envTables_) {
            if (!marked(table)) {
                deadTables.push_back(table);
            }
        }
        // A reading of the collector, not a part of every profile run's stderr: the line is
        // printed only when the run asks for it (`std::profile live_version_holders=true`), which
        // is the parameter's declared default (`src/stdlib/std.cml`). `kProfile` is the second,
        // independent condition -- a Release or Debug build has no such reading to print and
        // discards the block, so the flag stays in every build while only one build can act on it.
        if constexpr (camel::profile::kProfile) {
            if (camel::profile::liveVersionHolders()) {
                reportLiveVersionHolders();
            }
        }
        // Take every dead graph out of the manager's tables under this lock; the Store is told
        // and the destructor runs after the lock is given up (detachGraphLocked).
        for (auto *graph : deadGraphs) {
            detached.push_back(detachGraphLocked(graph));
        }
        mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
        if (!deadPrograms.empty()) {
            const std::unordered_set<Program *> dead(deadPrograms.begin(), deadPrograms.end());
            for (Program *program : deadPrograms) {
                if (program->factsVisible_) {
                    --factsPrograms_;
                }
            }
            std::erase_if(programs_, [&](Program *program) { return dead.contains(program); });
            for (Program *program : deadPrograms) {
                envTableSetOfProgram_.erase(program);
                envTableRootOfProgram_.erase(program);
            }
            // A freed program is no longer an answer to `programOf` or `forEachProgram`.
            std::erase_if(queryable_, [&](const Program *program) {
                return dead.contains(const_cast<Program *>(program));
            });
            // A freed program's holder entries stay in their rows until a lookup reads the row:
            // a row entry is dropped there when the program it names is no longer allocated, and
            // a row dies with the graph it is keyed by (detachGraphLocked). No sweep walks the
            // graphs of every program it frees.
        }
        for (const EnvTableSet *tables : deadTableSets) {
            envTableSets_.erase(tables);
            envTableSetOwners_.erase(tables);
        }
        for (const EnvTable *table : deadTables) {
            envTables_.erase(table);
            envTableOwners_.erase(table);
        }
    }
    // Everything this sweep found dead goes back to the graph space in one batch: the destructors
    // run here, in the same order as before, and the blocks are released together through
    // `freeRecordedBulk`, which sorts them by address and resumes its search where the previous
    // block ended. Releasing them one at a time (`freeEnvTable`, `freeDetachedGraph`, ...) walked
    // the free list from its head for every block, so a sweep paid the square of the blocks it
    // found dead. The lengths are the ones the space recorded at allocation (a block handed out
    // whole can be longer than the size the caller asked for), the same record `freeRecorded`
    // reads; the node chunks go with the graph that held their last reference, and the batch holds
    // their payloads on the same record.
    std::vector<void *> released;
    released.reserve(
        deadTableSets.size() + deadTables.size() + detached.size() + deadPrograms.size());
    for (const EnvTableSet *tables : deadTableSets) {
        if (tables != nullptr) {
            EnvTableSet *set = const_cast<EnvTableSet *>(tables);
            set->~EnvTableSet();
            released.push_back(set);
        }
    }
    for (const EnvTable *table : deadTables) {
        if (table != nullptr) {
            EnvTable *plain = const_cast<EnvTable *>(table);
            plain->~EnvTable();
            released.push_back(plain);
        }
    }
    for (const DetachedGraph &graph : detached) {
        GCGraph *plain = graph.graph;
        delete plain->debug_;
        for (gc_cnt_t c = 0; c < plain->nativePayload_.chunkCount; ++c) {
            GCNodeChunk *chunk = plain->nativePayload_.chunks[c];
            if (chunk != nullptr && chunk->shares.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                chunk->~GCNodeChunk();
                released.push_back(chunk);
            }
        }
        plain->~GCGraph();
        released.push_back(plain);
    }
    for (Program *program : deadPrograms) {
        program->~Program();
        released.push_back(program);
    }
    mm::graphSpace().freeRecordedBulk(released);
    {
        std::lock_guard lock(mutex_);
        mm::noteGraphSpaceCollection(
            programs_.size(),
            graphs_.size(),
            static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - started)
                                      .count()));
        noteSwept();
    }
}

GCGraphManager::~GCGraphManager() {
    std::vector<DetachedGraph> detached;
    std::vector<Program *> programs;
    std::vector<const EnvTableSet *> tableSets;
    std::vector<const EnvTable *> tables;
    {
        std::lock_guard lock(mutex_);
        // A watch that outlives the manager has no manager to leave.
        for (FreedGraphWatch *watch : watches_) {
            watch->manager_ = nullptr;
        }
        watches_.clear();
        queryable_.clear();
        graphHolders_.clear();
        const std::vector<GCGraph *> graphs(graphs_.begin(), graphs_.end());
        detached.reserve(graphs.size());
        for (auto *graph : graphs) {
            detached.push_back(detachGraphLocked(graph));
        }
        graphs_.clear();
        unbound_.clear();
        programs.assign(programs_.begin(), programs_.end());
        programs_.clear();
        tableSets.assign(envTableSets_.begin(), envTableSets_.end());
        tables.assign(envTables_.begin(), envTables_.end());
        envTableSets_.clear();
        envTables_.clear();
        envTableSetOwners_.clear();
        envTableOwners_.clear();
        envTableSetOfProgram_.clear();
        envTableRootOfProgram_.clear();
    }
    for (const DetachedGraph &graph : detached) {
        freeDetachedGraph(graph);
    }
    for (Program *program : programs) {
        freeProgram(program);
    }
    for (const EnvTableSet *set : tableSets) {
        freeEnvTableSet(set);
    }
    for (const EnvTable *table : tables) {
        freeEnvTable(table);
    }
}

void GCGraphManager::freeEnvTableSet(const EnvTableSet *tables) {
    if (tables == nullptr) {
        return;
    }
    EnvTableSet *set = const_cast<EnvTableSet *>(tables);
    set->~EnvTableSet();
    mm::graphSpace().freeRecorded(set);
}

void GCGraphManager::freeEnvTable(const EnvTable *table) {
    if (table == nullptr) {
        return;
    }
    EnvTable *plain = const_cast<EnvTable *>(table);
    plain->~EnvTable();
    mm::graphSpace().freeRecorded(plain);
}

} // namespace camel::runtime
