// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode hand-off of the parallel scheduler: the single image every graph of a run is
// compiled into (prepareBytecodeHandoff; "Bytecode hand-off" in taskflow.h), and the per-thread
// interpreters and chain pool that run it (TaskflowBytecodeHandoff, handoff.h).

#include "handoff.h"
#include "handed_over.h"

#include "camel/core/error/runtime.h"
#include "camel/core/global_config.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_propagation.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/observer.h"
#include "camel/execute/operator_call.h"
#include "camel/profile/build_mode.h"
#include "camel/profile/counters.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <format>
#include <iostream>
#include <limits>
#include <mutex>
#include <thread>

using camel::runtime::GCGraph;

namespace {

inline auto chainDataIndexOf(const GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    GUARD(node != nullptr, "Taskflow chain node lookup resolved to null.");
    return node->dataIndex;
}

// True once the thread has used a quarter of its native stack. A chain offered from here would
// run on another thread; the origin thread runs its own chain and, when the stack is this full,
// keeps the other chain for itself instead of stacking a helper's work on top of it.
bool nativeStackIsTight(const TaskflowGcGate::ThreadState &ts) {
    if (ts.stackLow == 0) {
        return false;
    }
    volatile char marker = 0;
    const uintptr_t here = reinterpret_cast<uintptr_t>(&marker);
    if (here <= ts.stackLow || here > ts.stackHigh) {
        return false;
    }
    return (ts.stackHigh - here) > (ts.stackHigh - ts.stackLow) / 4;
}

// The thread state a repetition range inherits from the activation it was split out of: the
// calls open below it, its fault domain and program, and that this is a round. Copied from the
// scheduler's own inheritance helpers without the scheduler's worker-reservation accounting.
struct EachInheritedDepth {
    EachInheritedDepth(
        TaskflowGcGate::ThreadState &thread, uint32_t depth, TaskflowFaultDomain *domain)
        : thread_(thread), savedDepth_(thread.callDepth), savedDomain_(thread.faultDomain),
          isolation_(domain ? domain->isolationDepth : 0) {
        thread.callDepth   = depth;
        thread.faultDomain = domain;
    }
    ~EachInheritedDepth() {
        thread_.callDepth   = savedDepth_;
        thread_.faultDomain = savedDomain_;
    }
    TaskflowGcGate::ThreadState &thread_;
    uint32_t savedDepth_;
    TaskflowFaultDomain *savedDomain_;
    camel::core::error::InheritedFaultIsolation isolation_;
};

struct EachInheritedProgram {
    EachInheritedProgram(
        TaskflowGcGate::ThreadState &thread, const camel::runtime::Program *program)
        : thread_(thread), saved_(thread.program) {
        thread.program = program;
    }
    ~EachInheritedProgram() { thread_.program = saved_; }
    TaskflowGcGate::ThreadState &thread_;
    const camel::runtime::Program *saved_;
};

struct EachInheritedRound {
    EachInheritedRound(TaskflowGcGate::ThreadState &thread, bool inRound)
        : thread_(thread), saved_(thread.inRound) {
        thread.inRound = inRound;
    }
    ~EachInheritedRound() { thread_.inRound = saved_; }
    TaskflowGcGate::ThreadState &thread_;
    bool saved_;
};

} // namespace

// ---------------------------------------------------------------------------------------------
// TaskflowBytecodeHandoff
// ---------------------------------------------------------------------------------------------

TaskflowBytecodeHandoff::TaskflowBytecodeHandoff(ctx::context_ptr_t context)
    : context_(std::move(context)) {}

// The interpreters go before the image they run (members are destroyed in reverse order).
TaskflowBytecodeHandoff::~TaskflowBytecodeHandoff() = default;

uint64_t TaskflowBytecodeHandoff::nextRunId() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

void TaskflowBytecodeHandoff::build(
    const camel::runtime::Program &program, std::span<GCGraph *const> graphs,
    bool allowRuntimeGraphs, bool emitWaits) {
    imageHasAtomic_ = false;
    for (GCGraph *graph : graphs) {
        if (graph == nullptr) {
            continue;
        }
        for (uint32_t region = 1; region < graph->regionCount(); ++region) {
            const camel::runtime::GCRegion *record = graph->region(region);
            if (record != nullptr && record->kind == camel::runtime::GCRegionKind::Atomic) {
                imageHasAtomic_ = true;
                break;
            }
        }
        if (imageHasAtomic_) {
            break;
        }
    }
    image_.build(context_, program, graphs, allowRuntimeGraphs, emitWaits);
}

TaskflowBytecodeHandoff::Interpreter &TaskflowBytecodeHandoff::interpreterOfThisThread() {
    struct Slot {
        uint64_t runId           = 0; // never a run: ids start at 1
        Interpreter *interpreter = nullptr;
    };
    thread_local Slot slot;
    if (slot.runId == runId_) [[likely]] {
        return *slot.interpreter;
    }
    // The thread's first hosted call of this run. Constructing the interpreter registers its
    // frame pool with the allocator (under the allocator's own lock); the pool is empty until
    // the caller takes a frame from it.
    auto owned = std::make_unique<Interpreter>(context_, image_);
    slot       = {runId_, owned.get()};
    std::lock_guard lock(interpretersMutex_);
    interpreters_.push_back(std::move(owned));
    return *slot.interpreter;
}

void TaskflowBytecodeHandoff::pollSafepoint(void *host, std::string_view reason) {
    // What evalGraph does at a graph boundary, and then back into the region: the interpreter
    // goes on reading frames as soon as this returns.
    auto &region = *static_cast<TaskflowGcRegion *>(host);
    region.safepoint(reason);
    region.enter();
}

void TaskflowBytecodeHandoff::runChainToken(void *raw) {
    auto *task = static_cast<ChainTask *>(raw);
    task->owner->runChain(*task);
}

void TaskflowBytecodeHandoff::runChain(ChainTask &task) {
    Interpreter &interpreter = interpreterOfThisThread();
    TaskflowGcRegion region;
    region.enter();
    ChainScope scope(*this, region, /*workerEntry=*/true, task.frame, task.chain);
    FastVmChainScope chains(scope.hook());
    EachScope eachScope(*this, region, &scope);
    FastVmSafepointScope safepoints({&pollSafepoint, &region});
    const camel::core::error::DescribedFaultScope describedFaults;
    // A fault boundary open on the thread that offered the chain is open here too (1.8): the
    // chain runs in the offering activation's fault domain.
    const camel::core::error::InheritedFaultIsolation isolation(task.faultDepth);
    try {
        interpreter.vm.callChainEntry(task.entryPc, task.frame, task.openCalls, eachScope.hook());
    } catch (...) {
        task.error = std::current_exception();
    }
}

