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
#include <iostream>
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

GCGraphManager::DetachedGraph GCGraphManager::detachGraphLocked(GCGraph *graph) {
    // A graph leaves every table of the manager here, under mutex_, and is only destroyed after
    // the lock is given up: ~GCGraph tells the facts store (Store::graphGone), and a reader that
    // holds the store's lock may call back into programOf, which takes mutex_. The store's lock
    // is therefore taken outside the manager's, the same rule noteGraph/forget already follow.
    for (FreedGraphWatch *watch : watches_) {
        watch->noteFreed(graph);
    }
    graphs_.erase(graph);
    unbound_.erase(graph);
    DetachedGraph detached{graph, kInvalidGraphId, false};
    const auto bound = boundIds_.find(graph);
    if (bound != boundIds_.end()) {
        detached.bound = bound->second;
        boundIds_.erase(bound);
    }
    // A graph-space block can be in the manager's books before it is a graph: an encoder binds
    // the memory a graph is built in, then builds it (graph_encode.cpp, a draft session), and a
    // run that ends while it builds -- the graph or the block space at its limit -- leaves the
    // blocks it had bound but not reached as memory with nothing built in it. The constructor is
    // what writes a graph's id (GCGraph::GCGraph), and no graph carries GraphId::Invalid, so a
    // block that names no graph is memory to give back, not an object to destruct: destructing it
    // dispatches through a vtable that was never written (a segmentation fault after the
    // out-of-memory diagnostic, which is the error the run was reporting).
    detached.built = isValid(graph->id());
    return detached;
}

void GCGraphManager::freeDetachedGraph(DetachedGraph detached) {
    GCGraph *graph = detached.graph;
    if (!detached.built) {
        // A block that was never built has no destructor to announce its end, and the facts store
        // was told about it when it was bound (`noteGraph`): the announcement a built graph makes
        // in `~GCGraph` is made here for it, or the store keeps a record naming freed memory and
        // reads it when it goes (`Store::~Store`).
        // The identity it was bound under is what the store keyed its line by (`boundIds_`).
        camel::facts::forgetGraph(graph, isValid(detached.bound) ? toValue(detached.bound) : 0);
        // The graph's storage was laid out for its nodes; the space recorded the length it handed
        // out, and there is nothing at the payload to read it from.
        mm::graphSpace().freeRecorded(graph);
        return;
    }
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
    return program;
}

namespace {

/// Rebinds the function values `slot` holds, and the ones they capture, to the graphs `program`
/// holds. `visited` keeps a value read once: a closure can reach itself and a constant can be
/// shared by two slots.
void rebindFunctionValuesInSlot(
    Program &program, camel::core::type::Type *type, slot_t slot,
    std::unordered_set<const camel::core::rtdata::Object *> &visited) {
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
        if (named.graph != nullptr && named.program == &program) {
            if (GCGraph *version = program.graph(named.id); version != nullptr) {
                // The value holds the table of the version it names: a load that attached the
                // tables after the values were made binds them here, and a commit that encoded a
                // new version binds the fresh values to the new version's table.
                function->rebind(&program, version, program.tableForGraph(version));
            }
        }
        ::Tuple *closure                   = function->tuple();
        const type::TupleType *closureType = function->closureType();
        for (size_t i = 0; closure != nullptr && closureType != nullptr &&
                           i < closureType->size() && i < closure->size();
             ++i) {
            rebindFunctionValuesInSlot(
                program,
                closureType->typeAt(i),
                closure->get<slot_t>(i),
                visited);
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
                visited);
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
                visited);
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
            rebindFunctionValuesInSlot(program, structType->typeAt(i), st->get<slot_t>(i), visited);
        }
        return;
    }
    default:
        if (const auto *coll = type::asCollectionType(type)) {
            rtdata::table::forEachSlot(
                rtdata::fromSlot<rtdata::Table *>(slot),
                coll,
                [&](slot_t inner, type::Type *innerType) {
                    rebindFunctionValuesInSlot(program, innerType, inner, visited);
                });
        }
        return;
    }
}

} // namespace

