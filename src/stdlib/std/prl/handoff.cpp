// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode hand-off of the parallel scheduler: the single image every graph of a run is
// compiled into (prepareBytecodeHandoff; "Bytecode hand-off" in prl_sched.h), and the per-thread
// interpreters and chain pool that run it (BytecodeHandoff, handoff.h).

#include "handoff.h"
#include "handed_over.h"

#include "camel/core/build_mode.h"
#include "camel/core/context/context.h"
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
#include "camel/profile/counters.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <format>
#include <iostream>
#include <limits>
#include <mutex>
#include <thread>

using camel::runtime::GCGraph;

namespace {
thread_local GcRegion *currentHostedRegion = nullptr;
} // namespace

GcRegion *BytecodeHandoff::currentRegion() noexcept { return currentHostedRegion; }

void BytecodeHandoff::setCurrentRegion(GcRegion *region) noexcept { currentHostedRegion = region; }

BytecodeHandoff::RegionScope::RegionScope(GcRegion &region) : previous_(currentRegion()) {
    setCurrentRegion(&region);
}

BytecodeHandoff::RegionScope::~RegionScope() { setCurrentRegion(previous_); }

namespace {

/// Installs the run's producer-segment runtime on a worker for the duration of one chain or one
/// repetition range; the worker restores whatever its thread had before.
struct StreamThreadScope {
    camel::execute::ProducerActivityWrapper previousWrapper;
    camel::execute::ResidentStreamPrefetcher *previousPrefetcher;

    StreamThreadScope(
        camel::execute::ProducerActivityWrapper wrapper,
        camel::execute::ResidentStreamPrefetcher *prefetcher)
        : previousWrapper(camel::execute::producerActivityWrapper()),
          previousPrefetcher(camel::execute::residentStreamPrefetcher()) {
        if (wrapper != nullptr) {
            camel::execute::setProducerActivityWrapper(wrapper);
        }
        if (prefetcher != nullptr) {
            camel::execute::setResidentStreamPrefetcher(prefetcher);
        }
    }
    ~StreamThreadScope() {
        camel::execute::setProducerActivityWrapper(previousWrapper);
        camel::execute::setResidentStreamPrefetcher(previousPrefetcher);
    }
};

inline auto chainDataIndexOf(const GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    GUARD(node != nullptr, "Bytecode chain node lookup resolved to null.");
    return node->dataIndex;
}

// True once the thread has used a quarter of its native stack. A chain offered from here would
// run on another thread; the origin thread runs its own chain and, when the stack is this full,
// keeps the other chain for itself instead of stacking a helper's work on top of it.
bool nativeStackIsTight(const GcGate::ThreadState &ts) {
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
    EachInheritedDepth(GcGate::ThreadState &thread, uint32_t depth, FaultDomain *domain)
        : thread_(thread), savedDepth_(thread.callDepth), savedDomain_(thread.faultDomain),
          isolation_(domain ? domain->isolationDepth : 0) {
        thread.callDepth   = depth;
        thread.faultDomain = domain;
    }
    ~EachInheritedDepth() {
        thread_.callDepth   = savedDepth_;
        thread_.faultDomain = savedDomain_;
    }
    GcGate::ThreadState &thread_;
    uint32_t savedDepth_;
    FaultDomain *savedDomain_;
    camel::core::error::InheritedFaultIsolation isolation_;
};

struct EachInheritedProgram {
    EachInheritedProgram(GcGate::ThreadState &thread, const camel::runtime::Program *program)
        : thread_(thread), saved_(thread.program) {
        thread.program = program;
    }
    ~EachInheritedProgram() { thread_.program = saved_; }
    GcGate::ThreadState &thread_;
    // program-holder-exempt: borrow-or-foreign-type -- the thread's previous program, put back
    // when the scope ends; the run or activation that installed it holds it for the scope.
    const camel::runtime::Program *saved_;
};

struct EachInheritedRound {
    EachInheritedRound(GcGate::ThreadState &thread, bool inRound)
        : thread_(thread), saved_(thread.inRound) {
        thread.inRound = inRound;
    }
    ~EachInheritedRound() { thread_.inRound = saved_; }
    GcGate::ThreadState &thread_;
    bool saved_;
};

} // namespace

// ---------------------------------------------------------------------------------------------
// BytecodeHandoff
// ---------------------------------------------------------------------------------------------

BytecodeHandoff::BytecodeHandoff(ctx::context_ptr_t context, bool jit)
    : jit_(jit), context_(std::move(context)) {}

// The interpreters go before the image they run (members are destroyed in reverse order).
BytecodeHandoff::~BytecodeHandoff() = default;

