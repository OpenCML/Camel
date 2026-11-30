// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode hand-off of the parallel scheduler: which graphs are serial
// (prepareBytecodeHandoff; the rule is stated at "Bytecode hand-off" in taskflow.h), and the
// per-thread interpreters that run them (TaskflowBytecodeHandoff, handoff.h).

#include "handoff.h"
#include <thread>

#include "camel/core/global_config.h"
#include "camel/core/operator_table.h"
#include "camel/execute/executor.h"
#include "camel/execute/observer.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"
#include "graph/graph_view.h"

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
    // The join keeps finished handles until the handoff dies; free them here.
    destroyForkHandles(retired_);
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

/// One call the interpreter handed to another thread. The frame is the caller's: it was filled with
/// the arguments before the call was offered and stays in the caller's pool until the value is
/// read, so nothing here roots it and nothing here releases it -- the pool of that interpreter
/// traces its active frames and takes them back.
struct ForkHandle {
    size_t entryPc    = 0;
    size_t openCalls  = 0;
    ctx::Frame *frame = nullptr;
    /// The one value of the activation, and the fault it ended on when it ended on one. The waiter
    /// reads both after `done` says the worker is finished.
    slot_t value = NullSlot;
    std::exception_ptr fault;
    /// Where this activation stands, for the join that may have to run it or wait for others:
    /// 0 queued, 1 running, 2 done. `done` stays the value-readiness flag it was.
    std::atomic<int> state{0}; // 0 queued, 1 running, 2 done
    /// Submission order, which is program order: the join reports the earliest faulted child.
    uint64_t seq = 0;
    std::atomic<int> done{0};
};

} // namespace

void destroyForkHandles(std::vector<void *> &handles) {
    for (void *raw : handles) {
        delete static_cast<ForkHandle *>(raw);
    }
}

void *TaskflowBytecodeHandoff::takeCallForFork(const FastVmForkCall &call) noexcept {
    noteForkCall(call);
    if (call.calleeFrame == nullptr || !forkSubmit_ || !call.costIsUnbounded) {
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
        forkCounters_.busy.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    // Only near the top of the split: a fork costs a task and a region, so it is taken while the
    // tree is still coarse (about two leaves per worker) and not below it. What stays here is run
    // by the caller as bytecode, which is the lazy half of the split.
    if (call.openCalls > 2 * static_cast<uint64_t>(workers)) {
        forksInFlight_.fetch_sub(1, std::memory_order_relaxed);
        return nullptr;
    }
    auto *handle = new ForkHandle{
        call.entryPc,
        static_cast<size_t>(call.openCalls),
        call.calleeFrame,
        NullSlot,
        std::exception_ptr{},
        {0}};
    {
        // Submission order is program order, and the list is read by any thread's join: the two
        // are written together, under one lock, or a join drains a half-written order.
        std::lock_guard lock(handlesMutex_);
        handle->seq = ++seqCounter_;
        handles_.push_back(handle);
    }
    forkCounters_.taken.fetch_add(1, std::memory_order_relaxed);
    forkSubmit_([this, handle] { runFork(handle); });
    return handle;
}

void TaskflowBytecodeHandoff::runFork(void *raw) {
    auto *claim       = static_cast<ForkHandle *>(raw);
    int expectedState = 0;
    if (!claim->state.compare_exchange_strong(expectedState, 1, std::memory_order_acq_rel)) {
        // Another thread is already running it (or has run it): nothing to do here.
        return;
    }
    auto *handle = static_cast<ForkHandle *>(raw);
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
        // No fork is offered from a taken call, whichever thread runs it: a worker that waited for
        // a child of its own would hold the thread the pool needs for that very child, and the
        // caller that ran it here would wait inside the wait it is already in. The scope says so
        // to the interpreter -- the invariant above, made a fact of the hook rather than of the
        // thread the activation happens to run on.
        const FastVmForkScope noNestedForks({});
        handle->value =
            interpreter.vm.callPrepared(handle->entryPc, handle->frame, handle->openCalls);
        region.leave();
    } catch (...) {
        // The fault is kept, not raised here: it comes out of the join, on the thread that waited
        // for the value, so a fault never crosses out of a worker.
        handle->fault = std::current_exception();
    }
    forksInFlight_.fetch_sub(1, std::memory_order_relaxed);
    handle->state.store(2, std::memory_order_release);
    handle->done.store(1, std::memory_order_release);
    handle->done.notify_all();
}

