// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode hand-off of the parallel scheduler: which graphs are serial
// (prepareBytecodeHandoff; the rule is stated at "Bytecode hand-off" in taskflow.h), and the
// per-thread interpreters that run them (TaskflowBytecodeHandoff, handoff.h).

#include "handoff.h"
#include <chrono>
#include <thread>

#include "camel/core/global_config.h"
#include "camel/core/mm/blocking.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/executor.h"
#include "camel/execute/observer.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"
#include "graph/graph_view.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <iostream>
#include <unordered_map>

using camel::runtime::GCGraph;

namespace {

/// Whether the graph's own body has a LOOP node. Such a body cannot be cut into scopes
/// (buildStructuredPlan throws "it has a loop"), so the scheduler can only walk it node by node --
/// unless the graph is handed to the bytecode compiler as one sequential call.
bool hasLoopNode(GCGraph *graph) {
    const camel::graph::GraphView &view = graph->view();
    for (const camel::graph::NodeRef ref : view.nodes()) {
        if (view.kindOf(ref) == camel::graph::NodeKind::Loop) {
            return true;
        }
    }
    return false;
}

} // namespace

thread_local TaskflowGcRegion *tActiveHandoffRegion = nullptr;

void *hostedCallTake(void *host, const FastVmForkCall &call) noexcept {
    auto *self = static_cast<TaskflowBytecodeHandoff *>(host);
    return self->takeCallForFork(call);
}

slot_t hostedCallForkJoin(void *host, void *handle) {
    auto *self = static_cast<TaskflowBytecodeHandoff *>(host);
    return self->joinFork(handle);
}

// ---------------------------------------------------------------------------------------------
// TaskflowBytecodeHandoff
// ---------------------------------------------------------------------------------------------

TaskflowBytecodeHandoff::TaskflowBytecodeHandoff(ctx::context_ptr_t context)
    : context_(std::move(context)) {}

// The interpreters go before the image they run (members are destroyed in reverse order).
void destroyForkHandles(std::vector<void *> &handles);

TaskflowBytecodeHandoff::~TaskflowBytecodeHandoff() {
    // Every handle of the run is freed here, once, and only after the pool tasks still carrying one
    // have looked at it: a task that reaches a handle freed under it is the crash this whole
    // lifetime dance exists to avoid. The owner of the pool is expected to have drained it first
    // (prepareBytecodeHandoff and the pass destructor both call wait_for_all), so this wait is the
    // last look, not the mechanism. `retired_` holds the same handles as `handles_` (it says which
    // joins are finished, not who owns the allocation), so it is only cleared.
    while (tasksPending_.load(std::memory_order_acquire) != 0) {
        std::this_thread::yield();
    }
    destroyForkHandles(handles_);
    retired_.clear();
}

uint64_t TaskflowBytecodeHandoff::nextRunId() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