void TaskflowBytecodeHandoff::markSharedValues(ctx::Frame &frame, uint32_t offeredChain) {
    const auto *graph = frame.runtimeGraph();
    if (graph == nullptr || frame.frameLayout() == nullptr) {
        return;
    }
    const camel::runtime::ExecPlan &plan              = camel::execute::planOf(frame);
    const camel::runtime::ExecPlan::ExecRegion *group = nullptr;
    uint32_t regionIndex                              = 0;
    uint32_t localChain                               = 0;
    for (uint32_t r = 0; r < plan.regions.size(); ++r) {
        const auto &candidate = plan.regions[r];
        if (offeredChain >= candidate.chainBegin &&
            offeredChain - candidate.chainBegin < candidate.chainCount) {
            group       = &candidate;
            regionIndex = r;
            localChain  = offeredChain - candidate.chainBegin;
            break;
        }
    }
    if (group == nullptr || group->chainCount < 2) {
        return;
    }
    // Which of the group's chains produces `value`, or -1 when no chain of the group does (a value
    // the group takes in from outside its chains, which is live before any chain is offered).
    const auto chainOfNode = [&](camel::runtime::gc_node_ref_t node) -> int64_t {
        if (node >= plan.topoIndexByRef.size()) {
            return -1;
        }
        const uint32_t produced = plan.topoIndexByRef[node];
        if (produced == camel::runtime::ExecPlan::kNotInPlan) {
            return -1;
        }
        for (uint32_t c = 0; c < group->chainCount; ++c) {
            const uint32_t begin = plan.regionChainStarts[group->chainBegin + c];
            const uint32_t end   = plan.regionChainStarts[group->chainBegin + c + 1];
            for (uint32_t k = begin; k < end; ++k) {
                const uint32_t itemIndex =
                    plan.regionItems[group->itemBegin + plan.regionChains[k]];
                const camel::runtime::gc_node_ref_t member = plan.items[itemIndex].node;
                if (member < plan.topoIndexByRef.size() &&
                    plan.topoIndexByRef[member] == produced) {
                    return c;
                }
            }
        }
        return -1;
    };
    const auto producerChain = [&](camel::runtime::gc_node_ref_t value) -> int64_t {
        // A value the group's chains make is an item of one of those chains. A value made inside
        // a region nested in the group (a branch arm, say) is settled by the chain that runs the
        // item owning that region: when a chain is offered before that item has run, the value is
        // not in the frame yet, and the item's chain is the producer that has to be waited for.
        uint32_t owner = value < plan.regionOf.size() ? plan.regionOf[value]
                                                      : camel::runtime::ExecPlan::kNoRegion;
        if (owner == camel::runtime::ExecPlan::kNoRegion) {
            owner = regionIndex;
        }
        while (owner != camel::runtime::ExecPlan::kNoRegion && owner != regionIndex) {
            const auto &owned = plan.regions[owner];
            if (owned.parent < 0) {
                return -1;
            }
            if (owned.parent == static_cast<int32_t>(regionIndex)) {
                if (owned.parentItem >= group->itemCount) {
                    return -1;
                }
                const uint32_t parentItemIndex =
                    plan.regionItems[group->itemBegin + owned.parentItem];
                return chainOfNode(plan.items[parentItemIndex].node);
            }
            owner = static_cast<uint32_t>(owned.parent);
        }
        return chainOfNode(value);
    };
    for (const camel::runtime::ExecPlan::ForkShared &shared : plan.forkShared) {
        if (shared.region != regionIndex) {
            continue;
        }
        const auto chains = plan.forkSharedChains.begin() + shared.chainBegin;
        if (std::find(chains, chains + shared.chainCount, localChain) ==
            chains + shared.chainCount) {
            continue; // another chain of the group; the hand-out that offers it marks it
        }
        // A chain reads only values already settled before it is offered: a value the group's
        // chains produce comes from a chain that precedes the offered one (its data edge keeps the
        // offered chain back until the producer finishes). A value produced by the offered chain
        // itself, or by a chain after it, is not in the frame yet.
        const int64_t producer = producerChain(shared.value);
        if (producer >= 0 && producer >= static_cast<int64_t>(localChain)) {
            continue;
        }
        const auto slot = chainDataIndexOf(graph, shared.value);
        if (slot <= 0) {
            continue;
        }
        // A slot of a type that is not traced holds a number, not an object to mark: leave it
        // unread, because a value carried through a branch may be the arm that was not taken and
        // its slot was never written. A traced slot the arm did not write is NullSlot (the frame
        // store clears its GC slots), which marks nothing.
        const camel::core::type::Type *type = frame.typeAt<camel::core::type::Type>(slot);
        if (type == nullptr || !type->isGCTraced()) {
            continue;
        }
        camel::prl::handed_over::markSlotHandedOver(frame.get<slot_t>(slot), type);
    }
}

TaskflowBytecodeHandoff::ChainScope::ChainScope(
    TaskflowBytecodeHandoff &owner, TaskflowGcRegion &region, bool workerEntry,
    ctx::Frame *entryFrame, uint32_t entryChain)
    : owner_(owner), region_(region) {
    if (workerEntry) {
        segments_.push_back(Segment{entryFrame, entryChain, true}); // the chain this entry runs
    }
}

TaskflowBytecodeHandoff::ChainScope::~ChainScope() {
    drain();
    atomic_.reset();
}

FastVmChainHook TaskflowBytecodeHandoff::ChainScope::hook() {
    FastVmChainHook result;
    result.fork         = &onFork;
    result.join         = &onJoin;
    result.end          = &onEnd;
    result.unwind       = &onUnwind;
    result.atomicLock   = &onAtomicLock;
    result.atomicUnlock = &onAtomicUnlock;
    result.host         = this;
    return result;
}