void rebindProgramFunctionValues(Program &program, std::span<GCGraph *const> graphs) {
    std::unordered_set<const camel::core::rtdata::Object *> visited;
    for (GCGraph *graph : graphs) {
        if (graph == nullptr) {
            continue;
        }
        const camel::core::type::TupleType *staticType = graph->staticDataType();
        const auto slots                               = graph->staticSlots();
        if (staticType == nullptr) {
            continue;
        }
        // Slot 0 is the reserved place and is never read.
        for (size_t i = 1; i < slots.size() && i < staticType->size(); ++i) {
            rebindFunctionValuesInSlot(program, staticType->typeAt(i), slots[i], visited);
        }
    }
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
        boundIds_[graph] = id;
        graphs_.insert(graph);
        unbound_.erase(graph);
        mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    }
    // The context's store is told about every graph it will be asked about, here rather than by
    // each reader: a graph belongs to the store of the context that made it (facts.h). A block a
    // commit bound before the graph was built in it (`Program::bindBlock`) is booked like a graph
    // but is none yet: the store is told its identity by `Program::noteBuilt`, once the encoder
    // has built the graph, and not here -- a store told an identity of a block would put the block
    // on the identity's line of versions and could hand a dying version's facts to it. The
    // store's own lock is taken outside the manager's: a reader holding the store may ask this
    // manager which program holds a graph (`programOf`), and taking the two in the other order
    // here would deadlock with it.
    if (factsStore_ != nullptr && graph != nullptr && !isGraphBlock(graph)) {
        camel::facts::holdGraph(*factsStore_, *graph, toValue(id));
    }
}