void TaskflowBytecodeHandoff::build(
    const camel::runtime::Program &program, std::span<GCGraph *const> serialGraphs) {
    image_.build(context_, program, serialGraphs);
    program_ = &program;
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
    auto owned = std::make_unique<Interpreter>(context_, image_.codes(), program_);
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

TaskflowBytecodeHandoff::Stats TaskflowBytecodeHandoff::stats() {
    Stats total;
    total.graphs    = image_.entries().size();
    total.bytecodes = image_.codes().size();
    std::lock_guard lock(interpretersMutex_);
    total.interpreters = interpreters_.size();
    for (const auto &interpreter : interpreters_) {
        total.calls += interpreter->calls;
    }
    return total;
}

namespace {

/// One call the interpreter handed to another thread. No frame is made for it here: the thread that
/// runs the activation takes a frame from its own pool and gives it back to that pool, so a frame
/// never crosses threads and no thread gives back a frame it did not take. What the activation
/// needs is the site it starts at, the graph it enters, and the arguments.
///
/// Nothing this handle carries between the two threads is a raw slot. The caller leaves its region
/// for the join that waits for the activation (joinFork), so a collection can run while the handle
/// is in flight: the arguments live in a tuple the allocator traces, held by `argsRoot`, and the
/// value is written into the caller's own slot for it, a frame slot, which is a root. Before that,
/// the two travelled as a bare std::vector and a bare slot_t, and were safe only because the
/// waiting caller kept its region held -- which is the very wait this join no longer performs.
struct ForkHandle {
    const Bytecode *site           = nullptr;
    camel::runtime::GCGraph *graph = nullptr;
    size_t entryPc                 = 0;
    size_t openCalls               = 0;
    /// The arguments, captured from the caller's frame while it was the caller's own (the offer
    /// runs on that thread), in an object the allocator traces.
    Tuple *args = nullptr;
    /// The root of `args`: made with the handle and dropped with it -- the retire of the handle is
    /// the one place the hand-off unregisters anything.
    std::unique_ptr<camel::core::mm::RootHandle> argsRoot;
    /// Where the value goes: the caller's slot for it (FastVmForkCall::resultSlot) in the caller's
    /// frame. The thread that runs the activation writes it there, inside its region.
    ctx::Frame *callerFrame = nullptr;
    data_idx_t resultSlot   = 0;
    /// The fault the activation ended on, when it ended on one. The waiter reads it after `done`
    /// says the worker is finished.
    std::exception_ptr fault;
    /// Where this activation stands, for the join that may have to run it or wait for others:
    /// queued (a task of the pool has it), running (that task has claimed it), claimed by the join
    /// (which runs it here), done. The two claims are told apart because the task and the join are
    /// both in flight: a claim that could be taken twice ran the same activation twice, and an
    /// activation that runs twice reads one frame from two threads.
    std::atomic<int> state{0}; // kQueued, kClaimed, kDone
    /// Submission order, which is program order: the join reports the earliest faulted child.
    uint64_t seq = 0;
    /// The hosted call this activation was offered from -- one element of one operator, one entry
    /// into `call()`. A join weighs its own forks against the forks of its own hosted call only: a
    /// sibling that an earlier `attempt` caught belongs to that attempt's group, and its fault is
    /// that attempt's, whatever order the two were submitted and joined in. The number is taken
    /// from a counter that is per run and never reused, so no earlier element -- and nothing from
    /// an earlier run -- can share a group with this one.
    uint64_t group = 0;
    std::atomic<int> done{0};
    /// 1 while a thread is blocked on this call, 0 otherwise. Written by the waiter and by nobody
    /// else, so the thread that runs the activation can ask one question -- "is somebody waiting
    /// for me" -- without reading another thread's list. `openCalls` and `handles_` were the other
    /// candidates and are worse for this: both would have to be read across threads, and neither
    /// means "waiting" -- a join that ran the activation work-first never waits in this loop at
    /// all.
    std::atomic<int> awaited{0};
};

/// Marks a handle awaited for exactly as long as this object lives, and clears it on every exit --
/// an early return or an exception included. The runner reads it before it offers a call of its own
/// (`runForkBody`), so a stale 1 would cost the run parallelism it could have had.
struct AwaitedFlag {
    explicit AwaitedFlag(ForkHandle *handle) : handle_(handle) {
        handle_->awaited.store(1, std::memory_order_release);
    }
    ~AwaitedFlag() { clear(); }
    /// Drops the mark early: the join that ran the activation work-first is its runner, not a
    /// waiter, and the runner offers calls of its own (runForkBody).
    void clear() { handle_->awaited.store(0, std::memory_order_release); }
    AwaitedFlag(const AwaitedFlag &)            = delete;
    AwaitedFlag &operator=(const AwaitedFlag &) = delete;

  private:
    ForkHandle *handle_;
};

/// The states of a ForkHandle: nobody has claimed the call, one thread has, and it has run. The
/// claim is taken once and never given back -- a join that claimed and then said "queued again"
/// would let the task already sitting on the pool run the same activation a second time, on a frame
/// the join has given back.
constexpr int kQueued  = 0;
constexpr int kClaimed = 1;
constexpr int kDone    = 2;

/// The group of the hosted call this thread is running, and the counter that hands the groups out.
/// A group is one element activation of one operator: `call()` starts one, every fork offered from
/// it carries it, and a join compares only the forks that carry its own. The counter belongs to the
/// run and is never reused, so the forks of an earlier element -- or of an earlier run on this
/// thread -- never carry the group of the call now unwinding.
thread_local uint64_t tHostedCallGroup = 0;
std::atomic<uint64_t> gNextHostedCallGroup{1};

} // namespace

uint64_t TaskflowBytecodeHandoff::beginHostedCall() noexcept {
    tHostedCallGroup = gNextHostedCallGroup.fetch_add(1, std::memory_order_relaxed);
    return tHostedCallGroup;
}

void destroyForkHandles(std::vector<void *> &handles) {
    for (void *raw : handles) {
        delete static_cast<ForkHandle *>(raw);
    }
}

/// How deep the split of a recursion may go, in call levels: two levels below the depth at which
/// the tree has a leaf per worker, so that the leaves are tasks of a few levels' worth and not a
/// call each. One worker never gets here (the caller takes no call at all), two split the top level
/// only, twenty split six levels -- about two leaves per worker, the same reading the scope split of
/// the scheduler uses. Deeper than this a call is run by its caller, in order: a task below it
/// would cost a region and a submission the activation it wraps cannot pay back.
size_t forkDepthCeiling(size_t workers) {
    if (workers <= 2) {
        return 1;
    }
    size_t levels = 0;
    for (size_t lanes = workers; lanes > 1; lanes >>= 1) {
        ++levels;
    }
    return levels + 2;
}

void *TaskflowBytecodeHandoff::takeCallForFork(const FastVmForkCall &call) noexcept {
    if constexpr (camel::profile::kProfile) {
        noteForkCall(call);
    }
    if (call.callerFrame == nullptr || call.site == nullptr || call.callee == nullptr ||
        !forkSubmit_ || !call.costIsUnbounded) {
        return nullptr;
    }
    const size_t workers = forkWorkers_.load(std::memory_order_relaxed);
    // A worker can take the call when there is one that is not the caller: the caller keeps its own
    // share of the work and waits for the rest, so the last worker is never given away. With one
    // worker no call is offered to another thread at all, which is what makes `-t 1` fork nothing.
    if (workers <= 1) {
        return nullptr;
    }
    // Reserve the thread this call will keep busy: the pool keeps the caller a worker to run what
    // it kept, so a call is taken only while fewer than one-per-other-worker are in flight. The
    // reservation is the fetch_add itself -- two callers that read the count before either wrote
    // it both took a call and left the run one worker short of what the rule promises.
    const int inFlight = forksInFlight_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (inFlight > static_cast<int>(workers) - 1) {
        forksInFlight_.fetch_sub(1, std::memory_order_relaxed);
        if constexpr (camel::profile::kProfile) {
            ++camel::profile::counters::thread().forkBusy;
        }
        return nullptr;
    }
    // Only near the top of the split: a fork costs a task and a region, so it is taken while the tree
    // is still coarse -- above `forkDepthCeiling(workers)` levels the activation below a call is no
    // longer worth a task of its own, and the recursion below that level runs in order on the caller
    // that keeps it. What stays here is run by the caller as bytecode, which is the lazy half of the
    // split.
    if (call.openCalls > forkDepthCeiling(workers)) {
        forksInFlight_.fetch_sub(1, std::memory_order_relaxed);
        return nullptr;
    }
    // The arguments go into an object the allocator traces before the activation is offered. A copy
    // in a std::vector would be a raw pointer outside every root for as long as the join that waits
    // for this activation lets a collection run; the tuple is reachable from the handle's root for
    // exactly as long as the handle lives.
    Tuple *args = nullptr;
    std::unique_ptr<camel::core::mm::RootHandle> argsRoot;
    try {
        const data_arr_t srcArgs = call.site->directCallSrcArgs();
        std::vector<type::Type *> argTypes;
        argTypes.reserve(srcArgs.size());
        for (const data_idx_t src : srcArgs) {
            // The caller's slot states the type the value has there, which is what the collector
            // needs to trace the field: the call site's own argument list holds codes, not types.
            argTypes.push_back(call.callerFrame->typeAt<type::Type>(src));
        }
        auto &space                         = camel::core::mm::autoSpace();
        type::TupleType *const argTupleType = type::TupleType::create(std::move(argTypes));
        args                                = Tuple::create(call.argValues.size(), space);
        // The tuple is young and reachable only from the root made here, and this runs inside the
        // caller's region, so the fields are filled with plain stores: no collection can be
        // running, and a young object needs no remembered-set entry.
        std::copy(call.argValues.begin(), call.argValues.end(), args->data());
        argsRoot = std::make_unique<camel::core::mm::RootHandle>(
            space,
            args,
            argTupleType,
            "prl.fork.args");
    } catch (...) {
        // A call is a call: without a rooted place for its arguments the caller runs it itself,
        // which is the answer this function gives whenever it does not take the call.
        forksInFlight_.fetch_sub(1, std::memory_order_relaxed);
        return nullptr;
    }
    auto *handle = new ForkHandle{
        call.site,
        call.callee,
        call.entryPc,
        static_cast<size_t>(call.openCalls),
        args,
        std::move(argsRoot),
        call.callerFrame,
        call.resultSlot,
        std::exception_ptr{},
        {0}};
    {
        // Submission order is program order, and the list is read by any thread's join: the two
        // are written together, under one lock, or a join drains a half-written order. The group
        // is fixed here for the same reason: it is read by every other thread's join, and it is
        // the group of the hosted call that is offering this fork, on this thread.
        std::lock_guard lock(handlesMutex_);
        handle->seq   = ++seqCounter_;
        handle->group = tHostedCallGroup;
        handles_.push_back(handle);
    }
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().forkTaken;
    }
    // One task is on the pool from here on, and it touches this handle: the handle outlives the run
    // until that task has returned (see the destructor).
    tasksPending_.fetch_add(1, std::memory_order_relaxed);
    forkSubmit_([this, handle] { runFork(handle); });
    return handle;
}