void TaskflowBytecodeHandoff::ChainScope::onFork(
    void *host, size_t entryPc, ctx::Frame *frame, size_t openCalls, uint32_t faultDepth,
    std::optional<uint32_t> offeredChain) {
    auto &scope = *static_cast<ChainScope *>(host);
    // Mark the values this chain shares with the group before its token is pushed: without the
    // mark both chains read the value's count as private and write it in place, or both drop the
    // same reference at once.
    if (offeredChain.has_value()) {
        scope.owner_.markSharedValues(*frame, *offeredChain);
    }
    auto owned      = std::make_unique<ChainTask>();
    ChainTask &task = *owned;
    task.owner      = &scope.owner_;
    task.frame      = frame;
    task.chain      = offeredChain.value_or(UINT32_MAX);
    task.entryPc    = entryPc;
    task.openCalls  = openCalls;
    task.faultDepth = faultDepth;
    // A tight native stack must not offer another activation to the pool: the thread would keep
    // running its own chain and then have no room for the chain at its join, or for the helper's
    // stack if it had to take one. Keep this chain for the owner, which runs it inline at its
    // join exactly as the single-threaded image does.
    task.offered = !nativeStackIsTight(scope.region_.thread());
    camel::execute::WorkToken token;
    token.payload = &task;
    token.run     = &TaskflowBytecodeHandoff::runChainToken;
    scope.tasks_.push_back(std::move(owned));
    if (task.offered) {
        scope.owner_.chainPool_->push(token, task.group);
    }
    scope.forks_.push_back(&task);
    // Hand the segment over: a collector that wants the world to stop may run here, and the
    // thread enters its region again before it goes on. No waiting on a collector.
    scope.region_.safepoint("prl chain handoff");
    scope.region_.enter();
}

bool TaskflowBytecodeHandoff::ChainScope::onJoin(void *host, ctx::Frame *frame, uint32_t chain) {
    auto &scope = *static_cast<ChainScope *>(host);
    if (scope.forks_.empty()) {
        return true;
    }
    // A join waits for the chain its own JOINCHAIN names, on the activation that reached it: a
    // branch can reach the joins in another order than the forks were pushed, and taking the top
    // of the stack would wait for another chain and let this chain's frame go while it still runs.
    ChainTask *task = nullptr;
    for (auto it = scope.forks_.rbegin(); it != scope.forks_.rend(); ++it) {
        if ((*it)->frame == frame && (chain == UINT32_MAX || (*it)->chain == chain)) {
            task = *it;
            break;
        }
    }
    if (task == nullptr) {
        task = scope.forks_.back();
    }
    const auto forget = [&]() {
        const auto it = std::find(scope.forks_.begin(), scope.forks_.end(), task);
        if (it != scope.forks_.end()) {
            scope.forks_.erase(it);
        }
    };
    if (!task->offered) {
        // Kept at the fork because the stack was tight: this thread runs the chain inline without
        // ever putting its token in the pool.
        forget();
        scope.segments_.push_back(Segment{frame, chain, false});
        return true;
    }
    camel::execute::WorkToken token;
    if (!scope.owner_.fanOutAll_ && scope.owner_.chainPool_->tryPop(task, token)) {
        // Still here: take it back, finish its accounting and run the chain inline. The chain's
        // ENDCHAIN pops the segment marker this pushes.
        scope.owner_.chainPool_->completeOwned(token);
        forget();
        scope.segments_.push_back(Segment{frame, chain, false});
        return true;
    }
    // Taken: wait outside the region, so a collector is not held behind this thread; the taker
    // runs the segment and ends it at its ENDCHAIN.
    scope.region_.leave();
    scope.owner_.chainPool_->join(task->group, !scope.owner_.fanOutAll_);
    scope.region_.enter();
    forget();
    if (task->error) {
        // A taker's fault ends the activation. Let every other chain this scope still has running
        // finish before the frame is unwound and released.
        std::exception_ptr error = task->error;
        scope.drain();
        std::rethrow_exception(error);
    }
    return false;
}

bool TaskflowBytecodeHandoff::ChainScope::onEnd(void *host, ctx::Frame *frame, uint32_t chain) {
    auto &scope = *static_cast<ChainScope *>(host);
    if (scope.segments_.empty()) {
        return false;
    }
    const Segment &top = scope.segments_.back();
    if (top.frame != frame || (top.chain != UINT32_MAX && top.chain != chain)) {
        // A chain of a nested call or a chain that was never offered has no marker of its own;
        // its ENDCHAIN must not end the entry's segment.
        return false;
    }
    const bool entry = top.entry;
    scope.segments_.pop_back();
    return entry;
}

void TaskflowBytecodeHandoff::ChainScope::onUnwind(void *host) {
    // A fault ends this activation even when a chain it offered has not reached a join. The
    // frames those chains read go back with the unwind, so wait for them while the frames still
    // exist; the same wait a taker's error takes at its join.
    static_cast<ChainScope *>(host)->drain();
}

void TaskflowBytecodeHandoff::ChainScope::onAtomicLock(
    void *host, uint32_t block, ctx::Frame *frame) {
    auto &scope = *static_cast<ChainScope *>(host);
    // A guard held here is the outer block of this activation. Constructing the next one while it
    // is still held is what refuses nesting: releasing it first would let a block entered through
    // a function value drop its caller's locks and run the inner one alone.
    auto *graph = frame != nullptr ? frame->runtimeGraph() : nullptr;
    if (graph == nullptr) {
        return;
    }
    const std::vector<camel::runtime::AtomicLock> locks =
        camel::runtime::atomicLocksOf(*graph, block);
    const auto identityOf = [frame, graph](camel::runtime::gc_node_ref_t ref) -> const void * {
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(
            frame->get<slot_t>(chainDataIndexOf(graph, ref)));
        if (object == nullptr) {
            return nullptr;
        }
        if (object->kind() == camel::core::rtdata::ValueKind::Ref) {
            return object;
        }
        auto *handle = dynamic_cast<camel::core::rtdata::ForeignResourceObject *>(object);
        return handle == nullptr || handle->disposed() ? nullptr : handle->resource();
    };
    const uint64_t origin = graph->region(block) != nullptr ? graph->region(block)->origin : 0;
    scope.atomic_         = std::make_unique<camel::execute::AtomicGuard>(
        camel::execute::atomicLockTargets(locks, identityOf),
        origin);
}

void TaskflowBytecodeHandoff::ChainScope::onAtomicUnlock(void *host) {
    auto &scope = *static_cast<ChainScope *>(host);
    scope.atomic_.reset();
}

void TaskflowBytecodeHandoff::ChainScope::drain() {
    if (forks_.empty()) {
        return;
    }
    region_.leave();
    while (!forks_.empty()) {
        ChainTask *task = forks_.back();
        forks_.pop_back();
        // Do not take the token back here: this runs on an unwinding path, where the activation
        // must not start more work on its own thread.
        owner_.chainPool_->join(task->group, /*helpOwn=*/false);
    }
    region_.enter();
}

