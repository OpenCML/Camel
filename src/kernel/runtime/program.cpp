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
#include "camel/runtime/freed_graph_watch.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_manager.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program_env_tables.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "closure_programs.h"
#include "runtime/graph_build.h" // GCGraphDebugRecord, which freeGraph deletes

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/mm.h"

#include "camel/core/build_mode.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/held_program.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/composite.h"
#include "camel/facts/facts.h"
#include "camel/profile/profile.h"
#include "camel/runtime/env_table.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>
#include <optional>
#include <string_view>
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
    // The rule is one place (`enclosingTableBy`): a commit's table rebuild asks it of the graphs
    // it delivers, so a table's links cover the names its graphs read there. The set records its
    // entry graphs' tables when it is built (`EnvTableSet::tableOwning`), so one level's table is
    // one lookup; the outer chain is walked only for a graph no entry names.
    const EnvTableSet *tables = envTables();
    if (tables == nullptr) {
        return nullptr;
    }
    return enclosingTableBy(
        rootTable(),
        root_ != nullptr ? root_->id() : kInvalidGraphId,
        graph,
        [&](const GCGraph *candidate) { return tables->tableOwning(candidate); },
        [&](GraphId id) { return static_cast<const GCGraph *>(this->graph(id)); },
        [](const GCGraph *current) { return current->outerGraphId(); });
}

const EnvTable *Program::declaredTable(camel::core::SymId name) const {
    if (name == camel::core::kEmptySym || envTables() == nullptr) {
        return nullptr;
    }
    const std::string_view module = envEntryKeyModule(camel::core::symbolText(name));
    return module.empty() ? nullptr : envTables()->table(module);
}

GCGraph *Program::calleeOfName(
    const EnvTable *table, camel::core::SymId name, const EnvTable **calleeTable) const {
    if (calleeTable != nullptr) {
        *calleeTable = nullptr;
    }
    if (name == camel::core::kEmptySym || table == nullptr) {
        return nullptr;
    }
    const EnvTable *owner = nullptr;
    const EnvEntry *entry = table->lookup(camel::core::symbolText(name), &owner);
    if (entry == nullptr) {
        return nullptr;
    }
    if (calleeTable != nullptr) {
        *calleeTable = owner;
    }
    return entry->graph;
}

std::vector<GCGraph *> Program::holders() const {
    std::vector<GCGraph *> holders;
    std::unordered_set<const GCGraph *> seen;
    const auto add = [&](GCGraph *graph) {
        if (graph != nullptr && seen.insert(graph).second) {
            holders.push_back(graph);
        }
    };
    add(root_);
    if (root_ != nullptr) {
        for (GCGraph *declared : subGraphs(*root_)) {
            add(declared);
        }
    }
    for (GCGraph *graph : byId_) {
        if (graph == nullptr) {
            continue;
        }
        if (graph->isImplBody() || graph->typeSpecializationRoot() != kInvalidGraphId) {
            add(graph);
        }
        for (GCGraph *entry : staticGraphRefs(*graph)) {
            add(entry);
        }
    }
    // A table entry names a graph the module declares or an instance of one of its templates.
    // A declaration is rooted here: the entry module's root lists its own declarations, and
    // another module's are rooted by the table that names them. An instance is not rooted --
    // it was made for a use, and a rewrite that removes the last use removes it -- so a graph
    // of this program reached through one is kept only while a holder reaches it. Only a graph
    // this program holds is added: a program of its own carries a copy of the set whose entries
    // may name the source program's graphs.
    if (const EnvTableSet *tables = envTables()) {
        for (const EnvTable *table : tables->all()) {
            if (table == nullptr) {
                continue;
            }
            for (const EnvEntry &entry : table->entries()) {
                if (entry.key.kind == EnvEntryKind::Plain && entry.graph != nullptr &&
                    contains(entry.graph)) {
                    add(entry.graph);
                }
            }
        }
    }
    return holders;
}