void TaskflowBytecodeHandoff::runFork(void *raw) {
    auto *handle      = static_cast<ForkHandle *>(raw);
    int expectedState = kQueued;
    const bool claimed =
        handle->state.compare_exchange_strong(expectedState, kClaimed, std::memory_order_acq_rel);
    if (claimed) {
        // Nobody else has it (the join would have claimed it work-first): this thread runs the
        // activation, and the pool task of a call the join did take becomes a no-op here instead of
        // running it a second time on a frame the join has already given back.
        runForkBody(raw);
    }
    // The task has looked at the claim, whichever way it went: this is the last time it reads the
    // handle, and the run may free the handles once every task has said so.
    tasksPending_.fetch_sub(1, std::memory_order_release);
}

void TaskflowBytecodeHandoff::runForkBody(void *raw) {
    auto *handle = static_cast<ForkHandle *>(raw);
    // This thread's time on the activation, on its own record: the other half of what a thread is
    // doing, beside the chunks of an element call (`runElements`).
    const camel::profile::counters::BusyScope busy;
    try {
        // The activation is a piece of leaf work of this thread, as a hosted call is: it runs
        // inside a region, and its own safepoints leave and re-enter that region.
        TaskflowGcRegion region;
        region.enter();
        Interpreter &interpreter = interpreterOfThisThread();
        ++interpreter.calls;
        // A taken call runs its activation whole, on this thread: no fork is offered from here. A
        // worker that waits for a child of its own would hold a thread the pool needs for that very
        // child, and with every worker waiting on a call that is still queued the run stops -- a
        // waiting join has to be able to run the work it waits for before a split can go deeper
        // than one level (the next step of the granularity work, not this one).
        // A fault of this activation is not recorded here: it is kept and raised where the caller
        // waits for the value, and that is the thread and the scope the run records it in.
        const camel::core::error::DescribedFaultScope describedFaults;
        // A call offered from inside this activation is handed off while nobody is waiting for the
        // activation itself. With a waiter it is not: a nested task would be a task the pool has to
        // take while the only thread that can run it is the one already blocked on this activation,
        // and with every worker blocked that way the run stops. Who is waiting is asked of the
        // handle (`awaited`), not of `openCalls` or the run's list of handles: only the waiter
        // writes it, and only the waiter knows the difference between "waiting for it" and "ran it
        // work-first, therefore waiting for nothing". The scope saves the hook this thread had and
        // puts it back on exit, so the installation lives for this execution alone: a worker thread
        // carries nothing for the calls that come after it.
        const bool parentWaiting = handle->awaited.load(std::memory_order_acquire) != 0;
        // A task forked at the ceiling is the last one worth making: below it the recursion runs in
        // order, so this activation's calls are not offered again -- and this subtree pays for the
        // asking once, when the scope is installed here, not once per call under it. The ceiling is
        // read as "at or above": the offer that was taken is the one at the ceiling itself (the
        // offer side refuses `call.openCalls > ceiling`), so its children are already past it.
        const bool atCeiling =
            handle->openCalls >= forkDepthCeiling(forkWorkers_.load(std::memory_order_relaxed));
        const FastVmForkScope nestedForks(
            parentWaiting || !forksUseful() || atCeiling
                ? FastVmForkHook{}
                : FastVmForkHook{&hostedCallTake, &hostedCallForkJoin, this});
        // The activation's safepoints leave and re-enter this thread's region through the gate, as
        // a hosted call's do. Without the scope the interpreter's call boundary falls back to the
        // allocator (fvm/hosted.cpp, fastVmSafepointSlowPath) and collects there: that collection
        // sets no stop request and waits for no region to empty, so an object can move while
        // another worker holds a raw pointer to it inside one.
        const FastVmSafepointScope safepoints({&pollSafepoint, &region});
        // The activation's region is published for the waits inside it: the join of a fork offered
        // from this activation has no region of its own to leave, so it leaves this one.
        const ScopedActiveHandoffRegion activeRegion(region);
        // The frame this activation runs on is this thread's own, taken here and given back here:
        // the caller that offered the call never made one.
        // The arguments are read out of the tuple the handle roots: it is a GC object, so the
        // pointer is asked for here and not kept from the offer -- a collection between the two may
        // have moved it.
        std::vector<slot_t> args;
        if (handle->argsRoot != nullptr) {
            const Tuple *argsTuple = handle->argsRoot->getAs<Tuple>();
            args.assign(argsTuple->data(), argsTuple->data() + argsTuple->size());
        }
        const slot_t result = interpreter.vm.callPrepared(
            handle->site,
            handle->graph,
            handle->entryPc,
            args,
            handle->openCalls);
        // The value goes straight into the caller's slot for it, in this thread's region: the
        // caller is parked in its join and reads it there, and a frame slot is a root -- the one
        // place the value can wait while a collection runs. A raw slot_t held by the handle would
        // not be.
        if (handle->callerFrame != nullptr) {
            const data_idx_t slot = handle->resultSlot;
            if (slot > 0) {
                handle->callerFrame->slotBase()[static_cast<size_t>(slot)] = result;
            } else {
                handle->callerFrame->set<slot_t>(slot, result);
            }
        }
        region.leave();
    } catch (...) {
        // The fault is kept, not raised here: it comes out of the join, on the thread that waited
        // for the value, so a fault never crosses out of a worker.
        handle->fault = std::current_exception();
    }
    forksInFlight_.fetch_sub(1, std::memory_order_relaxed);
    handle->state.store(kDone, std::memory_order_release);
    handle->done.store(1, std::memory_order_release);
    handle->done.notify_all();
}