uint64_t BytecodeHandoff::nextRunId() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

void BytecodeHandoff::build(
    const camel::runtime::Program &program, std::span<GCGraph *const> graphs,
    bool allowRuntimeGraphs, bool emitWaits) {
    image_.build(context_, program, graphs, allowRuntimeGraphs, emitWaits);
}

BytecodeHandoff::Interpreter &BytecodeHandoff::interpreterOfThisThread(bool opensRun) {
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
    FastVMConfig config{};
    if (jit_) {
        config.jitMode         = FastVMConfig::JitMode::OnDemand;
        config.jitHotThreshold = 1;
        config.passName        = "std::prl";
    }
    auto owned = std::make_unique<Interpreter>(context_, image_, opensRun, config);
    slot       = {runId_, owned.get()};
    std::lock_guard lock(interpretersMutex_);
    interpreters_.push_back(std::move(owned));
    return *slot.interpreter;
}

void BytecodeHandoff::pollSafepoint(void *host, std::string_view reason) {
    // What evalGraph does at a graph boundary, and then back into the region: the interpreter
    // goes on reading frames as soon as this returns.
    auto &region = *static_cast<GcRegion *>(host);
    region.safepoint(reason);
    region.enter();
}

void BytecodeHandoff::runChainToken(void *raw) {
    auto *task = static_cast<ChainTask *>(raw);
    task->owner->runChain(*task);
}