namespace {

/// The rounds a frame says a counted repetition has. The range of a counted space is its two
/// bounds' difference; an array's is its length. Both are read as the round loop reads them.
size_t eachRangeCount(ctx::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (loop.intervalIterates) {
        const int64_t from = camel::execute::detail::intervalBoundValue(frame, loop.intervalFrom);
        const int64_t to   = camel::execute::detail::intervalBoundValue(frame, loop.intervalTo);
        return to > from
                   ? static_cast<size_t>(static_cast<uint64_t>(to) - static_cast<uint64_t>(from))
                   : size_t{0};
    }
    ::Array *iterated = camel::execute::eachIterableArray(frame, loop);
    camel::execute::requireFirstDimension(iterated, loop.origin);
    iterated->requireHostElements("each");
    return iterated->size();
}

} // namespace

struct TaskflowBytecodeHandoff::EachRange {
    EachRun *run = nullptr;
    /// The round the range starts at and the exclusive round it stops before. `next` is the owner's
    /// next round and only the owner writes it; `end` is taken from above by a thief and only a
    /// successful compare-and-exchange lowers it. A round started after a theft sees the new end.
    uint64_t begin             = 0;
    std::atomic<uint64_t> next = 0;
    std::atomic<uint64_t> end  = 0;
    /// Set while a thief is lowering `end`. The owner takes a round by advancing `next`, then waits
    /// for this to clear and reads `stopAt`: a thief publishes the first round it owns there before
    /// lowering the flag, so a round the owner claimed before that theft (and only that round) is
    /// still its own, and a round the thief can see in `next` is never run by the owner.
    std::atomic<bool> taking{false};
    std::atomic<uint64_t> stopAt = 0;
    /// Where the range's frame came from; the repeating thread releases it after the merge, so the
    /// result arrays it holds stay rooted until they have been read.
    ctx::Frame *frame = nullptr;
    struct Arrival {
        uint64_t order = 0;
        size_t at      = 0;
        size_t count   = 0;
    };
    std::vector<Arrival> kept;
    size_t ran     = 0;
    size_t faultAt = std::numeric_limits<size_t>::max();
    std::optional<camel::core::error::ActivatedFault> fault;
    std::exception_ptr error;
};

struct TaskflowBytecodeHandoff::EachRun {
    TaskflowBytecodeHandoff *owner = nullptr;
    TaskflowGcRegion &region;
    ctx::Frame &frame;
    const camel::runtime::ExecLoop &loop;
    const LoopPc &pcs;
    camel::core::context::TaskflowFramePool &frames;
    size_t rounds                                = 0;
    bool collects                                = false;
    bool givesNothing                            = false;
    bool arrived                                 = false;
    uint32_t parentDepth                         = 0;
    TaskflowFaultDomain *parentDomain            = nullptr;
    const camel::runtime::Program *parentProgram = nullptr;
    std::vector<camel::runtime::gc_data_idx_t> carriedSlots;
    std::atomic<size_t> faultRound{std::numeric_limits<size_t>::max()};
    std::atomic<uint64_t> arrivalSequence{0};
    std::mutex rangesMutex;
    std::deque<std::unique_ptr<EachRange>> owned;
    std::vector<EachRange *> ranges;
    camel::execute::WorkPool::JoinGroup group;

    EachRun(
        TaskflowBytecodeHandoff *owner, TaskflowGcRegion &region, ctx::Frame &frame,
        const camel::runtime::ExecLoop &loop, const LoopPc &pcs,
        camel::core::context::TaskflowFramePool &frames, size_t rounds, bool collects,
        bool givesNothing, bool arrived)
        : owner(owner), region(region), frame(frame), loop(loop), pcs(pcs), frames(frames),
          rounds(rounds), collects(collects), givesNothing(givesNothing), arrived(arrived),
          parentDepth(region.thread().callDepth), parentDomain(region.thread().faultDomain),
          parentProgram(region.thread().program) {}

    EachRange *add(uint64_t begin, uint64_t end) {
        auto range   = std::make_unique<EachRange>();
        range->run   = this;
        range->begin = begin;
        range->next.store(begin, std::memory_order_relaxed);
        range->end.store(end, std::memory_order_relaxed);
        range->stopAt.store(end, std::memory_order_relaxed);
        EachRange *raw = range.get();
        {
            std::lock_guard lock(rangesMutex);
            owned.push_back(std::move(range));
            ranges.push_back(raw);
        }
        return raw;
    }
};

FastVmEachHook TaskflowBytecodeHandoff::EachScope::hook() {
    FastVmEachHook result;
    result.begin = &onBegin;
    result.host  = this;
    return result;
}

bool TaskflowBytecodeHandoff::EachScope::onBegin(
    void *host, ctx::Frame &frame, const camel::runtime::ExecLoop &loop, const LoopPc &pcs) {
    auto &scope = *static_cast<EachScope *>(host);
    if (scope.chains_ != nullptr && scope.chains_->atomicHeld()) {
        return false;
    }
    return scope.owner_.runEach(scope.region_, frame, loop, pcs, scope.hook());
}

void TaskflowBytecodeHandoff::runEachSnatch(EachRun &run, EachRange &range) {
    {
        const uint64_t n = range.next.load(std::memory_order_seq_cst);
        const uint64_t e = range.end.load(std::memory_order_acquire);
        if (e <= n) {
            return;
        }
    }
    // One thief at a time reads `next` and lowers `end`: the owner publishes a claim in `next`
    // before it checks `taking`, so either the claim is visible here (and the thief starts after
    // the claimed round) or the thief's stop is visible to the owner (and the owner leaves the
    // round to it). The flag is only held while these two words change; the range is then run with
    // no lock.
    while (range.taking.exchange(true, std::memory_order_seq_cst)) {
        std::this_thread::yield();
    }
    uint64_t n = range.next.load(std::memory_order_seq_cst);
    uint64_t e = range.end.load(std::memory_order_acquire);
    if (e <= n) {
        range.taking.store(false, std::memory_order_seq_cst);
        return;
    }
    uint64_t mid = n + (e - n) / 2;
    while (
        !range.end
             .compare_exchange_weak(e, mid, std::memory_order_acq_rel, std::memory_order_acquire)) {
        // No other thief can lower `end` while this one holds `taking`, and the owner never writes
        // it; a failed exchange only means a stale `e` and is retried with the current words.
        n = range.next.load(std::memory_order_seq_cst);
        if (e <= n) {
            range.taking.store(false, std::memory_order_seq_cst);
            return;
        }
        mid = n + (e - n) / 2;
    }
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().eachSplit;
    }
    // The owner may have claimed rounds while the end was being lowered: its `next` is exclusive,
    // and everything below it has already started. Starting at `next` when it is above `mid` leaves
    // no round run twice and no round skipped.
    const uint64_t ownerNext = range.next.load(std::memory_order_seq_cst);
    const uint64_t start     = std::min(e, std::max(mid, ownerNext));
    range.stopAt.store(start, std::memory_order_seq_cst);
    range.taking.store(false, std::memory_order_seq_cst);
    if (ownerNext < mid) {
        run.owner->chainPool_->fork(run.group, [&run, &range] {
            run.owner->runEachSnatch(run, range);
        });
    }
    if (start >= e) {
        return;
    }
    EachRange *mine = run.add(start, e);
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().eachTaken;
    }
    run.owner->chainPool_->fork(run.group, [&run, mine] { run.owner->runEachSnatch(run, *mine); });
    run.owner->runEachRangeTask(run, *mine);
}