slot_t TaskflowBytecodeHandoff::joinFork(void *raw) {
    auto *handle = static_cast<ForkHandle *>(raw);
    // Work-first: when the pool has not claimed this activation yet, the thread that wants its
    // value runs it here instead of waiting for a worker that may be waiting too. The claim is the
    // same one the pool task takes, and it is never given back: the task that arrives later finds
    // it taken and returns, so one activation has one runner and one frame has one thread.
    int expected = kQueued;
    // Marked before the claim, so the race is closed in the safe direction: a worker that takes the
    // activation later sees "somebody is waiting" even if it looked during this thread's first few
    // instructions. A join that runs it work-first clears the mark for itself, because then it is
    // the runner and not a waiter.
    AwaitedFlag awaited(handle);
    if (handle->state.compare_exchange_strong(expected, kClaimed, std::memory_order_acq_rel)) {
        if constexpr (camel::profile::kProfile) {
            // A fork no worker took: this thread runs it, so the hand-off brought no parallelism
            // here. Read beside `forkTaken`, which counts the ones that did go elsewhere.
            ++camel::profile::counters::thread().forkInlineRuns;
        }
        awaited.clear();
        runForkBody(raw);
    }
    // Waiting for this activation is a blocking wait: the region this thread is in is left for the
    // wait and entered again after it, as every other wait of the scheduler does (taskflow.h, "a
    // thread never waits for another task while it holds one"). The join has no region of its own,
    // so it leaves the activation's, published in tActiveHandoffRegion. Holding the region across
    // the wait is what held the collector off until it gave up; it was also the only thing keeping
    // the arguments and the value alive, which is why both are roots now.
    TaskflowGcRegion *const region = tActiveHandoffRegion;
    std::chrono::steady_clock::time_point waitStarted;
    if constexpr (camel::profile::kProfile) {
        waitStarted = std::chrono::steady_clock::now();
    }
    if (region != nullptr) {
        region->leave();
    }
    {
        // The activation's region is one of the regions this thread holds: a join that ran an
        // activation work-first is itself inside the region of the activation that asked for it,
        // so leaving the innermost one still leaves the thread inside the gate for the whole wait.
        // The wait leaves every region of the thread and enters them again, as any blocking wait
        // does.
        const camel::core::mm::BlockingWaitScope wait;
        while (handle->state.load(std::memory_order_acquire) != kDone) {
            std::this_thread::yield();
        }
    }
    if (region != nullptr) {
        region->enter();
    }
    if constexpr (camel::profile::kProfile) {
        // What the wait cost. Read beside `busyNs`, it is the part of a thread's life that neither
        // ran work nor waited for the pool: the reading that says whether the wait is worth a
        // blocking form (counters.h, joinWaitNs).
        camel::profile::counters::thread().joinWaitNs +=
            static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                           std::chrono::steady_clock::now() - waitStarted)
                                           .count());
    }
    // The value is the caller's own slot, written there by the thread that ran the activation.
    slot_t value = NullSlot;
    if (handle->callerFrame != nullptr) {
        const data_idx_t slot = handle->resultSlot;
        value = slot > 0 ? handle->callerFrame->slotBase()[static_cast<size_t>(slot)]
                         : handle->callerFrame->get<slot_t>(slot);
    }
    std::exception_ptr fault = handle->fault;
    if (fault) {
        // A fault is reported where the run would have reached it in program order: the children of
        // this hosted call submitted before this one are drained first, and the earliest of their
        // faults is raised. A sibling of another hosted call is not weighed at all: its fault is
        // that call's -- the caught faults of an earlier `attempt` are the case that matters, and
        // no order of submission and join tells that call's children from this one's, because a
        // join may complete after a later call was submitted yet still belong to the earlier round.
        // The group each fork carries says which call offered it, and that is the question here.
        // What is read here is the list as it stands now, copied under its lock: a call taken on
        // another thread while this join reads it may append to it.
        std::vector<void *> before;
        {
            std::lock_guard lock(handlesMutex_);
            before.reserve(handles_.size());
            for (void *rawSibling : handles_) {
                auto *sibling = static_cast<ForkHandle *>(rawSibling);
                if (sibling == handle || sibling->seq >= handle->seq) {
                    continue;
                }
                // Only the forks of this hosted call: the siblings of an earlier element, and the
                // answered children of an earlier `attempt`, carry another group and are left out.
                if (sibling->group != handle->group) {
                    continue;
                }
                before.push_back(rawSibling);
            }
        }
        std::exception_ptr earliest = fault;
        uint64_t earliestSeq        = handle->seq;
        // The siblings are waited for the same way this activation was: the region is left for the
        // wait, because a faulted join is still a wait, and the collector is not held off by it.
        if (region != nullptr) {
            region->leave();
        }
        {
            const camel::core::mm::BlockingWaitScope siblingWait;
            for (void *rawSibling : before) {
                auto *sibling = static_cast<ForkHandle *>(rawSibling);
                // Waited for, not run here: an activation of one of those calls runs whole on the
                // thread that took it (runFork gives it no fork of its own), so it always ends --
                // and running it here would put another activation's stack on this thread's.
                while (sibling->state.load(std::memory_order_acquire) != kDone) {
                    std::this_thread::yield();
                }
                if (sibling->fault && sibling->seq < earliestSeq) {
                    earliest    = sibling->fault;
                    earliestSeq = sibling->seq;
                }
            }
        }
        if (region != nullptr) {
            region->enter();
        }
        {
            std::lock_guard lock(handlesMutex_);
            retired_.push_back(handle);
        }
        std::rethrow_exception(earliest);
    }
    {
        std::lock_guard lock(handlesMutex_);
        retired_.push_back(handle);
    }
    return value;
}