slot_t TaskflowBytecodeHandoff::joinFork(void *raw) {
    auto *handle = static_cast<ForkHandle *>(raw);
    // Work-first: when the pool never picked this activation up, the thread that wants its value
    // runs it here instead of waiting for a worker that may be waiting too. The entry CAS of
    // runFork stays the only judge of who runs it.
    int expected = 0;
    if (handle->state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
        handle->state.store(0, std::memory_order_release);
        runFork(raw);
    }
    while (handle->state.load(std::memory_order_acquire) != 2) {
        std::this_thread::yield();
    }
    slot_t value             = handle->value;
    std::exception_ptr fault = handle->fault;
    if (fault) {
        // A fault is reported where the run would have reached it in program order: the children
        // submitted before this one are drained first, and the earliest of the faults is raised.
        // What is read here is the list as it stands now, copied under its lock: a call taken on
        // another thread while this join reads it may append to it.
        std::vector<void *> before;
        {
            std::lock_guard lock(handlesMutex_);
            before.reserve(handles_.size());
            for (void *rawSibling : handles_) {
                if (static_cast<ForkHandle *>(rawSibling)->seq < handle->seq) {
                    before.push_back(rawSibling);
                }
            }
        }
        std::exception_ptr earliest = fault;
        uint64_t earliestSeq        = handle->seq;
        for (void *rawSibling : before) {
            auto *sibling = static_cast<ForkHandle *>(rawSibling);
            // Waited for, not run here: an activation of one of those calls runs whole on the
            // thread that took it (runFork gives it no fork of its own), so it always ends -- and
            // running it here would put another activation's stack on this thread's.
            while (sibling->state.load(std::memory_order_acquire) != 2) {
                std::this_thread::yield();
            }
            if (sibling->fault && sibling->seq < earliestSeq) {
                earliest    = sibling->fault;
                earliestSeq = sibling->seq;
            }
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

void TaskflowBytecodeHandoff::noteForkCall(const FastVmForkCall &call) noexcept {
    forkCounters_.calls.fetch_add(1, std::memory_order_relaxed);
    if (!call.costIsUnbounded) {
        return;
    }
    forkCounters_.unbounded.fetch_add(1, std::memory_order_relaxed);
    // A worker can take the call when there is one that is not the caller: the caller waits for
    // the activation and helps with it, so the last worker keeps its own work. With one worker no
    // call is ever offered to another thread, which is why -t 1 pays for the rule and not for it.
    const size_t workers = forkWorkers_.load(std::memory_order_relaxed);
    if (workers > 1) {
        forkCounters_.idle.fetch_add(1, std::memory_order_relaxed);
    }
}

TaskflowBytecodeHandoff::ForkStats TaskflowBytecodeHandoff::forkStats() const {
    ForkStats stats;
    stats.calls     = forkCounters_.calls.load(std::memory_order_relaxed);
    stats.unbounded = forkCounters_.unbounded.load(std::memory_order_relaxed);
    stats.idle      = forkCounters_.idle.load(std::memory_order_relaxed);
    stats.taken     = forkCounters_.taken.load(std::memory_order_relaxed);
    stats.busy      = forkCounters_.busy.load(std::memory_order_relaxed);
    stats.workers   = forkWorkers_.load(std::memory_order_relaxed);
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

TaskflowExecSchedPass::~TaskflowExecSchedPass() = default;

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
    // answer -- a JOIN and a tombstone take no place in the view -- and both answered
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
    return {};
}

void TaskflowExecSchedPass::prepareBytecodeHandoff(GCGraph *root) {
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
        // The same set of nodes as before: a JOIN, a tombstone and a placeholder answer no kind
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
    handoff_ = std::move(handoff);
}