void BytecodeHandoff::runChain(ChainTask &task) {
    Interpreter &interpreter = interpreterOfThisThread(/*opensRun=*/false);
    GcRegion region;
    region.enter();
    RegionScope currentRegionScope(region);
    StreamThreadScope streamThread(streamWrapper_, streamPrefetcher_);
    ChainScope scope(*this, region, /*workerEntry=*/true, task.frame, task.chain, task.atomicHeld);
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

void BytecodeHandoff::runStreamWork(StreamWork work, void *context, uint32_t faultDepth) {
    Interpreter &interpreter = interpreterOfThisThread(/*opensRun=*/false);
    GcRegion region;
    region.enter();
    RegionScope currentRegionScope(region);
    const FastVmSafepointScope safepoints({&pollSafepoint, &region});
    const camel::core::error::DescribedFaultScope describedFaults;
    // A fault boundary open on the consumer's thread is open here too: the producer's next rounds
    // run in the consuming activation's fault domain, as the consumer's own pulls would.
    const camel::core::error::InheritedFaultIsolation isolation(faultDepth);
    interpreter.vm.runStreamWork(work, context);
}

void BytecodeHandoff::markSharedValues(ctx::Frame &frame, uint32_t offeredChain) {
    if (frame.runtimeGraph() == nullptr || frame.frameLayout() == nullptr) {
        return;
    }
    const camel::runtime::ExecPlan &plan = camel::execute::planOf(frame);
    if (offeredChain >= plan.forkSharedMarks.size()) {
        return;
    }
    // The plan's table names every value the offered chain reads but did not produce: a value
    // another chain made, a formal or capture, or a value the continuation outside the group
    // holds. Mark exactly those before the chain can run; marking is a no-op for a shared value.
    for (const camel::runtime::ExecPlan::ForkSharedMark &mark :
         plan.forkSharedMarks[offeredChain]) {
        camel::prl::handed_over::markSlotHandedOver(frame.get<slot_t>(mark.slot), mark.type);
    }
}

bool BytecodeHandoff::enclosingAtomicHeld() {
    // The chain hooks are the only host-installed hooks that name a work, and the host is the
    // scope of the activation or chain this thread is running; no hook at the top of a run.
    const FastVmChainHook &hook = fastVmChainHook();
    return hook.host != nullptr && static_cast<const ChainScope *>(hook.host)->holdsAtomicBlock();
}

BytecodeHandoff::ChainScope::ChainScope(
    BytecodeHandoff &owner, GcRegion &region, bool workerEntry, ctx::Frame *entryFrame,
    uint32_t entryChain, bool inheritedAtomic)
    : owner_(owner), region_(region), uncaughtAtCtor_(std::uncaught_exceptions()),
      inheritedAtomic_(inheritedAtomic) {
    if (workerEntry) {
        segments_.push_back(Segment{entryFrame, entryChain, true}); // the chain this entry runs
    }
}

BytecodeHandoff::ChainScope::~ChainScope() {
    if (std::uncaught_exceptions() > uncaughtAtCtor_) {
        // An activation that leaves by an exception is unwinding: wait for every chain it offered
        // while the frames are still there. Only an exception thrown inside it raises the count
        // above the one it was constructed with. A normal return is expected to have joined each
        // chain at the join that owns it; a pending one is a scheduling fault and is asserted
        // below.
        drain();
    } else {
        GUARD(
            forkCount() == 0,
            std::format(
                "an activation returned normally with {} offered chain(s) still unjoined",
                forkCount()));
    }
    atomic_.reset();
}

void BytecodeHandoff::ChainScope::onFrameReturn(void *host, ctx::Frame *frame) {
    auto &scope = *static_cast<ChainScope *>(host);
    for (std::size_t index = scope.forkCount(); index-- > 0;) {
        const ChainTask *pending = scope.forkAt(index);
        GUARD(
            pending->frame != frame,
            std::format(
                "a frame returned normally with its offered chain {} still unjoined",
                pending->chain));
    }
}

BytecodeHandoff::ChainTask *BytecodeHandoff::ChainScope::acquireTask() {
    if (freeHead_ != nullptr) {
        ChainTask *task = freeHead_;
        freeHead_       = task->nextFree;
        task->nextFree  = nullptr;
        return task;
    }
    if (inlineTaskNext_ < kInlineTasks) {
        return &inlineTasks_[inlineTaskNext_++];
    }
    if (taskBlocks_.empty() || taskNext_ == kTaskBlock) {
        taskBlocks_.push_back(std::make_unique<ChainTask[]>(kTaskBlock));
        taskNext_ = 0;
    }
    return &taskBlocks_.back()[taskNext_++];
}

void BytecodeHandoff::ChainScope::releaseTask(ChainTask *task) {
    task->owner      = nullptr;
    task->frame      = nullptr;
    task->chain      = UINT32_MAX;
    task->entryPc    = 0;
    task->openCalls  = 0;
    task->faultDepth = 0;
    task->offered    = true;
    task->atomicHeld = false;
    task->error      = nullptr;
    task->group.reset();
    task->nextFree = freeHead_;
    freeHead_      = task;
}

void BytecodeHandoff::ChainScope::eraseFork(ChainTask *task) {
    for (std::size_t index = 0; index < forkInlineCount_; ++index) {
        if (forkInline_[index] != task) {
            continue;
        }
        for (std::size_t next = index + 1; next < forkInlineCount_; ++next) {
            forkInline_[next - 1] = forkInline_[next];
        }
        --forkInlineCount_;
        if (!forkOverflow_.empty()) {
            forkInline_[forkInlineCount_++] = forkOverflow_.front();
            forkOverflow_.erase(forkOverflow_.begin());
        }
        return;
    }
    const auto it = std::find(forkOverflow_.begin(), forkOverflow_.end(), task);
    if (it != forkOverflow_.end()) {
        forkOverflow_.erase(it);
    }
}

FastVmChainHook BytecodeHandoff::ChainScope::hook() {
    FastVmChainHook result;
    result.fork         = &onFork;
    result.join         = &onJoin;
    result.end          = &onEnd;
    result.unwind       = &onUnwind;
    result.frameReturn  = &onFrameReturn;
    result.atomicLock   = &onAtomicLock;
    result.atomicUnlock = &onAtomicUnlock;
    result.host         = this;
    return result;
}

void BytecodeHandoff::ChainScope::onFork(
    void *host, size_t entryPc, ctx::Frame *frame, size_t openCalls, uint32_t faultDepth,
    std::optional<uint32_t> offeredChain, uint8_t flags) {
    auto &scope = *static_cast<ChainScope *>(host);
    // Mark the values the offered chain reads that it did not produce before its token is pushed:
    // without the mark both chains read the value's count as private and write it in place, or both
    // drop the same reference at once. The plan's table names those values, including a formal,
    // capture or value the continuation outside the group holds.
    if (offeredChain.has_value()) {
        scope.owner_.markSharedValues(*frame, *offeredChain);
    }
    ChainTask *task  = scope.acquireTask();
    task->owner      = &scope.owner_;
    task->frame      = frame;
    task->chain      = offeredChain.value_or(UINT32_MAX);
    task->entryPc    = entryPc;
    task->openCalls  = openCalls;
    task->faultDepth = faultDepth;
    // A tight native stack must not offer another activation to the pool: the thread would keep
    // running its own chain and then have no room for the chain at its join, or for the helper's
    // stack if it had to take one. Keep this chain for the owner, which runs it inline at its
    // join exactly as the single-threaded image does.
    task->offered    = !nativeStackIsTight(scope.region_.thread());
    task->atomicHeld = scope.holdsAtomicBlock();
    camel::execute::WorkToken token;
    token.payload = task;
    token.run     = &BytecodeHandoff::runChainToken;
    if (task->offered) {
        scope.owner_.chainPool_->push(token, task->group);
    }
    scope.pushFork(task);
    // Hand the segment over: a collector that wants the world to stop may run here, and the
    // thread enters its region again before it goes on. No waiting on a collector.
    scope.region_.safepoint("prl chain handoff");
    scope.region_.enter();
}

bool BytecodeHandoff::ChainScope::onJoin(
    void *host, ctx::Frame *frame, uint32_t chain, bool *faulted) {
    auto &scope = *static_cast<ChainScope *>(host);
    if (faulted != nullptr) {
        *faulted = false;
    }
    if (scope.forkCount() == 0) {
        return true;
    }
    // A join waits for the chain its own JOINCHAIN names, on the activation that reached it: a
    // branch can reach the joins in another order than the forks were pushed, and taking the top
    // of the stack would wait for another chain and let this chain's frame go while it still runs.
    ChainTask *task = nullptr;
    for (std::size_t index = scope.forkCount(); index-- > 0;) {
        ChainTask *candidate = scope.forkAt(index);
        if (candidate->frame == frame && (chain == UINT32_MAX || candidate->chain == chain)) {
            task = candidate;
            break;
        }
    }
    if (task == nullptr) {
        task = scope.forkAt(scope.forkCount() - 1);
    }
    const auto forget = [&]() { scope.eraseFork(task); };
    if (!task->offered) {
        // Kept at the fork because the stack was tight: this thread runs the chain inline without
        // ever putting its token in the pool.
        forget();
        scope.segments_.push_back(Segment{frame, chain, false});
        scope.releaseTask(task);
        return true;
    }
    camel::execute::WorkToken token;
    if (!scope.owner_.fanOutAll_ && scope.owner_.chainPool_->tryPop(task, token)) {
        // Still here: take it back, finish its accounting and run the chain inline. The chain's
        // ENDCHAIN pops the segment marker this pushes.
        scope.owner_.chainPool_->completeOwned(token);
        forget();
        scope.segments_.push_back(Segment{frame, chain, false});
        scope.releaseTask(task);
        return true;
    }
    // Taken: wait outside the region, so a collector is not held behind this thread; the taker
    // runs the segment and ends it at its ENDCHAIN.
    scope.region_.leave();
    scope.owner_.chainPool_->join(task->group, !scope.owner_.fanOutAll_);
    scope.region_.enter();
    if (faulted != nullptr) {
        // The taker records its fault in the frame before it ends its chain; the owner reads
        // that fact back here and chooses its dispatch for the next node from it.
        *faulted = camel::execute::frameHasFaults(*frame);
    }
    std::exception_ptr error = task->error;
    forget();
    scope.releaseTask(task);
    if (error) {
        // A taker's fault ends the activation. Let every other chain this scope still has running
        // finish before the frame is unwound and released.
        scope.drain();
        std::rethrow_exception(error);
    }
    return false;
}

bool BytecodeHandoff::ChainScope::onEnd(void *host, ctx::Frame *frame, uint32_t chain) {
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

void BytecodeHandoff::ChainScope::onUnwind(void *host) {
    // A fault ends this activation even when a chain it offered has not reached a join. The
    // frames those chains read go back with the unwind, so wait for them while the frames still
    // exist; the same wait a taker's error takes at its join.
    static_cast<ChainScope *>(host)->drain();
}

void BytecodeHandoff::ChainScope::onAtomicLock(void *host, uint32_t block, ctx::Frame *frame) {
    auto &scope = *static_cast<ChainScope *>(host);
    // A guard held here is the outer block of this work. The next block asks this scope, not the
    // thread, and a scope whose work continues one that already runs in a block answers yes: the
    // refusal is what keeps a block entered through a function value from dropping its caller's
    // locks and running alone.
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
        scope,
        origin);
}

void BytecodeHandoff::ChainScope::onAtomicUnlock(void *host) {
    auto &scope = *static_cast<ChainScope *>(host);
    scope.atomic_.reset();
}

void BytecodeHandoff::ChainScope::drain() {
    if (forkCount() == 0) {
        return;
    }
    region_.leave();
    while (forkCount() != 0) {
        ChainTask *task = forkAt(forkCount() - 1);
        popFork();
        // Do not take the token back here: this runs on an unwinding path, where the activation
        // must not start more work on its own thread.
        owner_.chainPool_->join(task->group, /*helpOwn=*/false);
        releaseTask(task);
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

struct BytecodeHandoff::EachRange {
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

struct BytecodeHandoff::EachRun {
    BytecodeHandoff *owner = nullptr;
    GcRegion &region;
    ctx::Frame &frame;
    const camel::runtime::ExecLoop &loop;
    const LoopPc &pcs;
    camel::core::context::EachFramePool &frames;
    size_t rounds                                = 0;
    bool collects                                = false;
    bool givesNothing                            = false;
    bool arrived                                 = false;
    uint32_t parentDepth                         = 0;
    FaultDomain *parentDomain                    = nullptr;
    /// The program the each's rounds run in, rooted by the run for as long as it runs them: the
    /// recipe's value may be consumed after the run that made it ended.
    camel::runtime::ProgramHold parentProgram;
    std::vector<camel::runtime::gc_data_idx_t> carriedSlots;
    std::atomic<size_t> faultRound{std::numeric_limits<size_t>::max()};
    std::atomic<uint64_t> arrivalSequence{0};
    std::mutex rangesMutex;
    std::deque<std::unique_ptr<EachRange>> owned;
    std::vector<EachRange *> ranges;
    camel::execute::WorkPool::JoinGroup group;

    EachRun(
        BytecodeHandoff *owner, GcRegion &region, ctx::Frame &frame,
        const camel::runtime::ExecLoop &loop, const LoopPc &pcs,
        camel::core::context::EachFramePool &frames, size_t rounds, bool collects,
        bool givesNothing, bool arrived)
        : owner(owner), region(region), frame(frame), loop(loop), pcs(pcs), frames(frames),
          rounds(rounds), collects(collects), givesNothing(givesNothing), arrived(arrived),
          parentDepth(region.thread().callDepth), parentDomain(region.thread().faultDomain) {
        // The each's rounds run in the program the thread is in: the run is an explicit root of
        // it, so a retaken range does not depend on the run that started the thread still being
        // there.
        if (owner->context_ != nullptr) {
            parentProgram = camel::runtime::ProgramHold(*owner->context_, region.thread().program);
        }
    }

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

FastVmEachHook BytecodeHandoff::EachScope::hook() {
    FastVmEachHook result;
    result.begin = &onBegin;
    result.host  = this;
    return result;
}

bool BytecodeHandoff::EachScope::onBegin(
    void *host, ctx::Frame &frame, const camel::runtime::ExecLoop &loop, const LoopPc &pcs) {
    auto &scope = *static_cast<EachScope *>(host);
    if (scope.chains_ != nullptr && scope.chains_->holdsAtomicBlock()) {
        // A repetition inside a block cannot split its rounds to other threads: they would wait
        // for the locks this work holds while it waits for them.
        return false;
    }
    return scope.owner_.runEach(scope.region_, frame, loop, pcs);
}

void BytecodeHandoff::ChainScope::releaseAtomic() noexcept { atomic_.reset(); }

void BytecodeHandoff::runEachSnatch(EachRun &run, EachRange &range) {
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

void BytecodeHandoff::runEachRangeTask(EachRun &run, EachRange &range) {
    GcRegion region;
    EachInheritedDepth inherited(region.thread(), run.parentDepth, run.parentDomain);
    EachInheritedProgram program(region.thread(), run.parentProgram);
    EachInheritedRound inRound(region.thread(), true);
    region.enter();
    RegionScope currentRegionScope(region);
    StreamThreadScope streamThread(streamWrapper_, streamPrefetcher_);
    const auto publishFault = [&] {
        range.faultAt = static_cast<size_t>(range.begin);
        size_t before = run.faultRound.load(std::memory_order_relaxed);
        while (range.faultAt < before &&
               !run.faultRound.compare_exchange_weak(before, range.faultAt)) {
        }
    };
    try {
        // The range is the range's own work: the thread that took it may be helping another
        // activation from inside a block, which this range's rounds are not.
        ChainScope chains(*this, region, /*workerEntry=*/false);
        FastVmChainScope chainHook(chains.hook());
        EachScope eachScope(*this, region, &chains);
        FastVmSafepointScope safepoints({&pollSafepoint, &region});
        const camel::core::error::DescribedFaultScope describedFaults;
        try {
            runEachRange(run, range, eachScope.hook());
        } catch (...) {
            // Publish the fault before the chain scope goes: a round that was already running
            // may take the locks this range releases, and it must see the lower round's fault
            // by its next node, not in the window the unwind itself takes.
            range.error = std::current_exception();
            publishFault();
            throw;
        }
    } catch (...) {
        if (range.error == nullptr) {
            range.error = std::current_exception();
        }
        publishFault();
    }
}

void BytecodeHandoff::runEachRange(EachRun &run, EachRange &range, FastVmEachHook eachHook) {
    Interpreter &interpreter = interpreterOfThisThread(/*opensRun=*/false);
    auto *graph              = run.frame.runtimeGraph();
    auto &loop               = run.loop;
    if (range.frame == nullptr) {
        // The range's own frame: the values its rounds read from outside are copied in once the
        // parent has marked them, and a collecting join starts a value of its own. The frame is a
        // copy, not a new owner: the base and copies the parent holds for those slots stay the
        // parent's to give back, and the child gives back only what its own rounds make.
        ctx::Frame *child = run.frames.acquire(graph->frameLayout());
        // A frame the pool hands back may carry the fault an earlier repetition recorded on it:
        // that fault was caught by its caller and is not this range's. Read only what this range
        // records from here on, or an old fault would decide the winner of a new repetition.
        child->clearFaultState();
        for (const auto slot : run.carriedSlots) {
            child->set(slot, run.frame.get<slot_t>(slot));
            child->markSlotBorrowed(slot);
        }
        if (loop.join == camel::runtime::ExecLoop::Join::Loop) {
            // A LOOP the hook may split carries no state; what its rounds collect is its own
            // tapes. A rows run keeps them in the collection slots and builds the value at the
            // exit (the entry rows do the same), so a range starts with the same empty shells;
            // a run without rows starts the value tuple the old driver reads.
            const auto &plan = camel::execute::planOf(*child);
            if (camel::execute::detail::loopRunsByRows(plan, loop)) {
                if (loop.collectionCount != 0) {
                    if (!loop.collectionSlotList.empty()) {
                        camel::execute::detail::initCollectionTapes(*child, loop);
                    } else {
                        const auto *arrayType =
                            child->typeAt<camel::core::type::ArrayType>(loop.stateSlot);
                        GUARD(
                            arrayType != nullptr,
                            "A repetition that collects with no state keeps its array in its own "
                            "slot.");
                        child->set(
                            loop.stateSlot,
                            ::Array::create(
                                camel::core::mm::autoSpace(),
                                const_cast<camel::core::type::ArrayType *>(arrayType),
                                0));
                    }
                }
            } else {
                camel::execute::detail::LoopFrameHost host{*child, loop};
                camel::execute::startLoopState(camel::execute::detail::loopShapeOf(loop), host);
            }
        } else {
            if (!run.collects && !run.givesNothing && loop.stateSlot > 0 &&
                loop.stateSlot < static_cast<camel::runtime::gc_data_idx_t>(
                                     child->runtimeDataLayout()->size())) {
                // The repetition's value crosses into the range frame for a by-position EACH:
                // the slot is the plan's state, not an edge a loop node reads, so gathering the
                // loop's inputs does not carry it. Whether the elements are GC-traced does not
                // decide the copy -- a compact `int[]` is a by-position value too. Only a void EACH
                // has no value to copy (`eachGivesNothing`), and its slot keeps the null the merge
                // leaves. The array stays the parent's; the child writes positions into it but does
                // not own the base.
                child->set(loop.stateSlot, run.frame.get<slot_t>(loop.stateSlot));
                child->markSlotBorrowed(loop.stateSlot);
            }
            if (run.collects && !run.givesNothing && loop.stateSlot > 0) {
                // A collecting join grows a value of its own; the parent's value is not copied, so
                // replacing this slot in the child cannot give the parent's base back.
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
        FastVmEachHook roundHook = eachHook;
        roundHook.faultRound     = &run.faultRound;
        roundHook.round          = round;
        try {
            const auto roundResult =
                interpreter.vm
                    .callEachRange(child, loop, run.pcs.roundStartPc, run.parentDepth, roundHook);
            if (roundResult.stopped) {
                // A lower round's fault is known: this round stopped at its next root-frame
                // node. It neither adds to the answer nor records a fault; its values and frame
                // go with the range.
                break;
            }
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

bool BytecodeHandoff::runEach(
    GcRegion &region, ctx::Frame &frame, const camel::runtime::ExecLoop &loop, const LoopPc &pcs) {
    if (eachFramePool_ == nullptr || chainPool_ == nullptr) {
        return false;
    }
    if (chainPool_->threads() < 2 || loop.terminalRecord || loop.delivers ||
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

    // The range frames read the parent's values through borrowed slots. The parent's plan may
    // release its own reference at the repetition's boundary, in the same frame that runs the
    // host, before every range has finished; the borrowed copy names a value nobody then owns.
    // Keep one reference in the parent for each copied value until every range is released, so
    // the base the plan gave back is still held for the whole repetition. The extra reference is
    // the parent's own, not the ranges': the range frames still copy and borrow as before, and
    // the value goes back once after `releaseFrames` below, whatever the ranges did with it.
    struct CarriedReferences {
        std::vector<camel::core::rtdata::Object *> objects;
        ~CarriedReferences() {
            for (auto *object : objects) {
                if (object != nullptr) {
                    camel::core::rtdata::giveBackTracedCount(object);
                }
            }
        }
    } carriedReferences;
    const bool copiesLoopState = loop.join != camel::runtime::ExecLoop::Join::Loop && !collects &&
                                 !givesNothing && loop.stateSlot > 0 && loop.stateSlot < slotCount;
    if (frame.holdsCounts()) {
        const auto holdForRanges = [&](camel::runtime::gc_data_idx_t slot) {
            if (slot <= 0 || static_cast<size_t>(slot) >= slotCount) {
                return;
            }
            const auto *type = frame.typeAt<camel::core::type::Type>(slot);
            if (type == nullptr || !camel::runtime::isCountedType(type)) {
                return;
            }
            auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(
                frame.get<slot_t>(slot));
            if (object == nullptr) {
                return;
            }
            camel::core::rtdata::retainTracedCount(object);
            carriedReferences.objects.push_back(object);
        };
        for (const auto slot : run.carriedSlots) {
            holdForRanges(slot);
        }
        if (copiesLoopState) {
            holdForRanges(loop.stateSlot);
        }
    }

    EachRange *first = run.add(0, rounds);
    chainPool_->fork(run.group, [this, &run, first] { runEachSnatch(run, *first); });
    // A chain a round of this range offers while the range runs on the calling thread belongs
    // to a scope of its own, not to the caller's: the caller would join it only at its own
    // activation's end, after the range's frame and the loop's values have gone back. The scope
    // outlives the range run so that its chains can be joined before the range frames go back.
    // The rounds of this range ask that scope, through an `EachScope` of their own, whether they
    // run inside a block: the caller's `EachScope` names the work the caller runs, which is not
    // the work these rounds run under.
    ChainScope inlineChains(
        *this,
        region,
        /*workerEntry=*/false,
        nullptr,
        UINT32_MAX,
        enclosingAtomicHeld());
    FastVmChainScope inlineHooks(inlineChains.hook());
    EachScope inlineEach(*this, region, &inlineChains);
    try {
        runEachRange(run, *first, inlineEach.hook());
    } catch (...) {
        first->error   = std::current_exception();
        first->faultAt = static_cast<size_t>(first->begin);
        size_t before  = run.faultRound.load(std::memory_order_relaxed);
        while (first->faultAt < before &&
               !run.faultRound.compare_exchange_weak(before, first->faultAt)) {
        }
    }
    // A round that ends at a fault leaves its block without reaching the ATOMICUNLOCK, the lock
    // staying in the scope until the round's frame goes. The inline range's scope outlives the
    // join, so the locks go back before it: a chain's round waiting for one of them would wait on
    // this join. A round a worker ran drops them as its scope unwinds.
    inlineChains.releaseAtomic();
    region.leave();
    chainPool_->join(run.group, true);
    region.enter();
    // The inline range's error was caught above, so no exception is unwinding here: that error
    // path waits for the chains it offered before the range frames go back. A normal completion
    // joined every offered chain, and the scope's destructor asserts that none is left unjoined.
    if (first->error != nullptr) {
        inlineChains.drain();
    }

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
        // The range ran the round in a frame of its own. The nodes that range found without a
        // value are nodes of this activation without a value too, so the marks come back with the
        // fault before the frame goes: the frame that owns the loop answers whether the loop's
        // value is there by the marks it reads for its own nodes. The fault recorded is the
        // winner's alone.
        if (winner->frame != nullptr && winner->frame->faultState() != nullptr) {
            frame.ensureFaultState()->absorbMarksFrom(*winner->frame->faultState());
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
    const bool loopRunsByRows = camel::execute::detail::loopRunsByRows(plan, loop);
    if (loopCollecting && (!loopRunsByRows || !loop.collectionSlotList.empty())) {
        // A LOOP split by the hook carries no state; each range collects its own tapes, and the
        // merge appends them in index order, so a reader after the loop sees the rounds' values
        // as one run would have written them. A rows run keeps the tapes in the frame's
        // collection slots and builds the value tuple at the exit; a run without rows keeps them
        // in the value tuple itself.
        if (loopRunsByRows) {
            for (size_t c = 0; c < loop.collectionCount; ++c) {
                const camel::runtime::gc_data_idx_t slot = loop.collectionSlotList[c];
                const auto *arrayType = frame.typeAt<camel::core::type::ArrayType>(slot);
                ::Array *target       = frame.get<::Array *>(slot);
                GUARD(target != nullptr, "A collecting loop's tape is not in its collection slot.");
                if (!target->appendableInPlace()) {
                    ::Array *copy = static_cast<::Array *>(
                        target->clone(camel::core::mm::autoSpace(), arrayType, true));
                    frame.set(slot, camel::core::rtdata::toSlot(copy));
                    target = copy;
                }
                for (EachRange *range : ordered) {
                    if (range->frame == nullptr) {
                        continue;
                    }
                    ::Array *kept = range->frame->get<::Array *>(slot);
                    if (kept == nullptr) {
                        continue;
                    }
                    for (size_t i = 0; i < kept->size(); ++i) {
                        target->appendSlot(kept->get<slot_t>(i), arrayType);
                    }
                }
                camel::prl::handed_over::markSlotHandedOver(
                    camel::core::rtdata::toSlot(target),
                    arrayType);
            }
        } else {
            auto *value = frame.get<::Tuple *>(loop.stateSlot);
            GUARD(value != nullptr, "A collecting loop's value tuple is not in its slot.");
            for (size_t c = 0; c < loop.collectionCount; ++c) {
                const size_t index    = loop.layout.collectionValueIndex(c);
                const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(
                    loop.valueType->typeAt(index));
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
            // The ranges' tapes were theirs until the merge: the parent now holds the same
            // elements the ranges' frames are about to give back, so mark the merged value once
            // before those frames go. Marking each range would walk the same array once per
            // range.
            camel::prl::handed_over::markSlotHandedOver(
                camel::core::rtdata::toSlot(value),
                loop.valueType);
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
        // The ranges' kept elements were theirs until the merge: the parent now holds the same
        // values the ranges' frames are about to give back, so mark the merged array once before
        // those frames go. Marking each range's array would walk the value once per range.
        camel::prl::handed_over::markSlotHandedOver(camel::core::rtdata::toSlot(value), arrayType);
    }
    releaseFrames();
    frame.set(loop.roundSlot, camel::core::rtdata::toSlot(int64_t{-1}));
    // The value the repetition leaves is the parent frame's (a collecting join's merged array, a
    // by-position array its ranges wrote into, or the absence of one): its shut-down is the one a
    // linear run makes, whatever range happened to run the last round in its own frame. That a
    // range finalized its own frame is therefore not a reason to skip the parent's, and the take
    // is folded into the parent with `loopEnd`'s round < 0 branch exactly as the one-round path
    // does.
    (void)
        camel::execute::loopEnd(frame, loop, camel::execute::loopRoundSafepoint([] {}), plan, true);
    return true;
}

BytecodeHandoff::Stats BytecodeHandoff::stats() {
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

PrlSchedPass::PrlSchedPass(const ctx::context_ptr_t &ctx, size_t max_concurrent_tasks)
    : RuntimeGraphSchedulePass(ctx) {
    workers_ = workerCount(ctx, max_concurrent_tasks);
    if (ctx) {
        // The same count as on the other schedulers, with the same default (design
        // principles 3.6).
        maxRecursionDepth_ = camel::execute::recursionLimit(*ctx).frames;
        framePool_.setActivities(&ctx->frameActivities());
    }
}

PrlSchedPass::~PrlSchedPass() {
    // The hand-off goes before the pool does (it is declared after it).
    handoff_.reset();
}

void PrlSchedPass::prepareBytecodeHandoff(GCGraph *root) {
    // The interpreters of the previous hand-off go before the image they read, and nothing of them
    // may still be on the pool: a hosted call of that run would reach an image that is gone. This
    // is the one place the pool is certainly quiet again, so the old hand-off is dropped here.
    handoff_.reset();

    // Every graph the run can reach is compiled into the image and the entry graph runs on the
    // calling thread's interpreter (P = 1) or on the pool's workers (P > 1): one execution path.
    // A compile failure is the run's failure, and a graph the run creates later is appended to
    // the same image by its interpreter.
    const std::vector<GCGraph *> reachable =
        camel::runtime::collectReachableGraphs(programs_.of(root), root);
    auto handoff = std::make_unique<BytecodeHandoff>(context_, options_.jit);
    handoff->build(programs_.of(root), reachable, /*allowRuntimeGraphs=*/true, /*emitWaits=*/true);
    handoff->setEachFramePool(&framePool_);
    handoff_ = std::move(handoff);
}