void TaskflowBytecodeHandoff::runEachRangeTask(EachRun &run, EachRange &range) {
    TaskflowGcRegion region;
    EachInheritedDepth inherited(region.thread(), run.parentDepth, run.parentDomain);
    EachInheritedProgram program(region.thread(), run.parentProgram);
    EachInheritedRound inRound(region.thread(), true);
    region.enter();
    try {
        ChainScope chains(*this, region, /*workerEntry=*/false);
        FastVmChainScope chainHook(chains.hook());
        EachScope eachScope(*this, region, &chains);
        FastVmSafepointScope safepoints({&pollSafepoint, &region});
        const camel::core::error::DescribedFaultScope describedFaults;
        runEachRange(run, range, eachScope.hook());
    } catch (...) {
        range.error   = std::current_exception();
        range.faultAt = static_cast<size_t>(range.begin);
        size_t before = run.faultRound.load(std::memory_order_relaxed);
        while (range.faultAt < before &&
               !run.faultRound.compare_exchange_weak(before, range.faultAt)) {
        }
    }
}

void TaskflowBytecodeHandoff::runEachRange(
    EachRun &run, EachRange &range, FastVmEachHook eachHook) {
    Interpreter &interpreter = interpreterOfThisThread();
    auto *graph              = run.frame.runtimeGraph();
    auto &loop               = run.loop;
    if (range.frame == nullptr) {
        // The range's own frame: the values its rounds read from outside are copied in once the
        // parent has marked them, and a collecting join starts a value of its own.
        ctx::Frame *child = run.frames.acquire(graph->frameLayout());
        // A frame the pool hands back may carry the fault an earlier repetition recorded on it:
        // that fault was caught by its caller and is not this range's. Read only what this range
        // records from here on, or an old fault would decide the winner of a new repetition.
        child->clearFaultState();
        for (const auto slot : run.carriedSlots) {
            child->set(slot, run.frame.get<slot_t>(slot));
        }
        if (loop.join == camel::runtime::ExecLoop::Join::Loop) {
            // A LOOP the hook may split carries no state; what its rounds collect is its own
            // tapes, so each range makes an empty value tuple of its own and the merge appends
            // the ranges' tapes in index order. A LOOP that collects nothing still starts the
            // (empty) value its Begin would have made.
            camel::execute::detail::LoopFrameHost host{*child, loop};
            camel::execute::startLoopState(camel::execute::detail::loopShapeOf(loop), host);
        } else {
            if (!run.givesNothing && loop.stateSlot > 0 &&
                loop.stateSlot < static_cast<camel::runtime::gc_data_idx_t>(
                                     child->runtimeDataLayout()->size())) {
                // The repetition's value crosses into the range frame for every EACH that answers
                // one: the slot is the plan's state, not an edge a loop node reads, so gathering
                // the loop's inputs does not carry it. Whether the elements are GC-traced does not
                // decide the copy -- a compact `int[]` is a by-position value too. Only a void EACH
                // has no value to copy (`eachGivesNothing`), and its slot keeps the null the merge
                // leaves.
                child->set(loop.stateSlot, run.frame.get<slot_t>(loop.stateSlot));
            }
            if (run.collects && !run.givesNothing && loop.stateSlot > 0) {
                auto *arrayType = child->typeAt<camel::core::type::ArrayType>(loop.stateSlot);
                child->set(
                    loop.stateSlot,
                    ::Array::create(camel::core::mm::autoSpace(), arrayType, 0));
            }
        }
        child->set(loop.roundSlot, camel::core::rtdata::toSlot(static_cast<int64_t>(range.begin)));
        if (loop.join != camel::runtime::ExecLoop::Join::Loop) {
            // An EACH's round starts at its test, whose ports are the condition's: bind the round's
            // element and number here. A LOOP's round start is its own condition, and the body
            // ports are bound by the test the round runs first.
            camel::execute::detail::bindEachRound(
                *child,
                loop,
                static_cast<size_t>(range.begin),
                0,
                loop.condPortCount);
        }
        range.frame = child;
    }
    ctx::Frame *child = range.frame;
    uint64_t claimed  = range.begin;
    while (true) {
        const size_t round = static_cast<size_t>(claimed);
        // Publish the claim before looking at the theft side: a thief that reads it starts after
        // this round, and a thief that was already taking is waited for and leaves its stop below.
        range.next.store(claimed + 1, std::memory_order_seq_cst);
        while (range.taking.load(std::memory_order_seq_cst)) {
            std::this_thread::yield();
        }
        const uint64_t stop = range.stopAt.load(std::memory_order_seq_cst);
        if (claimed >= stop) {
            break;
        }
        if (run.faultRound.load(std::memory_order_relaxed) <= round) {
            break;
        }
        ++claimed;
        ++range.ran;
        size_t keptBefore = 0;
        if (run.arrived && !run.givesNothing) {
            ::Array *before = child->get<::Array *>(loop.stateSlot);
            keptBefore      = before == nullptr ? 0 : before->size();
        }
        try {
            interpreter.vm
                .callEachRange(child, loop, run.pcs.roundStartPc, run.parentDepth, eachHook);
        } catch (...) {
            range.error   = std::current_exception();
            range.faultAt = round;
            size_t before = run.faultRound.load(std::memory_order_relaxed);
            while (round < before && !run.faultRound.compare_exchange_weak(before, round)) {
            }
            break;
        }
        if (run.arrived && !run.givesNothing) {
            ::Array *after         = child->get<::Array *>(loop.stateSlot);
            const size_t keptAfter = after == nullptr ? 0 : after->size();
            if (keptAfter > keptBefore) {
                range.kept.push_back(
                    EachRange::Arrival{
                        run.arrivalSequence.fetch_add(1, std::memory_order_relaxed),
                        keptBefore,
                        keptAfter - keptBefore});
            }
        }
        if (child->faultState() != nullptr && !child->faultState()->empty()) {
            range.faultAt = round;
            range.fault   = child->faultState()->faults().front();
            size_t before = run.faultRound.load(std::memory_order_relaxed);
            while (round < before && !run.faultRound.compare_exchange_weak(before, round)) {
            }
            break;
        }
        const int64_t nextRound =
            camel::core::rtdata::fromSlot<int64_t>(child->get<slot_t>(loop.roundSlot));
        if (nextRound < 0) {
            break;
        }
    }
}