void TaskflowBytecodeHandoff::setForkCountsAsked(bool asked) noexcept {
    if constexpr (camel::profile::kProfile) {
        if (asked) {
            // Only what this run counts: a process that runs several programs in a row keeps
            // one registry, and the line printed at the end of this run owes the reader only
            // this run.'s numbers.
            forkBaseline_ = camel::profile::counters::totals();
        }
        return;
    }
    if (asked) {
        std::fprintf(
            stderr,
            "COUNTS not recorded: the fork counts (offered, taken, inlined) are kept only by "
            "a profile build (`npm run profile`), and this build is not one.\n");
    }
}

TaskflowBytecodeHandoff::ForkStats TaskflowBytecodeHandoff::forkStats() const {
    ForkStats stats;
    if constexpr (camel::profile::kProfile) {
        const camel::profile::counters::ThreadCounts total =
            camel::profile::counters::since(forkBaseline_, camel::profile::counters::totals());
        stats.calls     = total.forkCalls;
        stats.unbounded = total.forkUnbounded;
        stats.idle      = total.forkIdle;
        stats.taken     = total.forkTaken;
        stats.busy      = total.forkBusy;
    }
    stats.workers = forkWorkers_.load(std::memory_order_relaxed);
    return stats;
}

// ---------------------------------------------------------------------------------------------
// Which graphs are serial
// ---------------------------------------------------------------------------------------------

