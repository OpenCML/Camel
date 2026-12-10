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
#include "runtime/graph_build.h" // GCGraphDebugRecord, which freeGraph deletes

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/func.h"
#include "camel/facts/facts.h"
#include "camel/profile/build_mode.h"
#include "camel/profile/profile.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <unordered_set>
#include <utility>

namespace camel::runtime {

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

void GCGraphManager::freeGraph(GCGraph *graph) {
    // Every cache keyed by this graph's address is told before the memory can be handed on.
    for (FreedGraphWatch *watch : watches_) {
        watch->noteFreed(graph);
    }
    // A graph-space block can be in the manager's books before it is a graph: an encoder binds
    // the memory a graph is built in, then builds it (graph_encode.cpp, a draft session), and a
    // run that ends while it builds -- the graph or the block space at its limit -- leaves the
    // blocks it had bound but not reached as memory with nothing built in it. The constructor is
    // what writes a graph's id (GCGraph::GCGraph), and no graph carries GraphId::Invalid, so a
    // block that names no graph is memory to give back, not an object to destruct: destructing it
    // dispatches through a vtable that was never written (a segmentation fault after the
    // out-of-memory diagnostic, which is the error the run was reporting).
    if (!isValid(graph->id())) {
        // A block that was never built has no destructor to announce its end, and the facts store
        // was told about it when it was bound (`noteGraph`): the announcement a built graph makes
        // in `~GCGraph` is made here for it, or the store keeps a record naming freed memory and
        // reads it when it goes (`Store::~Store`).
        // The identity it was bound under is what the store keyed its line by (`boundIds_`).
        const auto bound = boundIds_.find(graph);
        camel::facts::forgetGraph(graph, bound != boundIds_.end() ? toValue(bound->second) : 0);
        boundIds_.erase(graph);
        // The graph's storage was laid out for its nodes; the block records that size and the
        // release states it from there.
        mm::graphSpace().free(graph, mm::headerOf(graph)->objSize());
        return;
    }
    boundIds_.erase(graph);
    delete graph->debug_;
    graph->releaseNodeChunks();
    const size_t graphBytes = mm::headerOf(graph)->objSize();
    graph->~GCGraph();
    mm::graphSpace().free(graph, graphBytes);
}

void GCGraphManager::freeProgram(Program *program) {
    program->~Program();
    mm::graphSpace().free(program, sizeof(Program));
}

const Program *makeProgram(
    camel::core::context::Context &context, const Program *base, std::span<GCGraph *const> graphs) {
    Program *program = context.reserveProgram();
    if (base != nullptr) {
        *program = *base;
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
    return program;
}

void GCGraphManager::noteGraph(GCGraph *graph, GraphId id) {
    std::lock_guard lock(mutex_);
    boundIds_[graph] = id;
    graphs_.insert(graph);
    unbound_.erase(graph);
    mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    // The context's store is told about every graph it will be asked about, here rather than by
    // each reader: a graph belongs to the store of the context that made it (facts.h).
    if (factsStore_ != nullptr && graph != nullptr) {
        camel::facts::holdGraph(*factsStore_, *graph, toValue(id));
    }
}

void GCGraphManager::forget(GCGraph *graph, GraphId id) {
    std::lock_guard lock(mutex_);
    graphs_.erase(graph);
    unbound_.erase(graph);
    boundIds_.erase(graph);
    mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    // The graph leaves the books without being destructed, so its own announcement (~GCGraph)
    // never comes: it is made here.
    camel::facts::forgetGraph(graph, isValid(id) ? toValue(id) : 0);
}

void Program::abandonConstruction(std::span<GCGraph *const> unconstructed) {
    if (manager_ != nullptr) {
        for (auto *graph : unconstructed) {
            // The identity each block was bound under is the place the program holds it at: the
            // block itself is memory nothing was built in, and has no id to read.
            GraphId bound = kInvalidGraphId;
            for (size_t index = 0; index < byId_.size(); ++index) {
                if (byId_[index] == graph) {
                    bound = static_cast<GraphId>(index);
                    break;
                }
            }
            manager_->forget(graph, bound);
        }
    }
    byId_.clear();
    own_.clear();
    count_ = 0;
    root_  = nullptr;
    ++version_;
}

void GCGraphManager::noteUnbound(GCGraph *graph) {
    std::lock_guard lock(mutex_);
    graphs_.insert(graph);
    unbound_.insert(graph);
    mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    // A rewrite's encoded graph is read by the passes that follow before any program binds it, so
    // it is told to the store here, as a bound one is (see noteGraph).
    if (factsStore_ != nullptr && graph != nullptr) {
        camel::facts::holdGraph(*factsStore_, *graph, toValue(graph->id()));
    }
}

void GCGraphManager::release(GCGraph *graph) {
    std::lock_guard lock(mutex_);
    graphs_.erase(graph);
    unbound_.erase(graph);
    freeGraph(graph);
}

const Program *GCGraphManager::programOf(const camel::graph::Graph &graph) const {
    std::lock_guard lock(mutex_);
    for (auto program = programs_.rbegin(); program != programs_.rend(); ++program) {
        // The identity the caller names, not an id read off a representation: a value no program
        // here holds -- a draft, a graph of another context -- answers nullptr, which is the
        // answer "no program holds it" and not a program chosen by a number or an address.
        if ((*program)->holds(graph)) {
            return *program;
        }
    }
    return nullptr;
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
        // made by the pipeline is held until the pass is over (settle).
        if (running_ == 0) {
            provisional_.push_back(program);
            gcRoots_.push_back(program);
        }
    }
    // Outside the lock: the collector takes its own lock first and ours in the sweep.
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

void GCGraphManager::replaceRoot(const Program *program) {
    {
        mm::NoCollectionScope noCollection;
        std::lock_guard lock(mutex_);
        current_ = program;
        rebuildGcRoots();
    }
    collectIfGrown();
}

bool GCGraphManager::replaceRootIfCurrent(const Program *expected, const Program *program) {
    bool replaced = false;
    {
        mm::NoCollectionScope noCollection;
        std::lock_guard lock(mutex_);
        if (current_ == expected) {
            current_ = program;
            rebuildGcRoots();
            replaced = true;
        }
    }
    if (replaced) {
        collectIfGrown();
    }
    return replaced;
}

void GCGraphManager::adoptRoot(const Program *program) {
    {
        mm::NoCollectionScope noCollection;
        std::lock_guard lock(mutex_);
        current_ = program;
        rebuildGcRoots();
    }
    collectIfGrown();
}

const Program *GCGraphManager::root() const {
    std::lock_guard lock(mutex_);
    return current_;
}

void GCGraphManager::clear() {
    {
        mm::NoCollectionScope noCollection;
        std::lock_guard lock(mutex_);
        current_ = nullptr;
        unbound_.clear();
        rebuildGcRoots();
    }
    collect();
}

void GCGraphManager::trackDetached(const Program *program) {
    mm::NoCollectionScope noCollection;
    std::lock_guard lock(mutex_);
    if (program && std::find(detached_.begin(), detached_.end(), program) == detached_.end()) {
        detached_.push_back(program);
        rebuildGcRoots();
    }
}

void GCGraphManager::releaseDetached() {
    {
        mm::NoCollectionScope noCollection;
        std::lock_guard lock(mutex_);
        detached_.clear();
        rebuildGcRoots();
    }
    collectIfGrown();
}

void GCGraphManager::pin(const Program *program) {
    mm::NoCollectionScope noCollection;
    std::lock_guard lock(mutex_);
    // Counted: every pin is one name in `pinned_`, and unpin() drops one. A program two holders
    // root at once (a session's committed program, when it is the context's too) stays rooted
    // until both are done with it.
    if (program != nullptr) {
        pinned_.push_back(program);
        rebuildGcRoots();
    }
}

void GCGraphManager::unpin(const Program *program) {
    mm::NoCollectionScope noCollection;
    std::lock_guard lock(mutex_);
    if (auto it = std::find(pinned_.begin(), pinned_.end(), program); it != pinned_.end()) {
        pinned_.erase(it);
        rebuildGcRoots();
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
        mm::NoCollectionScope noCollection;
        std::lock_guard lock(mutex_);
        if (provisional_.empty() && keep == nullptr && unbound_.empty()) {
            return;
        }
        // `keep`, the program the pass handed on, is the one thing that must stay.
        provisional_.clear();
        if (keep != nullptr && keep != current_) {
            provisional_.push_back(keep);
        }
        // The graphs a rewrite encoded and its commit did not bind belong to the pass that made
        // them; from here they live only if a program holds them.
        unbound_.clear();
        rebuildGcRoots();
    }
    collectIfGrown();
}

void GCGraphManager::rootForRun(const Program *program) {
    mm::NoCollectionScope noCollection;
    std::lock_guard lock(mutex_);
    runRoots_.push_back(program);
    rebuildGcRoots();
}

void GCGraphManager::unrootForRun(const Program *program) {
    mm::NoCollectionScope noCollection;
    std::lock_guard lock(mutex_);
    if (auto it = std::find(runRoots_.begin(), runRoots_.end(), program); it != runRoots_.end()) {
        runRoots_.erase(it);
        rebuildGcRoots();
    }
}

void GCGraphManager::rebuildGcRoots() {
    gcRoots_.clear();
    const auto add = [&](const Program *program) {
        if (program != nullptr) {
            gcRoots_.push_back(const_cast<Program *>(program));
        }
    };
    add(current_);
    for (const auto *list : {&detached_, &pinned_, &provisional_, &runRoots_}) {
        for (const Program *program : *list) {
            add(program);
        }
    }
}

namespace {

/// The function values among the static values of `graph`, with the Programs they name.
void functionsInStatics(GCGraph *graph, std::vector<::Function *> &found) {
    std::unordered_set<Object *> visited;
    std::vector<std::pair<Object *, const camel::core::type::Type *>> stack;
    const Object::RefRelocator relocate = [&](Object *ref,
                                              const camel::core::type::Type *refType,
                                              const RefTraceInfo &info) -> Object * {
        if (ref == nullptr) {
            return ref;
        }
        if (info.slotName == "program") {
            found.push_back(const_cast<::Function *>(static_cast<const ::Function *>(info.owner)));
            return ref;
        }
        if (info.slotName == "graph" || mm::graphSpace().contains(ref) ||
            mm::permSpace().contains(ref)) {
            return ref;
        }
        if (visited.insert(ref).second) {
            stack.emplace_back(ref, refType);
        }
        return ref;
    };
    graph->updateRefs(relocate, nullptr);
    while (!stack.empty()) {
        const auto [object, type] = stack.back();
        stack.pop_back();
        object->updateRefs(relocate, type);
    }
}

} // namespace

void retargetFunctions(GCGraph *graph, const Program &to) {
    std::vector<::Function *> functions;
    functionsInStatics(graph, functions);
    for (::Function *function : functions) {
        if (function->program() != &to && to.graph(function->graphId()) != nullptr &&
            to.graph(function->graphId()) == function->graph()) {
            function->rebind(&to, function->graphId());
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
        return reinterpret_cast<const mm::ObjectHeader *>(object)[-1].marked();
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
    const std::vector<const Program *> current = {current_};
    std::unordered_set<const GCGraph *> rooted;
    const auto line = [&](const char *name, const std::vector<const Program *> &list) {
        const auto graphs = graphsOf(list);
        std::cerr << " " << name << "_programs=" << list.size() << " " << name
                  << "_graphs=" << graphs.size();
        rooted.insert(graphs.begin(), graphs.end());
    };
    std::cerr << "[camel] live-version-holders:";
    line("current", current);
    line("detached", detached_);
    line("pinned", pinned_);
    line("provisional", provisional_);
    line("run", runRoots_);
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
    std::unordered_set<const Program *> rootedPrograms;
    for (const auto *list : {&current, &detached_, &pinned_, &provisional_, &runRoots_}) {
        rootedPrograms.insert(list->begin(), list->end());
    }
    for (const Program *program : programs_) {
        if (marked(program) && !rootedPrograms.contains(program)) {
            ++markedProgramsOutsideRoots;
        }
    }
    std::cerr << " rooted_graphs=" << rooted.size() << " marked_graphs=" << markedGraphs
              << " marked_graphs_outside_roots=" << heldByHeapOnly
              << " marked_programs_outside_roots=" << markedProgramsOutsideRoots
              << " programs=" << programs_.size() << "\n";
}

void GCGraphManager::sweepMarked() {
    const auto started = std::chrono::steady_clock::now();
    std::lock_guard lock(mutex_);
    const auto marked = [](const void *object) {
        return reinterpret_cast<const mm::ObjectHeader *>(object)[-1].marked();
    };
    struct Swept {
        GCGraphManager &manager;
        ~Swept() { manager.noteSwept(); }
    } swept{*this};
    std::vector<Program *> deadPrograms;
    for (Program *program : programs_) {
        if (!marked(program)) {
            deadPrograms.push_back(program);
        }
    }
    std::vector<GCGraph *> deadGraphs;
    for (auto *graph : graphs_) {
        // A graph a rewrite encoded and no program bound yet is only reachable from the session
        // that encoded it: it is freed once that pass is over (settle).
        if (unbound_.contains(graph)) {
            continue;
        }
        if (!marked(graph)) {
            deadGraphs.push_back(graph);
        }
    }
    // A reading of the collector, not a part of every profile run's stderr: the line is printed
    // only when the run asks for it (`std::profile live_version_holders=true`), which is the
    // parameter's declared default (`src/stdlib/std.cml`). `kProfile` is the second, independent
    // condition -- a Release or Debug build has no such reading to print and discards the block, so
    // the flag stays in every build while only one build can act on it.
    if constexpr (camel::profile::kProfile) {
        if (camel::profile::liveVersionHolders()) {
            reportLiveVersionHolders();
        }
    }
    freeDead(deadPrograms, deadGraphs);
    mm::noteGraphSpaceCollection(
        programs_.size(),
        graphs_.size(),
        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                  std::chrono::steady_clock::now() - started)
                                  .count()));
}

void GCGraphManager::freeDead(
    const std::vector<Program *> &deadPrograms, const std::vector<GCGraph *> &deadGraphs) {
    for (auto *graph : deadGraphs) {
        graphs_.erase(graph);
        freeGraph(graph);
    }
    mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    if (!deadPrograms.empty()) {
        const std::unordered_set<Program *> dead(deadPrograms.begin(), deadPrograms.end());
        std::erase_if(programs_, [&](Program *program) { return dead.contains(program); });
        for (Program *program : deadPrograms) {
            freeProgram(program);
        }
    }
}

GCGraphManager::~GCGraphManager() {
    std::lock_guard lock(mutex_);
    // A watch that outlives the manager has no manager to leave.
    for (FreedGraphWatch *watch : watches_) {
        watch->manager_ = nullptr;
    }
    watches_.clear();
    gcRoots_.clear();
    for (auto *graph : graphs_) {
        freeGraph(graph);
    }
    graphs_.clear();
    for (Program *program : programs_) {
        freeProgram(program);
    }
    programs_.clear();
}

} // namespace camel::runtime