bool TaskflowBytecodeHandoff::runEach(
    TaskflowGcRegion &region, ctx::Frame &frame, const camel::runtime::ExecLoop &loop,
    const LoopPc &pcs, FastVmEachHook eachHook) {
    if (eachFramePool_ == nullptr || chainPool_ == nullptr) {
        return false;
    }
    if (chainPool_->startedThreads() < 2 || loop.terminalRecord || loop.delivers ||
        loop.cursorSlot != UINT32_MAX) {
        return false;
    }
    // A LOOP carries state between its rounds and keeps the linear order; only one that carries no
    // state at all can have its rounds arranged (the plan's `canSplit` says so).
    if (loop.join == camel::runtime::ExecLoop::Join::Loop && loop.stateCount != 0) {
        return false;
    }
    const size_t rounds = eachRangeCount(frame, loop);
    if (rounds <= 1) {
        return false;
    }
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().eachAsked;
    }
    // A LOOP whose rounds carry no state can still collect a value from every round (its value is
    // the tuple of its state and collection tapes, with no state component): those rounds are
    // merged by index like an EACH's, while a LOOP with nothing to collect leaves only its value.
    const bool loopCollecting =
        loop.join == camel::runtime::ExecLoop::Join::Loop && loop.collectionCount != 0;
    const bool collects =
        loopCollecting || loop.join == camel::runtime::ExecLoop::Join::Keep ||
        loop.join == camel::runtime::ExecLoop::Join::Arrived ||
        (loop.join == camel::runtime::ExecLoop::Join::Position && loop.handsOutARun);
    const bool givesNothing = loop.join != camel::runtime::ExecLoop::Join::Loop &&
                              camel::execute::detail::eachGivesNothing(frame, loop);
    const bool arrived      = loop.join == camel::runtime::ExecLoop::Join::Arrived;
    EachRun run(
        this,
        region,
        frame,
        loop,
        pcs,
        *eachFramePool_,
        rounds,
        collects,
        givesNothing,
        arrived);
    auto *graph      = frame.runtimeGraph();
    const auto &plan = camel::execute::planOf(frame);
    const size_t loopEndPos =
        std::min<size_t>(static_cast<size_t>(loop.position) + 1, plan.topo.size());
    const auto loopSlot = [&](size_t i) {
        const auto *node = graph->node(plan.topo[i]);
        return static_cast<camel::runtime::gc_data_idx_t>(node->dataIndex);
    };
    const auto writtenInRound = [&](camel::runtime::gc_data_idx_t slotIdx) {
        for (size_t i = loop.begin; i < loop.position; ++i) {
            if (graph->node(plan.topo[i])->kind == camel::runtime::GCNodeKind::Port) {
                continue;
            }
            if (loopSlot(i) == slotIdx) {
                return true;
            }
        }
        return false;
    };
    const auto slotCount =
        static_cast<camel::runtime::gc_data_idx_t>(frame.runtimeDataLayout()->size());
    const auto boundByRound = [&](camel::runtime::gc_data_idx_t slotIdx) {
        if (slotIdx <= 0) {
            return false;
        }
        const size_t tableSize = static_cast<size_t>(plan.loopSlots.size() - loop.slotsOffset);
        const auto inSlots     = [&](uint32_t offset, uint32_t count) {
            for (uint32_t i = 0; i < count; ++i) {
                const size_t at = static_cast<size_t>(offset + i);
                if (at < tableSize && loop.slots[at] == slotIdx) {
                    return true;
                }
            }
            return false;
        };
        // A state's first values come before the condition's ports; a condition port's own index
        // is therefore stateCount + i, not i.
        if (loop.hasCond && inSlots(static_cast<uint32_t>(loop.stateCount), loop.condPortCount)) {
            return true;
        }
        if (!loop.iterates && !loop.hasFilter) {
            return loop.indexPortSlot == slotIdx;
        }
        if (loop.iterates) {
            if (loop.bodyPortCount > 0) {
                if (inSlots(loop.bodyPortsOffset, loop.bodyPortCount)) {
                    return true;
                }
            } else if (
                loop.bodyPortsOffset < tableSize && loop.slots[loop.bodyPortsOffset] == slotIdx) {
                return true;
            }
        }
        if (loop.hasFilter && inSlots(loop.filterPortsOffset, loop.filterPortCount)) {
            return true;
        }
        return loop.indexPortSlot == slotIdx;
    };
    // A nested loop's ports lie inside an enclosing loop's range, so the enclosing range must not
    // copy those unset slots from its frame. A parameter is a port too, and its slot is a value
    // the enclosing frame hands this one; a port of an enclosing loop is such a value for a nested
    // range. So only the ports of the loops this range holds are skipped.
    std::vector<camel::runtime::gc_data_idx_t> loopPortSlots;
    const auto addLoopSlots =
        [&](const camel::runtime::ExecLoop &one, uint32_t offset, uint32_t count) {
            const size_t tableSize = static_cast<size_t>(plan.loopSlots.size() - one.slotsOffset);
            for (uint32_t i = 0; i < count; ++i) {
                const size_t at = static_cast<size_t>(offset + i);
                if (at < tableSize) {
                    loopPortSlots.push_back(one.slots[at]);
                }
            }
        };
    for (const auto &one : plan.loops) {
        // A loop whose node is outside this range is an enclosing loop or a sibling: its ports hold
        // values this round reads, so they are carried rather than skipped as a nested loop's ports
        // are.
        if (one.position < loop.begin || one.position >= loopEndPos) {
            continue;
        }
        if (one.hasCond && one.bodyPortsOffset >= one.stateCount) {
            addLoopSlots(
                one,
                static_cast<uint32_t>(one.stateCount),
                one.bodyPortsOffset - static_cast<uint32_t>(one.stateCount));
        }
        if (one.iterates) {
            addLoopSlots(one, one.bodyPortsOffset, one.bodyPortCount > 0 ? one.bodyPortCount : 1);
        }
        if (one.hasFilter) {
            addLoopSlots(one, one.filterPortsOffset, one.filterPortCount);
        }
    }
    const auto isLoopPort = [&](camel::runtime::gc_data_idx_t slotIdx) {
        return std::find(loopPortSlots.begin(), loopPortSlots.end(), slotIdx) !=
               loopPortSlots.end();
    };
    const auto collectCarried = [&](camel::runtime::gc_node_ref_t inputRef) {
        const auto *inputNode = graph->node(inputRef);
        if (inputNode == nullptr) {
            return;
        }
        const auto slotIdx = static_cast<camel::runtime::gc_data_idx_t>(inputNode->dataIndex);
        if (slotIdx <= 0 || slotIdx >= slotCount || writtenInRound(slotIdx) ||
            boundByRound(slotIdx)) {
            return;
        }
        if (inputNode->kind == camel::runtime::GCNodeKind::Port && isLoopPort(slotIdx)) {
            return;
        }
        // The round counter and the loop's own result are driven by the hand-off itself: a range
        // frame starts its own round count, and its collecting value when it keeps one. A nested
        // loop's counter is not a value its enclosing round has written, so carrying it would read
        // a slot this frame never set.
        if (slotIdx == loop.roundSlot || slotIdx == loop.stateSlot) {
            return;
        }
        if (std::find(run.carriedSlots.begin(), run.carriedSlots.end(), slotIdx) !=
            run.carriedSlots.end()) {
            return;
        }
        run.carriedSlots.push_back(slotIdx);
    };
    for (size_t i = loop.begin; i < loopEndPos; ++i) {
        const camel::runtime::gc_node_ref_t nodeRef = plan.topo[i];
        for (const camel::runtime::gc_node_ref_t inputRef : graph->normInputsOf(nodeRef)) {
            collectCarried(inputRef);
        }
        for (const camel::runtime::gc_node_ref_t inputRef : graph->withInputsOf(nodeRef)) {
            collectCarried(inputRef);
        }
    }
    for (const auto slot : run.carriedSlots) {
        const auto *t = frame.typeAt<camel::core::type::Type>(slot);
        if (t != nullptr && t->isGCTraced()) {
            camel::prl::handed_over::markSlotHandedOver(frame.get<slot_t>(slot), t);
        }
    }
    if (loop.stateSlot > 0 && loop.stateSlot < slotCount) {
        const auto *t = frame.typeAt<camel::core::type::Type>(loop.stateSlot);
        if (t != nullptr && t->isGCTraced()) {
            camel::prl::handed_over::markSlotHandedOver(frame.get<slot_t>(loop.stateSlot), t);
        }
    }

    EachRange *first = run.add(0, rounds);
    chainPool_->fork(run.group, [this, &run, first] { runEachSnatch(run, *first); });
    try {
        runEachRange(run, *first, eachHook);
    } catch (...) {
        first->error   = std::current_exception();
        first->faultAt = static_cast<size_t>(first->begin);
        size_t before  = run.faultRound.load(std::memory_order_relaxed);
        while (first->faultAt < before &&
               !run.faultRound.compare_exchange_weak(before, first->faultAt)) {
        }
    }
    region.leave();
    chainPool_->join(run.group, true);
    region.enter();

    const auto releaseFrames = [&] {
        for (EachRange *range : run.ranges) {
            if (range->frame != nullptr) {
                range->frame->releaseHeldCounts(false);
                eachFramePool_->release(range->frame);
                range->frame = nullptr;
            }
        }
    };

    EachRange *winner = nullptr;
    for (EachRange *range : run.ranges) {
        if (range->error == nullptr && !range->fault.has_value()) {
            continue;
        }
        if (winner == nullptr || range->faultAt < winner->faultAt) {
            winner = range;
        }
    }
    if (winner != nullptr) {
        frame.set(loop.roundSlot, camel::core::rtdata::toSlot(int64_t{-1}));
        if (winner->error != nullptr) {
            releaseFrames();
            std::rethrow_exception(winner->error);
        }
        camel::execute::recordFrameFault(
            frame,
            winner->fault->fault,
            winner->fault->site,
            winner->fault->node);
        releaseFrames();
        return true;
    }

    std::vector<EachRange *> ordered = run.ranges;
    std::sort(ordered.begin(), ordered.end(), [](const EachRange *a, const EachRange *b) {
        return a->begin < b->begin;
    });
    if (loopCollecting) {
        // A LOOP split by the hook carries no state; its value is the tuple of its empty state and
        // its collection tapes, each range has its own tapes, and the merge appends them in index
        // order, so a reader after the loop sees the rounds' values as one run would have written
        // them.
        auto *value = frame.get<::Tuple *>(loop.stateSlot);
        GUARD(value != nullptr, "A collecting loop's value tuple is not in its slot.");
        for (size_t c = 0; c < loop.collectionCount; ++c) {
            const size_t index = loop.layout.collectionValueIndex(c);
            const auto *arrayType =
                static_cast<const camel::core::type::ArrayType *>(loop.valueType->typeAt(index));
            ::Array *target = value->get<::Array *>(index);
            GUARD(target != nullptr, "A collecting loop's tape is not in its value tuple.");
            if (!target->appendableInPlace()) {
                ::Array *copy = static_cast<::Array *>(
                    target->clone(camel::core::mm::autoSpace(), arrayType, true));
                value->set(index, camel::core::rtdata::toSlot(copy), loop.valueType);
                target = copy;
            }
            for (EachRange *range : ordered) {
                if (range->frame == nullptr) {
                    continue;
                }
                auto *keptValue = range->frame->get<::Tuple *>(loop.stateSlot);
                if (keptValue == nullptr) {
                    continue;
                }
                ::Array *kept = keptValue->get<::Array *>(index);
                if (kept == nullptr) {
                    continue;
                }
                for (size_t i = 0; i < kept->size(); ++i) {
                    target->appendSlot(kept->get<slot_t>(i), arrayType);
                }
            }
        }
    } else if (collects && !givesNothing) {
        auto *arrayType = frame.typeAt<camel::core::type::ArrayType>(loop.stateSlot);
        ::Array *value  = frame.get<::Array *>(loop.stateSlot);
        if (!value->appendableInPlace()) {
            ::Array *copy =
                static_cast<::Array *>(value->clone(camel::core::mm::autoSpace(), arrayType, true));
            value = copy;
            frame.set(loop.stateSlot, camel::core::rtdata::toSlot(copy));
        }
        if (arrived) {
            struct Entry {
                uint64_t order;
                EachRange *range;
                size_t at;
                size_t count;
            };
            std::vector<Entry> entries;
            for (EachRange *range : ordered) {
                for (const auto &arrival : range->kept) {
                    entries.push_back(Entry{arrival.order, range, arrival.at, arrival.count});
                }
            }
            std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
                return a.order < b.order;
            });
            for (const Entry &entry : entries) {
                if (entry.range->frame == nullptr) {
                    continue;
                }
                ::Array *kept = entry.range->frame->get<::Array *>(loop.stateSlot);
                if (kept == nullptr) {
                    continue;
                }
                GUARD(
                    entry.at <= kept->size() && entry.count <= kept->size() - entry.at,
                    "An arrived range named elements its frame's array does not hold.");
                for (size_t i = 0; i < entry.count; ++i) {
                    value->appendSlot(kept->get<slot_t>(entry.at + i), arrayType);
                }
            }
        } else {
            for (EachRange *range : ordered) {
                if (range->frame == nullptr) {
                    continue;
                }
                ::Array *kept = range->frame->get<::Array *>(loop.stateSlot);
                if (kept == nullptr) {
                    continue;
                }
                for (size_t i = 0; i < kept->size(); ++i) {
                    value->appendSlot(kept->get<slot_t>(i), arrayType);
                }
            }
        }
    }
    releaseFrames();
    frame.set(loop.roundSlot, camel::core::rtdata::toSlot(int64_t{-1}));
    // The value the repetition leaves is the parent frame's (a collecting join's merged array, a
    // by-position array its ranges wrote into, or the absence of one): its shut-down is the one a
    // linear run makes, whatever range happened to run the last round in its own frame. That a
    // range finalized its own frame is therefore not a reason to skip the parent's, and the take
    // is folded into the parent with `loopEnd`'s round < 0 branch exactly as the one-round path
    // does.
    (void)camel::execute::loopEnd(
        frame,
        loop,
        camel::execute::loopRoundSafepoint([] {}),
        &plan,
        true);
    return true;
}