TaskflowExecSchedPass::TaskflowExecSchedPass(
    const ctx::context_ptr_t &ctx, size_t max_concurrent_tasks)
    : RuntimeGraphSchedulePass(ctx), executor_(workerCount(ctx, max_concurrent_tasks)) {
    if (ctx) {
        // The same count as on the other schedulers, with the same default (design
        // principles 3.9).
        maxRecursionDepth_ = camel::execute::recursionLimit(*ctx).frames;
    }
}

TaskflowExecSchedPass::~TaskflowExecSchedPass() {
    // The hand-off goes before the pool does (it is declared after it), and it frees the handles of
    // the last run: whatever that run left on the pool has to be finished first, or a task runs
    // against a handle that is gone.
    executor_.wait_for_all();
}

std::string_view TaskflowExecSchedPass::serialObstacle(const GraphPlan &plan) const {
    return obstacleOf(plan, true);
}

std::string_view TaskflowExecSchedPass::compilableObstacle(const GraphPlan &plan) const {
    return obstacleOf(plan, false);
}

std::string_view
TaskflowExecSchedPass::obstacleOf(const GraphPlan &plan, bool requireOperatorBodies) const {
    auto *graph = plan.graph;
    // The frame layout is the plan's own subject (section 13) and not on the face.
    if (!graph->hasFrameLayout()) {
        return "it has no frame layout";
    }
    // Everything else here is the graph's content, so it is asked of the face: the nodes it has,
    // what each one is, and the operator it names. `nodes()` skips exactly the places that carry no
    // answer -- a merge and a tombstone take no place in the view -- and both answered
    // `default:` here, so the set of nodes this loop speaks about is the same.
    const camel::graph::GraphView &view = graph->view();
    for (const camel::graph::NodeRef ref : view.nodes()) {
        switch (view.kindOf(ref)) {
        case camel::graph::NodeKind::Call:
            return "it calls a function value";
        case camel::graph::NodeKind::Func:
            // A callee by id: the program's table is keyed by `GraphId`, which the face does not
            // answer (CalleeRef names the value, not the id).
            if (programs_.of(graph).calleeOf(*graph, ref) == nullptr) {
                return "a direct call has no callee graph";
            }
            break;
        case camel::graph::NodeKind::Oper: {
            // A CAST, a COPY, a FILL and an ACCS carry the kind `Oper` and name no operator record
            // (graph_view.h); the record is what "an operator has no body" was asked of. The
            // bytecode compiler compiles those four nodes itself (FastVMHostImage::build compiles
            // with std::fvm's own strategy), so a graph that only has them to show is still one
            // sequential run's worth of bytecode: `requireOperatorBodies` is the strict rule for
            // the serial set, and it is not asked of the graphs a loop adds (see
            // prepareBytecodeHandoff).
            if (!view.isOperRecord(ref)) {
                if (requireOperatorBodies) {
                    return "an operator has no body";
                }
                break;
            }
            const auto &table = camel::core::OperatorTable::instance();
            const camel::core::OperId oper = view.operatorOf(ref);
            // The higher-order operators and `attempt` declare that they call function values
            // (OperatorTraits::callsGraphs), and a marked operator is always one of them.
            const auto traits = table.find(oper);
            if (traits && traits->callsGraphs) {
                return "it has a higher-order operator";
            }
            if (!context_->execMgr().findWithoutImport(std::string(table.uri(oper)))) {
                return "an operator of it is not loaded yet";
            }
            break;
        }
        default:
            break;
        }
    }
    // A plan that is not structured is evaluated node by node in the linear order: nothing of
    // it runs as a task graph.
    if (plan.structured) {
        for (const auto &scope : plan.scopes) {
            if (!scope->sequential) {
                return "a scope of it runs as a task graph";
            }
        }
    }
    // A repetition whose rounds may run in blocks is not one sequential run either. A plan that
    // holds one is never structured -- the scopes are what a loop refuses ("it has a loop") -- so
    // the test above says nothing about it, and a graph whose only parallel work is an EACH was
    // serial here: handed to the bytecode interpreter whole, its repetition never reached the walk
    // that runs the rounds in blocks (runEachInBlocks). The repetition is what the scheduler holds
    // the graph for, so it is an obstacle to "one sequential run" in both modes: the serial set and
    // the image a loop adds.
    for (const uint8_t inBlocks : plan.eachInBlocks) {
        if (inBlocks != 0) {
            return "it has a repetition whose rounds can run at once";
        }
    }
    return {};
}

