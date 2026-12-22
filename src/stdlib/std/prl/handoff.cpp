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
#include "camel/core/rtdata/foreign.h"
#include "camel/execute/executor.h"
#include "camel/execute/observer.h"
#include "camel/execute/operator_call.h"
#include "camel/profile/build_mode.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <iostream>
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
    FastVmSafepointScope safepoints({&pollSafepoint, &region});
    const camel::core::error::DescribedFaultScope describedFaults;
    // A fault boundary open on the thread that offered the chain is open here too (1.8): the
    // chain runs in the offering activation's fault domain.
    const camel::core::error::InheritedFaultIsolation isolation(task.faultDepth);
    try {
        interpreter.vm.callChainEntry(task.entryPc, task.frame, task.openCalls);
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
    const auto producerChain = [&](camel::runtime::gc_node_ref_t value) -> int64_t {
        const uint32_t produced = value < plan.topoIndexByRef.size()
                                      ? plan.topoIndexByRef[value]
                                      : camel::runtime::ExecPlan::kNotInPlan;
        if (produced == camel::runtime::ExecPlan::kNotInPlan) {
            return -1;
        }
        for (uint32_t c = 0; c < group->chainCount; ++c) {
            const uint32_t begin = plan.regionChainStarts[group->chainBegin + c];
            const uint32_t end   = plan.regionChainStarts[group->chainBegin + c + 1];
            for (uint32_t k = begin; k < end; ++k) {
                const uint32_t itemIndex =
                    plan.regionItems[group->itemBegin + plan.regionChains[k]];
                const camel::runtime::gc_node_ref_t node = plan.items[itemIndex].node;
                if (node < plan.topoIndexByRef.size() && plan.topoIndexByRef[node] == produced) {
                    return c;
                }
            }
        }
        return -1;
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
        camel::prl::handed_over::markSlotHandedOver(
            frame.get<slot_t>(slot),
            frame.typeAt<camel::core::type::Type>(slot));
    }
}

TaskflowBytecodeHandoff::ChainScope::ChainScope(
    TaskflowBytecodeHandoff &owner, TaskflowGcRegion &region, bool workerEntry,
    ctx::Frame *entryFrame, uint32_t entryChain)
    : owner_(owner), region_(region) {
    camel::runtime::enterChainForkRows();
    if (workerEntry) {
        segments_.push_back(Segment{entryFrame, entryChain, true}); // the chain this entry runs
    }
}

TaskflowBytecodeHandoff::ChainScope::~ChainScope() {
    drain();
    atomic_.reset();
    camel::runtime::leaveChainForkRows();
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
    // The image owns all entries; the scheduler's plan names the entry of every graph it knows,
    // and a graph created later is resolved and appended by the interpreter (fastvm.cpp,
    // graphEntryPc).
    for (const auto &[graph, pc] : handoff->entries()) {
        planFor(graph)->bytecodeEntry = pc;
    }
    handoff_ = std::move(handoff);
}