TaskflowBytecodeHandoff::Stats TaskflowBytecodeHandoff::stats() {
    Stats total;
    total.graphs    = image_.entries().size();
    total.bytecodes = image_.codes().size();
    total.appended  = image_.appendedGraphs();
    std::lock_guard lock(interpretersMutex_);
    total.interpreters = interpreters_.size();
    for (const auto &interpreter : interpreters_) {
        total.calls += interpreter->calls;
        if constexpr (camel::profile::kProfile) {
            const auto waits = interpreter->vm.waitStats();
            total.suspends += waits.suspends;
            total.resumes += waits.resumes;
            total.dueNow += waits.dueNow;
            total.fallbackNested += waits.fallbackNested;
            total.fallbackProducer += waits.fallbackProducer;
            total.fallbackOther += waits.fallbackOther;
        }
    }
    return total;
}

// ---------------------------------------------------------------------------------------------
// The one image of a run
// ---------------------------------------------------------------------------------------------

TaskflowExecSchedPass::TaskflowExecSchedPass(
    const ctx::context_ptr_t &ctx, size_t max_concurrent_tasks)
    : RuntimeGraphSchedulePass(ctx), executor_(workerCount(ctx, max_concurrent_tasks)) {
    if (ctx) {
        // The same count as on the other schedulers, with the same default (design
        // principles 3.9).
        maxRecursionDepth_ = camel::execute::recursionLimit(*ctx).frames;
        framePool_.setActivities(&ctx->frameActivities());
    }
}