void TaskflowExecSchedPass::prepareBytecodeHandoff(GCGraph *root) {
    // Nothing of the previous hand-off may still be on the pool when its handles are freed: a fork
    // task of that run that has not been picked up yet would reach a handle that is gone. This is
    // the one place the pool is certainly quiet again, so the old hand-off is dropped here.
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

    // Every graph the run can reach without creating one, in a fixed order (the order of the
    // image). Their plans are built here; the run would build them at their first call.
    const std::vector<GCGraph *> graphs =
        camel::runtime::collectReachableGraphs(programs_.of(root), root);
    std::unordered_map<GCGraph *, size_t> indexOf;
    indexOf.reserve(graphs.size());
    for (size_t i = 0; i < graphs.size(); ++i) {
        indexOf.emplace(graphs[i], i);
    }

    // Conditions 1 to 4 for each graph by itself, and who calls whom directly.
    std::vector<std::string_view> obstacle(graphs.size());
    // The same conditions for a graph the scheduler would run as one sequential call: a body-less
    // operator is not an obstacle there (see "A loop with nothing to fork" below).
    std::vector<std::string_view> loopObstacle(graphs.size());
    std::vector<std::vector<size_t>> callersOf(graphs.size());
    std::vector<std::vector<size_t>> calleesOf(graphs.size());
    std::vector<size_t> spoiled; // not serial, callers not yet told
    for (size_t i = 0; i < graphs.size(); ++i) {
        auto *graph = graphs[i];
        const camel::graph::GraphView &view = graph->view();
        obstacle[i]                         = serialObstacle(*planFor(graph));
        loopObstacle[i]                     = compilableObstacle(*planFor(graph));
        // The same set of nodes as before: a merge, a tombstone and a placeholder answer no kind
        // here, and none of them is the FUNC node this asks about.
        for (const camel::graph::NodeRef ref : view.nodes()) {
            if (view.kindOf(ref) != camel::graph::NodeKind::Func) {
                continue;
            }
            const auto callee = indexOf.find(programs_.of(graph).calleeOf(*graph, ref));
            if (callee != indexOf.end()) {
                callersOf[callee->second].push_back(i);
                calleesOf[i].push_back(callee->second);
            } else {
                if (obstacle[i].empty()) {
                    obstacle[i] = "it calls a graph outside the program's graphs";
                }
                if (loopObstacle[i].empty()) {
                    loopObstacle[i] = "it calls a graph outside the program's graphs";
                }
            }
        }
        if (!obstacle[i].empty()) {
            spoiled.push_back(i);
        }
    }
    // Closure under direct calls: a graph that calls a graph that is not serial is not serial.
    // What is left is the largest set that satisfies the definition; a recursion whose bodies
    // all pass stays in it.
    while (!spoiled.empty()) {
        const size_t callee = spoiled.back();
        spoiled.pop_back();
        for (size_t caller : callersOf[callee]) {
            if (obstacle[caller].empty()) {
                obstacle[caller] = "it calls a graph that is not serial";
                spoiled.push_back(caller);
            }
        }
    }

    // ---- A loop with nothing to fork ---------------------------------------------------------
    //
    // A body with a LOOP in it cannot be cut into scopes (buildStructuredPlan refuses it with "it
    // has a loop"), so the scheduler can only walk it node by node -- and a walk costs four to six
    // times the bytecode of the same graph (design principles 9.10). A graph that has a loop and
    // nothing the scheduler could fork is therefore run as bytecode too: the compiler is what
    // judges whether it can be one sequential run, and every condition of "serial" still refuses
    // it, except that a CAST, a COPY, a FILL and an ACCS -- the nodes of the kind `Oper` that name
    // no operator record -- are compiled by the compiler itself, so they are not an obstacle
    // (compilableObstacle above; build() below refuses the image if the compiler cannot take one).
    //
    // The image is compiled and linked as a whole, so a graph a compiled graph calls must be in it:
    // the set is closed under direct calls, and one whose callee cannot be compiled keeps its
    // caller -- and therefore the loop that reaches it -- on the scheduler.
    std::vector<char> loopGraph(graphs.size(), 0);
    for (size_t i = 0; i < graphs.size(); ++i) {
        loopGraph[i] = hasLoopNode(graphs[i]) ? 1 : 0;
    }
    std::vector<std::string_view> loopRefusal = loopObstacle;
    std::vector<size_t> loopSpoiled;
    for (size_t i = 0; i < graphs.size(); ++i) {
        if (!loopRefusal[i].empty()) {
            loopSpoiled.push_back(i);
        }
    }
    while (!loopSpoiled.empty()) {
        const size_t callee = loopSpoiled.back();
        loopSpoiled.pop_back();
        for (size_t caller : callersOf[callee]) {
            if (loopRefusal[caller].empty()) {
                loopRefusal[caller] = "it calls a graph that cannot be compiled";
                loopSpoiled.push_back(caller);
            }
        }
    }
    // The image keeps the serial graphs exactly as they were, and adds each loop graph that is one
    // sequential run, with the graphs it calls directly.
    std::vector<char> inImage(graphs.size(), 0);
    for (size_t i = 0; i < graphs.size(); ++i) {
        inImage[i] = obstacle[i].empty() ? 1 : 0;
    }
    std::vector<size_t> pending;
    for (size_t i = 0; i < graphs.size(); ++i) {
        if (!inImage[i] && loopGraph[i] != 0 && loopRefusal[i].empty()) {
            inImage[i] = 1;
            pending.push_back(i);
        }
    }
    while (!pending.empty()) {
        const size_t caller = pending.back();
        pending.pop_back();
        for (size_t callee : calleesOf[caller]) {
            if (!inImage[callee]) {
                inImage[callee] = 1;
                pending.push_back(callee);
            }
        }
    }

    std::vector<GCGraph *> image;
    for (size_t i = 0; i < graphs.size(); ++i) {
        if (inImage[i]) {
            image.push_back(graphs[i]);
        }
    }
    if (diag) {
        for (size_t i = 0; i < graphs.size(); ++i) {
            if (obstacle[i].empty()) {
                std::cerr << std::format(
                    "[taskflow] graph '{}' is serial: runs as bytecode\n",
                    graphs[i]->view().name());
            } else if (inImage[i] != 0) {
                std::cerr << std::format(
                    "[taskflow] graph '{}' is one sequential run: runs as bytecode (it {})\n",
                    graphs[i]->view().name(),
                    loopGraph[i] != 0 ? "has a loop and nothing to fork"
                                      : "is called by a graph with a loop and nothing to fork");
            } else {
                std::cerr << std::format(
                    "[taskflow] graph '{}' stays on the scheduler: {}\n",
                    graphs[i]->view().name(),
                    obstacle[i]);
            }
        }
    }
    if (image.empty()) {
        return;
    }

    auto handoff = std::make_unique<TaskflowBytecodeHandoff>(context_);
    handoff->setForkWorkers(executor_.num_workers());
    // The fork counts are a reading of the run: the pass parameters that print them (`diag`,
    // `stats` and `gc_stats`, the last one through the hand-off's own block) ask for them, and a
    // run that asks for none of them does not pay for the additions (see noteForkCall).
    handoff->setForkCountsAsked(options_.diag || options_.stats || options_.gcStats > 0);
    // A call the interpreter hands on runs as one task of this pool: that is the thread that is not
    // the caller, and it is all the handoff needs from the scheduler.
    handoff->setForkSubmit(
        [this](std::function<void()> task) { executor_.silent_async(std::move(task)); });
    try {
        handoff->build(programs_.of(root), image);
    } catch (const std::exception &error) {
        // The hand-off is an optimisation and the evaluator runs every graph: a graph the
        // bytecode compiler refuses (std::fvm would refuse the program) is no reason to fail a
        // run that may never reach it.
        return off(std::format("the bytecode compiler failed: {}", error.what()));
    }
    for (const auto &[graph, pc] : handoff->entries()) {
        planFor(graph)->bytecodeEntry = pc;
    }
    // Whether an offer can lead anywhere: a worker that is not the caller, and a call in the image
    // whose callee is one of the image's own graphs -- the shape a fork is about. Both are facts of
    // the run, read once here: with one worker the answer is no whatever the image holds, and an
    // image of graphs that call nothing outside themselves has nothing to offer. Where it is no, the
    // fragments run on the bytecode std::fvm runs, with no hook installed (handoff.h, `call`).
    {
        bool reachesAnother = false;
        for (const auto &[graph, pc] : handoff->entries()) {
            const camel::graph::GraphView &view = graph->view();
            for (const camel::graph::NodeRef ref : view.nodes()) {
                if (view.kindOf(ref) != camel::graph::NodeKind::Func) {
                    continue;
                }
                if (handoff->entries().find(programs_.of(graph).calleeOf(*graph, ref)) !=
                    handoff->entries().end()) {
                    reachesAnother = true;
                    break;
                }
            }
            if (reachesAnother) {
                break;
            }
        }
        handoff->setForksUseful(executor_.num_workers() > 1 && reachesAnother);
    }
    handoff_ = std::move(handoff);
}