void ProgramEnvTables::setEnvTables(const EnvTableSet *tables, const EnvTable *rootTable) {
    // A definition library is finished and published before the entry program's tables exist;
    // its one table is attached when they do. Every other write to a published program is
    // refused, and a second table cannot replace the first.
    const EnvTableSet *current = program_->envTables();
    GUARD(
        !program_->queryable_ || current == nullptr || current == tables,
        "A published program's table can be attached once; it cannot be replaced.");
    GUARD(
        program_->manager_ != nullptr || tables == nullptr,
        "A program attaches its environment tables through the graph manager.");
    if (tables != nullptr) {
        // A table set belongs to one program: the manager records the program that attaches
        // it (a table names no program of its own), and a second program that needs the same
        // names builds a set of its own (`copyEnvTableSet`). Attaching one set to a second
        // program is an internal error.
        GUARD(
            program_->manager_ == nullptr ||
                program_->manager_->envTableSetOwner(tables) == nullptr ||
                program_->manager_->envTableSetOwner(tables) == program_,
            "An environment table set belongs to one program; it cannot be attached to a "
            "second one.");
        GUARD(
            rootTable == nullptr || tables->table(rootTable->moduleKey()) == rootTable,
            "A program's root table must be one of the tables of the set it attaches.");
    }
    // A program that is still being built attaches its tables before it becomes readable: the
    // attach is finished when it is published, and that is the moment the bindings its
    // readers answer from move (`GCGraphManager::publishLocked`). A program already readable
    // attaches a table once (`attachModuleTable`): its graphs' names resolve now.
    if (current != tables && program_->queryable_) {
        noteEnvironmentTablesChanged();
    }
    if (program_->manager_ != nullptr) {
        if (tables != nullptr) {
            program_->manager_->noteEnvTableSet(tables, rootTable, program_);
        } else {
            program_->manager_->forgetEnvTableAttachment(program_);
        }
    }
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

void ProgramGraphHold::pinHolder() const {
    if (program_->manager_ != nullptr) {
        program_->manager_->pin(program_);
    }
}

void ProgramGraphHold::unpinHolder() const {
    if (program_->manager_ != nullptr) {
        program_->manager_->unpin(program_);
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

void ProgramGraphHold::holdClosureOf(const Function &function) {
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
    camel::runtime::ProgramEnvTables(*program_).setEnvTables(tables, mappedRoot);
    for (const auto &[version, home] : reachable) {
        (void)home;
        if (version == nullptr) {
            continue;
        }
        // A closure holds the versions its walk actually reached: a call's reference names the
        // version it runs, and Program::calleeOf answers only for the graph the closure holds
        // under that id. An older version a whole-table entry mentions under the same id must not
        // replace the first one the walk reached from the function value.
        if (version != root && program_->graph(version->id()) != nullptr) {
            continue;
        }
        program_->bind(version->id(), version);
    }
    // The root's version wins under its own id: a whole-table closure can reach an older version
    // of the root's graph through a table entry (a function a commit made keeps the id of the
    // function it was opened on), and a reader of this closure must see the value's own graph.
    program_->bind(root->id(), root);
    program_->setRoot(root);
}

void ProgramEnvTables::adoptEnvironmentTables(const Program &other) {
    GUARD(!program_->queryable_, "A published program is read-only; its tables cannot be adopted.");
    const EnvTableSet *otherTables = other.envTables();
    if (otherTables == nullptr) {
        if (program_->manager_ != nullptr) {
            program_->manager_->forgetEnvTableAttachment(program_);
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

Program *ClosurePrograms::programFor(std::uint64_t envId) const {
    // The generation is read before and after the record: a publication between the two reads
    // (the version anchored another program, or a collection moved one and published the record
    // again) says this read may have taken a record the version has already left, so it reads
    // again. A record the reader accepts was current for the whole read, and a record is never
    // edited after it is published.
    for (;;) {
        const std::uint64_t before = generation_.load(std::memory_order_acquire);
        const Record *record       = record_.load(std::memory_order_acquire);
        const std::uint64_t after  = generation_.load(std::memory_order_acquire);
        if (before != after) {
            continue;
        }
        if (record == nullptr) {
            return nullptr;
        }
        const std::vector<Entry> &entries = record->entries;
        const auto found                  = std::lower_bound(
            entries.begin(),
            entries.end(),
            envId,
            [](const Entry &entry, std::uint64_t value) { return entry.envId < value; });
        if (found != entries.end() && found->envId == envId) {
            return found->program;
        }
        return nullptr;
    }
}

void ClosurePrograms::publishLocked() {
    auto next = std::make_unique<Record>();
    next->entries.reserve(anchors_.size());
    for (const Anchor &anchor : anchors_) {
        next->entries.push_back(Entry{anchor.envId, anchor.program});
    }
    std::sort(
        next->entries.begin(),
        next->entries.end(),
        [](const Entry &left, const Entry &right) { return left.envId < right.envId; });
    const Record *published = next.get();
    records_.push_back(std::move(next));
    // The record is stored before the generation moves: a reader that reads the new generation
    // finds the new record, and a reader that read the old generation and the new record on one
    // side of it retries.
    record_.store(published, std::memory_order_release);
    generation_.store(generation_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
}

void ClosurePrograms::addAnchor(
    std::uint64_t revision, std::uint64_t envId, Program *program, bool owner) {
    std::lock_guard lock(*mutex_);
    for (const Anchor &anchor : anchors_) {
        if (anchor.revision == revision && anchor.envId == envId) {
            GUARD(
                anchor.program == program,
                std::format(
                    "Internal error: the graph version keeps a closure program for environment "
                    "{} (revision {}), and anchoring another program for the same pair would "
                    "replace it",
                    envId,
                    revision));
            return;
        }
    }
    anchors_.push_back(Anchor{revision, envId, program, owner});
    publishLocked();
}

void ClosurePrograms::eachAnchor(const std::function<void(const Anchor &)> &visit) const {
    std::lock_guard lock(*mutex_);
    for (const Anchor &anchor : anchors_) {
        visit(anchor);
    }
}

void ClosurePrograms::trace(
    const camel::core::rtdata::Object::RefRelocator &relocate, const camel::core::type::Type *type,
    const GCGraph &graph) {
    std::lock_guard lock(*mutex_);
    bool moved = false;
    for (size_t i = 0; i < anchors_.size(); ++i) {
        Anchor &anchor = anchors_[i];
        if (anchor.program != nullptr &&
            mm::graphSpace().isAllocated(static_cast<Object *>(anchor.program))) {
            Program *relocated = static_cast<Program *>(relocate(
                static_cast<Object *>(anchor.program),
                nullptr,
                camel::core::rtdata::RefTraceInfo{
                    .owner     = const_cast<GCGraph *>(&graph),
                    .ownerType = type,
                    .slotType  = nullptr,
                    .ownerKind = "GCGraph",
                    .slotName  = "closureProgram",
                    .slotIndex = i,
                }));
            if (relocated != anchor.program) {
                anchor.program = relocated;
                moved          = true;
            }
        }
    }
    // A graph space that does not move its objects leaves the programs where they were, so the
    // record stays true; a trace that moved one publishes the record again over the moved
    // programs, and a reader that loaded the old record sees the new generation and reads the new
    // record.
    if (moved) {
        publishLocked();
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
        const auto found = graphs_.find(graph);
        if (found == graphs_.end()) {
            continue;
        }
        const ClosurePrograms *closures = found->second.get();
        closures->eachAnchor([this](const ClosurePrograms::Anchor &anchor) {
            if (!anchor.owner) {
                return;
            }
            const auto entry = programs_.find(PairKey{anchor.revision, anchor.envId});
            if (entry != programs_.end() && entry->second == anchor.program) {
                programs_.erase(entry);
            }
        });
        graphs_.erase(found);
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

Program *ClosureProgramCache::find(const GCGraph *graph, std::uint64_t envId) {
    // The version's published record is the whole answer for a pair the version already keeps: the
    // path a call through a function value takes each time it runs reads no lock and no hash. The
    // cache's lock and tables are for a pair the version has not kept yet, and are where the freed
    // versions are dropped.
    if (const ClosurePrograms *closures = graph->closurePrograms()) {
        if (Program *found = closures->programFor(envId)) {
            return found;
        }
    }
    std::lock_guard lock(mutex_);
    forgetFreedLocked();
    const PairKey key{graph->revision(), envId};
    const auto found = programs_.find(key);
    if (found == programs_.end()) {
        return nullptr;
    }
    // The graph version keeps the program alive from here on, as well as the version that
    // created the pair: a version that asks for a program another version built is one of the
    // versions the program's graphs answer for. Its anchor publishes the version's record, so the
    // next ask for the same pair is answered without the lock.
    ClosurePrograms *closures = bucketLocked(graph, true);
    closures->addAnchor(key.revision, key.envId, found->second, false);
    return found->second;
}

void ClosureProgramCache::add(const GCGraph *graph, std::uint64_t envId, Program *program) {
    std::lock_guard lock(mutex_);
    forgetFreedLocked();
    const PairKey key{graph->revision(), envId};
    ClosurePrograms *closures = bucketLocked(graph, true);
    closures->addAnchor(key.revision, key.envId, program, true);
    programs_[key] = program;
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
            "a closure program is determined by the graph version's content and the environment "
            "the value carries.",
            root->name(),
            toValue(root->id())));
    ClosureProgramCache &cache = context.closureProgramCache();
    const std::uint64_t envId  = table->envId();
    if (Program *found = cache.find(root, envId)) {
        return found;
    }
    // The pair has no closure program yet: root the value across the build (the collector may
    // move it), then build the one program for (this graph version, this environment). A second
    // caller for the same pair finds it above or under the fill lock and does not build another.
    camel::core::mm::RootHandle functionRoot(
        camel::core::mm::autoSpace(),
        function,
        nullptr,
        "camel.runtime.closure");
    std::lock_guard fill(cache.fillMutex());
    Function *current = functionRoot.getAs<Function>();
    if (Program *found = cache.find(current->graph(), envId)) {
        function = current;
        return found;
    }
    Program *closure = context.reserveClosureProgram();
    ProgramHold hold(context, closure);
    ProgramGraphHold(*closure).holdClosureOf(*current);
    // The closure program is finished and read-only, and it is not committed: a fact about one
    // of its graphs still resolves in it (facts-only visibility, not `programOf`).
    camel::core::context::ContextRuntimeFacts(context).noteFactsRuntimeProgram(closure);
    cache.add(current->graph(), envId, closure);
    function = current;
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
        ProgramEnvTables(*program).adoptEnvironmentTables(*base);
    }
    ProgramGraphHold(*program).makeSatellite();
    // The program is of this context, and says so: a draft's rewrite types its nodes through the
    // rules of the context that holds them.
    program->setContext(context.handle());
    for (auto *graph : graphs) {
        ProgramGraphHold(*program).bindOwn(graph->id(), graph);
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
    camel::core::context::ContextRuntimeFacts(context).publishRuntimeProgram(program);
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
    const Program *owner         = ProgramEnvTables(program).environmentTableOwner(table);
    const bool own = table != nullptr ? (owner != nullptr ? owner == &program : programHasVersion)
                                      : programHasVersion;
    return own;
}

void bindLoadedDeclarations(const Program &program, std::span<const GraphId> installed) {
    GCGraph *root = program.root();
    if (root == nullptr) {
        return;
    }
    const auto refs = root->refs();
    for (size_t i = 0; i < refs.size(); ++i) {
        // A declaration is a role-0 by-value entry of the root (`subGraphs`); a reference is by
        // name and holds no graph here. The entry names its graph by number, so a declaration
        // whose body the load installed at that number is the graph the program holds there now.
        if (root->isNamedRef(i) || root->refRoles(i) != 0) {
            continue;
        }
        GCGraph *target = refs[i];
        if (target == nullptr || !mm::graphSpace().isAllocated(target)) {
            continue;
        }
        const GraphId id = target->id();
        if (std::find(installed.begin(), installed.end(), id) == installed.end()) {
            continue;
        }
        GCGraph *version = program.graph(id);
        if (version != nullptr && version != target) {
            GCGraphBuildAccess::bindReference(root, i, version);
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

void ProgramGraphHold::abandonConstruction() {
    // Every graph the program held was built and is already in the manager's books, so the table
    // is all there is to give up: nothing reaches the graphs through the program from here on,
    // and the collector frees the ones nothing else holds. The encoder's own unbound memory was
    // never put in a table, and the encoder gives it back itself. This is a construction failure
    // of an unpublished program, so it is not in the manager's query list and no reader of
    // `programOf` can see the table it clears; the collector traces the program with the mutators
    // stopped, so no manager lock is needed here.
    GUARD(
        !program_->queryable_,
        "A published program is read-only; its construction cannot be abandoned.");
    program_->byId_.clear();
    program_->own_.clear();
    program_->count_ = 0;
    program_->root_  = nullptr;
    ++program_->version_;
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

std::uint64_t GCGraphManager::registerProgramLocked(const Program *program) {
    const std::uint64_t id = nextProgramId_++;
    programIdOf_[program]  = id;
    programById_[id]       = program;
    return id;
}

const Program *GCGraphManager::liveProgramLocked(std::uint64_t id) const {
    const auto found = programById_.find(id);
    return found != programById_.end() ? found->second : nullptr;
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
        // (`ProgramEnvTables::setEnvTables`); the manager records the program that attached it, and
        // that is the program the value was made in -- a closure program for the values made over
        // it, the program a pass runs on while the pass runs -- while a newer program that copied
        // the tables is only another holder of the graph. An owner that is a facts-visible program
        // and holds the graph answers; otherwise the graph-only answer below stands. A table can
        // outlive the program that attached it (a value is no longer a root of its program): the
        // row records the owner's registration number, and the manager answers with the program
        // only while it still keeps it, so a freed owner names none and the graph-only answer
        // stands.
        const auto recorded = envTableOwners_.find(valueTable);
        const Program *owner =
            recorded != envTableOwners_.end() ? liveProgramLocked(recorded->second) : nullptr;
        if (owner != nullptr && visible(owner) && owner->holds(graph)) {
            return owner;
        }
    }
    // The graph-only answer: the newest program that became readable while holding the graph
    // (`graphHolders_`, filled in `publishLocked` and `noteFactsProgram`). The row is ordered by
    // the moment a program became readable, so its last entry is the answer unless that program
    // has since been forgotten or freed; nothing walks the programs the manager keeps. A holder
    // entry records a registration number: a program the sweep freed has no number left to
    // resolve, so the read drops the entries that name no live program while the row is in hand.
    // A number is never handed out again, so such an entry can never answer, and a row that kept
    // it would only grow with the short-lived programs that held the graph and make every later
    // read walk them.
    const auto *runtime = dynamic_cast<const GCGraph *>(&graph);
    if (runtime == nullptr) {
        return nullptr;
    }
    const auto holders = graphHolders_.find(runtime);
    if (holders == graphHolders_.end()) {
        return nullptr;
    }
    std::erase_if(holders->second, [this](std::uint64_t holder) {
        return liveProgramLocked(holder) == nullptr;
    });
    for (auto holder = holders->second.rbegin(); holder != holders->second.rend(); ++holder) {
        const Program *program = liveProgramLocked(*holder);
        if (program == nullptr || !visible(program) || !program->holds(graph)) {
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
    const auto id = programIdOf_.find(program);
    if (id == programIdOf_.end()) {
        return;
    }
    for (GCGraph *graph : program->graphs()) {
        if (graph == nullptr) {
            continue;
        }
        std::vector<std::uint64_t> &holders = graphHolders_[graph];
        // A program becomes readable once (publish and noteFactsProgram both index it); the row
        // is in the order programs became readable, so a repeat is the entry already at its end.
        if (holders.empty() || holders.back() != id->second) {
            holders.push_back(id->second);
        }
    }
}

void GCGraphManager::unindexHoldersLocked(const Program *program) {
    if (program == nullptr) {
        return;
    }
    const auto id = programIdOf_.find(program);
    if (id == programIdOf_.end()) {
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
        std::erase_if(row->second, [&](std::uint64_t holder) { return holder == id->second; });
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
        registerProgramLocked(program);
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
        registerProgramLocked(program);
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
        camel::core::context::ContextRuntimeFacts(*context_).pinRuntimeProgram(program_);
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
            camel::core::context::ContextRuntimeFacts(*context_).unpinRuntimeProgram(program_);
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
    const auto id               = programIdOf_.find(program);
    const std::uint64_t ownerId = id != programIdOf_.end() ? id->second : 0;
    envTableSets_.insert(tables);
    envTableSetOwners_[tables]     = ownerId;
    envTableSetOfProgram_[program] = tables;
    if (rootTable != nullptr) {
        envTableRootOfProgram_[program] = rootTable;
    } else {
        envTableRootOfProgram_.erase(program);
    }
    for (const EnvTable *table : tables->all()) {
        if (table != nullptr) {
            envTables_.insert(table);
            envTableOwners_[table] = ownerId;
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
    return owner != envTableSetOwners_.end() ? liveProgramLocked(owner->second) : nullptr;
}

const Program *GCGraphManager::programOfEnvTable(const EnvTable *table) const {
    if (table == nullptr) {
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const auto owner = envTableOwners_.find(table);
    return owner != envTableOwners_.end() ? liveProgramLocked(owner->second) : nullptr;
}

const Program *ProgramEnvTables::environmentTableOwner(const EnvTable *table) const {
    return program_->manager_ != nullptr ? program_->manager_->programOfEnvTable(table) : nullptr;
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
        std::unordered_set<std::uint64_t> deadProgramIds;
        for (Program *program : deadPrograms) {
            if (const auto id = programIdOf_.find(program); id != programIdOf_.end()) {
                deadProgramIds.insert(id->second);
            }
        }
        for (const EnvTableSet *tables : envTableSets_) {
            const auto owner      = envTableSetOwners_.find(tables);
            const bool ownerDying =
                owner != envTableSetOwners_.end() && deadProgramIds.contains(owner->second);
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
                // A freed program's registration number leaves the manager here. Rows that record
                // the number -- the environment-table owner rows and the holder rows -- keep it,
                // and a lookup through it finds no program: a number is never handed out again, so
                // an old row never answers with the object that later sits at the old address.
                // `envTableSetOfProgram_` and `envTableRootOfProgram_` are keyed by the program's
                // address and are erased here with it.
                const auto id = programIdOf_.find(program);
                if (id != programIdOf_.end()) {
                    programById_.erase(id->second);
                    programIdOf_.erase(id);
                }
                envTableSetOfProgram_.erase(program);
                envTableRootOfProgram_.erase(program);
            }
            // A freed program is no longer an answer to `programOf` or `forEachProgram`.
            std::erase_if(queryable_, [&](const Program *program) {
                return dead.contains(const_cast<Program *>(program));
            });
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
        programIdOf_.clear();
        programById_.clear();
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

Program &Program::operator=(const Program &other) {
    GUARD(!queryable_ && !factsVisible_, "A finished program is read-only; it cannot be assigned.");
    // An assigned program is a draft (a working table, a satellite, a commit's whole-program
    // copy): it is not in the manager's query list, and only the thread that builds it writes
    // this table. A reader of `programOf` reaches only published programs, which are immutable;
    // the collector's own trace is taken by the graph space with the mutators stopped. So the
    // manager's lock is not what makes this write safe.
    byId_            = other.byId_;
    own_             = other.own_;
    satellite_       = other.satellite_;
    version_         = other.version_ + 1;
    count_           = other.count_;
    root_            = other.root_;
    specializations_ = other.specializations_;
    context_         = other.context_;
    // The tables belong to the load that made the other program; an assigned copy is a
    // different program and attaches its own when (if) it is loaded.
    if (manager_ != nullptr) {
        manager_->forgetEnvTableAttachment(this);
    }
    // A copy is a new program and made nothing itself: the commit that produces one records
    // that it recorded made graphs (`recordMadeCommit`). Carrying the source's record would
    // let a work table or a satellite claim graphs it did not make. What the graphs
    // themselves carry (`GCGraph::madeByPass`) is the graph value's own and stays with
    // them.
    madeRecorded_ = false;
    if (manager_ != nullptr) {
        noteAll();
    }
    return *this;
}

const EnvTable *Program::rootTable() const {
    return manager_ != nullptr ? manager_->envTableRootOf(this) : nullptr;
}

const EnvTable *Program::valueTable(const GCGraph *graph) const {
    if (const EnvTable *table = enclosingTable(graph)) {
        return table;
    }
    return rootTable();
}

std::vector<GCGraph *> Program::resolve(std::span<const GraphId> ids) const {
    std::vector<GCGraph *> graphs;
    graphs.reserve(ids.size());
    for (GraphId id : ids) {
        if (GCGraph *found = this->graph(id)) {
            graphs.push_back(found);
        }
    }
    return graphs;
}

std::vector<GCGraph *> Program::dependencies(const GCGraph &graph) const {
    std::vector<GCGraph *> resolved = graph.dependencies();
    const GCGraph *held             = dynamic_cast<const GCGraph *>(&graph);
    const EnvTable *table           = enclosingTable(held);
    const auto names                = graph.refNames();
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i] == camel::core::kEmptySym || (graph.refRoles(i) & kGraphRefCallee) == 0) {
            continue;
        }
        GCGraph *callee = calleeOfName(table, names[i]);
        if (callee != nullptr &&
            std::find(resolved.begin(), resolved.end(), callee) == resolved.end()) {
            resolved.push_back(callee);
        }
    }
    if (!graph.hasNodePayload()) {
        return resolved;
    }
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        if (graph.calleeNameOf(it.ref()) == camel::core::kEmptySym) {
            continue;
        }
        GCGraph *callee = calleeOf(table, graph, it.ref());
        if (callee != nullptr &&
            std::find(resolved.begin(), resolved.end(), callee) == resolved.end()) {
            resolved.push_back(callee);
        }
    }
    return resolved;
}

std::vector<GCGraph *> Program::subGraphs(const GCGraph &graph) const {
    return graph.refsWithRole(0);
}

std::vector<GCGraph *> Program::staticGraphRefs(const GCGraph &graph) const {
    std::vector<GCGraph *> refs = graph.staticGraphRefs();
    // A function value written by name holds its graph through a by-name static reference
    // entry: the graph is the one the key resolves to in this program's tables, the same
    // answer a by-name direct call gets.
    const auto names = graph.refNames();
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i] == camel::core::kEmptySym || (graph.refRoles(i) & kGraphRefStatic) == 0) {
            continue;
        }
        GCGraph *target =
            calleeOfName(enclosingTable(dynamic_cast<const GCGraph *>(&graph)), names[i]);
        if (target != nullptr && std::find(refs.begin(), refs.end(), target) == refs.end()) {
            refs.push_back(target);
        }
    }
    return refs;
}

std::vector<GCGraph *> Program::ruleGraphs(const GCGraph &graph) const {
    std::vector<GCGraph *> rules;
    const auto names = graph.refNames();
    for (size_t i = 0; i < graph.refs().size(); ++i) {
        if ((graph.refRoles(i) & kGraphRefRule) == 0) {
            continue;
        }
        GCGraph *target = graph.refs()[i];
        if (names[i] != camel::core::kEmptySym) {
            target = calleeOfName(enclosingTable(dynamic_cast<const GCGraph *>(&graph)), names[i]);
        }
        if (target != nullptr && std::find(rules.begin(), rules.end(), target) == rules.end()) {
            rules.push_back(target);
        }
    }
    return rules;
}

std::vector<GCGraph *> Program::reachableFrom(std::span<GCGraph *> roots, bool followRules) const {
    std::vector<GCGraph *> graphs;
    std::unordered_set<const GCGraph *> seen;
    std::vector<GCGraph *> worklist(roots.begin(), roots.end());
    while (!worklist.empty()) {
        GCGraph *graph = worklist.back();
        worklist.pop_back();
        if (graph == nullptr || !seen.insert(graph).second) {
            continue;
        }
        graphs.push_back(graph);
        for (const GraphEdge &edge :
             graphEdges(this, *graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
            if (!followRules &&
                (edge.target->ruleSide() != GraphRuleSide::None ||
                 ((edge.roles & kGraphRefRule) != 0 && (edge.roles & ~kGraphRefRule) == 0))) {
                continue;
            }
            worklist.push_back(edge.target);
        }
        if (followRules) {
            for (const GraphEdge &edge : graphEdges(this, *graph, {kEdgeStatic, kEdgeRule})) {
                if ((edge.roles & kGraphRefRule) != 0) {
                    worklist.push_back(edge.target);
                }
            }
        }
        for (const GraphEdge &edge : graphEdges(this, *graph, {kEdgeCall, kEdgeCallValue})) {
            worklist.push_back(edge.target);
        }
    }
    return graphs;
}

std::vector<GCGraph *> ProgramGraphHold::heldGraphs(GCGraph *root) const {
    if (root == nullptr) {
        return {};
    }
    const std::span<GCGraph *> roots(&root, 1);
    return program_->reachableFrom(roots);
}

std::vector<GCGraph *> ProgramGraphHold::keptGraphs() const {
    std::vector<GCGraph *> roots = program_->holders();
    return program_->reachableFrom(roots);
}

std::vector<GCGraph *> Program::graphs() const {
    std::vector<GCGraph *> graphs;
    graphs.reserve(count_);
    for (GCGraph *graph : byId_) {
        if (graph != nullptr) {
            graphs.push_back(graph);
        }
    }
    return graphs;
}

std::vector<GCGraph *> Program::implBodies() const {
    std::vector<GCGraph *> bodies;
    for (GCGraph *graph : byId_) {
        if (graph != nullptr && graph->isImplBody()) {
            bodies.push_back(graph);
        }
    }
    return bodies;
}

bool Program::owns(GraphId id) const {
    if (!isValid(id)) {
        return false;
    }
    if (!satellite_) {
        return graph(id) != nullptr;
    }
    const size_t index = toValue(id);
    return index < own_.size() && own_[index] != 0;
}

void ProgramGraphHold::bindOwn(GraphId id, GCGraph *graph) {
    program_->satellite_ = true;
    program_->bind(id, graph);
    program_->markOwn(id, Program::kOwnAddedHere);
    if (graph != nullptr) {
        graph->recordMadeByPass();
    }
}

void ProgramGraphHold::bindTaken(GraphId id, GCGraph *graph, bool made) {
    program_->bind(id, graph);
    if (program_->satellite_) {
        program_->markOwn(id, Program::kOwnTakenIn);
    }
    if (made && graph != nullptr) {
        graph->recordMadeByPass();
    }
}

void ProgramGraphHold::bindTakenIfMissing(GCGraph *graph, bool made) {
    if (graph == nullptr || program_->holdsId(graph->id())) {
        return;
    }
    bindTaken(graph->id(), graph, made);
}

GCGraph *ProgramGraphHold::bindIfMissing(GCGraph *graph, bool *bound) {
    if (bound != nullptr) {
        *bound = false;
    }
    if (graph == nullptr) {
        return nullptr;
    }
    if (GCGraph *held = program_->graph(graph->id())) {
        return held;
    }
    program_->bind(graph->id(), graph);
    if (bound != nullptr) {
        *bound = true;
    }
    return graph;
}

void ProgramGraphHold::makeSatellite() {
    GUARD(!program_->queryable_, "A published program is read-only; it cannot become a satellite.");
    program_->satellite_ = true;
}

void Program::bind(GraphId id, GCGraph *graph) {
    GUARD(
        isValid(id),
        "A graph was bound under GraphId::Invalid (0); a bind needs an allocated graph id.");
    GUARD(!queryable_, "A published program is read-only; a graph cannot be bound into it.");
    if (manager_ != nullptr && graph != nullptr) {
        note(graph, id);
    }
    // This program is a draft: the manager registers it with the collector at `reserve`, but
    // only `publish`, once the tables, graphs and root are complete, makes it an answer to
    // `programOf`. A published program is immutable and a reader that finds it through
    // `programOf` reads its table without another writer; a draft is written only by the thread
    // that builds it, and the collector traces it with the mutators stopped. So no manager
    // lock is taken around this write. The note above must still come first: telling the facts
    // store about a graph takes that store's lock and may wait on a facts reader.
    ++version_;
    const size_t index = toValue(id);
    if (index >= byId_.size()) {
        byId_.resize(index + 1, nullptr);
    }
    GCGraph *old = byId_[index];
    if (old == nullptr && graph != nullptr) {
        ++count_;
    } else if (old != nullptr && graph == nullptr) {
        --count_;
    }
    byId_[index] = graph;
}

void Program::setRoot(GCGraph *root) {
    GUARD(!queryable_, "A published program is read-only; its root cannot be set.");
    root_ = root;
}

bool ProgramGraphHold::hasMadeRecord() const { return program_->madeRecorded_; }

void ProgramGraphHold::recordMadeCommit() {
    GUARD(
        !program_->queryable_,
        "A published program is read-only; its made record cannot be set.");
    program_->madeRecorded_ = true;
}

void Program::setContext(const std::shared_ptr<camel::core::context::Context> &context) {
    GUARD(!queryable_, "A published program is read-only; its context cannot be set.");
    context_ = context;
}

const EnvTableSet *Program::envTables() const {
    return manager_ != nullptr ? manager_->envTableSetOf(this) : nullptr;
}

const std::unordered_map<GraphId, std::string> &ProgramEnvTables::graphTableModules() const {
    return program_->graphTableModules_;
}

void ProgramEnvTables::recordGraphTableModule(GraphId graph, std::string module) {
    if (!module.empty()) {
        program_->graphTableModules_[graph] = std::move(module);
    }
}

const GCGraph *Program::heldGraph(const GCGraph &graph) const {
    if (!isValid(graph.id())) {
        return nullptr;
    }
    const size_t index = toValue(graph.id());
    return index < byId_.size() && byId_[index] == &graph ? &graph : nullptr;
}

void Program::markOwn(GraphId id, uint8_t how) {
    const size_t index = toValue(id);
    if (index >= own_.size()) {
        own_.resize(index + 1, 0);
    }
    own_[index] = how;
}

} // namespace camel::runtime

// The three things a heap value does with a program it holds by a raw pointer; the declarations
// are in the core layer's `held_program.h`, which says why.
namespace camel::core::rtdata {

void pinHeldProgram(const camel::runtime::Program *program) noexcept {
    if (program != nullptr) {
        camel::runtime::ProgramGraphHold(*program).pinHolder();
    }
}

void unpinHeldProgram(const camel::runtime::Program *program) noexcept {
    if (program != nullptr) {
        camel::runtime::ProgramGraphHold(*program).unpinHolder();
    }
}

const camel::runtime::Program *traceHeldProgram(
    const camel::runtime::Program *program, const Object::RefRelocator &relocate,
    RefTraceInfo info) {
    if (program == nullptr || !camel::core::mm::graphSpace().isAllocated(
                                  const_cast<camel::runtime::Program *>(program))) {
        return program;
    }
    // The program is a graph-space object like the graphs: the collector moves it the way it moves
    // any other object, through the slot that names it, and the slot is written back here.
    return static_cast<const camel::runtime::Program *>(relocate(
        static_cast<Object *>(const_cast<camel::runtime::Program *>(program)),
        nullptr,
        std::move(info)));
}

} // namespace camel::core::rtdata