TaskflowExecSchedPass::~TaskflowExecSchedPass() {
    // The hand-off goes before the pool does (it is declared after it), and a thread that is still
    // running a hosted call reads the interpreter the hand-off owns: whatever the last run left on
    // the pool has to be finished first.
    executor_.wait_for_all();
}

void TaskflowExecSchedPass::prepareBytecodeHandoff(GCGraph *root) {
    // The interpreters of the previous hand-off go before the image they read, and nothing of them
    // may still be on the pool: a hosted call of that run would reach an image that is gone. This
    // is the one place the pool is certainly quiet again, so the old hand-off is dropped here.
    executor_.wait_for_all();
    handoff_.reset();
    const bool diag = options_.diag;
    const auto off  = [&](std::string_view why) {
        if (diag) {
            std::cerr << std::format("[taskflow] bytecode hand-off is off: {}\n", why);
        }
    };
    if (!options_.bytecode) {
        return off("std::prl bytecode=false");
    }
    if (forceLinear_) {
        return off("std::prl linear=true asks for the node-by-node evaluator");
    }
    // The interpreter reports to an execution observer from whichever thread runs it, and in
    // inspection mode it keeps one "current origin" for the whole process: both are for one
    // thread. (A debugger runs a program on std::fvm instead of this scheduler anyway.)
    if (camel::execute::executionObserver() != nullptr ||
        InternalGlobalConfig::IsInspectionMode()) {
        return off("an execution observer or the inspection mode is active");
    }
    // The counted-block check names the plan node under which a box was made. The scheduler's
    // evaluator brackets each operator with its node; a graph run as bytecode has no such
    // brackets, and the hand-off image does not register the pc ranges through which the anchor
    // maps an instruction back to its node, so a box made there would be reported without a node.
    // With the check on, the scheduler runs its own walk and the reading names the plan's nodes.
    if (camel::core::mm::allocatorChecks().printForeignResources) {
        return off("the counted-block check reads the scheduler's own operator anchors");
    }

    // Every graph the run can reach is compiled into the image and the entry graph runs on the
    // calling thread's interpreter (P = 1) or on the pool's workers (P > 1): one execution path,
    // no classification and no fallback to the walk. A compile failure is the run's failure, and a
    // graph the run creates later is appended to the same image by its interpreter. The explicit
    // opt-outs above still hold.
    const std::vector<GCGraph *> reachable =
        camel::runtime::collectReachableGraphs(programs_.of(root), root);
    for (GCGraph *graph : reachable) {
        (void)planFor(graph);
    }
    auto handoff = std::make_unique<TaskflowBytecodeHandoff>(context_);
    handoff->build(programs_.of(root), reachable, /*allowRuntimeGraphs=*/true, /*emitWaits=*/true);
    handoff->setEachFramePool(&framePool_);
    // The image owns all entries; the scheduler's plan names the entry of every graph it knows,
    // and a graph created later is resolved and appended by the interpreter (fastvm.cpp,
    // graphEntryPc).
    for (const auto &[graph, pc] : handoff->entries()) {
        planFor(graph)->bytecodeEntry = pc;
    }
    handoff_ = std::move(handoff);
}