void GCGraphManager::forget(GCGraph *graph, GraphId id) {
    {
        std::lock_guard lock(mutex_);
        graphs_.erase(graph);
        unbound_.erase(graph);
        boundIds_.erase(graph);
        mm::noteGraphVersionCount(graphs_.size() - unbound_.size());
    }
    // The graph leaves the books without being destructed, so its own announcement (~GCGraph)
    // never comes: it is made here, outside the manager's lock for the same reason as in
    // `noteGraph`.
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
        // made by the pipeline is held by the manager until the pass is over (settle).
        if (running_ == 0) {
            program->takeGraphHold();
            provisional_.push_back(program);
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

void GCGraphManager::adoptEntry(const Program *program) {
    {
        std::lock_guard lock(mutex_);
        // The new entry is held before the old one is let go: a collection between the two steps
        // would otherwise see neither rooted.
        if (entry_ != program) {
            if (program != nullptr) {
                program->takeGraphHold();
            }
            if (entry_ != nullptr) {
                entry_->returnGraphHold();
            }
            entry_ = program;
        }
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
        if (entry_ != nullptr) {
            entry_->returnGraphHold();
            entry_ = nullptr;
        }
        unbound_.clear();
    }
    collect();
}

void GCGraphManager::trackDetached(const Program *program) {
    std::lock_guard lock(mutex_);
    if (program && std::find(detached_.begin(), detached_.end(), program) == detached_.end()) {
        program->takeGraphHold();
        detached_.push_back(program);
    }
}

void GCGraphManager::releaseDetached() {
    {
        std::lock_guard lock(mutex_);
        for (const Program *program : detached_) {
            program->returnGraphHold();
        }
        detached_.clear();
    }
    collectIfGrown();
}

void GCGraphManager::pin(const Program *program) {
    // One graph hold on the program itself: no lock, no list, and no collection inhibited.
    if (program != nullptr) {
        program->takeGraphHold();
    }
}

void GCGraphManager::unpin(const Program *program) {
    if (program != nullptr) {
        program->returnGraphHold();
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
        // reservation the manager took is given back here. The graphs a rewrite encoded and its
        // commit did not bind belong to the pass that made them; from here they live only if a
        // program holds them.
        std::vector<const Program *> previous;
        previous.swap(provisional_);
        for (const Program *program : previous) {
            if (program != keep || keep == entry_) {
                program->returnGraphHold();
            }
        }
        if (keep != nullptr && keep != entry_) {
            if (std::find(previous.begin(), previous.end(), keep) == previous.end()) {
                keep->takeGraphHold();
            }
            provisional_.push_back(keep);
        }
        unbound_.clear();
    }
    collectIfGrown();
}

void GCGraphManager::rootForRun(const Program *program) {
    if (program != nullptr) {
        program->takeGraphHold();
    }
}

void GCGraphManager::unrootForRun(const Program *program) {
    if (program != nullptr) {
        program->returnGraphHold();
    }
}

namespace {

/// Whether a value of a static area escaped the pool it is a constant of: the pool holds one count
/// of it, so a count above one (in either of the two counted states: a shared value's count is
/// negative, and its magnitude is the number of holders) means a frame or another value holds one
/// too. A static constant (a compile-time value) is not counted at all and never escapes this way.
bool escapedThePool(const Object *object) {
    const int32_t count = object->count();
    return count > 1 || count < -1;
}

/// Roots the graphs the escaped constant function values `slot` holds name. A function value a
/// static area holds is a pool constant: it takes no graph hold of the program it names
/// (`Function::createConstant` is called at four places -- the two compile-time static slots of
/// graph_encode.cpp, which are static values of count zero, and the heap copies of
/// draft_session.cpp's `cloneStaticSlot` and draft group, count one), and in count mode nothing
/// else keeps that program while the holding graph's static area is not traced. One that escaped
/// the pool into a frame is held by a holder of its own (and its count says so), and a call
/// through it -- or a call through a function value it captures in its closure -- must still find
/// the graph it names after this collection. That is why its target is rooted here, from the
/// static areas of the graphs the manager owns: the value's own holding graph stays the constant's
/// keeper (a graph in a frame in use is a root), so the value is the pool's while its holder
/// lives, and what the pool cannot do is keep the graph named. A value can outlive the program and
/// the graph it names: a constant of a static area keeps naming them after the collector freed
/// them, and a target the value's own trace no longer sees as live is nothing to root. `escaped`
/// says a value above this one already escaped the pool; `seen`/`seenEscaped` keep a value read
/// once, a closure reaching itself and a constant in two slots among it -- a value already walked
/// as escaped is done, and one walked with no escape yet is walked again when an escaped path
/// reaches it.
void rootEscapedConstantFunctionTargets(
    const Object::RefRelocator &relocate, slot_t slot, camel::core::type::Type *type, bool escaped,
    std::unordered_set<const Object *> &seen, std::unordered_set<const Object *> &seenEscaped) {
    using namespace camel::core;
    if (type == nullptr || slot == NullSlot || !shouldTraverseStaticSlotType(type)) {
        return;
    }
    auto *object = rtdata::fromSlot<rtdata::Object *>(slot);
    if (object == nullptr) {
        return;
    }
    const bool isEscaped = escaped || escapedThePool(object);
    if (isEscaped) {
        if (!seenEscaped.insert(object).second) {
            return;
        }
    } else if (seenEscaped.contains(object) || !seen.insert(object).second) {
        return;
    }
    switch (type->code()) {
    case type::TypeCode::Function: {
        auto *function = rtdata::fromSlot<::Function *>(slot);
        if (function == nullptr) {
            return;
        }
        if (isEscaped) {
            const Program *program = function->program();
            GCGraph *graph         = function->graph();
            // A value can outlive the program and the graph it names: a constant of a static area
            // keeps naming a target the collector has already freed. The value's trace tests the
            // same liveness (`Function::updateRefs`), and a target that is gone is nothing to
            // root.
            const bool programLive =
                program != nullptr &&
                camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(program));
            if (programLive) {
                // A Program traces its graphs: naming the program keeps the graph the value
                // names and the rest of the program with it.
                relocate(
                    const_cast<Program *>(program),
                    nullptr,
                    RefTraceInfo{
                        .owner     = nullptr,
                        .ownerType = nullptr,
                        .slotType  = nullptr,
                        .ownerKind = "EscapedConstant",
                        .slotName  = "program",
                    });
            }
            // A graph the value names that the program does not carry (a graph a rewrite made
            // while the program runs) is reachable only through the value; a program graph is
            // already traced by its program, and re-tracing it is a no-op through its mark bit.
            if (graph != nullptr && camel::core::mm::graphSpace().isAllocated(graph)) {
                relocate(
                    static_cast<Object *>(graph),
                    nullptr,
                    RefTraceInfo{
                        .owner     = nullptr,
                        .ownerType = nullptr,
                        .slotType  = nullptr,
                        .ownerKind = "EscapedConstant",
                        .slotName  = "graph",
                    });
            }
        }
        // What the value captured reaches through its closure: a captured function value is a
        // constant of the same pool, and an escaped value keeps it reachable outside the pool too.
        ::Tuple *closure                   = function->tuple();
        const type::TupleType *closureType = function->closureType();
        for (size_t i = 0; closure != nullptr && closureType != nullptr &&
                           i < closureType->size() && i < closure->size();
             ++i) {
            rootEscapedConstantFunctionTargets(
                relocate,
                closure->get<slot_t>(i),
                closureType->typeAt(i),
                isEscaped,
                seen,
                seenEscaped);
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
            rootEscapedConstantFunctionTargets(
                relocate,
                tuple->get<slot_t>(i),
                tupleType->typeAt(i),
                isEscaped,
                seen,
                seenEscaped);
        }
        return;
    }
    case type::TypeCode::Array: {
        auto *array     = rtdata::fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<type::ArrayType *>(type);
        if (array == nullptr) {
            return;
        }
        // A compact array holds pure data (its elements are bytes, not references), so no function
        // value is inside it. It is left alone: its element read materialises an aggregate
        // element -- an allocation, and the collector cannot allocate while it marks. The trace
        // of an array is the same way (`Array::updateRefs` returns on a compact array).
        if (!array->isSlots()) {
            return;
        }
        for (size_t i = 0; i < array->numel(); ++i) {
            rootEscapedConstantFunctionTargets(
                relocate,
                array->get<slot_t>(i),
                arrayType->elemType(),
                isEscaped,
                seen,
                seenEscaped);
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
            rootEscapedConstantFunctionTargets(
                relocate,
                st->get<slot_t>(i),
                structType->typeAt(i),
                isEscaped,
                seen,
                seenEscaped);
        }
        return;
    }
    default:
        if (const auto *coll = type::asCollectionType(type)) {
            rtdata::table::forEachSlot(
                rtdata::fromSlot<rtdata::Table *>(slot),
                coll,
                [&](slot_t inner, type::Type *innerType) {
                    rootEscapedConstantFunctionTargets(
                        relocate,
                        inner,
                        innerType,
                        isEscaped,
                        seen,
                        seenEscaped);
                });
        }
        return;
    }
}

} // namespace

/// The static areas of the graphs the manager owns. Every graph the collector considers is
/// here: a graph a frame runs is one the manager noted when a program bound it or a rewrite
/// made it (`noteGraph`, `noteUnbound`). The pool constants of a graph whose program the
/// collection is about to free are read too: the value that escaped them is the one holding
/// the target.
void GCGraphManager::rootEscapedConstantFunctions(
    const camel::core::rtdata::Object::RefRelocator &relocate) const {
    std::unordered_set<const Object *> seen;
    std::unordered_set<const Object *> seenEscaped;
    for (GCGraph *graph : graphs_) {
        const camel::core::type::TupleType *staticType =
            graph != nullptr ? graph->staticDataType() : nullptr;
        if (staticType == nullptr || graph->staticArea() == nullptr) {
            continue;
        }
        const auto slots = graph->staticSlots();
        // Slot 0 is the reserved place and is never read.
        for (size_t i = 1; i < slots.size() && i < staticType->size(); ++i) {
            rootEscapedConstantFunctionTargets(
                relocate,
                slots[i],
                staticType->typeAt(i),
                false,
                seen,
                seenEscaped);
        }
    }
}

void GCGraphManager::markHeldPrograms(
    const camel::core::rtdata::Object::RefRelocator &relocate) const {
    std::lock_guard lock(mutex_);
    for (const Program *program : programs_) {
        if (program->graphHolds() > 0) {
            relocate(
                const_cast<Program *>(program),
                nullptr,
                rtdata::RefTraceInfo{
                    .owner     = nullptr,
                    .ownerType = nullptr,
                    .slotType  = nullptr,
                    .ownerKind = "GraphHold",
                    .slotName  = "program",
                });
        }
    }
    // The graphs a function value the static areas hold names are not reached by the hold
    // count: a pool constant takes no graph hold. An escaped one is a root of the graph it
    // names.
    rootEscapedConstantFunctions(relocate);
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
    // A program whose hold count is above zero and that none of the manager's own holds names is
    // rooted by its holders (a function value, a handle, an edit session): one count with no list.
    std::vector<const Program *> held;
    std::unordered_set<const Program *> listed;
    for (const auto *list : {&entry, &detached_, &provisional_}) {
        listed.insert(list->begin(), list->end());
    }
    for (const Program *program : programs_) {
        if (program->graphHolds() > 0 && !listed.contains(program)) {
            held.push_back(program);
        }
    }
    line("held", held);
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
              << " programs=" << programs_.size() << "\n";
}

void GCGraphManager::sweepMarked() {
    const auto started = std::chrono::steady_clock::now();
    const auto marked  = [](const void *object) {
        return reinterpret_cast<const rtdata::Object *>(object)->marked();
    };
    std::vector<DetachedGraph> detached;
    std::vector<Program *> deadPrograms;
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
            std::erase_if(programs_, [&](Program *program) { return dead.contains(program); });
        }
    }
    for (const DetachedGraph &graph : detached) {
        freeDetachedGraph(graph);
    }
    for (Program *program : deadPrograms) {
        freeProgram(program);
    }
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
    {
        std::lock_guard lock(mutex_);
        // A watch that outlives the manager has no manager to leave.
        for (FreedGraphWatch *watch : watches_) {
            watch->manager_ = nullptr;
        }
        watches_.clear();
        const std::vector<GCGraph *> graphs(graphs_.begin(), graphs_.end());
        detached.reserve(graphs.size());
        for (auto *graph : graphs) {
            detached.push_back(detachGraphLocked(graph));
        }
        graphs_.clear();
        unbound_.clear();
        boundIds_.clear();
        programs.assign(programs_.begin(), programs_.end());
        programs_.clear();
    }
    for (const DetachedGraph &graph : detached) {
        freeDetachedGraph(graph);
    }
    for (Program *program : programs) {
        freeProgram(program);
    }
}

} // namespace camel::runtime
