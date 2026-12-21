// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "taskflow.h"
#include "camel/execute/fork_points.h"
#include "camel/execute/function_call.h"
#include "camel/execute/loop_frame.h"
#include "handoff.h"

#include "camel/core/arrival_table.h"
#include "camel/core/effect_trace.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm/blocking.h"
#include "camel/core/mm/native_kernel.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/atomic_locks.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/pass/registration.h"
#include "camel/execute/shaped_operators.h"
#include "camel/execute/stream_recipe.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/operators.h"
#include "camel/profile/profile.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/log.h"
#include "nodevm.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>

#if defined(__linux__) && defined(__GLIBC__)
#include <pthread.h>
#endif

using namespace camel::core::context;
using namespace camel::core::error;
using namespace camel::core::rtdata;
using namespace camel::core::type;
using camel::core::OperatorTable;
namespace oper = camel::core::oper;

namespace {

using runtime_data_idx_t = camel::runtime::gc_data_idx_t;

using camel::execute::dispatchNode;
using camel::execute::ExecutionPredecessor;
using camel::execute::NodeAction;
using camel::execute::nodeActionOf;
using camel::execute::NodeOutcome;
using camel::execute::RuntimeBranchArmRegion;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::kInvalidNodeRef;

/// A structured plan obeys every edge kind, the order edge included. An order edge says which of
/// two nodes that both run goes first (design principles 3.1, `docs/design/effects/edges.cn.md` 2),
/// and no back end may ignore that: `std::nvm` walks one order and so obeys it, and the plan is cut
/// along the same predecessor edges. A pair of effects that may run at once is a pair the graph
/// builder left unordered -- an effect on an `unordered` resource, or two nodes of different
/// resources in a body that is no `sync` block -- and never a pair it ordered.

inline runtime_data_idx_t dataIndexOf(const GCGraph *graph, gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    GUARD(node != nullptr, "Taskflow runtime node lookup resolved to null.");
    return node->dataIndex;
}

inline const GCNode *requireNode(const GCGraph *graph, gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    GUARD(node != nullptr, "Taskflow runtime node lookup resolved to null.");
    return node;
}

slot_t readForwardedRuntimeValue(GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    GUARD(graph != nullptr, "Taskflow forwarded-value read requires a graph.");
    GUARD(frame != nullptr, "Taskflow forwarded-value read requires a frame.");

    const gc_node_ref_t current = camel::execute::resolveRuntimeForwardedValueRef(graph, nodeRef);
    if (current == kInvalidNodeRef) {
        return NullSlot;
    }
    const auto *node = requireNode(graph, current);
    GUARD(node->dataIndex != 0, "Taskflow forwarded-value chain resolved to slot 0.");
    return frame->get<slot_t>(node->dataIndex);
}

// The collector moves objects. A task of a higher-order operator therefore does not keep the
// array by address: it reads it, inside its region, from where the collector updates it (the
// frame of the operator's node, a root handle).
inline Array *arrayAt(Frame *frame, runtime_data_idx_t idx) { return frame->get<Array *>(idx); }

} // namespace

TaskflowExecSchedPass::RuntimeBuildInfo
TaskflowExecSchedPass::buildRuntimeBuildInfo(GCGraph *graph) {
    GUARD(graph != nullptr, "Taskflow build info requires a runtime graph.");

    RuntimeBuildInfo info;
    info.execPlan = camel::runtime::execPlanOf(*graph);
    info.skipNodes.resize(graph->nodeCount(), 0);
    info.branchArms.resize(graph->nodeCount());

    for (gc_node_ref_t nodeRef : info.execPlan->topo) {
        const auto *node = requireNode(graph, nodeRef);
        if (node->kind != GCNodeKind::Pick) {
            continue;
        }
        const size_t armCount = graph->armCountOf(nodeRef);
        auto &arms            = info.branchArms[nodeRef];
        arms.reserve(armCount);
        for (size_t armIndex = 0; armIndex < armCount; ++armIndex) {
            auto arm = camel::execute::collectRuntimeBranchArmRegion(graph, nodeRef, armIndex);
            for (gc_node_ref_t bodyRef : arm.topoIndices) {
                if (bodyRef < info.skipNodes.size()) {
                    info.skipNodes[bodyRef] = 1;
                }
            }
            if (arm.joinIndex < info.skipNodes.size()) {
                info.skipNodes[arm.joinIndex] = 1;
            }
            arms.push_back(std::move(arm));
        }
    }

    framePool_.warmup(graph, 1);
    return info;
}

// ---------------------------------------------------------------------------------------------
// Stop-the-world gate
// ---------------------------------------------------------------------------------------------

namespace {

void nativeStackBounds(uintptr_t &low, uintptr_t &high) {
    camel::execute::nativeStackBounds(low, high);
}

// True once the calling thread has used a quarter of its native stack. A scope that would run
// as a nested task graph is then run inline in linear order: a nested task graph costs several
// times the stack of an inline call (the executor's own frames, and whatever other task the
// waiting worker picks up meanwhile), and deep non-tail recursion must not end in a stack
// overflow that the node-by-node evaluator would not have had.
bool nativeStackUsedBeyond(const TaskflowGcGate::ThreadState &ts, unsigned num, unsigned den) {
    if (ts.stackLow == 0) {
        return false; // stack bounds are not read on this platform: no guard
    }
    volatile char marker = 0;
    const uintptr_t here = reinterpret_cast<uintptr_t>(&marker);
    if (here <= ts.stackLow || here > ts.stackHigh) {
        return false;
    }
    return (ts.stackHigh - here) > (ts.stackHigh - ts.stackLow) / den * num;
}

bool nativeStackIsTight(const TaskflowGcGate::ThreadState &ts) {
    return nativeStackUsedBeyond(ts, 1, 4);
}

// The shared native stack guard keeps space for reporting and fault unwinding on each platform.
// This is apart from the count of open calls (requireCallRoom): what a thread can nest
// depends on its stack and on what else the worker picked up while waiting. The depth the
// diagnostic reports is the number of calls open on that thread (a recursion that started on
// another worker is deeper than that).
bool nativeStackIsExhausted(const TaskflowGcGate::ThreadState &) {
    return camel::execute::nativeStackNearlyExhausted();
}

// One more call open on a thread, for as long as the object lives.
struct OpenCall {
    explicit OpenCall(uint32_t &depth) : depth_(depth) { ++depth_; }
    ~OpenCall() { --depth_; }
    uint32_t &depth_;
};

// A task continues from the calls open on the thread that started it, in that thread's fault
// domain: while the object lives, the running thread counts from `depth` and works in `domain`;
// afterwards it has what it had (a worker that picked the task up while waiting inside another
// call).
struct InheritedDepth {
    InheritedDepth(TaskflowGcGate::ThreadState &thread, uint32_t depth, TaskflowFaultDomain *domain)
        : thread_(thread), savedDepth_(thread.callDepth), savedDomain_(thread.faultDomain),
          isolation_(domain ? domain->isolationDepth : 0) {
        thread.callDepth   = depth;
        thread.faultDomain = domain;
    }
    ~InheritedDepth() {
        thread_.callDepth   = savedDepth_;
        thread_.faultDomain = savedDomain_;
    }
    TaskflowGcGate::ThreadState &thread_;
    uint32_t savedDepth_;
    TaskflowFaultDomain *savedDomain_;
    camel::core::error::InheritedFaultIsolation isolation_;
};

// Whether the thread is running a repetition's round, carried the way the depth above is: the block
// a round runs in says yes (`runEachInBlocks`), a task started from inside that round inherits the
// answer, and afterwards the thread has what it had. It is on the thread and not on the scope
// because it is not a property of the scope: one graph's plan is one plan (`plans_`, keyed by the
// graph) and the same function is called both from inside a round and from a plain scope, so the
// answer belongs to the activation.
struct InheritedRound {
    InheritedRound(TaskflowGcGate::ThreadState &thread, bool inRound)
        : thread_(thread), saved_(thread.inRound) {
        thread.inRound = inRound;
    }
    ~InheritedRound() { thread_.inRound = saved_; }
    TaskflowGcGate::ThreadState &thread_;
    bool saved_;
};

// The program whose environment table this activation reads, carried the way the depth and the
// round answer are: a call through a function value enters the program the value names, a worker
// that takes the call starts from that program, and when the activation returns the thread has
// what it had. A by-name callee inside an activation is read in this program's table.
struct InheritedProgram {
    InheritedProgram(TaskflowGcGate::ThreadState &thread, const camel::runtime::Program *program)
        : thread_(thread), saved_(thread.program) {
        thread.program = program;
    }
    ~InheritedProgram() { thread_.program = saved_; }
    TaskflowGcGate::ThreadState &thread_;
    const camel::runtime::Program *saved_;
};

// Gives a worker reservation back on every way out of the scope that took it: the flow finishing,
// a failure kept for the waiting thread, or an exception on the way. The count is the granularity
// rule's state (reserveFreeWorker), so a leaked reservation would quietly shrink the pool.
struct WorkerHold {
    WorkerHold(std::atomic<uint64_t> &inFlight, bool held) : inFlight_(inFlight), held_(held) {}
    ~WorkerHold() {
        if (held_) {
            inFlight_.fetch_sub(1, std::memory_order_relaxed);
        }
    }
    WorkerHold(const WorkerHold &)            = delete;
    WorkerHold &operator=(const WorkerHold &) = delete;

  private:
    std::atomic<uint64_t> &inFlight_;
    bool held_;
};

int64_t steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

struct PlanMismatch {
    std::string reason;
};

} // namespace

const camel::runtime::Program &TaskflowExecSchedPass::activeProgram(
    const TaskflowGcGate::ThreadState &thread, const camel::runtime::GCGraph *graph) const {
    if (thread.program != nullptr && thread.program->contains(graph)) {
        return *thread.program;
    }
    return programs_.of(graph);
}

namespace {

// std::prl gc_stats=2: one line per collection, and per time the collector gave up. Set by the
// run in progress; the collector's gate is one per process.
std::atomic<bool> &gcTraceFlag() {
    static std::atomic<bool> flag{false};
    return flag;
}
bool gcTraceEnabled() { return gcTraceFlag().load(std::memory_order_relaxed); }

// Resident set of the process in MB (0 where /proc is not available).
long residentMegabytes() {
    long pages = 0;
#if defined(__linux__)
    if (std::FILE *statm = std::fopen("/proc/self/statm", "r")) {
        long total = 0;
        if (std::fscanf(statm, "%ld %ld", &total, &pages) != 2) {
            pages = 0;
        }
        std::fclose(statm);
    }
#endif
    return pages * 4096 / (1024 * 1024);
}

} // namespace

void TaskflowGcGate::resetStats() {
    for (auto *counter :
         {&stats_.pendingPolls,
          &stats_.collections,
          &stats_.collectionsInFlow,
          &stats_.emptySafepoints,
          &stats_.cappedPolls,
          &stats_.gaveUp,
          &stats_.backoffPolls}) {
        counter->store(0, std::memory_order_relaxed);
    }
    for (auto *counter : {&stats_.waitNs, &stats_.maxWaitNs, &stats_.collectNs}) {
        counter->store(0, std::memory_order_relaxed);
    }
}

void TaskflowGcGate::reportStats(std::ostream &os) const {
    const auto heap = camel::core::mm::autoSpace().stats();
    os << std::format(
        "[taskflow] gc: pending_polls={} collections={} in_flow={} empty={} capped={} "
        "gave_up={} backoff={} wait_ms={:.1f} max_wait_ms={:.1f} collect_ms={:.1f} "
        "heap_major={} heap_requested={} heap_deferred={} rss_mb={}\n",
        stats_.pendingPolls.load(),
        stats_.collections.load(),
        stats_.collectionsInFlow.load(),
        stats_.emptySafepoints.load(),
        stats_.cappedPolls.load(),
        stats_.gaveUp.load(),
        stats_.backoffPolls.load(),
        static_cast<double>(stats_.waitNs.load()) / 1e6,
        static_cast<double>(stats_.maxWaitNs.load()) / 1e6,
        static_cast<double>(stats_.collectNs.load()) / 1e6,
        heap.majorCollections,
        heap.requestedCollections,
        heap.deferredCollections,
        residentMegabytes());
}

namespace {

// Something that is not region work runs outside every GC region: a wait
// (mm/blocking.h) or a long native kernel that computes (mm/native_kernel.h). A worker that holds
// a region while it does either one is what makes a cooperative stop-the-world collection give up;
// leaving the region for it and re-entering it after lets the collector in, so such a worker stops
// being what stops the world. The two announcements differ in what the leaf promises -- a wait
// touches nothing, a kernel touches only block bytes and roots what it holds -- and not in the
// mechanics, so both are registered with this one pair. The depth is kept and put back exactly, so
// nesting works (a kernel that waits, a wait inside a kernel) and a region is as deep after the
// announcement as it was before it.
thread_local uint32_t regionEscapeNesting    = 0;
thread_local uint32_t regionEscapeSavedDepth = 0;

void taskflowRegionEscapeEnter() {
    if (regionEscapeNesting++ != 0) {
        return;
    }
    TaskflowGcGate &gate            = TaskflowGcGate::instance();
    TaskflowGcGate::ThreadState &ts = gate.self();
    regionEscapeSavedDepth          = ts.depth;
    while (ts.depth > 0) {
        gate.leave(ts);
    }
}

void taskflowRegionEscapeLeave() {
    if (regionEscapeNesting == 0 || --regionEscapeNesting != 0) {
        return;
    }
    TaskflowGcGate &gate            = TaskflowGcGate::instance();
    TaskflowGcGate::ThreadState &ts = gate.self();
    for (uint32_t i = 0; i < regionEscapeSavedDepth; ++i) {
        // Re-entering waits for a collector already in, as every region entry does: the thread
        // joins the world at a safepoint, not in the middle of a collection.
        gate.enter(ts);
    }
    regionEscapeSavedDepth = 0;
}

} // namespace

TaskflowGcGate &TaskflowGcGate::instance() {
    // Never destroyed: worker threads may still hold their state while statics are torn down.
    static TaskflowGcGate *gate = new TaskflowGcGate();
    return *gate;
}

TaskflowGcGate::ThreadState &TaskflowGcGate::self() {
    thread_local ThreadState *state = nullptr;
    if (state == nullptr) {
        auto owned = std::make_unique<ThreadState>();
        nativeStackBounds(owned->stackLow, owned->stackHigh);
        std::lock_guard lock(registryMutex_);
        state = owned.get();
        threads_.push_back(std::move(owned));
    }
    return *state;
}

void TaskflowGcGate::waitForCollector() {
    // The collector holds this mutex for as long as it keeps the world stopped.
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().gcGateWaits;
    }
    std::lock_guard lock(collectorMutex_);
}

void TaskflowGcGate::collect(ThreadState &ts, std::string_view reason) {
    using namespace std::chrono_literals;
    // How long the collector waits for the other threads to leave their regions, and how long
    // polls are ignored after it gave up (doubling up to the maximum while it keeps failing).
    constexpr auto kPatience          = 500ms;
    constexpr int64_t kFirstBackoffNs = 10'000'000;
    constexpr int64_t kMaxBackoffNs   = 1'000'000'000;
    // Give-ups in a row after which a refusal stops reading as a transient and is reported as
    // what it is: the heap is not being collected while it lasts.
    constexpr uint64_t kEscalateAfterGiveUps = 3;
    static std::atomic<int64_t> backoffNs{kFirstBackoffNs};

    stats_.pendingPolls.fetch_add(1, std::memory_order_relaxed);
    // The pacing below is for a production run: it keeps the collector at a third of the run
    // however often the workers poll. A run whose work *is* the collections -- an arm under
    // collection stress, where the stress asked for a collection at every safepoint -- asks for
    // them unpaced (`std::prl gc_stress=true`), because pacing them skipped 3,525 of the 3,532
    // polls of the `_prl` arms of test/plans/stress/mm/gc_collections.plan.toml and left them with
    // 12 collections against the 3,538 the same case made on std::fvm. The give-up backoff below
    // applies either way: it is what keeps a blocked operator from deadlocking the collector.
    const bool paced   = collectionsPaced();
    const auto tooSoon = [this, paced]() {
        const int64_t now = steadyNowNs();
        if (paced && now < capUntilNs_.load(std::memory_order_relaxed)) {
            stats_.cappedPolls.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        if (now < retryAfterNs_.load(std::memory_order_relaxed)) {
            stats_.backoffPolls.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        return false;
    };
    if (tooSoon()) {
        return;
    }
    std::lock_guard collector(collectorMutex_);
    if (!camel::core::mm::detail::autoSpaceSafepointSlowPath.load(std::memory_order_acquire) ||
        tooSoon()) {
        return; // another thread collected, or gave up, while this one waited for the mutex
    }

    stopRequested_.store(true, std::memory_order_seq_cst);
    bool quiet              = false;
    const int64_t waitBegin = steadyNowNs();
    {
        std::lock_guard registry(registryMutex_);
        const auto deadline = std::chrono::steady_clock::now() + kPatience;
        for (unsigned spins = 0;; ++spins) {
            quiet = true;
            for (const auto &other : threads_) {
                if (other.get() != &ts && other->active.load(std::memory_order_seq_cst)) {
                    quiet = false;
                    break;
                }
            }
            if (quiet || std::chrono::steady_clock::now() >= deadline) {
                break;
            }
            if (spins < 128) {
                std::this_thread::yield();
            } else {
                std::this_thread::sleep_for(50us);
            }
        }
    }
    {
        const int64_t waited = steadyNowNs() - waitBegin;
        stats_.waitNs.fetch_add(waited, std::memory_order_relaxed);
        if (waited > stats_.maxWaitNs.load(std::memory_order_relaxed)) {
            stats_.maxWaitNs.store(waited, std::memory_order_relaxed);
        }
    }
    try {
        if (quiet) {
            const auto collectionsSoFar = []() {
                const auto heap = camel::core::mm::autoSpace().stats();
                return heap.majorCollections;
            };
            const uint64_t before = collectionsSoFar();
            const int64_t begin   = steadyNowNs();
            camel::core::mm::safepoint(reason);
            const int64_t end = steadyNowNs();
            stats_.collectNs.fetch_add(end - begin, std::memory_order_relaxed);
            if (const uint64_t ran = collectionsSoFar() - before; ran != 0) {
                stats_.collections.fetch_add(ran, std::memory_order_relaxed);
                if (flowsRunning_.load(std::memory_order_relaxed) > 0) {
                    stats_.collectionsInFlow.fetch_add(ran, std::memory_order_relaxed);
                }
                if (gcTraceEnabled()) {
                    std::cerr << std::format(
                        "[taskflow] gc collection: flows={} waited_ms={:.2f} took_ms={:.2f} "
                        "rss_mb={}\n",
                        flowsRunning_.load(std::memory_order_relaxed),
                        static_cast<double>(begin - waitBegin) / 1e6,
                        static_cast<double>(end - begin) / 1e6,
                        residentMegabytes());
                }
            } else {
                stats_.emptySafepoints.fetch_add(1, std::memory_order_relaxed);
            }
            // The next collection starts no sooner than twice the time this one took, so the
            // collector takes at most a third of the run however often the workers poll
            // (every graph boundary of every worker; the pacing was introduced because a
            // collection forced at every safepoint, as the GC stress modes do, was thousands of
            // full collections for a small program). A poll that found nothing to do costs
            // nothing here. A run that asked for its collections unpaced (`gc_stress=true`)
            // states no cap at all: under collection stress the collections are the run, and
            // pacing them left the `_prl` arms of gc_collections.plan.toml with 12 of them.
            if (paced) {
                capUntilNs_.store(end + 2 * (end - begin), std::memory_order_relaxed);
            }
            backoffNs.store(kFirstBackoffNs, std::memory_order_relaxed);
            consecutiveGiveUps_.store(0, std::memory_order_relaxed);
        } else {
            stats_.gaveUp.fetch_add(1, std::memory_order_relaxed);
            if (gcTraceEnabled()) {
                std::cerr << std::format(
                    "[taskflow] gc gave up: flows={} rss_mb={}\n",
                    flowsRunning_.load(std::memory_order_relaxed),
                    residentMegabytes());
            }
            const int64_t wait = backoffNs.load(std::memory_order_relaxed);
            retryAfterNs_.store(steadyNowNs() + wait, std::memory_order_relaxed);
            backoffNs.store(std::min(wait * 2, kMaxBackoffNs), std::memory_order_relaxed);
            // Escalation (C24, MG/R5/BE/6): one give-up is a transient -- an operator that blocks
            // once -- and the run goes on. A refusal that keeps repeating is not: for as long as
            // it lasts the heap is not collected at all, so the heap limit is a request rather
            // than a limit, and the loop that says "the collector will catch this" is not being
            // told the truth. Say so, on stderr and regardless of the trace switches, because a
            // user's diagnostic has to carry it: the first threshold reached and then every
            // doubling of it, which keeps a long block to a handful of lines.
            const uint64_t inARow = consecutiveGiveUps_.fetch_add(1, std::memory_order_relaxed) + 1;
            if (inARow >= kEscalateAfterGiveUps &&
                (inARow == kEscalateAfterGiveUps || (inARow & (inARow - 1)) == 0)) {
                std::cerr << std::format(
                    "[taskflow] gc: no collection for {} polls in a row: a thread has been inside "
                    "a GC region for at least {:.0f} ms (flows={} rss_mb={} reason={}); the heap "
                    "is not being collected, so its limit does not hold while this lasts. The "
                    "region a wait is taken in is what the cooperative stop cannot end: a "
                    "blocking operator leaves it (C24, MG/R5/BE/6).\n",
                    inARow,
                    static_cast<double>(kPatience.count()),
                    flowsRunning_.load(std::memory_order_relaxed),
                    residentMegabytes(),
                    reason);
            }
        }
    } catch (...) {
        stopRequested_.store(false, std::memory_order_seq_cst);
        throw;
    }
    stopRequested_.store(false, std::memory_order_seq_cst);
}

// ---------------------------------------------------------------------------------------------
// Graph plans
// ---------------------------------------------------------------------------------------------

namespace {

/// Whether the graph has an `atomic` block: its region is where the locks are taken.
bool graphHasAtomicRegion(const GCGraph *graph) {
    for (uint32_t region = 1; region < graph->regionCount(); ++region) {
        const camel::runtime::GCRegion *record = graph->region(region);
        if (record != nullptr && record->kind == camel::runtime::GCRegionKind::Atomic) {
            return true;
        }
    }
    return false;
}

} // namespace

bool TaskflowExecSchedPass::graphIsHeavy(GCGraph *graph) {
    if (graph == nullptr) {
        return true; // unknown callee
    }
    if (freedGraphs_ != nullptr && freedGraphs_->pending()) [[unlikely]] {
        dropFreedGraphs();
    }
    {
        std::lock_guard lock(heavyMutex_);
        if (auto it = heavyGraphs_.find(graph); it != heavyGraphs_.end()) {
            return it->second;
        }
    }
    // Is a graph with a heavy body reachable through direct calls? A plain search: a cycle of
    // light graphs (a recursion) stays light.
    std::vector<GCGraph *> work{graph};
    std::unordered_set<GCGraph *> seen{graph};
    bool heavy = false;
    while (!heavy && !work.empty()) {
        auto *current = work.back();
        work.pop_back();
        // What a node is and which operator it names are the face's answers; the walk keeps the
        // representation because a callee is a `GraphId` in the program's table, which the face
        // does not answer (`CalleeRef` names the value).
        // A graph with an atomic block is never run as bytecode: the block takes locks.
        if (graphHasAtomicRegion(current)) {
            heavy = true;
            break;
        }
        const camel::graph::GraphView &view = current->view();
        for (const camel::graph::NodeRef ref : view.nodes()) {
            switch (view.kindOf(ref)) {
            case camel::graph::NodeKind::Call:
                heavy = true;
                break;
            case camel::graph::NodeKind::Oper: {
                // The four kinds the view folds into `Oper` name no operator record: a node with no
                // record is what `body == nullptr` said, and it is heavy.
                if (!view.isOperRecord(ref)) {
                    heavy = true;
                    break;
                }
                // Built-in operators have an empty protocol ("std:op/add_l"); the marked ones
                // ("std:mark/...") are the higher-order ones.
                const auto &table              = OperatorTable::instance();
                const camel::core::OperId oper = view.operatorOf(ref);
                heavy                          = !table.isBuiltin(oper) || table.isMarked(oper);
                break;
            }
            case camel::graph::NodeKind::Func: {
                auto *callee = programs_.of(current).calleeOf(*current, ref);
                if (callee == nullptr) {
                    heavy = true;
                } else if (seen.insert(callee).second) {
                    work.push_back(callee);
                }
                break;
            }
            default:
                break;
            }
            if (heavy) {
                break;
            }
        }
    }
    std::lock_guard lock(heavyMutex_);
    heavyGraphs_[graph] = heavy;
    if (!heavy) {
        // Everything reachable from a light graph is light.
        for (auto *reached : seen) {
            heavyGraphs_[reached] = false;
        }
    }
    return heavy;
}

bool TaskflowExecSchedPass::reserveFreeWorker() {
    const size_t workers = std::max<size_t>(1, executor_.num_workers());
    if (workers <= 1) {
        return false;
    }
    // The reservation is the fetch_add itself: two threads that read the count before either wrote
    // it would both take a task and leave the run one worker short of what the rule promises.
    // `workers - 1` is the caller's own share: the caller keeps working while a task runs
    // elsewhere.
    const uint64_t inFlight = taskGraphsInFlight_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (inFlight > workers - 1) {
        taskGraphsInFlight_.fetch_sub(1, std::memory_order_relaxed);
        return false;
    }
    return true;
}

size_t TaskflowExecSchedPass::freeWorkerSlots() const {
    // The workers a repetition may cut itself into: every worker that is not the caller and not
    // already running a task graph, plus the caller itself (it runs a block and waits for the
    // rest). One answer, read from the pool's width and its in-flight count -- no multiple of the
    // width and no floor.
    const size_t workers = std::max<size_t>(1, executor_.num_workers());
    if (workers <= 1) {
        return 1;
    }
    const uint64_t busy = taskGraphsInFlight_.load(std::memory_order_relaxed);
    const size_t own    = workers - 1;
    const size_t free   = busy < own ? own - static_cast<size_t>(busy) : 0;
    return free + 1;
}

uint64_t TaskflowExecSchedPass::nextPlanEpoch() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

void TaskflowExecSchedPass::dropFreedGraphs() {
    // Under the plans' lock, so a thread that meets the notice while another drops what it names
    // waits for the drop instead of reading a plan that is about to go.
    std::unique_lock lock(plansMutex_);
    // An arena is dropped only while no frame of it is active. The graphs that were still busy
    // when they were freed wait here and are asked again on this entry.
    std::erase_if(pendingArenaRetire_, [this](camel::runtime::GCGraph *graph) {
        return framePool_.retireArena(graph);
    });
    const std::vector<const GCGraph *> freed = freedGraphs_->take();
    if (!freed.empty()) {
        for (const GCGraph *graph : freed) {
            plans_.erase(const_cast<GCGraph *>(graph));
        }
        // Everything keyed by the graph's address goes with the graph: its plan, its weight, and
        // its frame arena -- an arena is made for one graph's layout, and a graph that comes to
        // hold the same address later would otherwise be handed the frames of the one before it.
        for (const GCGraph *graph : freed) {
            auto *runtimeGraph = const_cast<camel::runtime::GCGraph *>(graph);
            if (!framePool_.retireArena(runtimeGraph)) {
                pendingArenaRetire_.push_back(runtimeGraph);
            }
        }
        // The plans the threads remember are by address too: a new epoch puts them all aside.
        planEpoch_ = nextPlanEpoch();
        std::lock_guard heavy(heavyMutex_);
        for (const GCGraph *graph : freed) {
            heavyGraphs_.erase(const_cast<GCGraph *>(graph));
        }
    }
    freedGraphs_->settled();
}

TaskflowExecSchedPass::GraphPlan *TaskflowExecSchedPass::planFor(GCGraph *graph) {
    GUARD(graph != nullptr, "Taskflow plan lookup requires a runtime graph.");
    if (freedGraphs_ != nullptr && freedGraphs_->pending()) [[unlikely]] {
        dropFreedGraphs();
    }
    // Every call looks the plan of its callee up. The plans a thread used last are remembered
    // per thread, so that the table and its lock, which all workers share, are only reached
    // the first time a thread meets a graph in a run.
    struct CachedPlan {
        uint64_t epoch  = 0;
        GCGraph *graph  = nullptr;
        GraphPlan *plan = nullptr;
    };
    thread_local std::array<CachedPlan, 128> cache{};
    const auto key     = reinterpret_cast<uintptr_t>(graph);
    CachedPlan &cached = cache[(key >> 4 ^ key >> 11 ^ key >> 18) % cache.size()];
    if (cached.epoch == planEpoch_ && cached.graph == graph) [[likely]] {
        return cached.plan;
    }
    GraphPlan *plan = nullptr;
    {
        std::shared_lock lock(plansMutex_);
        if (auto it = plans_.find(graph); it != plans_.end()) {
            plan = it->second.get();
        }
    }
    if (plan == nullptr) {
        // Built outside the lock; two workers that meet a graph for the first time may both
        // build it, and the first to publish wins. A published plan is never changed or
        // removed while the run lasts.
        auto built = buildGraphPlan(graph);
        std::unique_lock lock(plansMutex_);
        auto [it, inserted] = plans_.try_emplace(graph, std::move(built));
        (void)inserted;
        plan = it->second.get();
    }
    cached = {planEpoch_.load(), graph, plan};
    return plan;
}

bool TaskflowExecSchedPass::boundedLight(GraphPlan &plan) {
    if (const int8_t known = plan.boundedLightState.load(std::memory_order_relaxed); known >= 0) {
        return known != 0;
    }
    // Light (graphIsHeavy) and without a cycle of calls. Two workers may both work it out;
    // they find the same.
    bool bounded = !graphIsHeavy(plan.graph);
    if (bounded) {
        // 1: being visited (reaching it again is a recursion), 2: done.
        std::unordered_map<GCGraph *, uint8_t> state;
        std::function<bool(GCGraph *)> acyclic = [&](GCGraph *current) {
            if (state.size() > 256) {
                return false; // not worth more: taken as unbounded
            }
            state[current] = 1;
            for (auto it = current->nodes().begin(); it != current->nodes().end(); ++it) {
                const auto *node = *it;
                if (node == nullptr || node->kind != GCNodeKind::Func) {
                    continue;
                }
                auto *callee = programs_.of(current).calleeOf(*current, it.ref());
                if (callee == nullptr) {
                    return false;
                }
                const auto found = state.find(callee);
                if (found == state.end() ? !acyclic(callee) : found->second == 1) {
                    return false;
                }
            }
            state[current] = 2;
            return true;
        };
        bounded = acyclic(plan.graph);
    }
    plan.boundedLightState.store(bounded ? 1 : 0, std::memory_order_relaxed);
    return bounded;
}

std::unique_ptr<TaskflowExecSchedPass::GraphPlan>
TaskflowExecSchedPass::buildGraphPlan(GCGraph *graph) {
    auto plan      = std::make_unique<GraphPlan>();
    plan->graph    = graph;
    plan->execPlan = camel::runtime::execPlanOf(*graph);
    plan->shared   = plan->execPlan.get();
    // The plan's own print of its fork points, when the run asks for it: what a scheduler would
    // read about the rounds of every repetition (camel/execute/fork_points.h). Off by default, so
    // every other run's output stays as it was.
    if (options_.planPrint) {
        camel::runtime::printForkPoints(*plan->shared, stderr);
    }
    plan->topo     = plan->shared->topo;
    // The ExecNode records of the linear order, read once here: the shared classifier takes one
    // and the linear, range and node-body paths classify a node on every round or task. They
    // borrow the graph and this plan's shared arrays, which the plan holds and keeps alive.
    plan->execNodes = plan->shared->nodesOfTopo();

    // Tail position, by the rule every back end shares (ExecPlan::tailCalls).
    plan->lastNode       = plan->shared->tailValueRef;
    plan->lastNodeIsBranchValue = plan->shared->tailValueIsBranch;
    plan->anchorOk       = plan->shared->tailAnchorOk;
    plan->tailCalls      = plan->shared->tailCalls;

    // Where each operator of the graph reads its arguments, and room for the operator itself
    // once it has been resolved (executePreparedOperator).
    plan->opers.resize(graph->nodeCount());
    // The function each operator node was resolved to, once it has run: the scheduler's own table,
    // kept for this graph version rather than in the plan, which is an immutable fact of the graph.
    plan->resolvedOpers = std::make_unique<std::atomic<operator_t>[]>(graph->nodeCount());
    for (gc_node_ref_t ref : plan->topo) {
        if (ref >= plan->opers.size() || requireNode(graph, ref)->kind != GCNodeKind::Oper) {
            continue;
        }
        PreparedOper &oper = plan->opers[ref];
        oper.withBegin     = static_cast<uint32_t>(plan->operArgs.size());
        for (gc_node_ref_t inputRef : graph->withInputsOf(ref)) {
            plan->operArgs.push_back(dataIndexOf(graph, inputRef));
        }
        oper.normBegin = static_cast<uint32_t>(plan->operArgs.size());
        for (gc_node_ref_t inputRef : graph->normInputsOf(ref)) {
            plan->operArgs.push_back(dataIndexOf(graph, inputRef));
        }
        oper.end      = static_cast<uint32_t>(plan->operArgs.size());
        oper.prepared = true;
        // Whether its kernel may leave the region, from the declaration the operator carries.
        oper.outsideRegionKernel =
            OperatorTable::instance().outsideRegionKernel(graph->nodeBodyAs<GCOperBody>(ref)->oper);
        // Whether the result arrives later, from the same record: a fact the walk and the
        // structured plan both read once here, at plan build, and never again.
        oper.arrivesLater =
            OperatorTable::instance().arrivesLater(graph->nodeBodyAs<GCOperBody>(ref)->oper);
    }

    // What the walk does at each node of the linear order, and -- for an operator whose function is
    // a plain pointer -- everything its call needs. Both are facts of this graph version, so they
    // are read once here, and a round reads them off the plan (see runNodesInRange). The `opers`
    // table above is filled by this loop, so the steps that copy from it come after it. The action
    // is the shared classifier's answer; the operator declarations it was formerly sorted by are
    // cached as `operMode`, which the range path still reads for a shaped operator.
    plan->linearSteps.resize(plan->topo.size());
    for (size_t i = 0; i < plan->topo.size(); ++i) {
        LinearStep &step        = plan->linearSteps[i];
        const NodeAction action = nodeActionOf(*graph, plan->execNodes[i], plan->shared->step[i]);
        step.action             = action;
        if (action != NodeAction::Oper && action != NodeAction::Shaped) {
            continue;
        }
        const gc_node_ref_t ref = plan->topo[i];
        const size_t position   = ref < plan->shared->topoIndexByRef.size()
                                      ? plan->shared->topoIndexByRef[ref]
                                      : camel::runtime::ExecPlan::kNotInPlan;
        step.resultSlot         = static_cast<uint32_t>(dataIndexOf(graph, ref));
        step.resultType         = graph->node(ref)->dataType();
        step.attrs              = graph->nodeAttrs(ref);
        step.oper               = graph->nodeBodyAs<GCOperBody>(ref)->oper;
        const auto &table       = OperatorTable::instance();
        step.operMode           = table.isMarked(step.oper)      ? LinearOperMode::Marked
                                  : table.callsGraphs(step.oper) ? LinearOperMode::CallsGraphs
                                                                 : LinearOperMode::Plain;
        // A row at this position is a counted handle's hold or give-back (exec_plan.cpp,
        // applyRefEntriesAtPosition). Most positions have none, and a call with none is not one:
        // the table is the one `applyRefEntriesAtPosition` would walk, so skipping the call when it
        // is empty skips nothing that would have run.
        step.hasRows = !plan->shared->refActionsAt(position).empty();
        if (ref < plan->opers.size() && plan->opers[ref].prepared) {
            step.withBegin           = plan->opers[ref].withBegin;
            step.normBegin           = plan->opers[ref].normBegin;
            step.end                 = plan->opers[ref].end;
            step.outsideRegionKernel = plan->opers[ref].outsideRegionKernel;
        }
    }

    if (!forceLinear_) {
        try {
            buildStructuredPlan(*plan);
            plan->structured = true;
        } catch (const PlanMismatch &mismatch) {
            plan->scopes.clear();
            plan->branches.clear();
            plan->structured = false;
            plan->refusal    = mismatch.reason;
            if (options_.diag) {
                std::cerr << std::format(
                    "[taskflow] graph '{}' is evaluated node by node: {}\n",
                    graph->name(),
                    mismatch.reason);
            }
        }
    }
    // Which repetitions may run their rounds in blocks (runEachInBlocks): an EACH whose two regions
    // hold no other repetition and no tail call. A repetition is either wholly in blocks or wholly
    // linear, and the linear walk reads the answer without a lock.
    plan->eachInBlocks.assign(plan->shared->loops.size(), 0);
    {
        const auto &loops = plan->shared->loops;
        for (size_t l = 0; l < loops.size(); ++l) {
            const auto &loop = loops[l];
            if (loop.join == camel::runtime::ExecLoop::Join::Loop) {
                continue; // a LOOP carries state: its rounds have an order
            }
            if (loop.delivers) {
                // A construct that delivers its sequence as a stream is not run where it stands:
                // the linear walk writes its recipe and skips its rounds, so its blocks never run
                // either (design/release streams 2.4).
                continue;
            }
            if (loop.cursorSlot != UINT32_MAX) {
                // A space the rounds pull from has no round count before the first pull: a stream's
                // elements do not exist until a round asks for one, and a space of several
                // sequences may hold one beside a counted component (`ExecLoop::cursorSlot`,
                // exec_plan.h). Blocks are cut from that count and each one is handed the rounds it
                // owns, so this repetition runs the linear way instead, where the rounds are pulled
                // one at a time by the same loop events every back end that walks the plan uses
                // (loop_frame.h, `openStreamConsumption`). This is not a refusal and nothing is
                // said about it: the shape has no count to split, so there is no other way it could
                // have run.
                continue;
            }
            // `Arrived` is deliberately not a reason to skip: a counted repetition whose rounds may
            // run in blocks collects them in the order they finish (runEachInBlocks). A stream
            // space is skipped above for its cursor, not for its join: its rounds are pulled one at
            // a time, so the order they finish in is the order of their positions.
            bool plain = true;
            for (size_t other = 0; other < loops.size() && plain; ++other) {
                if (other == l) {
                    continue;
                }
                const auto &o = loops[other];
                if (o.guard) {
                    continue; // the test before a condition, not a repetition
                }
                // A repetition that starts inside this one would be entered from several blocks at
                // once; one this repetition stands inside of would enter it again every round.
                if (o.begin >= loop.begin && o.begin <= loop.position) {
                    plain = false;
                }
                if (o.begin < loop.begin && o.position >= loop.begin) {
                    plain = false;
                }
            }
            // A tail call leaves the graph, not the round: it has no meaning inside a block.
            for (size_t at = loop.begin; plain && at <= loop.position; ++at) {
                const gc_node_ref_t ref = plan->topo[at];
                if (ref < plan->graph->nodeCount() && plan->isTailCall(ref)) {
                    plain = false;
                }
            }
            plan->eachInBlocks[l] = plain ? 1 : 0;
        }
    }
    if (plan->structured && options_.diag) {
        size_t parallelScopes = 0;
        size_t chains         = 0;
        for (const auto &scope : plan->scopes) {
            if (!scope->sequential) {
                ++parallelScopes;
                chains += scope->chains.size();
            }
        }
        std::cerr << std::format(
            "[taskflow] graph '{}': {} scope(s), {} run as task graphs ({} tasks)\n",
            graph->name(),
            plan->scopes.size(),
            parallelScopes,
            chains);
    }
    if (options_.segments) {
        printSegments(*plan);
    }
    return plan;
}

/// `segments=true`: what the plan cut, read back. Reads the plan only; the run is not changed.
///
///   [taskflow] segments 'main': 2 segment(s), 3 chain(s), 9 operator(s)
///   [taskflow] segments 'main' segment 0 (top): 12 item(s), 2 chain(s), as tasks
///   [taskflow] segments 'main' segment 0 chain 0: 7 item(s)
///   [taskflow] segments 'main' segment 0 chain 0 -> 1
///   [taskflow] segments 'main' segment 1 (arm 0 of #57): 4 item(s), inline
///   [taskflow] segments 'main' oper :io/println #18: segment 0 chain 1
void TaskflowExecSchedPass::printSegments(const GraphPlan &plan) const {
    if (plan.graph == nullptr) {
        return;
    }
    const std::string name = plan.graph->name();
    if (!plan.structured) {
        std::cerr << std::format(
            "[taskflow] segments '{}': no segments, evaluated node by node: {}\n",
            name,
            plan.refusal.empty() ? "task graphs are switched off" : plan.refusal);
        return;
    }
    size_t chains    = 0;
    size_t operators = 0;
    for (const auto &scope : plan.scopes) {
        chains += scope->chains.size();
    }
    for (gc_node_ref_t ref : plan.topo) {
        if (ref < plan.graph->nodeCount() &&
            requireNode(plan.graph, ref)->kind == GCNodeKind::Oper) {
            ++operators;
        }
    }
    std::cerr << std::format(
        "[taskflow] segments '{}': {} segment(s), {} chain(s), {} operator(s)\n",
        name,
        plan.scopes.size(),
        chains,
        operators);
    for (size_t s = 0; s < plan.scopes.size(); ++s) {
        const PlanScope &scope = *plan.scopes[s];
        if (scope.parentScope < 0) {
            std::cerr << std::format(
                "[taskflow] segments '{}' segment {} (top): {} item(s), {} chain(s), {}\n",
                name,
                s,
                scope.items.size(),
                scope.chains.size(),
                scope.sequential ? "inline" : "as tasks");
            continue;
        }
        const auto &parent = *plan.scopes[static_cast<size_t>(scope.parentScope)];
        const gc_node_ref_t pick =
            scope.parentItem < parent.items.size() &&
                    parent.items[scope.parentItem].branch < plan.branches.size()
                ? plan.branches[parent.items[scope.parentItem].branch].pick
                : kInvalidNodeRef;
        std::cerr << std::format(
            "[taskflow] segments '{}' segment {} (arm of #{}): {} item(s), {} chain(s), {}, after "
            "segment {} item {}\n",
            name,
            s,
            pick,
            scope.items.size(),
            scope.chains.size(),
            scope.sequential ? "inline" : "as tasks",
            scope.parentScope,
            scope.parentItem);
    }
    for (size_t s = 0; s < plan.scopes.size(); ++s) {
        const PlanScope &scope = *plan.scopes[s];
        for (size_t c = 0; c < scope.chains.size(); ++c) {
            std::cerr << std::format(
                "[taskflow] segments '{}' segment {} chain {}: {} item(s)\n",
                name,
                s,
                c,
                scope.chains[c].size());
        }
        for (const auto &[from, to] : scope.chainEdges) {
            std::cerr << std::format(
                "[taskflow] segments '{}' segment {} chain {} -> {}\n",
                name,
                s,
                from,
                to);
        }
    }
    for (gc_node_ref_t ref : plan.topo) {
        if (ref >= plan.graph->nodeCount() ||
            requireNode(plan.graph, ref)->kind != GCNodeKind::Oper) {
            continue;
        }
        const std::string uri(plan.graph->nodeBodyAs<GCOperBody>(ref)->uri());
        int32_t segment = -1;
        int32_t chain   = -1;
        for (size_t s = 0; s < plan.scopes.size() && segment < 0; ++s) {
            const PlanScope &scope = *plan.scopes[s];
            for (size_t c = 0; c < scope.chains.size() && segment < 0; ++c) {
                for (const PlanItem &item : scope.chains[c]) {
                    if (item.node == ref) {
                        segment = static_cast<int32_t>(s);
                        chain   = static_cast<int32_t>(c);
                        break;
                    }
                }
            }
            for (size_t i = 0; i < scope.items.size() && segment < 0; ++i) {
                if (scope.items[i].node == ref) {
                    segment = static_cast<int32_t>(s);
                    chain   = -1;
                    break;
                }
            }
        }
        if (chain < 0) {
            std::cerr << std::format(
                "[taskflow] segments '{}' oper {} #{}: segment {}, inline\n",
                name,
                uri,
                ref,
                segment);
        } else {
            std::cerr << std::format(
                "[taskflow] segments '{}' oper {} #{}: segment {} chain {}\n",
                name,
                uri,
                ref,
                segment,
                chain);
        }
    }
}

// The plan's regions, read into the scheduler's own plan: which piece of a graph one activation
// runs, which of its nodes are the items of that piece in the linear order, how those items are
// ordered against each other, and which runs of them nothing can run beside. That cut is the
// plan's answer (camel/runtime/exec_plan.h, "The regions of the graph, and the chains inside
// them", worked out by `planRegions`) and is one answer for every back end; what is built here is
// what this scheduler reads while it runs, and nothing is cut here.
//
// The two readings of an item list -- "the item after this one waits for it" and "the place this
// item's value is first read at" -- are the scheduler's own (design principles 3.6, `runScope`
// and `runItems`), and they are read off the plan's edges: the graph before the transitive
// reduction for a region's list, the reduced graph for the copies a chain holds, which is the pair
// the cut itself is cut from.
void TaskflowExecSchedPass::buildStructuredPlan(GraphPlan &plan) {
    using camel::runtime::ExecBranch;
    using camel::runtime::ExecPlan;
    const ExecPlan &shared = *plan.shared;
    if (!shared.regionsBuilt) {
        throw PlanMismatch{
            shared.regionRefusal.empty() ? std::string("the plan holds no regions")
                                         : shared.regionRefusal};
    }

    const auto itemOf = [](const ExecPlan::ExecItem &from, uint32_t position) {
        PlanItem item;
        item.node     = from.node;
        item.position = position;
        item.branch   = from.branch;
        switch (from.kind) {
        case ExecPlan::ExecItemKind::Call:
            item.kind = ItemKind::Call;
            break;
        case ExecPlan::ExecItemKind::Mark:
            item.kind = ItemKind::Mark;
            break;
        case ExecPlan::ExecItemKind::NativeCall:
            item.kind = ItemKind::NativeCall;
            break;
        case ExecPlan::ExecItemKind::Branch:
            item.kind = ItemKind::Branch;
            break;
        case ExecPlan::ExecItemKind::Leaf:
            item.kind = ItemKind::Leaf;
            break;
        }
        item.tailCall   = from.tailCall;
        item.afterTail  = from.afterTail;
        item.leaveAfter = from.leaveAfter;
        return item;
    };

    plan.scopes.clear();
    plan.branches.clear();
    plan.scopes.reserve(shared.regions.size());
    for (const ExecPlan::ExecRegion &region : shared.regions) {
        auto scope         = std::make_unique<PlanScope>();
        scope->parentScope = region.parent;
        scope->parentItem  = region.parentItem;
        scope->depth       = region.depth;
        scope->sequential  = region.sequential;
        scope->items.reserve(region.itemCount);
        for (uint32_t k = 0; k < region.itemCount; ++k) {
            const uint32_t itemIndex = shared.regionItems[region.itemBegin + k];
            const uint32_t position  = itemIndex < shared.itemHeadPlaces.size()
                                           ? shared.itemHeadPlaces[itemIndex]
                                           : ExecPlan::kNotInPlan;
            scope->items.push_back(itemOf(shared.items[itemIndex], position));
        }
        const size_t n = scope->items.size();
        std::vector<std::vector<uint32_t>> next(n);
        for (uint32_t edge = region.edgeBegin; edge < region.edgeBegin + region.edgeCount; ++edge) {
            next[shared.regionEdgeFrom[edge]].push_back(shared.regionEdgeTo[edge]);
        }
        for (size_t i = 0; i < n; ++i) {
            scope->items[i].valueReadAt =
                next[i].empty() ? static_cast<uint32_t>(n) : next[i].front();
            if (i + 1 < n) {
                scope->items[i].nextWaits = std::binary_search(
                    next[i].begin(),
                    next[i].end(),
                    static_cast<uint32_t>(i + 1));
            }
        }
        if (!region.sequential) {
            std::vector<std::vector<uint32_t>> reduced(n);
            for (uint32_t edge = region.reducedBegin;
                 edge < region.reducedBegin + region.reducedCount;
                 ++edge) {
                reduced[shared.regionReducedFrom[edge]].push_back(shared.regionReducedTo[edge]);
            }
            constexpr uint32_t kNoPlace = std::numeric_limits<uint32_t>::max();
            std::vector<uint32_t> placeInChain(n, kNoPlace);
            scope->chains.reserve(region.chainCount);
            for (uint32_t c = 0; c < region.chainCount; ++c) {
                const uint32_t begin = shared.regionChainStarts[region.chainBegin + c];
                const uint32_t end   = shared.regionChainStarts[region.chainBegin + c + 1];
                std::vector<uint32_t> places;
                places.reserve(end - begin);
                for (uint32_t k = begin; k < end; ++k) {
                    places.push_back(shared.regionChains[k]);
                }
                std::vector<PlanItem> items;
                items.reserve(places.size());
                for (const uint32_t place : places) {
                    items.push_back(scope->items[place]);
                    placeInChain[place] = static_cast<uint32_t>(items.size() - 1);
                }
                for (size_t p = 0; p < places.size(); ++p) {
                    if (p + 1 < places.size()) {
                        items[p].nextWaits = std::binary_search(
                            reduced[places[p]].begin(),
                            reduced[places[p]].end(),
                            places[p + 1]);
                    }
                    // The chain's own list: the first item of this chain that reads the value, or
                    // the end of the chain when the reader is in another one (it runs after this
                    // chain's last item, so the join goes at the end of this list).
                    uint32_t readAt = static_cast<uint32_t>(places.size());
                    for (const uint32_t succ : reduced[places[p]]) {
                        const uint32_t at = placeInChain[succ];
                        if (at != kNoPlace && at > p && at < readAt) {
                            readAt = at;
                        }
                    }
                    items[p].valueReadAt = readAt;
                }
                scope->chains.push_back(std::move(items));
            }
            for (uint32_t edge = region.chainEdgeBegin;
                 edge < region.chainEdgeBegin + region.chainEdgeCount;
                 ++edge) {
                scope->chainEdges.emplace_back(
                    shared.regionChainEdgeFrom[edge],
                    shared.regionChainEdgeTo[edge]);
            }
        }
        plan.scopes.push_back(std::move(scope));
    }
    plan.branches.reserve(shared.branches.size());
    for (const ExecBranch &branch : shared.branches) {
        PlanBranch projected;
        projected.pick = branch.pick;
        projected.join = branch.value;
        projected.armScopes.reserve(branch.armCount);
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t armRegion = shared.branchArmRegion[branch.armBegin + arm];
            projected.armScopes.push_back(
                armRegion == ExecPlan::kNoRegion ? -1 : static_cast<int32_t>(armRegion));
        }
        plan.branches.push_back(std::move(projected));
    }
}

// ---------------------------------------------------------------------------------------------
// Regions: the producer side of a stream loop
// ---------------------------------------------------------------------------------------------

std::unique_ptr<camel::core::exec::StreamActivity> TaskflowExecSchedPass::openRegion(
    const ::Stream &recipe, std::shared_ptr<TaskflowExecSchedPass> owner) {
    GUARD(recipe.isRegion(), "A region's consumption is opened from a region recipe.");
    const camel::runtime::Program *program = recipe.program();
    GUARD(program != nullptr, "A region recipe names the program its graph is read in.");
    auto *graph = const_cast<camel::runtime::GCGraph *>(program->graph(recipe.graphId()));
    GUARD(graph != nullptr, "A region recipe names a graph its program no longer holds.");

    // The opener that consumes a region recipe makes a pass of its own (the end of this file), so
    // that pass has no run yet. Its walk still reads callee tables and plans from the program the
    // recipe names; borrow that program rather than opening a run of its own, because the stream
    // value and this activity may outlive the run that owns the program. A pass that is already
    // running (a caller that opens a region itself) keeps its own run.
    if (programs_.main() == nullptr) {
        programs_.borrow(program);
    }

    // The construct the recipe names, in the plan of the graph it names: a pull runs the rounds of
    // that repetition, not the whole graph, and the recipe's number is the place its repetition has
    // in the plan, so the two cannot disagree about which one they mean.
    GraphPlan *plan                          = planFor(graph);
    const camel::runtime::ExecPlan &execPlan = *plan->shared;
    GUARD(
        recipe.construct() < execPlan.loops.size(),
        std::format(
            "A region recipe names the construct {} of a plan that has {} of them.",
            recipe.construct(),
            execPlan.loops.size()));
    const camel::runtime::ExecLoop *construct = &execPlan.loops[recipe.construct()];
    GUARD(
        construct->delivers,
        "A region recipe names a repetition that does not deliver its sequence as a stream.");

    // The consumption's frames are its own: a producer that stops between two pulls outlives the
    // frames opened after it, and the pool hands frames back last in, first out (frame.h,
    // `ActiveFrameStore`). The store is the collector's way to them, and the activity holds it.
    auto frames = std::make_unique<ctx::ActiveFrameStore>(true, &context_->frameActivities());
    frames->registerGcTracer();
    ctx::Frame *pooled = framePool_.acquire(graph->frameLayout());
    // What the run starts with, put back where the graph's constructs read it: the graph's
    // parameters first, then what the construct read from outside it, in the one place every back
    // end asks (`putRecipeCapturesBack`), which also refuses a recipe holding a different number of
    // values than these slots.
    camel::execute::putRecipeCapturesBack(execPlan, *graph, *construct, recipe.captures(), *pooled);
    ctx::Frame *held = frames->adopt(pooled);
    framePool_.release(pooled);

    // What the repetition the recipe names says it is: a producer's walk runs that repetition's
    // rounds at the events the plan laid out, so the shape the plan gave it -- a stream to pull one
    // element from, a space counted by index, a sequence delivered as a stream -- is the shape the
    // walk will meet. Saying it here puts that shape beside the run that used it.
    if (options_.diag) {
        std::cerr << std::format(
            "[taskflow] region '{}': produced loop join={} hasCond={} cursorSlot={} "
            "intervalIterates={} delivers={}\n",
            graph->name(),
            static_cast<int>(construct->join),
            construct->hasCond,
            construct->cursorSlot,
            construct->intervalIterates,
            construct->delivers);
    }
    PrlRegionWalk walk;
    walk.resume(static_cast<size_t>(construct->begin), construct);

    /// One consumption of a region recipe: the walk that runs the producer, the frames it runs in,
    /// and the element it last stopped with. A pull is one round of the repetition, which goes on
    /// from where the walk stopped and stops again at the event that ends that round.
    class WalkActivity final : public camel::core::exec::StreamActivity {
      public:
        WalkActivity(
            std::shared_ptr<TaskflowExecSchedPass> owner, camel::core::context::Context *context,
            GraphPlan *plan, ctx::Frame *frame, std::unique_ptr<ctx::ActiveFrameStore> frames,
            PrlRegionWalk walk, const camel::runtime::ExecLoop *loop)
            : owner_(std::move(owner)), context_(context), plan_(plan), frame_(frame),
              frames_(std::move(frames)), walk_(walk), loop_(loop) {}

        camel::core::exec::StreamAnswer resume() override {
            if (faulted_) {
                return camel::core::exec::StreamAnswer::End;
            }
            // The region is the producer's own and is not kept: it is entered for the round this
            // pull runs and left when the round is over, so a thread that runs a round leaves the
            // regions empty for the collector at every stop between two pulls.
            TaskflowGcRegion region;
            region.enter();
            started_ = true;
            try {
                if (loop_->runWindow > 1) {
                    return resumeWindowed(region);
                }
                // A round that handed out a run yields that run's elements before the walk runs
                // another round; the run lives in the round value the frame keeps until the next
                // round overwrites it.
                if (pending_.kind != camel::execute::detail::DeliveringRun::Kind::None) {
                    if (yieldPendingRun()) {
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    pending_ = {};
                }
                for (;;) {
                    walk_.yielded = false;
                    std::atomic<uint32_t> tailNode{0};
                    std::atomic<uint32_t> tailPosition{camel::runtime::ExecPlan::kNotInPlan};
                    owner_->runLinearBody(
                        *plan_,
                        frame_,
                        tailNode,
                        tailPosition,
                        region,
                        walk_.position,
                        &walk_);
                    if (!walk_.yielded) {
                        frames_->markNormalEnd();
                        return camel::core::exec::StreamAnswer::End;
                    }
                    if (!(loop_->delivers && loop_->handsOutARun)) {
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    pending_ = camel::execute::detail::beginDeliveringRun(*frame_, *loop_);
                    if (pending_.kind == camel::execute::detail::DeliveringRun::Kind::None) {
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    if (yieldPendingRun()) {
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    pending_ = {};
                }
            } catch (const Diagnostic &fault) {
                if (faultIsolationDepth() != 0 && isIsolatedFault(fault)) {
                    fault_        = fault;
                    faulted_      = true;
                    walk_.yielded = false;
                    return camel::core::exec::StreamAnswer::Fault;
                }
                throw;
            } catch (const camel::core::error::RuntimeFault &fault) {
                if (faultIsolationDepth() != 0 && isIsolatableFault(fault.diag())) {
                    auto site = makeGraphExecutionSite(
                        context_->sourceContext(),
                        frame_ != nullptr ? frame_->runtimeGraph() : nullptr,
                        0,
                        "taskflow");
                    fault_        = reportRuntimeFault(*context_, fault, site);
                    faulted_      = true;
                    walk_.yielded = false;
                    return camel::core::exec::StreamAnswer::Fault;
                }
                throw;
            }
        }
        bool done() const override { return faulted_ || (started_ && !walk_.yielded); }
        bool fault(Diagnostic &diagnosed) const override {
            if (!faulted_) {
                return false;
            }
            diagnosed = fault_;
            return true;
        }
        bool delivered(slot_t &element) const override {
            if (!walk_.yielded) {
                return false;
            }
            element = walk_.answer;
            return true;
        }
        bool endedWith(slot_t &value) const override {
            if (faulted_ || !done() || frame_ == nullptr || loop_ == nullptr) {
                return false;
            }
            return camel::execute::endedWithRepetition(*frame_, *loop_, value);
        }

      private:
        /// One pull of an Arrived EACH over a counted space: each round's stream run is opened as
        /// the round ends, up to the window, and the live runs are read round-robin. A run that
        /// ends leaves the window and the next round's run takes its place.
        camel::core::exec::StreamAnswer resumeWindowed(TaskflowGcRegion &region) {
            for (;;) {
                while (!exhausted_ && window_.active < camel::runtime::kEachRunWindow) {
                    const uint32_t slot = window_.freeSlot();
                    if (slot == UINT32_MAX) {
                        break;
                    }
                    walk_.yielded = false;
                    std::atomic<uint32_t> tailNode{0};
                    std::atomic<uint32_t> tailPosition{camel::runtime::ExecPlan::kNotInPlan};
                    owner_->runLinearBody(
                        *plan_,
                        frame_,
                        tailNode,
                        tailPosition,
                        region,
                        walk_.position,
                        &walk_);
                    if (!walk_.yielded) {
                        exhausted_ = true;
                        break;
                    }
                    const uint32_t activation = loop_->runCursorSlot + slot;
                    const camel::execute::detail::DeliveringRun run =
                        camel::execute::detail::beginDeliveringRunAt(*frame_, *loop_, activation);
                    if (run.kind == camel::execute::detail::DeliveringRun::Kind::Stream) {
                        window_.open(slot, run);
                    }
                }
                walk_.yielded = false;
                while (window_.active > 0) {
                    const uint32_t slot = window_.nextActive();
                    if (slot == UINT32_MAX) {
                        break;
                    }
                    slot_t element = NullSlot;
                    if (camel::execute::detail::nextDeliveringRunElement(
                            *frame_,
                            *loop_,
                            window_.runs[slot],
                            element)) {
                        walk_.answer  = element;
                        walk_.yielded = true;
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    window_.drop(slot);
                }
                if (exhausted_) {
                    frames_->markNormalEnd();
                    walk_.yielded = false;
                    return camel::core::exec::StreamAnswer::End;
                }
            }
        }

        bool yieldPendingRun() {
            slot_t element = NullSlot;
            if (!camel::execute::detail::nextDeliveringRunElement(
                    *frame_,
                    *loop_,
                    pending_,
                    element)) {
                pending_ = {};
                return false;
            }
            walk_.answer  = element;
            walk_.yielded = true;
            noteDelivered();
            return true;
        }

        std::shared_ptr<TaskflowExecSchedPass> owner_;
        camel::core::context::Context *context_;
        GraphPlan *plan_   = nullptr;
        ctx::Frame *frame_ = nullptr;
        /// The frames this consumption holds: the walk's, kept alive and traced for as long as the
        /// activity is, so a producer that stopped between two pulls keeps what it computed.
        std::unique_ptr<ctx::ActiveFrameStore> frames_;
        PrlRegionWalk walk_;
        const camel::runtime::ExecLoop *loop_ = nullptr;
        bool started_ = false;
        camel::execute::detail::DeliveringRun pending_{};
        camel::execute::detail::EachRunWindow window_;
        bool exhausted_ = false;
        bool faulted_   = false;
        Diagnostic fault_;
    };

    return std::make_unique<WalkActivity>(
        std::move(owner),
        context_.get(),
        plan,
        held,
        std::move(frames),
        walk,
        construct);
}

namespace {

/// The scheduler's answer to `camel::core::exec::regionOpener()`: one consumption of a region
/// recipe, whose producer the taskflow walks drive (stream_activity.h). Installed where this pass
/// runs, so a run of any other back end finds the slot as that back end left it.
std::unique_ptr<camel::core::exec::StreamActivity> openRegionOnTaskflow(const ::Stream &recipe) {
    GUARD(recipe.program() != nullptr, "A region recipe names the program its graph is read in.");
    auto pass = std::make_shared<TaskflowExecSchedPass>(recipe.program()->context());
    return pass->openRegion(recipe, pass);
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------------------------

const camel::runtime::Program *
TaskflowExecSchedPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph = program->root();
    GUARD(graph != nullptr, "Taskflow requires a non-null runtime root graph.");
    // The run's clock: this pass's virtual mode is the run's until the run ends. The fallback to
    // the node VM below runs inside this scope, so it inherits the mode instead of inventing one.
    camel::execute::ClockRunScope clockScope(context_->arrivalTable(), virtualClock());
    // A JOIN's segments are run by the consumer that pulls the join, one segment at a time and
    // with a stop at the segment's end. This scheduler has no join activity yet, so a program whose
    // reachable graphs hold one runs on the node VM's interpreter: the same program, the same
    // values, the same order of segments -- the join is simply pulled on the one thread that runs
    // it. The fallback is decided before any plan or thread state is built.
    {
        bool hasJoin = false;
        for (camel::runtime::GCGraph *reachable :
             camel::runtime::collectReachableGraphs(*program, graph)) {
            const auto reachablePlan = reachable->execPlan();
            if (!reachablePlan->joins.empty()) {
                hasJoin = true;
                break;
            }
        }
        if (hasJoin) {
            NodeVMSchedPass fallback(context_);
            return fallback.apply(program, os);
        }
    }
    if (camel::profile::enabled()) {
        camel::profile::setBackend("std::prl");
    }
    camel::execute::RunScope runScope(programs_, *context_, program);
    // The root activation reads the tables of the program the run was given; a call through a
    // function value changes this for the activation it enters and restores it on return.
    const InheritedProgram runProgram(TaskflowGcGate::instance().self(), program);

    forceLinear_ = options_.linear;
    fanOutAll_   = options_.fanOutAll;
    // Nothing about the machine is read into a limit here: the only machine fact the granularity
    // rule needs is the pool's width, and it asks for it where it is used (`reserveFreeWorker`).
    gcTraceFlag().store(options_.gcStats >= 2, std::memory_order_relaxed);
    // A run whose work is the collection stress asks for its collections one for one
    // (`gc_stress=true`); every other run keeps the gate's pacing.
    TaskflowGcGate::instance().setCollectionsPaced(!options_.gcStress);
    if constexpr (camel::profile::kProfile) {
        taskGraphBaseline_ = camel::profile::counters::totals();
        threadBaseline_      = camel::profile::counters::rows();
        threadReportStartNs_ = steadyNowNs();
    }
    {
        std::lock_guard lock(heavyMutex_);
        heavyGraphs_.clear();
    }
    {
        std::unique_lock lock(plansMutex_);
        plans_.clear();
        planEpoch_ = nextPlanEpoch();
    }
    freedGraphs_ = context_->watchFreedGraphs();
    const bool gcStats = options_.gcStats > 0;
    TaskflowGcGate::instance().resetStats();
    // The one scheduler of the process says how a wait announces itself, so that a blocking
    // operator can take its thread out of its region for the wait. A run that
    // asks for the old behaviour (`blocking_leaves=false`) clears the pair instead: the wait then
    // holds the region and a collector that finds it gives up, which is the path the escalation
    // diagnostic reports on.
    if (options_.blockingLeaves) {
        camel::core::mm::setBlockingWaitHooks(taskflowRegionEscapeEnter, taskflowRegionEscapeLeave);
    } else {
        camel::core::mm::setBlockingWaitHooks(nullptr, nullptr);
    }
    // And how a long native kernel announces itself, so that an operator whose declaration says
    // its kernel may run outside the region can take its thread out for it (mm/native_kernel.h).
    // The permission is per call and comes from that declaration, so a kernel of an operator that
    // declared nothing stays inside whatever this pair says: the pair only opens the door.
    camel::core::mm::setNativeKernelHooks(taskflowRegionEscapeEnter, taskflowRegionEscapeLeave);
    prepareBytecodeHandoff(graph);
    // The bytecode side of the run, on the line after the collector's.
    const auto reportHandoff = [this]() {
        if (handoff_) {
            const auto stats = handoff_->stats();
            std::cerr << std::format(
                "[taskflow] bytecode: graphs={} bytecodes={} calls={} interpreters={} "
                "appended={}\n",
                stats.graphs,
                stats.bytecodes,
                stats.calls,
                stats.interpreters,
                stats.appended);
        } else {
            std::cerr << "[taskflow] bytecode: off\n";
        }
    };
    // The wait path has its own line, asked for by `wait_stats=true`: it is a diagnostic of
    // which kernels a run stopped at and which stayed blocking, not a second gate. The counts
    // are kept only by a profile build (`camel/profile/build_mode.h`); a Release build names
    // them as not recorded, and a run that does not ask prints nothing either way.
    const auto reportWaitStats = [this]() {
        if (!options_.waitStats) {
            return;
        }
        if constexpr (camel::profile::kProfile) {
            TaskflowBytecodeHandoff::Stats stats;
            if (handoff_) {
                stats = handoff_->stats();
            }
            std::cerr << std::format(
                "[prl-wait] suspends={} resumes={} due_now={} fallback_nested={} "
                "fallback_producer={} fallback_other={}\n",
                stats.suspends,
                stats.resumes,
                stats.dueNow,
                stats.fallbackNested,
                stats.fallbackProducer,
                stats.fallbackOther);
        } else {
            std::cerr
                << "[prl-wait] counts not recorded: suspends, resumes, due_now, fallback_nested, "
                   "fallback_producer and fallback_other are kept only by a profile build "
                   "(`npm run profile`), and this build is not one.\n";
        }
    };
    try {
        slot_t result = NullSlot;
        {
            // The entry graph is called like any other graph: a program with nothing to
            // parallelise runs as bytecode from here. The calling thread's own work on the entry
            // graph is one stretch of busy time, as a task's is (`evalGraphTF`).
            const camel::profile::counters::BusyScope busy;
            TaskflowGcRegion region;
            result = callGraph(
                graph,
                nullptr,
                region,
                [](Frame *) {},
                /*callerWaitsOnCall=*/false,
                /*allowWait=*/executor_.num_workers() == 1);
        }
        context_->captureProcessExitCode(graph, result);
    } catch (Diagnostic &fault) {
        if (gcStats) {
            TaskflowGcGate::instance().reportStats(std::cerr);
            reportHandoff();
        }
        reportWaitStats();
        // The one fault that ends the run is recorded here, after everything that had started
        // has ended (raiseFault only describes a fault). Recording gives the diagnostic back
        // to be thrown, or throws itself when the sink stops at the first error.
        auto reporter = context_->runtimeErrorReporter();
        if (!fault.persisted && reporter && reporter->sink()) {
            throw reporter->sink()->add(std::move(fault));
        }
        throw;
    } catch (...) {
        if (gcStats) {
            TaskflowGcGate::instance().reportStats(std::cerr);
            reportHandoff();
        }
        reportWaitStats();
        throw;
    }
    if (options_.stats) {
        // The granularity rule, as the run asked it: one line, written only when the run asks for
        // it, so the output of every other run stays as it was. `asked` counts the scopes that
        // reached the question with something to split; each one is then `taken` by a free worker,
        // runs `in_place`, or -- in the `fanout_all` comparison reading -- is `forced` out without
        // asking the pool. The three answers add up: `taken + in_place + forced == asked`. The
        // numbers are a diagnostic and exist only in the profile build
        // (camel/profile/build_mode.h); a Release build says which reading is missing instead of
        // printing zeros.
        //
        // `mask` is the cores this process may run on, read here from the process's own affinity
        // (`ctx::hardwareThreadCount`, `sched_getaffinity`), not from the machine's total and not
        // from anything the caller wrote down: it is the figure the pool above was capped at, so
        // `workers <= mask` is the one statement this line makes about the width the run really
        // had. A reading of that width taken outside the process is a prediction about this number.
        if constexpr (camel::profile::kProfile) {
            const camel::profile::counters::ThreadCounts total = camel::profile::counters::since(
                taskGraphBaseline_,
                camel::profile::counters::totals());
            std::cerr << std::format(
                "[taskflow] grain: asked={} taken={} in_place={} forced={} workers={} mask={}\n",
                total.grainAsked,
                total.grainTaken,
                total.grainInPlace,
                total.grainForced,
                executor_.num_workers(),
                ctx::hardwareThreadCount());
        } else {
            std::cerr << "[taskflow] grain counts not recorded: asked, taken, in_place and forced "
                         "are kept only by a profile build (`npm run profile`), and this build is "
                         "not one.\n";
        }
    }
    if (gcStats) {
        TaskflowGcGate::instance().reportStats(std::cerr);
        if constexpr (camel::profile::kProfile) {
            const camel::profile::counters::ThreadCounts total = camel::profile::counters::since(
                taskGraphBaseline_,
                camel::profile::counters::totals());
            reportHandoff();
            // The count means what it says and nothing more: it is how often the reservation was
            // taken, which is a number about the run's shape and the pool, not a limit the run was
            // held to. `workers` is printed beside it for the same reason the grain line prints it.
            std::cerr << std::format(
                "[taskflow] run: task_graphs={} workers={}\n",
                total.taskGraphs,
                executor_.num_workers());
            // What each thread did with its time and where it could have waited. Busy is what the
            // work itself recorded (element chunks and hosted calls); what is left of the run is
            // time in the executor's own queue, which this tree does not own and cannot count.
            reportThreads();
        } else {
            // A Release build has the numbers nowhere: saying which diagnosis is missing is what
            // keeps the line from reading as "the run started no task graphs".
            std::cerr
                << "[taskflow] counts not recorded: task_graphs is kept only "
                   "by a profile build (`npm run profile`), and this build is not one; `gc_stats` "
                   "printed the allocator's statistics above and nothing else.\n";
            std::cerr << "[taskflow] counts not recorded: the per-thread busy time, the frame "
                         "pool's takes and gives and the GC gate's wait count are kept only by a "
                         "profile build (`npm run profile`), and this build is not one.\n";
        }
    }
    // Every profile run of the pass, whatever it asked to be printed: the wait share is a reading
    // of the run, not one of the diagnostic counters `gc_stats` turns on.
    if constexpr (camel::profile::kProfile) {
        reportJoinWait();
    }
    reportWaitStats();
    return nullptr;
}

void TaskflowExecSchedPass::reportThreads() {
    if constexpr (!camel::profile::kProfile) {
        return;
    }
    const std::vector<camel::profile::counters::ThreadCounts> now =
        camel::profile::counters::rows();
    // The run's own clock, from the moment its records were taken: what a thread did not spend
    // working is the rest of it. That rest is mostly the executor's queue, which this tree does not
    // own -- the reading says how much of the wall was not the work, not what it was.
    const double wallMs = static_cast<double>(steadyNowNs() - threadReportStartNs_) / 1e6;
    const auto total =
        camel::profile::counters::since(taskGraphBaseline_, camel::profile::counters::totals());
    std::string busy;
    std::string idle;
    for (size_t i = 0; i < now.size(); ++i) {
        const uint64_t before = i < threadBaseline_.size() ? threadBaseline_[i].busyNs : 0;
        const double busyMs   = static_cast<double>(now[i].busyNs - before) / 1e6;
        if (i != 0) {
            busy += ',';
            idle += ',';
        }
        busy += std::format("{:.1f}", busyMs);
        idle += std::format("{:.1f}", std::max(0.0, wallMs - busyMs));
    }
    std::cerr << std::format(
        "[taskflow] threads: count={} wall_ms={:.1f} busy_ms=[{}] idle_ms=[{}]\n",
        now.size(),
        wallMs,
        busy,
        idle);
    std::cerr << std::format(
        "[taskflow] pool: take={} give={} empty={} over={}\n",
        total.frameTake,
        total.frameGive,
        total.frameListEmpty,
        total.frameListOver);
    std::cerr << std::format("[taskflow] waits: gc_gate={}\n", total.gcGateWaits);
}

void TaskflowExecSchedPass::reportJoinWait() {
    if constexpr (!camel::profile::kProfile) {
        return;
    }
    // The wait for a handed-off activation, in the units and the shape the workstation's runner
    // reads it in: nanoseconds over the threads (the numerator of the wait share), the worker count
    // and the run's wall clock (its denominator), then the reporting thread's own share. The two
    // lines are one reading, printed once per run; `joinWaitNs` is counted per thread at the wait
    // itself, so the sum is thread time and the denominator is thread time too.
    const camel::profile::counters::ThreadCounts total =
        camel::profile::counters::since(taskGraphBaseline_, camel::profile::counters::totals());
    const std::uint64_t wallNs =
        static_cast<std::uint64_t>(std::max<int64_t>(0, steadyNowNs() - threadReportStartNs_));
    const std::uint64_t workers = static_cast<std::uint64_t>(executor_.num_workers());
    std::cerr << std::format(
        "[prl-join] join_wait_ns={} workers={} wall_ns={}\n",
        total.joinWaitNs,
        workers,
        wallNs);
    std::cerr << std::format(
        "[prl-join-main] join_wait_ns={} wall_ns={}\n",
        camel::profile::counters::thread().joinWaitNs,
        wallNs);
}

slot_t TaskflowExecSchedPass::evalGraphTF(GCGraph *graph, Frame *frame) {
    GUARD(graph != nullptr, "Taskflow evaluation requires a runtime graph.");
    // This task's time on the thread's record: the whole of what the thread does for the task is
    // below, nested calls included, so one scope here counts the work once and nothing below needs
    // its own (a scope per call would count the same work again at every level).
    const camel::profile::counters::BusyScope busy;
    TaskflowGcRegion region;
    return evalGraph(graph, frame, region);
}

slot_t TaskflowExecSchedPass::evalGraph(
    GCGraph *graph, Frame *frame, TaskflowGcRegion &region, GraphPlan *plan,
    bool callerWaitsOnCall) {
    GUARD(graph != nullptr, "Taskflow evaluation requires a runtime graph.");
    const camel::runtime::Program *entryProgram = region.thread().program;
    if (entryProgram == nullptr || !entryProgram->contains(graph)) {
        entryProgram = &programs_.of(graph);
    }
    const InheritedProgram graphProgram(region.thread(), entryProgram);
    Frame *currFrame = frame;
    if (plan == nullptr) {
        plan = planFor(graph);
    }
    std::atomic<uint32_t> tailNode{kInvalidNodeRef};
    std::atomic<uint32_t> tailPosition{camel::runtime::ExecPlan::kNotInPlan};

    // The frames this activation runs tail calls in, one per graph, with the plan of the graph:
    // [0] is the caller's frame, the others were taken here and go back to the pool when the
    // activation ends. Graphs that tail-call each other in a cycle (a recursive function whose
    // `if` arms are graphs of their own makes a cycle of three or four) then alternate between
    // the frames they already have. With a single spare frame every step of a cycle of three
    // gave a frame back and took another, and looked its plan up again: two mutexes of the
    // pool and the lock of the plan table per tail call, shared by all workers.
    struct TailFrames {
        struct Entry {
            GCGraph *graph  = nullptr;
            Frame *frame    = nullptr;
            GraphPlan *plan = nullptr;
        };
        TaskflowFramePool &pool;
        std::array<Entry, 4> entries{};
        size_t count  = 0;
        size_t victim = 0;
        // The frame the activation ends on, when this walk took it: its kept references transfer to
        // the caller. Every other frame here was left by a tail call and gives everything back.
        Frame *normalFrame = nullptr;
        ~TailFrames() {
            for (size_t i = 1; i < count; ++i) {
                entries[i].frame->releaseHeldCounts(entries[i].frame == normalFrame);
                pool.release(entries[i].frame);
            }
        }
    } tailFrames{.pool = framePool_};
    tailFrames.entries[0] = {graph, frame, plan};
    tailFrames.count      = 1;

    for (;;) {
        // Nothing of this graph instance is in flight here: every live value is in a frame.
        region.safepoint("taskflow graph boundary");

        if (plan->structured) {
            // The call site's answer is the entry scope's own. A graph reached through a tail call
            // is entered with nothing after it in the caller, which is the tail call's point: the
            // only step this walk has left is the join of the answer. Every round of this loop is
            // such a graph, so from the second round on the answer is the same one every time --
            // the caller waits -- and a tail chain stays on the thread it started on instead of
            // handing its arm out once per round.
            runScope(
                *plan,
                *plan->scopes.front(),
                currFrame,
                tailNode,
                tailPosition,
                region,
                callerWaitsOnCall);
            callerWaitsOnCall = true;
        } else {
            runLinearBody(*plan, currFrame, tailNode, tailPosition, region);
        }

        const gc_node_ref_t tailRef = tailNode.load(std::memory_order_acquire);
        if (tailRef == kInvalidNodeRef) {
            break;
        }
        const uint32_t tailPos = tailPosition.load(std::memory_order_acquire);
        tailNode.store(kInvalidNodeRef, std::memory_order_relaxed);
        tailPosition.store(camel::runtime::ExecPlan::kNotInPlan, std::memory_order_relaxed);

        // A tail call whose input carries a failure the callee does not take at that position does
        // not run either: the callee is not entered and this graph's frame is not replaced
        // (camel/execute/operator_call.h, `runNode`). The
        // failure goes into the call's slot and its rows run, and the graph's answer -- its tail
        // value -- is the failure. Both walks that reach this loop (the structured walk and
        // `runLinearBody`) store their tail node here, so the gate is shared by the two.
        {
            const auto tailSite =
                camel::execute::siteOfNode(plan->graph, *currFrame, tailRef, tailPos);
            if (camel::execute::faultOfInputs(tailSite).has_value()) {
                (void)camel::execute::runNode(tailSite, [] { return NullSlot; });
                break;
            }
        }

        // Tail call: the frame protocol of the node-by-node evaluator. A self call refills
        // the frame in place; two graphs calling each other alternate between two frames.
        region.enter();
        auto *callerGraph = plan->graph;
        const bool indirect = callerGraph->view().kindOf(tailRef) == camel::graph::NodeKind::Call;
        GCGraph *target     = nullptr;
        const camel::runtime::Program *tailProgram = nullptr;
        if (indirect) {
            const auto withInputs = callerGraph->withInputsOf(tailRef);
            GUARD(!withInputs.empty(), "Taskflow tail CALL must have function input.");
            Function *func =
                currFrame->get<Function *>(dataIndexOf(callerGraph, withInputs.front()));
            target      = func ? programs_.graphOf(func) : nullptr;
            tailProgram = func != nullptr ? func->program() : nullptr;
            if (target == nullptr) {
                camel::core::error::throwUnmaterializedCallTarget();
            }
        } else {
            tailProgram = &activeProgram(region.thread(), callerGraph);
            target      = tailProgram->calleeOf(*callerGraph, tailRef);
            GUARD(target != nullptr, "Taskflow tail FUNC target graph is null.");
        }
        GraphPlan *targetPlan = planFor(target);
        target                = targetPlan->graph;
        if (tailProgram != nullptr) {
            region.thread().program = tailProgram;
        }
        // The entry graph's call of its callee keeps an activation of its own and counts, and a
        // callee whose exit turns faults into errors opens a boundary of its own: neither is a
        // replacement. Both run the call position as an ordinary call, with its rows and count.
        if (region.thread().callDepth == 0 || opensFaultBoundary(target)) {
            const slot_t result =
                executeCallNodeWithRows(callerGraph, tailRef, tailPos, currFrame, region);
            tailFrames.normalFrame = currFrame;
            return result;
        }
        // What the call writes into the target frame is read before the caller frame may be
        // reused or released; a self call would otherwise overwrite its own arguments.
        camel::execute::StagedIndirectCall staged;
        std::vector<slot_t> directValues;
        std::vector<camel::runtime::gc_data_idx_t> directDstSlots;
        if (indirect) {
            staged = camel::execute::stageIndirectCall(currFrame, callerGraph, tailRef, target);
        } else {
            // Direct tail calls bind their arguments from the source frame; stage them here so
            // the source rows (a handoff empties the slot) can run before the target is filled and
            // a self call does not read values it has already overwritten.
            const auto callerNorm = callerGraph->normInputsOf(tailRef);
            const auto callerWith = callerGraph->withInputsOf(tailRef);
            const auto targetNorm = target->normPorts();
            const auto targetWith = target->withPorts();
            auto stageArg         = [&](gc_node_ref_t arg, gc_node_ref_t port) {
                const GCNode *argNode  = callerGraph->node(arg);
                const GCNode *portNode = target->node(port);
                GUARD(
                    argNode != nullptr && portNode != nullptr,
                    "Direct tail argument/port is null.");
                directDstSlots.push_back(portNode->dataIndex);
                directValues.push_back(currFrame->get<slot_t>(argNode->dataIndex));
            };
            for (size_t i = 0; i < callerNorm.size() && i < targetNorm.size(); ++i) {
                stageArg(callerNorm[i], targetNorm[i]);
            }
            for (size_t i = 0; i < callerWith.size() && i < targetWith.size(); ++i) {
                stageArg(callerWith[i], targetWith[i]);
            }
        }
        Frame *const lastFrame = currFrame;
        const auto fill        = [&](Frame *dest) {
            if (indirect) {
                camel::execute::fillFrameFromStagedIndirectCall(dest, staged);
            } else {
                for (size_t i = 0; i < directDstSlots.size(); ++i) {
                    dest->set(directDstSlots[i], directValues[i]);
                }
                camel::runtime::shareCallArgumentsForSecondName(*target, dest);
            }
        };
        // The source's pre/post rows run before the target is filled, and the call's own result
        // slot is cleared without a count: the result belongs to the target, which writes it where
        // the caller reads it.
        camel::execute::applyTailCallRows(camel::execute::planOf(*currFrame), currFrame, tailPos);
        if (const GCNode *tailNode = callerGraph->node(tailRef);
            tailNode != nullptr && tailNode->dataIndex != 0) {
            currFrame->set(tailNode->dataIndex, NullSlot);
        }
        // The source activation ends at its tail call: the rows above handed the arguments on and
        // what the frame still holds is not the target's. Its target is filled from the staged
        // values, so nothing of this frame is read after this point.
        lastFrame->releaseHeldCounts(false);
        if (target == callerGraph) {
            fill(currFrame);
            camel::execute::applyCalleeIncoming(*targetPlan->shared, currFrame);
            continue;
        }
        TailFrames::Entry *entry = nullptr;
        for (size_t i = 0; i < tailFrames.count; ++i) {
            if (tailFrames.entries[i].graph == target) {
                entry = &tailFrames.entries[i];
                break;
            }
        }
        if (entry == nullptr) {
            // The image entry is the tail target's activation program's. A plan's entry was made
            // for the program it was prepared under; a tail call through a function value whose
            // program has no entry for the graph walks instead of running another program's code.
            size_t tailBytecodeEntry = targetPlan->bytecodeEntry;
            if (handoff_ != nullptr) {
                if (const auto imageEntry = handoff_->entryOf(target, tailProgram)) {
                    tailBytecodeEntry = *imageEntry;
                } else if (tailBytecodeEntry != kNoBytecode) {
                    tailBytecodeEntry = kNoBytecode;
                }
            }
            if (tailBytecodeEntry != kNoBytecode) {
                // A tail call of a serial graph: the rest of this activation is the callee, and
                // the callee runs as bytecode. Its value is this activation's value. The call
                // replaces the one open for this activation, so the count is the thread's as
                // it stands. (A serial graph tail-calls serial graphs only: nothing comes back
                // here.)
                return handoff_->call(tailBytecodeEntry, target, region, [&](Frame *dest) {
                    fill(dest);
                    camel::execute::applyCalleeIncoming(*targetPlan->shared, dest);
                });
            }
            if (tailFrames.count < tailFrames.entries.size()) {
                entry = &tailFrames.entries[tailFrames.count];
            } else {
                // Full: replace one that is neither the caller's frame nor the frame the
                // arguments are about to be read from.
                do {
                    tailFrames.victim = tailFrames.victim % (tailFrames.entries.size() - 1) + 1;
                    entry             = &tailFrames.entries[tailFrames.victim];
                } while (entry->frame == lastFrame);
                entry->frame->releaseHeldCounts(false);
                framePool_.release(entry->frame);
                // Keep the table consistent should the two calls below throw.
                *entry = tailFrames.entries[tailFrames.count - 1];
                --tailFrames.count;
                entry = &tailFrames.entries[tailFrames.count];
            }
            *entry = {target, framePool_.acquire(target->frameLayout()), targetPlan};
            ++tailFrames.count;
        }
        plan      = entry->plan;
        currFrame = entry->frame;
        fill(currFrame);
        camel::execute::applyCalleeIncoming(*targetPlan->shared, currFrame);
    }

    region.enter();
    const slot_t result    = camel::execute::readRuntimeGraphReturn(plan->graph, currFrame);
    tailFrames.normalFrame = currFrame;
    return result;
}

void TaskflowExecSchedPass::runScope(
    GraphPlan &plan, PlanScope &scope, Frame *frame, std::atomic<uint32_t> &tailNode,
    std::atomic<uint32_t> &tailPosition, TaskflowGcRegion &region, bool callerWaitsOnThisItem) {
    // A piece of work is handed to the pool when the thread that would hand it out has a step of
    // its own to run while the piece is out, and a worker is free at that moment; otherwise it runs
    // where it is. That is the whole rule, and this is the only place it is asked (design
    // principles 3.6, work-first). Nothing about the piece is read to answer it -- not how deep in
    // a recursion it sits, not where it was entered from, not what the plan guessed it costs.
    // `fanout_all` is the comparison reading: it hands every scope the planner can split out and
    // ignores both halves of the answer -- the caller's next step and the free worker -- which is
    // how a reading can come from the program rather than the rule.
    //
    // The step of its own is a dependency the plan already states, and it is what "independent"
    // means here: an ordered operator is not a special case, it is the shape whose step i is always
    // followed by the join of step i (`fold`, `scan`, `pairwise_fold`, `pairwise_scan` and
    // `foreach` all wait for the step before starting the next one). The thread arriving here is
    // inside one item list, and the item it runs next is the one the plan puts after the item it is
    // at; when that item waits for this one, the thread can only wait, so the work is not
    // independent and it runs in place. `PlanItem::nextWaits` is that answer for the step after an
    // item of the same list, filled once per list from the edges the items were ordered by
    // (buildStructuredPlan). Where a list ends, or where the step after the item is a node of the
    // item rather than the next item -- the join of a branch -- the item cannot answer it, and the
    // walk states it instead (`callerWaitsOnThisItem`).
    //
    // A scope that came out as one chain answers the same question from the other side: the
    // arriving thread has no second chain of its own to run while the first is out. It is inlined
    // for that reason, not as a granularity judgement, and before the reservation, so that a piece
    // nothing is split from does not spend one.
    const bool callerWaits = callerWaitsOnThisItem;
    const bool oneChain = scope.chains.size() <= 1;
    if (oneChain || nativeStackIsTight(region.thread())) {
        runItems(plan, scope.items, frame, tailNode, tailPosition, region, true);
        return;
    }
    const bool forced = fanOutAll_;
    // What a dispatch costs, and what a scope has to carry to repay it, read in the one unit this
    // pass can count: plan items. The dispatch -- the reservation, the flow's submit, the wake and
    // the join -- is measured at about 33 us of CPU (`map_chunks` at eight threads: 7.7 s of CPU
    // over 229 966 dispatches, against 687 ms of CPU for the same program on one thread). A cheap
    // item -- a leaf, an operator this back end runs in place -- is measured at about 0.2 us of CPU
    // in that program (687 ms over 1.69 million items), so a scope repays a dispatch at about 165
    // of them, and the floor sits well below that, at 32.
    //
    // The count is a cost estimate, and one kind of item is not one cheap thing: a call to a graph
    // (`ItemKind::Call`) costs what the callee costs, which this estimate cannot see, so a scope of
    // the caller's own walk that holds one is eligible whatever its size. That is the answer for a
    // scope the walk reached on its own; a scope reached from inside a repetition's round is not
    // asked that question, because a round is already the answer a repetition got from the pool.
    // The rounds of an EACH were split across the free workers (`runEachInBlocks`,
    // `freeWorkerSlots`
    // -- that is the one place a round runs), so the scopes inside a round are that round's work:
    // handing them out asks the pool the same question a second time, for a piece of work that is
    // parallel already. They are measured by their own count, calls included as one item, and stay
    // in place below 32. The fact is on the thread (`ThreadState::inRound`) rather than on the
    // scope: a graph has one plan for every call site its callers make (`planFor`), so the same
    // function is the work of a round at one call and the walk's own work at another.
    //
    // Placed before the reservation, like the one-chain answer: a piece that is not handed out must
    // not spend a worker's slot. `fanout_all` skips it, being the reading taken without the rule.
    constexpr size_t kMinItemsWorthADispatch = 32;
    // A call to a graph is read as what the plan says the item is, not from any name: the item kind
    // is the one `startPendingCall` hands out, and a call in tail position is a call to a graph all
    // the same, since the graph it enters is what the thread then runs.
    bool holdsAGraphCall = false;
    if (!region.thread().inRound) {
        for (const PlanItem &item : scope.items) {
            if (item.kind == ItemKind::Call) {
                holdsAGraphCall = true;
                break;
            }
        }
    }
    if (!forced && !holdsAGraphCall && scope.items.size() < kMinItemsWorthADispatch) {
        if constexpr (camel::profile::kProfile) {
            camel::profile::counters::ThreadCounts &counts = camel::profile::counters::thread();
            ++counts.grainAsked;
            ++counts.grainInPlace;
        }
        runItems(plan, scope.items, frame, tailNode, tailPosition, region, true);
        return;
    }
    if (callerWaits && !forced) {
        // Reached the question with something to split, and the plan's answer is that the calling
        // thread has nowhere else to put itself: `asked`, answered `in_place`.
        if constexpr (camel::profile::kProfile) {
            camel::profile::counters::ThreadCounts &counts = camel::profile::counters::thread();
            ++counts.grainAsked;
            ++counts.grainInPlace;
        }
        runItems(plan, scope.items, frame, tailNode, tailPosition, region, true);
        return;
    }
    const bool reserved = !forced && reserveFreeWorker();
    if constexpr (camel::profile::kProfile) {
        // The rule's own account, one count per scope that reached the question: `asked`, and then
        // its one answer. A forced scope is counted as asked and as forced, never as taken or in
        // place: `fanout_all` is the reading taken without the answer, so a reader can subtract it
        // (`taken + in_place + forced == asked`).
        camel::profile::counters::ThreadCounts &counts = camel::profile::counters::thread();
        ++counts.grainAsked;
        if (forced) {
            ++counts.grainForced;
        } else if (reserved) {
            ++counts.grainTaken;
        } else {
            ++counts.grainInPlace;
        }
    }
    if (!forced && !reserved) {
        runItems(plan, scope.items, frame, tailNode, tailPosition, region, true);
        return;
    }
    // The reservation is given back however this runs out -- the flow finishing, a failure in the
    // middle, an exception on the way -- because the next scope on any thread asks the same
    // question and must get the truth.
    const WorkerHold hold(taskGraphsInFlight_, reserved);

    std::unique_ptr<FlowInstance> instance;
    {
        std::lock_guard lock(scope.poolMutex);
        if (!scope.idle.empty()) {
            instance = std::move(scope.idle.back());
            scope.idle.pop_back();
        }
    }
    if (!instance) {
        instance           = std::make_unique<FlowInstance>();
        FlowInstance *self = instance.get();
        std::vector<tf::Task> tasks;
        tasks.reserve(scope.chains.size());
        for (size_t chain = 0; chain < scope.chains.size(); ++chain) {
            tasks.push_back(instance->flow
                                .emplace([this, self, planPtr = &plan, scopePtr = &scope, chain]() {
                                    // Nothing may escape into the executor: the first failure is
                                    // kept for the thread that runs this scope, and the chains of
                                    // the scope that have not started are skipped.
                                    if (self->failed.load(std::memory_order_acquire)) [[unlikely]] {
                                        return;
                                    }
                                    try {
                                        TaskflowGcRegion taskRegion;
                                        InheritedDepth inherited(
                                            taskRegion.thread(),
                                            self->parentDepth,
                                            self->parentDomain);
                                        const InheritedRound inRound(
                                            taskRegion.thread(),
                                            self->parentInRound);
                                        const InheritedProgram programScope(
                                            taskRegion.thread(),
                                            self->parentProgram);
                                        runItems(
                                            *planPtr,
                                            scopePtr->chains[chain],
                                            self->frame,
                                            *self->tailNode,
                                            *self->tailPosition,
                                            taskRegion);
                                    } catch (...) {
                                        self->failed.store(true, std::memory_order_release);
                                        std::lock_guard lock(self->errorMutex);
                                        if (!self->error) {
                                            self->error = std::current_exception();
                                        }
                                    }
                                })
                                .name("CHAIN"));
        }
        for (const auto &[from, to] : scope.chainEdges) {
            tasks[from].precede(tasks[to]);
        }
    }

    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().taskGraphs;
    }
    instance->frame           = frame;
    instance->tailNode        = &tailNode;
    instance->tailPosition    = &tailPosition;
    instance->parentDepth     = region.thread().callDepth;
    instance->parentDomain    = region.thread().faultDomain;
    instance->parentInRound   = region.thread().inRound;
    instance->parentProgram   = region.thread().program;
    region.leave(); // the calling thread waits for (and helps with) the tasks from here on
    runOnExecutor(instance->flow);
    std::exception_ptr error = std::exchange(instance->error, nullptr);
    instance->failed.store(false, std::memory_order_relaxed);
    {
        std::lock_guard lock(scope.poolMutex);
        scope.idle.push_back(std::move(instance));
    }
    if (error) {
        std::rethrow_exception(error);
    }
}

void TaskflowExecSchedPass::runItems(
    GraphPlan &plan, std::span<const PlanItem> items, Frame *frame, std::atomic<uint32_t> &tailNode,
    std::atomic<uint32_t> &tailPosition, TaskflowGcRegion &region, bool walkIsScopeItems) {
    // The work one thread does for one chain of a scope: the stretch a scope task is counted by. A
    // chain run inside another stretch (the entry graph's own items, a nested call) counts nothing
    // here.
    const camel::profile::counters::BusyScope busy;
    auto *graph = plan.graph;
    // The calls this walk has out. The two children of a node are independent pieces of the same
    // rule, so the walk holds two slots: a walk that could hold only one dives into
    // one subtree while the other waits for a reservation, and a refused reservation then runs two
    // calls in a row on that one thread -- their waits add up where their work should.
    std::array<PendingCall, kMaxPendingCalls> pending{};
    size_t index = 0;
    // The walk may be unwinding past a handed-out call: the wait still has to happen before the
    // frame goes back to the pool, so it is the one thing this function does on every way out.
    struct AbandonOnUnwind {
        TaskflowExecSchedPass &pass;
        std::array<PendingCall, kMaxPendingCalls> &pending;
        TaskflowGcRegion &region;
        ~AbandonOnUnwind() {
            for (PendingCall &call : pending) {
                pass.abandonPendingCall(region, call);
            }
        }
    } abandonOnUnwind{*this, pending, region};
    for (const PlanItem &item : items) {
        // Every call whose value is needed at this item is joined before it runs: a call the step
        // after it waits for (`PlanItem::nextWaits`) is joined there, and one the step after it
        // does not wait for is joined one item later, where the plan stops promising that the value
        // is not needed. The two child calls of a node are therefore both out until the node that
        // reads them.
        for (PendingCall &call : pending) {
            if (call.live && call.joinAt <= index) {
                joinPendingCall(plan, items[call.item], frame, region, call);
            }
        }
        // What each kind does about the GC region while it runs, one sentence each. A kind added
        // here has to say it too: `scripts/check-prl-item-disposition.mjs` reads the answer out of
        // the case body, and a kind whose body says nothing about the region is a gap and not a
        // default (`Call` was the one kind that neither left nor polled, so a walk of
        // back-to-back calls held the region for a whole run).
        //   Leaf        enters for the node and leaves after it when the plan says the operator can
        //               run long (`item.leaveAfter`);
        //   Call        holds the region across the call and takes a safepoint at its boundary;
        //   NativeCall  an operator of a module: leaves the region for it, always;
        //   Mark        the scheduler runs the element calls itself: leaves the region for them;
        //   Branch      takes a safepoint at the arm boundary and enters for the arm.
        switch (item.kind) {
        case ItemKind::Leaf: {
            if (item.afterTail && tailNode.load(std::memory_order_acquire) != kInvalidNodeRef) {
                break; // an item after the tail value: the walk counts it and runs nothing
            }
            region.enter();
            (void)executeLinearNode(graph, item.node, item.position, frame, &plan, &region);
            if (item.leaveAfter) {
                // An operator of a module can run for long; do not keep a collector waiting
                // for the next one as well.
                region.leave();
            }
            break;
        }
        case ItemKind::Call:
            if (item.tailCall) {
                tailPosition.store(item.position, std::memory_order_release);
                tailNode.store(item.node, std::memory_order_release);
                break;
            }
            // The step this item's caller runs next is the item after this one in the list it is
            // run from, and the plan says whether it waits for this call (`PlanItem::nextWaits`,
            // design principles 3.6). Either answer leaves the call a piece of work the caller may
            // hand out: when the next step waits, the caller has nothing of its own to run and
            // waits for this call here; when it does not, the caller runs that step while the
            // worker runs the call. What the answer decides is where the walk joins (joinAt),
            // not whether the call may be handed out -- the two children of a node are both out
            // until the node that reads them, which is the item the plan points at
            // (`PlanItem::valueReadAt`; the item after a call is not that node when an argument is
            // computed between two calls).
            if (walkIsScopeItems) {
                bool handedOut = false;
                for (PendingCall &call : pending) {
                    if (call.live) {
                        continue;
                    }
                    handedOut = startPendingCall(plan, item, frame, region, call);
                    if (handedOut) {
                        call.item   = index;
                        call.joinAt = item.valueReadAt != 0
                                          ? item.valueReadAt
                                          : (item.nextWaits ? index + 1 : index + 2);
                    }
                    // The rule refused (no free worker): the caller runs the call. Asking the other
                    // slot would be the same question to the same pool.
                    break;
                }
                if (handedOut) {
                    break;
                }
            }
            (void)executeCallNodeWithRows(
                graph,
                item.node,
                item.position,
                frame,
                region,
                item.nextWaits);
            // The region was held across the call and its value is read from the frame here, so the
            // wait for a collector goes at the call's boundary, where every live value of this
            // thread sits in a frame: the same safepoint the graph boundary (`evalGraph`) and a
            // loop round
            // (`runLinearBody`) take, written the way the `Branch` case below writes it -- it
            // leaves the region only when a collector wants it empty, and comes straight back.
            region.safepoint("taskflow call boundary");
            region.enter();
            break;
        case ItemKind::NativeCall:
            if (item.afterTail && tailNode.load(std::memory_order_acquire) != kInvalidNodeRef) {
                break; // an item after the tail value: the walk counts it and runs nothing
            }
            region.leave();
            (void)executePreparedOperator(graph, item.node, item.position, frame, &plan);
            break;
        case ItemKind::Mark:
            region.leave();
            (void)executeLinearMarkedOperator(graph, item.node, item.position, frame, plan.shared);
            break;
        case ItemKind::Branch: {
            const PlanBranch &branch = plan.branches[item.branch];
            region.safepoint("taskflow branch boundary");
            region.enter();
            const size_t arm = camel::execute::selectRuntimeBranchArm(graph, branch.pick, frame);
            const auto *execBranch = camel::execute::runtimeBranchOf(*plan.shared, branch.pick);
            frame->set(execBranch->choiceSlot, static_cast<Int32>(arm));
            if (arm >= branch.armScopes.size()) {
                throw std::runtime_error("Taskflow PICK arm index is out of range.");
            }
            if (const int32_t armScope = branch.armScopes[arm]; armScope >= 0) {
                // An arm is never answered with "the caller has nothing else to run", and that is
                // not a granularity judgement: it is what the question is about. An arm's caller
                // waits for the arm's value in every case -- the join below reads it, or the graph
                // hands its answer on and leaves -- so that answer is true of every arm and
                // distinguishes none of them; `PlanItem::nextWaits` cannot state it either, since
                // the join is a node of this item and not the item after it. What an arm's own work
                // says about it is said by its shape, in `runItems` (one chain runs in place,
                // several ask the pool), and the entry scope's `callerWaits` is about the entry
                // scope: the thread that took an activation has nothing else of its own, which says
                // nothing about the chains of an arm inside it. Passing that answer down answered
                // every arm of every activation in place, so a call whose arm holds two unordered
                // calls ran whole on the one thread that took the activation and no recursion could
                // nest a dispatch, however wide the pool was.
                const bool armCallerWaits = false;
                runScope(
                    plan,
                    *plan.scopes[static_cast<size_t>(armScope)],
                    frame,
                    tailNode,
                    tailPosition,
                    region,
                    armCallerWaits);
            }
            if (item.afterTail && tailNode.load(std::memory_order_acquire) != kInvalidNodeRef) {
                break; // the arm ended in a tail call: there is no value to join
            }
            region.enter();
            (void)executeLinearNode(graph, branch.join, execBranch->merge, frame, &plan, &region);
            break;
        }
        }
        ++index;
    }
    // The calls still out at the end of the list: nothing after them here, so the walk is where
    // they are waited for.
    for (PendingCall &call : pending) {
        if (call.live) {
            joinPendingCall(plan, items[call.item], frame, region, call);
        }
    }
}

namespace {

/// The rounds `frame` says the repetition `loop` has: the length of its array, or the difference of
/// the two bounds of its range (taken the way the round loop takes them, so no array of a range is
/// ever built). The array is read through `eachIterableArray`, the one place that checks the value
/// in the slot is the array the plan says it is, so this back end refuses the same value as the
/// three that walk the plan.
size_t eachRoundCount(Frame &frame, const camel::runtime::ExecLoop &loop) {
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

/// The index of the repetition whose Begin event is at topo index `at`, or SIZE_MAX.
size_t eachStartingAt(const camel::runtime::ExecPlan &plan, size_t at) {
    for (const uint32_t code : plan.loopEventsAt(at)) {
        if (camel::runtime::execLoopEventOf(code) == camel::runtime::ExecLoopEvent::Begin) {
            return camel::runtime::execLoopIndexOf(code);
        }
    }
    return SIZE_MAX;
}

/// Whether the join's value is one round's result, which is where a repetition stops early.
bool eachJoinsOneRound(camel::runtime::ExecLoop::Join join) {
    return join == camel::runtime::ExecLoop::Join::First ||
           join == camel::runtime::ExecLoop::Join::Fastest;
}

/// The join's word, as the design and the graph's label spell it.
std::string_view eachJoinWord(camel::runtime::ExecLoop::Join join) {
    switch (join) {
    case camel::runtime::ExecLoop::Join::Keep:
        return "keep";
    case camel::runtime::ExecLoop::Join::Arrived:
        return "arrived";
    case camel::runtime::ExecLoop::Join::First:
        return "first";
    case camel::runtime::ExecLoop::Join::Fastest:
        return "fastest";
    case camel::runtime::ExecLoop::Join::Loop:
        return "loop";
    default:
        return "collect";
    }
}

/// Holds the region for exactly the scope that needs it, and leaves it again however the scope
/// ends: a round's join reads the node's value out of the frame slot and appends to it, and a
/// collection on another worker may move that value between the two while this thread sits
/// outside every region -- which is what tells the stop-the-world handshake (`TaskflowGcGate`)
/// that this thread needs no wait. The region is the caller's own object on purpose: the round's
/// safepoint leaves and re-enters that same object, and a second one would count this thread as
/// active twice and keep the collector out of the rounds. A thread that was already inside a
/// region is left exactly as it was found, so the pair is balanced even where an outer scope
/// holds one.
class RegionHeld {
  public:
    explicit RegionHeld(TaskflowGcRegion &region)
        : region_(region), entering_(region.thread().depth == 0) {
        if (entering_) {
            region_.enter();
        }
    }
    ~RegionHeld() {
        if (entering_) {
            region_.leave();
        }
    }
    RegionHeld(const RegionHeld &)            = delete;
    RegionHeld &operator=(const RegionHeld &) = delete;

  private:
    TaskflowGcRegion &region_;
    const bool entering_;
};

} // namespace

// ---------------------------------------------------------------------------------------------
// The linear policies. `nodeActionOf` answers what a plan position asks for, and `dispatchNode`
// calls one of these methods; the walks keep no node-kind switch of their own. The region
// enters/leaves and the arm state stay where they were before the migration.
struct TaskflowExecSchedPass::LinearWalkPolicy {
    TaskflowExecSchedPass &pass;
    GraphPlan &plan;
    GCGraph *graph;
    Frame *frame;
    TaskflowGcRegion &region;
    std::atomic<uint32_t> &tailNode;
    std::atomic<uint32_t> &tailPosition;
    size_t &tillPos;
    size_t &skipPos;
    size_t &mergePos;
    std::vector<std::pair<size_t, size_t>> &enclosingArms;
    uint32_t position     = 0;
    gc_node_ref_t nodeRef = kInvalidNodeRef;

    LinearWalkPolicy(
        TaskflowExecSchedPass &p, GraphPlan &pl, GCGraph *g, Frame *f, TaskflowGcRegion &r,
        std::atomic<uint32_t> &tn, std::atomic<uint32_t> &tp, size_t &till, size_t &skip,
        size_t &merge, std::vector<std::pair<size_t, size_t>> &enclosing)
        : pass(p), plan(pl), graph(g), frame(f), region(r), tailNode(tn), tailPosition(tp),
          tillPos(till), skipPos(skip), mergePos(merge), enclosingArms(enclosing) {}

    NodeOutcome onBind() {
        region.enter();
        (void)pass.executeLinearNode(graph, nodeRef, position, frame, &plan, &region);
        return NodeOutcome::Continue;
    }
    NodeOutcome onShaped() {
        // The shape fast path is in the node body, the same as every back end's shaped
        // operator; the walk enters and leaves the region around it as it did for a plain OPER.
        region.enter();
        (void)pass.executeLinearNode(graph, nodeRef, position, frame, &plan, &region);
        region.leave();
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchHead() {
        region.leave();
        region.poll("taskflow branch boundary");
        region.enter();
        const size_t jumpIdx = camel::execute::selectRuntimeBranchArm(graph, nodeRef, frame);
        const camel::runtime::ExecBranch *branch =
            camel::execute::runtimeBranchOf(*plan.shared, nodeRef);
        frame->set(branch->choiceSlot, static_cast<Int32>(jumpIdx));

        GUARD(
            branch != nullptr && jumpIdx < branch->armCount,
            "Taskflow linear PICK arm index is out of range.");
        // Same arm range as NodeVM: from the arm's first executable node in the linear order
        // (nodes of an inlined arm can precede its recorded head) through its tail.
        if (skipPos != SIZE_MAX) {
            enclosingArms.emplace_back(skipPos, mergePos);
        }
        mergePos = branch->merge;
        tillPos  = plan.shared->armEntriesOf(*branch)[jumpIdx];
        skipPos  = tillPos == mergePos ? SIZE_MAX : plan.shared->armTailsOf(*branch)[jumpIdx];
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchMerge() {
        region.enter();
        (void)pass.executeLinearNode(graph, nodeRef, position, frame, &plan, &region);
        return NodeOutcome::Continue;
    }
    NodeOutcome onCall() { return call(); }
    NodeOutcome onFunc() { return call(); }
    NodeOutcome onOper() {
        const camel::core::OperId oper = graph->nodeBodyAs<GCOperBody>(nodeRef)->oper;
        if (OperatorTable::instance().isMarked(oper)) {
            region.leave();
            (void)pass.executeLinearMarkedOperator(graph, nodeRef, position, frame, plan.shared);
            return NodeOutcome::Continue;
        }
        if (OperatorTable::instance().callsGraphs(oper)) {
            region.leave();
            (void)pass.executePreparedOperator(graph, nodeRef, position, frame, &plan);
            return NodeOutcome::Continue;
        }
        region.enter();
        (void)pass.executeLinearNode(graph, nodeRef, position, frame, &plan, &region);
        region.leave();
        return NodeOutcome::Continue;
    }
    NodeOutcome onLoop() { return NodeOutcome::Continue; }
    NodeOutcome onEach() { return NodeOutcome::Continue; }
    NodeOutcome onValue() { return NodeOutcome::Continue; }
    NodeOutcome onGate() { return onBind(); }
    NodeOutcome onJoin() { return NodeOutcome::Continue; }
    NodeOutcome onUnsupported() {
        // A PICK that is not a branch position: the walk sends it to the node body and keeps the
        // same region hold around it.
        region.enter();
        (void)pass.executeLinearNode(graph, nodeRef, position, frame, &plan, &region);
        return NodeOutcome::Continue;
    }

  private:
    NodeOutcome call() {
        if (plan.isTailCall(nodeRef)) {
            tailPosition.store(position, std::memory_order_release);
            tailNode.store(nodeRef, std::memory_order_release);
            return NodeOutcome::TailCall;
        }
        (void)pass.executeCallNodeWithRows(graph, nodeRef, position, frame, region);
        return NodeOutcome::Continue;
    }
};

struct TaskflowExecSchedPass::LinearRangePolicy {
    TaskflowExecSchedPass &pass;
    GraphPlan &plan;
    GCGraph *graph;
    Frame *frame;
    TaskflowGcRegion &region;
    size_t &tillPos;
    size_t &skipPos;
    size_t &mergePos;
    std::vector<std::pair<size_t, size_t>> &enclosingArms;
    const LinearStep *step = nullptr;
    uint32_t position      = 0;
    gc_node_ref_t nodeRef  = kInvalidNodeRef;

    LinearRangePolicy(
        TaskflowExecSchedPass &p, GraphPlan &pl, GCGraph *g, Frame *f, TaskflowGcRegion &r,
        size_t &till, size_t &skip, size_t &merge,
        std::vector<std::pair<size_t, size_t>> &enclosing)
        : pass(p), plan(pl), graph(g), frame(f), region(r), tillPos(till), skipPos(skip),
          mergePos(merge), enclosingArms(enclosing) {}

    NodeOutcome onBind() {
        region.enter();
        (void)pass.executeLinearNode(graph, nodeRef, position, frame, &plan, &region);
        region.leave();
        return NodeOutcome::Continue;
    }
    NodeOutcome onShaped() {
        // The range path still sorts a shaped OPER by its declarations and runs the plain one
        // through runLinearOperator, not through the shape fast path the whole walk and node
        // body use. That difference is kept here, not unified in this change.
        switch (step->operMode) {
        case LinearOperMode::Marked:
            region.leave();
            (void)pass.executeLinearMarkedOperator(graph, nodeRef, position, frame, plan.shared);
            return NodeOutcome::Continue;
        case LinearOperMode::CallsGraphs:
            region.leave();
            (void)pass.executePreparedOperator(graph, nodeRef, position, frame, &plan);
            return NodeOutcome::Continue;
        case LinearOperMode::Plain:
            region.enter();
            (void)pass.runLinearOperator(plan, *step, position, nodeRef, frame);
            region.leave();
            return NodeOutcome::Continue;
        }
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchHead() {
        region.leave();
        region.poll("taskflow each branch boundary");
        region.enter();
        const size_t jumpIdx = camel::execute::selectRuntimeBranchArm(graph, nodeRef, frame);
        const camel::runtime::ExecBranch *branch =
            camel::execute::runtimeBranchOf(*plan.shared, nodeRef);
        frame->set(branch->choiceSlot, static_cast<Int32>(jumpIdx));
        GUARD(
            branch != nullptr && jumpIdx < branch->armCount,
            "Taskflow each PICK arm index is out of range.");
        if (skipPos != SIZE_MAX) {
            enclosingArms.emplace_back(skipPos, mergePos);
        }
        mergePos = branch->merge;
        tillPos  = plan.shared->armEntriesOf(*branch)[jumpIdx];
        skipPos  = tillPos == mergePos ? SIZE_MAX : plan.shared->armTailsOf(*branch)[jumpIdx];
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchMerge() { return onBind(); }
    NodeOutcome onCall() { return call(); }
    NodeOutcome onFunc() { return call(); }
    NodeOutcome onOper() {
        switch (step->operMode) {
        case LinearOperMode::Marked:
            region.leave();
            (void)pass.executeLinearMarkedOperator(graph, nodeRef, position, frame, plan.shared);
            return NodeOutcome::Continue;
        case LinearOperMode::CallsGraphs:
            region.leave();
            (void)pass.executePreparedOperator(graph, nodeRef, position, frame, &plan);
            return NodeOutcome::Continue;
        case LinearOperMode::Plain:
            region.enter();
            (void)pass.runLinearOperator(plan, *step, position, nodeRef, frame);
            region.leave();
            return NodeOutcome::Continue;
        }
        return NodeOutcome::Continue;
    }
    NodeOutcome onLoop() { return NodeOutcome::Continue; }
    NodeOutcome onEach() { return NodeOutcome::Continue; }
    NodeOutcome onValue() { return NodeOutcome::Continue; }
    NodeOutcome onGate() { return onBind(); }
    NodeOutcome onJoin() { return NodeOutcome::Continue; }
    NodeOutcome onUnsupported() { return onBind(); }

  private:
    NodeOutcome call() {
        (void)pass.executeCallNodeWithRows(graph, nodeRef, position, frame, region);
        return NodeOutcome::Continue;
    }
};

struct TaskflowExecSchedPass::LinearNodeBodyPolicy {
    TaskflowExecSchedPass &pass;
    const GraphPlan *plan;
    const camel::runtime::ExecPlan *resolvedPlan;
    const camel::runtime::ExecPlan *heldPlan;
    GCGraph *graph;
    gc_node_ref_t nodeRef;
    uint32_t position;
    Frame *frame;
    camel::execute::OperShape shape = camel::execute::OperShape::None;
    slot_t result                   = NullSlot;

    LinearNodeBodyPolicy(
        TaskflowExecSchedPass &p, const GraphPlan *pl, const camel::runtime::ExecPlan *resolved,
        const camel::runtime::ExecPlan *held, GCGraph *g, gc_node_ref_t ref, uint32_t pos, Frame *f,
        camel::execute::OperShape s)
        : pass(p), plan(pl), resolvedPlan(resolved), heldPlan(held), graph(g), nodeRef(ref),
          position(pos), frame(f), shape(s) {}

    NodeOutcome onBind() {
        result = camel::execute::runBind(
            pass.activeProgram(TaskflowGcGate::instance().self(), graph),
            *graph,
            nodeRef,
            *frame);
        return NodeOutcome::Continue;
    }
    NodeOutcome onShaped() {
        result = camel::execute::callOperator(
            camel::execute::siteOfNode(graph, *frame, nodeRef, position),
            [&]() -> slot_t {
                if (shape == camel::execute::OperShape::Conversion) {
                    // A checked conversion (`x as T` into a module type) that fails is an error
                    // of the program, reported at the conversion like the fault of an operator.
                    try {
                        return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
                    } catch (const RuntimeFault &fault) {
                        pass.raiseFault(fault, graph, nodeRef);
                    }
                }
                return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
            });
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchHead() {
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchMerge() {
        // `runtimeBranchOf` is taken before dispatch (the early merge), so a merge that reaches
        // the body has none of its own; a PICK that reaches here answers NullSlot.
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onCall() { return call(); }
    NodeOutcome onFunc() { return call(); }
    NodeOutcome onOper() {
        const auto *body = graph->nodeBodyAs<GCOperBody>(nodeRef);
        if (OperatorTable::instance().isMarked(body->oper)) {
            result =
                pass.executeLinearMarkedOperator(graph, nodeRef, position, frame, resolvedPlan);
            return NodeOutcome::Continue;
        }
        result = pass.executePreparedOperator(graph, nodeRef, position, frame, plan, heldPlan);
        return NodeOutcome::Continue;
    }
    NodeOutcome onLoop() { return NodeOutcome::Continue; }
    NodeOutcome onEach() { return NodeOutcome::Continue; }
    NodeOutcome onValue() {
        result = nodeData();
        return NodeOutcome::Continue;
    }
    NodeOutcome onGate() {
        const slot_t value = readForwardedRuntimeValue(graph, nodeRef, frame);
        if (requireNode(graph, nodeRef)->dataIndex != 0) {
            frame->set(requireNode(graph, nodeRef)->dataIndex, value);
        }
        result = value;
        return NodeOutcome::Continue;
    }
    NodeOutcome onJoin() {
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onUnsupported() {
        result = NullSlot;
        return NodeOutcome::Continue;
    }

  private:
    NodeOutcome call() {
        TaskflowGcRegion callRegion;
        pass.executeCallNode(graph, nodeRef, position, frame, callRegion, false);
        const auto *node = requireNode(graph, nodeRef);
        result           = node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);
        return NodeOutcome::Continue;
    }
    slot_t nodeData() const {
        const auto *node = requireNode(graph, nodeRef);
        return node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);
    }
};

struct TaskflowExecSchedPass::PreparedPolicy {
    TaskflowExecSchedPass &pass;
    const camel::runtime::ExecPlan *resolvedPlan;
    GCGraph *graph;
    const GCNode *node;
    gc_node_ref_t nodeRef;
    uint32_t position;
    Frame *frame;
    tf::Subflow &sf;
    camel::execute::OperShape shape = camel::execute::OperShape::None;
    slot_t result                   = NullSlot;

    PreparedPolicy(
        TaskflowExecSchedPass &p, const camel::runtime::ExecPlan *resolved, GCGraph *g,
        const GCNode *n, gc_node_ref_t ref, uint32_t pos, Frame *f, tf::Subflow &subflow,
        camel::execute::OperShape s)
        : pass(p), resolvedPlan(resolved), graph(g), node(n), nodeRef(ref), position(pos), frame(f),
          sf(subflow), shape(s) {}

    NodeOutcome onBind() {
        result = camel::execute::runBind(
            pass.activeProgram(TaskflowGcGate::instance().self(), graph),
            *graph,
            nodeRef,
            *frame);
        return NodeOutcome::Continue;
    }
    NodeOutcome onShaped() {
        // The shaped operators run through their own fast path; this scheduler reads no node kind
        // for them (camel/execute/shaped_operators.h). The failure model of a conversion stays
        // here, as it does on the linear path.
        result = camel::execute::callOperator(
            camel::execute::siteOfNode(graph, *frame, nodeRef, position),
            [&]() -> slot_t {
                if (shape == camel::execute::OperShape::Conversion) {
                    // A checked conversion (`x as T` into a module type) that fails is an error
                    // of the program, reported at the conversion like the fault of an operator.
                    try {
                        return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
                    } catch (const RuntimeFault &fault) {
                        pass.raiseFault(fault, graph, nodeRef);
                    }
                }
                return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
            });
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchHead() {
        // The prepared branch head is the PICK selector in the task graph, not a node body; a
        // PICK that reaches here answers no value.
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onBranchMerge() {
        // `runtimeBranchOf` is taken before dispatch (the early merge), so a merge that reaches
        // the body has none of its own; a PICK that reaches here answers NullSlot.
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onCall() {
        const auto withInputs = graph->withInputsOf(nodeRef);
        GUARD(!withInputs.empty(), "Taskflow CALL node must have function input.");
        Function *func    = frame->get<Function *>(dataIndexOf(graph, withInputs.front()));
        auto *targetGraph = func ? pass.programs_.graphOf(func) : nullptr;
        GUARD(targetGraph != nullptr, "Taskflow CALL target graph is null.");
        Frame *calleeFrame =
            pass.acquirePreparedRuntimeCallFrame(targetGraph, nodeRef, position, frame);
        result = pass.runPreparedSubgraph(
            sf,
            targetGraph,
            calleeFrame,
            func != nullptr ? func->program() : nullptr);
        frame->set(node->dataIndex, result);
        return NodeOutcome::Continue;
    }
    NodeOutcome onFunc() {
        const auto &program = pass.activeProgram(TaskflowGcGate::instance().self(), graph);
        auto *targetGraph   = program.calleeOf(*graph, nodeRef);
        GUARD(targetGraph != nullptr, "Taskflow FUNC target graph is null.");
        Frame *calleeFrame =
            pass.acquirePreparedRuntimeCallFrame(targetGraph, nodeRef, position, frame);
        result = pass.runPreparedSubgraph(sf, targetGraph, calleeFrame, &program);
        frame->set(node->dataIndex, result);
        return NodeOutcome::Continue;
    }
    NodeOutcome onOper() {
        const auto *body = graph->nodeBodyAs<GCOperBody>(nodeRef);
        if (!OperatorTable::instance().isMarked(body->oper)) {
            result = pass.executePreparedOperator(
                graph,
                nodeRef,
                position,
                frame,
                nullptr,
                resolvedPlan);
            return NodeOutcome::Continue;
        }
        // A marked operator on the prepared path is the linear form, which runs it through the one
        // hook (camel/execute/operator_call.h) and so counts it like every other operator call. No
        // program reaches this branch today -- its three callers cannot reach an Oper, and the only
        // task graph that is built is the one std::tfdump prints -- and it is written this way so
        // that a path that did have a trigger could not reach the count by a second route.
        result = pass.executeLinearMarkedOperator(graph, nodeRef, position, frame, resolvedPlan);
        return NodeOutcome::Continue;
    }
    NodeOutcome onLoop() {
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onEach() {
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onValue() {
        result = node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);
        return NodeOutcome::Continue;
    }
    NodeOutcome onGate() {
        const slot_t value = readForwardedRuntimeValue(graph, nodeRef, frame);
        if (node->dataIndex != 0) {
            frame->set(node->dataIndex, value);
        }
        result = value;
        return NodeOutcome::Continue;
    }
    NodeOutcome onJoin() {
        result = NullSlot;
        return NodeOutcome::Continue;
    }
    NodeOutcome onUnsupported() {
        result = NullSlot;
        return NodeOutcome::Continue;
    }
};

void TaskflowExecSchedPass::runLinearBody(
    GraphPlan &plan, Frame *frame, std::atomic<uint32_t> &tailNode,
    std::atomic<uint32_t> &tailPosition, TaskflowGcRegion &region, size_t from,
    PrlRegionWalk *walk) {
    auto *graph = plan.graph;
    const std::span<const gc_node_ref_t> nodes(plan.topo);

    // Positions of the plan, as in NodeVM; kNoPosition is "not skipping".
    constexpr size_t kNoPosition = SIZE_MAX;
    size_t tillPos               = kNoPosition;
    size_t skipPos               = kNoPosition;
    size_t mergePos              = kNoPosition;
    // Same as NodeVM: the (tail, merge) pairs of the arms that enclose a nested branch.
    std::vector<std::pair<size_t, size_t>> enclosingArms;
    LinearWalkPolicy policy(
        *this,
        plan,
        graph,
        frame,
        region,
        tailNode,
        tailPosition,
        tillPos,
        skipPos,
        mergePos,
        enclosingArms);

    // The atomic blocks of the graph: the locks of a block are taken when the first node of its
    // region runs and given back after the last one, and by unwinding when the activation faults.
    // A block whose last node is skipped (an arm not taken) keeps them until another block starts
    // or the activation ends.
    std::unordered_map<uint32_t, size_t> atomicLast;
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (const uint32_t block =
                camel::runtime::atomicRegionAround(*graph, graph->nodeRegion(nodes[i]));
            block != 0) {
            atomicLast[block] = i;
        }
    }
    std::optional<camel::execute::AtomicGuard> held;
    uint32_t heldRegion   = 0;
    const auto identityOf = [&](gc_node_ref_t ref) -> const void * {
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(
            frame->get<slot_t>(dataIndexOf(graph, ref)));
        if (object == nullptr) {
            return nullptr;
        }
        // A `Ref<T>` handle is the kernel's Ref box itself: its copies name the same box, so the
        // box is the resource a block locks. A foreign handle locks the resource its control block
        // names; a handle whose resource has gone is not a lock target.
        if (object->kind() == camel::core::rtdata::ValueKind::Ref) {
            return object;
        }
        auto *handle = dynamic_cast<camel::core::rtdata::ForeignResourceObject *>(object);
        return handle == nullptr || handle->disposed() ? nullptr : handle->resource();
    };

    const auto &shared   = *plan.shared;
    // The repetition a producer's walk is in the middle of: the round it stopped after named it,
    // and starting the repetition again would give every round the first state. A walk that has
    // not run a round yet is not in the middle of anything: its first pull has to start the
    // repetition, because the frames it keeps have never been through the construct's Begin. Every
    // other run of this function begins outside every repetition.
    uint32_t resumedLoop = camel::execute::kNoLoop;
    if (walk != nullptr && walk->producing != nullptr && walk->begun) {
        resumedLoop = static_cast<uint32_t>(walk->producing - shared.loops.data());
    }
    for (size_t i = from; i < nodes.size(); ++i) {
        const gc_node_ref_t nodeRef = nodes[i];
        policy.position             = static_cast<uint32_t>(i);
        policy.nodeRef              = nodeRef;
        if (!atomicLast.empty()) {
            const uint32_t block =
                camel::runtime::atomicRegionAround(*graph, graph->nodeRegion(nodeRef));
            if (block != 0 && block != heldRegion) {
                held.reset();
                held.emplace(
                    camel::execute::atomicLockTargets(
                        camel::runtime::atomicLocksOf(*graph, block),
                        identityOf));
                heldRegion = block;
            }
            if (held.has_value() && atomicLast[heldRegion] < i) {
                held.reset();
                heldRegion = 0;
            }
        }

        if (tillPos != kNoPosition) {
            if (tillPos == i) {
                tillPos = kNoPosition;
            } else {
                continue;
            }
        }
        // An EACH whose rounds may run at once: the whole repetition runs here, in blocks, and the
        // walk goes on at the node that ends it -- where the End event closes the loop on the stop
        // the blocks left in it.
        //
        // A fault the repetition raises while it counts its rounds or binds an element arrives
        // here with no node behind it: no operator node ran, so nothing described it, and at the
        // pass boundary it was reported as the pass's own internal error -- a defect of the
        // compiler -- where every other back end names the repetition and the access. Described at
        // the repetition's origin, it is that same report.
        if (!shared.loops.empty() && !plan.eachInBlocks.empty()) {
            const size_t loopIndex = eachStartingAt(shared, i);
            if (loopIndex != SIZE_MAX && plan.eachInBlocks[loopIndex] != 0) {
                const camel::runtime::ExecLoop &each = shared.loops[loopIndex];
                bool ran                             = false;
                try {
                    ran = runEachInBlocks(plan, each, frame, region);
                } catch (const Diagnostic &) {
                    throw; // located where it was raised
                } catch (const camel::core::error::RuntimeFault &fault) {
                    raiseFault(fault, graph, kInvalidNodeRef, each.origin);
                }
                if (ran) {
                    i = static_cast<size_t>(each.position) - 1;
                    continue;
                }
            }
        }
        // A repetition that delivers its sequence as a stream is not run by the walk that meets it:
        // its elements are made when a consumer pulls, and what the walk hands on is the recipe --
        // the graph, its version, the construct and the values captured out of it -- written into
        // the construct's own slot (design/release streams 2.4). The construct is skipped from
        // where it starts to the node it ends at, so none of its rounds runs here. A producer's
        // walk is the one walk that does run them: the elements are its rounds, and the event that
        // ends one of them is where it stops (below). It is recorded where the construct starts, so
        // that a later pull knows which repetition it is in the middle of and the walk stops at
        // that repetition's event instead of running on into the nodes behind it.
        // The one repetition a walk produces is the one it started producing, not "the walk
        // produces nothing": another delivering repetition met by the same walk hands on its recipe
        // like any other, because running its rounds there would leave its own slot holding rounds,
        // and a consumer refuses a value that is not a recipe.
        if (!shared.loops.empty()) {
            const camel::runtime::ExecLoop *delivers = camel::execute::deliveringLoopAt(shared, i);
            const bool startsProducing = walk != nullptr && walk->producing == nullptr;
            const bool isProducing     = walk != nullptr && walk->producing == delivers;
            if (delivers != nullptr && !startsProducing && !isProducing) {
                try {
                    camel::execute::writeRegionRecipe(
                        *frame,
                        shared,
                        *delivers,
                        &activeProgram(region.thread(), graph),
                        graph);
                } catch (const camel::core::error::RuntimeFault &fault) {
                    raiseFault(fault, graph, nodes[i]);
                }
                tillPos = static_cast<size_t>(delivers->position) + 1;
                continue;
            }
            if (startsProducing && delivers != nullptr) {
                walk->producing = delivers;
            }
        }
        // A loop of the graph starts, tests its round, or ends one here (stepLoops). The round's
        // element is bound here too, for the repetitions that do not run in blocks, and binding it
        // raises a fault of the same kind as the blocks path's: no node behind it, nothing having
        // described it. It is described at the node the walk is at, which is the repetition's.
        if (!shared.loops.empty()) {
            // The round's frame slots are read and written with the region held: `stepLoops`
            // reads the round's result out of a frame slot, joins it into the collection it reads
            // out of another, and writes the node's value back. A collection on another worker
            // relocates the pointers in those slots -- the pool traces every active frame, and a
            // frame is active from `acquire` to `release` -- and a thread outside every region is
            // a thread the stop-the-world handshake need not wait for (`TaskflowGcGate::collect`).
            // This is the same window the block's `loopEnd` closes (runEachInBlocks): `RegionHeld`
            // leaves the region however the round ends, and the round's safepoint below still
            // leaves and re-enters it, so the collector still starts between two rounds.
            const RegionHeld loopHeld(region);
            size_t resume = camel::execute::kNoLoopJump;
            // Opening a region consumption is this scheduler's own answer, given where it opens one
            // instead of installed for the whole program: a run that hands part of its work to
            // another executor leaves that one's opener in the slot, and a region loop opened here
            // would then be read by an executor that has no places for its graph's loops.
            camel::core::exec::setRegionOpener(&openRegionOnTaskflow);
            try {
                resume = camel::execute::stepLoops(
                    shared,
                    i,
                    *frame,
                    resumedLoop,
                    camel::execute::loopRoundSafepoint([&] {
                        // The region is left only when a collector wants the regions empty: leaving
                        // and entering it are sequentially consistent stores, and a round that pays
                        // for them pays for them on every round of a repetition. The poll below
                        // finds nothing to do when nobody is waiting, so the guard moves no wait --
                        // it is the same one the call and branch safepoints keep
                        // (`TaskflowGcRegion::safepoint`).
                        if (region.collectorWanted()) [[unlikely]] {
                            region.leave();
                            region.poll("taskflow loop round");
                            region.enter();
                        }
                    }));
            } catch (const Diagnostic &) {
                throw; // located where it was raised
            } catch (const camel::core::error::RuntimeFault &fault) {
                raiseFault(fault, graph, nodes[i]);
            }
            if (walk != nullptr && walk->producing != nullptr &&
                i == static_cast<size_t>(walk->producing->position)) {
                // The event that ends this walk's round: a round that ran left its element in the
                // repetition's slot (joinEachRound), and the walk keeps the place the next round
                // starts at, so the next pull begins the round after this one. A repetition with no
                // round left is the stream's end, and the walk says so by handing nothing out.
                walk->begun = true;
                if (resume == camel::execute::kNoLoopJump) {
                    return;
                }
                // A round its condition did not keep hands nothing out: the walk goes on at the
                // round after it, and the repetition's slot still holds the element of the last
                // round that was kept -- handing that out again would give a consumer two of it.
                if (!camel::execute::detail::roundKept(*frame, *walk->producing)) {
                    i = resume - 1;
                    continue;
                }
                walk->answer =
                    camel::execute::detail::deliveredRoundValue(*frame, *walk->producing);
                walk->yielded  = true;
                walk->position = resume;
                return;
            }
            if (resume != camel::execute::kNoLoopJump) {
                i = resume - 1;
                continue;
            }
        }
        if (skipPos == kNoPosition && !enclosingArms.empty() && i == mergePos) {
            skipPos  = enclosingArms.back().first;
            mergePos = enclosingArms.back().second;
            enclosingArms.pop_back();
        }
        if (skipPos != kNoPosition && skipPos == i) {
            skipPos = kNoPosition;
            tillPos = mergePos;
        }

        const NodeAction action = nodeActionOf(*graph, plan.execNodes[i], shared.step[i]);
        if (dispatchNode(action, policy) == NodeOutcome::TailCall) {
            return;
        }
    }
}

namespace {

/// Marks what a value handed to another task holds: the value's own count goes shared (design:
/// value representation, section 2.3, `Object::markSharedCount`) and every block the value reaches
/// keeps the bit `Block::unique` and `Block::appendOnlyShared` read. A hand-out here is a slot
/// copy, and a copy does not retain: the counts stay at one while two tasks hold the same array, so
/// both tasks answer "alone" and both write in place -- one appends past the end the other just
/// wrote, and the value's own length disagrees with its storage. The walk stops at a value already
/// shared and at one that is not counted at all (a static value, an object of the graph or of a
/// type), so a value handed over twice is marked once and data that points at itself cannot run the
/// walk away.
camel::core::rtdata::Object *markHandedOver(
    camel::core::rtdata::Object *object, const camel::core::type::Type *type,
    const camel::core::rtdata::RefTraceInfo & /*info*/) {
    if (object == nullptr || object->countIsZero() || object->countIsShared()) {
        return object;
    }
    object->markSharedCount();
    if (camel::core::mm::Block *block = object->heldBlock()) {
        // The slot copy shares this value, not the block: the block keeps the holders it had (this
        // value among them, and its views), and each of them already holds a reference it drops in
        // its own finalizer. What the hand-out changes is which state the count is in, so that
        // those drops are counted when two tasks make them at once.
        block->markSharedAcrossTasks();
    }
    object->updateRefs(markHandedOver, type);
    return object;
}

/// The walk for one handed-over slot. A slot of a type that is not traced holds a number: read as a
/// pointer it is not a value to mark. Index 0 is the null slot, which `Frame::typeAt` refuses.
void markSlotHandedOver(slot_t value, const camel::core::type::Type *type) {
    if (type == nullptr || !type->isGCTraced() || value == NullSlot) {
        return;
    }
    markHandedOver(camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value), type, {});
}

} // namespace

// ---------------------------------------------------------------------------------------------
// An EACH run in blocks
// ---------------------------------------------------------------------------------------------
//
// An EACH's rounds have no order against each other (exec_plan.h, ExecLoop::Join), so the rounds
// of one repetition may run in several frames at once. The linear walk hands the whole repetition
// here when it reaches the loop's `begin`: the rounds are cut into one block per worker that is
// free at that moment (the caller's own share included -- `freeWorkerSlots`), a block runs in a
// frame of its own on a task of the pool, and the join the node carries decides what the rounds'
// results become. The number of blocks is the pool's answer, not a multiple of its width: a
// repetition that would be given one block has nothing to run beside, and the linear way runs it
// instead (the check is at the top, before anything of the repetition starts).
//
//   Position  a round writes its result at its own position of the value array the parent started,
//             so the blocks write into that array and no merge and no order remain.
//   Keep      a block appends what its rounds keep to an array of its own (a shared length is the
//             one thing parallel appends cannot have), and the parent appends the blocks' arrays
//             in the order of their rounds.
//   Arrived   a block appends what its rounds keep to an array of its own too, but each kept round
//             takes a completion number as it finishes; the parent merges the blocks' results in
//             completion-number order, not in block order. On one worker the rounds finish in their
//             order and the result is the position order a sequential back end gives.
//   First     the value is one round's result, of the lowest round that kept one: no round above
//             the lowest keeping round starts, and the parent takes that round's boxed value.
//   Fastest   the same one-round value, from whichever round keeps one first: the block that keeps
//             one first records itself the winner, and the others stop what they have not started.
//
// A round here runs the nodes of the two regions of the loop and nothing else: it does not leave
// the frame it runs in (a tail call) and it does not start a repetition of its own. The plan says
// which repetitions are that plain (GraphPlan::eachInBlocks), and the rest run the linear way.
//
// Faults follow the rule the concurrent element calls already follow: the rounds that have started
// run to their end, no round above the smallest known fault starts, and the smallest index is the
// fault reported. What a round's effects did is not undone: the rounds of an EACH have no order,
// so there is nothing to undo them to.
bool TaskflowExecSchedPass::runEachInBlocks(
    GraphPlan &plan, const camel::runtime::ExecLoop &loop, Frame *frame, TaskflowGcRegion &region) {
    using camel::core::rtdata::fromSlot;
    using camel::core::rtdata::toSlot;
    using camel::runtime::ExecLoop;
    auto *graph = plan.graph;

    // A graph with an atomic block is evaluated node by node -- `buildStructuredPlan` refuses it
    // with "it has an atomic block", and the block's locks are taken by that walk (runLinearBody's
    // `atomicLast` and `AtomicGuard`, around the nodes of the region). A round run in a block
    // executes its nodes in `runNodesInRange`, which has no such step: the locks of a region the
    // round's body stands in would not be taken at all, and a round would then run beside another
    // with nothing keeping them apart -- the one answer the block exists to prevent. So the rounds
    // of a repetition in such a graph run the linear way, in the frame the walk is in: that is the
    // decision the structured plan already made for the graph, and the count of the rounds stays
    // exact (a read-modify-write round no other round can come between).
    // The walk comes through here once per round it runs, so a refusal is said once for the
    // repetition -- its graph and its origin -- and not once per round: a sentence per round would
    // be read by a count as a count of decisions. A thread's walk is the only caller of a
    // repetition.
    const auto alreadySaid = [&] {
        static thread_local std::vector<std::pair<const void *, uint64_t>> said;
        const std::pair<const void *, uint64_t> key{graph, static_cast<uint64_t>(loop.origin)};
        if (std::find(said.begin(), said.end(), key) != said.end()) {
            return true;
        }
        if (said.size() >= 256) {
            // A run long enough to name 256 repetitions is not one this diag is read on, and a
            // table that grows with every call is the smaller fault than a repetition named twice.
            said.clear();
        }
        said.push_back(key);
        return false;
    };
    if (graphHasAtomicRegion(graph)) {
        // The refusal is a sentence, not a silence: the graph goes on to run its rounds in the
        // walk, where the atomic block's locks are taken, and a caller reading the run's stderr has
        // to be able to tell that from a run whose rounds ran in blocks. Every other reason a graph
        // is walked node by node is named this way (`buildStructuredPlan`'s "it has an atomic
        // block"), and a diagonal that stopped here without one left the count of the rounds
        // unexplained.
        if (options_.diag && !alreadySaid()) {
            std::cerr << std::format(
                "[taskflow] each '{}' runs the linear way: its graph has an atomic block\n",
                graph->name());
        }
        return false;
    }

    // A terminal-record EACH's value is the `(last delivered, delivered rounds)` record the linear
    // walk keeps in its frame, not an array the blocks collect and the merge joins: the rounds'
    // results are not gathered. Running its rounds in the linear walk keeps that record in one
    // place, with the same `joinEachRound`/`loopEnd` a LOOP uses.
    if (loop.terminalRecord) {
        return false;
    }

    // How many rounds run at once is the pool's answer, not a multiple of it: one block per worker
    // that is free right now, the caller's own among them (it waits for the rest and helps with
    // it). Nothing is measured and nothing is multiplied: a repetition that would get one block
    // has no round to run beside another, and it runs in the linear way -- `eachInBlocks` said the
    // shape allows blocks, this says the pool does not have them. The check is before anything of
    // the repetition starts, because the linear way runs it all again.
    const size_t slots = freeWorkerSlots();
    if (slots <= 1) {
        // Named, like the atomic refusal above: the repetition's line in the stderr is absent
        // because the pool had nothing to split into, and a reading that only knows "the line is
        // missing" cannot tell that from a scheduler that never reached the repetition.
        if (options_.diag && !alreadySaid()) {
            const size_t workers = std::max<size_t>(1, executor_.num_workers());
            std::cerr << std::format(
                "[taskflow] each '{}' runs the linear way: only {} free worker(s) of {}\n",
                graph->name(),
                slots,
                workers);
        }
        return false;
    }

    region.enter();
    // The value starts once, here: positions for a joining `Position`, an empty array for a
    // collecting join or a round that spreads a run, the null slot for the two one-round joins.
    camel::execute::detail::startEachValue(*frame, loop);
    // The repetition is over as far as the walk is concerned: it resumes at the node that ends it,
    // whose End event closes the loop on the stop written here (loopEnd's `round < 0` branch), so
    // the value's leave rule -- the trim of a `Keep` or `Arrived`, the give-back of a loop's exit
    // -- runs there as it does after a linear run.
    frame->set(loop.roundSlot, toSlot(int64_t{-1}));
    const size_t rounds = eachRoundCount(*frame, loop);
    if (rounds == 0) {
        return true;
    }

    // A `Position` whose round spreads a run is a collection too: each block appends the run's
    // elements to its own array, and the merge appends those arrays in round order. Without it the
    // blocks append to the parent's array at once, and appendSlot moves or drops entries.
    const bool collects = loop.join == ExecLoop::Join::Keep ||
                          loop.join == ExecLoop::Join::Arrived ||
                          (loop.join == ExecLoop::Join::Position && loop.handsOutARun);
    const bool oneRound = eachJoinsOneRound(loop.join);
    // A walk whose body gives no value keeps nothing: the value is `void`, so no block starts an
    // array for it and the merge has nothing to join. The type the plan puts on the value's slot is
    // the graph's own answer (loop_frame.h, `eachGivesNothing`), read once for the whole
    // repetition.
    const bool eachGivesNothing = camel::execute::detail::eachGivesNothing(*frame, loop);
    const size_t blocks = std::min(rounds, slots);
    const size_t grain  = (rounds + blocks - 1) / blocks;

    // One block's record: the rounds it ran, what it kept or found, the frame it ran in (which also
    // keeps the array or the box it produced alive until the merge) and its fault, with the round
    // it happened in -- the round, not the block, is the index a fault is reported by.
    struct Block {
        size_t begin    = 0;
        size_t end      = 0;
        size_t round    = 0;
        size_t ran      = 0; // rounds this block started
        Frame *frame    = nullptr;
        // Which round kept the round's value, not the value: the word itself is read out of the
        // block's frame at the merge, with the region held (see the merge below).
        bool foundRound = false;
        size_t foundAt  = 0;
        // Arrived only: for each round that put elements into this block's array, the completion
        // number and the stretch its elements took in that array. A round that spreads a run puts
        // as many elements in as the run holds, so the place is the array's size before the round
        // and the count is what it added; an empty run adds nothing and is not recorded. The
        // numbers come from one counter shared by the blocks, so sorting these records by number is
        // the order the rounds finished in; nothing in the record is a value or a pointer the
        // collector moves.
        struct Arrival {
            uint64_t order;
            size_t at;
            size_t count;
        };
        std::vector<Arrival> arrivals;
        std::exception_ptr error;
        size_t faultAt = 0;
    };
    std::vector<Block> blockRecords(blocks);
    struct Shared {
        // The two stops of the one-round joins, and they are different stops. `first` stops only at
        // a round: no round above the lowest round that kept a value or faulted starts, and the
        // rounds below it must still run -- one of them may keep a lower value. `fastest` stops the
        // whole repetition at the first round to finish, whether it kept a value or faulted: a
        // fault before the winner ends the race, and the rounds not started are abandoned.
        std::atomic<size_t> hitRound{std::numeric_limits<size_t>::max()};
        std::atomic<bool> won{false};
        // `fastest`'s first finish: the block whose round kept a value is its index, the block
        // whose round faulted is `-(block + 2)`, and -1 is no finish yet. The compare-exchange is
        // what makes the first finish the event; a later finish does not replace it.
        std::atomic<int64_t> fastestEvent{-1};
        // `arrived`'s completion numbers: taken after a kept round's result has been appended to
        // its block's array, in the order the rounds end. The merge sorts the recorded results by
        // them.
        std::atomic<uint64_t> arrivalSequence{0};
    } shared;

    const uint32_t parentDepth = region.thread().callDepth;
    const auto parentDomain    = region.thread().faultDomain;
    const auto parentProgram   = region.thread().program;

    // The first finish of a `fastest` race is its result, whether it kept a value or faulted. The
    // compare-exchange decides which finish that is; a later finish does not replace it.
    const auto publishFastest = [&](int64_t event) {
        int64_t expected = -1;
        if (shared.fastestEvent.compare_exchange_strong(expected, event)) {
            shared.won.store(true, std::memory_order_release);
        }
    };

    // Publishes a hit at once: the rounds that have not started must not, and they read this before
    // each round rather than after the block that found it is over.
    const auto publishHit = [&](size_t blockIndex, size_t round) {
        if (loop.join == ExecLoop::Join::Fastest) {
            publishFastest(static_cast<int64_t>(blockIndex));
            return;
        }
        size_t before = shared.hitRound.load(std::memory_order_relaxed);
        while (round < before && !shared.hitRound.compare_exchange_weak(before, round)) {
        }
    };

    // What a block carries in from this frame, and the mark that makes the copy a hand-out. A carry
    // is a slot a round reads and does not bind (the walk below says why); the set is read from the
    // loop's slot table and the graph's edges, not from a round, so it is the same for every block.
    // It is gathered once here, and the values in it are marked once here before a block starts: a
    // block that marked its own copy would mark the value every other block copies too, and the
    // count it writes is not atomic -- two blocks marking one value is a race on the word the write
    // rules read, and the block that loses it can be told the value is alone when it is not.
    const size_t loopEnd =
        std::min<size_t>(static_cast<size_t>(loop.position) + 1, plan.topo.size());
    const auto loopSlot = [&](size_t i) {
        const auto *node = requireNode(graph, plan.topo[i]);
        return static_cast<camel::runtime::gc_data_idx_t>(node->dataIndex);
    };
    // What the round writes: the condition's and the body's nodes. The loop node's own slot is not
    // one of them -- its value is carried in from before the loop.
    //
    // A port node is not one of them either, and that is not a detail: a port declares what the
    // round is given; it neither runs nor belongs to a round's work (exec_plan.cpp says this where
    // it measures a loop's ranges). The slot standing for a port's own value is the value the round
    // reads from outside, so it is always carried: counting it as a slot written in the round left
    // the block's frame holding the null slot there, and the round then read no reference where the
    // graph said a reference was.
    const auto writtenInRound = [&](camel::runtime::gc_data_idx_t slotIdx) {
        for (size_t i = loop.begin; i < loop.position; ++i) {
            if (requireNode(graph, plan.topo[i])->kind == GCNodeKind::Port) {
                continue;
            }
            if (loopSlot(i) == slotIdx) {
                return true;
            }
        }
        return false;
    };
    // The frame a block is made from is this one, so the slots this frame has are the slots the
    // block's frame has: the layout is the graph's and the block asks the pool for that layout.
    const auto slotCount =
        static_cast<camel::runtime::gc_data_idx_t>(frame->runtimeDataLayout()->size());
    std::vector<camel::runtime::gc_data_idx_t> carriedSlots;
    // What a carry is: a slot a round of this block *reads* and this round does not *bind*. The
    // slots a round binds are the repetition's own ports, and the plan's slot table names them by
    // segment (`ExecLoop::loopSlots`, exec_plan.cpp): the condition's ports first -- the round's
    // element and, when the condition declares it, the round's number, both bound by
    // `bindEachRound` -- and then the body's ports, written by `loopTest` once the round is kept
    // (loop_frame.h).
    //
    // `slots[0]` is the condition's first port, not the segment's first slot: the two readers of
    // these ports index them the same way from 0 (`bindEachRound` is called with `first = 0` by the
    // linear walk and by this one), so a segment that held anything before the condition's ports
    // would make both wrong together. It holds nothing: an EACH's state count is 0 by construction
    // (exec_plan.cpp, the `each ? 0 : ...` it sets `stateCount` with), and a repetition that
    // carries state never reaches a block at all (a LOOP carries state, so its rounds have an order
    // and it runs linearly). The bound below is therefore not dead: it is the range
    // `bindEachRound` writes.
    const auto boundByRound = [&](camel::runtime::gc_data_idx_t slotIdx) {
        if (slotIdx <= 0) {
            return false;
        }
        const auto tableSize =
            static_cast<size_t>(plan.execPlan->loopSlots.size() - loop.slotsOffset);
        for (uint32_t i = 0; i < loop.condPortCount; ++i) {
            const auto at = static_cast<size_t>(i);
            if (at < tableSize && loop.slots[at] == slotIdx) {
                return true;
            }
        }
        if (!loop.iterates) {
            return false;
        }
        // The body's ports: `slots[bodyPortsOffset]` is its element, and its index port, when the
        // body declares one, is named by the plan beside the table. A space written as several
        // sequences one of which is a stream binds one port per stream component after the round's
        // number and its index, and the plan says how many ports the body has
        // (`ExecLoop::bodyPortCount`): a round binds every one of them, so none of them is carried
        // from the frame the block was made from -- a carried stream port would hand the block the
        // element of the round before it.
        if (loop.bodyPortCount > 0) {
            for (uint32_t port = 0; port < loop.bodyPortCount; ++port) {
                const auto at = static_cast<size_t>(loop.bodyPortsOffset + port);
                if (at < tableSize && loop.slots[at] == slotIdx) {
                    return true;
                }
            }
        } else if (
            loop.bodyPortsOffset < tableSize && loop.slots[loop.bodyPortsOffset] == slotIdx) {
            return true;
        }
        return loop.indexPortSlot == slotIdx;
    };
    const auto collectCarried = [&](const gc_node_ref_t inputRef) {
        const auto slotIdx = dataIndexOf(graph, inputRef);
        if (slotIdx <= 0 || slotIdx >= slotCount || writtenInRound(slotIdx) ||
            boundByRound(slotIdx)) {
            return;
        }
        if (std::find(carriedSlots.begin(), carriedSlots.end(), slotIdx) != carriedSlots.end()) {
            return;
        }
        carriedSlots.push_back(slotIdx);
    };
    // Not the whole dynamic area: a slot of a node inside the loop has no value when a block starts
    // -- nothing has run it -- and copying every slot read it as one. A Debug pool fills a frame
    // with the marker of a slot never written, so that read was the guarantee's error
    // (`camel/core/context/frame.h#Frame::get`, "Accessing uninitialized slot"), and a Release
    // build read whatever the frame held before instead.
    for (size_t i = loop.begin; i < loopEnd; ++i) {
        const gc_node_ref_t nodeRef = plan.topo[i];
        for (const gc_node_ref_t inputRef : graph->normInputsOf(nodeRef)) {
            collectCarried(inputRef);
        }
        for (const gc_node_ref_t inputRef : graph->withInputsOf(nodeRef)) {
            collectCarried(inputRef);
        }
    }
    // The mark is the hand-out: what a block copies in was this thread's until a block was made,
    // and the copy does not retain.
    for (const auto slotIdx : carriedSlots) {
        markSlotHandedOver(
            frame->get<slot_t>(slotIdx),
            frame->typeAt<camel::core::type::Type>(slotIdx));
    }
    // The repetition's own slot is a hand-out of the same kind: it is this frame's value and every
    // block copies it in, so marking it in each block would mark one value once per block -- the
    // same race, on the same word. A block that keeps the read values replaces its copy with an
    // array of its own below, so the value marked here is the one they all start from.
    if (loop.stateSlot > 0 && loop.stateSlot < slotCount) {
        markSlotHandedOver(
            frame->get<slot_t>(loop.stateSlot),
            frame->typeAt<camel::core::type::Type>(loop.stateSlot));
    }

    const auto runBlock = [&](size_t b) {
        Block &block = blockRecords[b];
        try {
            // The block's region exists before its frame does: the pool's tracer walks every
            // active frame -- a frame is active from `acquire` to `release` -- and relocates the
            // pointers in its slots, while a thread outside every region is a thread the
            // stop-the-world handshake need not wait for (`TaskflowGcGate::collect`). Taken
            // later, the frame would be traced while this thread is still filling it.
            TaskflowGcRegion taskRegion;
            InheritedDepth inherited(taskRegion.thread(), parentDepth, parentDomain);
            const InheritedProgram programScope(taskRegion.thread(), parentProgram);
            // This is the one place a repetition's round runs, so this is the one place the answer
            // is set: the block, and every call the round makes from here on, is the round's work
            // (`ThreadState::inRound`, read by the run's scope question).
            const InheritedRound inRound(taskRegion.thread(), true);
            Frame *child = nullptr;
            {
                const RegionHeld prepHeld(taskRegion);
                child       = framePool_.acquire(graph->frameLayout());
                block.frame = child;
                // The values the rounds read from outside the repetition: gathered and marked
                // once before the blocks start (the walk above). A block copies them in and
                // marks nothing -- the mark is not the block's to make, and two blocks making
                // it on one value is the race the walk above is written to keep out of the
                // blocks.
                for (const auto slotIdx : carriedSlots) {
                    child->set(slotIdx, frame->get<slot_t>(slotIdx));
                }
            }
            // The repetition's own slot: the value it carries across rounds. No node of the loop
            // reads it as an input -- it is the plan's field (`ExecLoop::stateSlot`), not an edge
            // of the graph -- so a set of slots gathered from the loop nodes' inputs cannot reach
            // it, and this copy looks redundant beside them and is not. A block that starts
            // without it starts with nothing to fill; with this line gone the run does not fail
            // at the fan-out, it fails later in the rounds, on the value this slot should hold.
            // The block's own value is made and stored with the region held: the stop-the-world
            // handshake may run between the array being made and its slot being set, and the array
            // is young, so a collection in that window reaches it through no root and leaves a
            // moved pointer in the slot.
            {
                const RegionHeld setupHeld(taskRegion);
                if (loop.stateSlot > 0 && loop.stateSlot < slotCount) {
                    // Copied, not marked: the mark is made once above, before the blocks start.
                    child->set(loop.stateSlot, frame->get<slot_t>(loop.stateSlot));
                }
                if (collects && !eachGivesNothing) {
                    auto *arrayType = child->typeAt<camel::core::type::ArrayType>(loop.stateSlot);
                    child->set(
                        loop.stateSlot,
                        ::Array::create(camel::core::mm::autoSpace(), arrayType, 0));
                }
                child->set(loop.roundSlot, toSlot(static_cast<int64_t>(block.begin)));
            }
            taskRegion.enter();
            // The condition's ports name the first round of this block; the rounds after it are
            // bound by the `loopEnd` that ended the round before (the same call the linear run
            // makes).
            //
            // Bound with the region held: binding writes the round's ports into frame slots and
            // reads the round's element out of the sequence's, and the pool's tracer relocates the
            // pointers in every active frame while a thread outside every region is a thread the
            // stop-the-world handshake need not wait for. `runNodesInRange` below is deliberately
            // not covered: it enters and leaves the region around each node's own work, and that
            // per-node boundary is the scheduler's contract with the collector, not something to
            // hoist away.
            {
                const RegionHeld bound(taskRegion);
                camel::execute::detail::bindEachRound(
                    *child,
                    loop,
                    block.begin,
                    0,
                    loop.condPortCount);
            }
            for (size_t r = block.begin; r < block.end; ++r) {
                block.round = r;
                if (oneRound) {
                    const bool stop = loop.join == ExecLoop::Join::Fastest
                                          ? shared.won.load(std::memory_order_acquire)
                                          : r > shared.hitRound.load(std::memory_order_acquire);
                    if (stop) {
                        break;
                    }
                }
                ++block.ran;
                runNodesInRange(plan, child, taskRegion, loop.begin, loop.condEnd);
                // The test reads the round's sequence out of a frame slot and binds the round's
                // element and number into three more, so it holds the region while it does: the
                // walk above restores the region only around each node's own work, and between two
                // of those a collection may walk this frame.
                bool skipped = false;
                {
                    const RegionHeld roundTest(taskRegion);
                    skipped = camel::execute::loopTest(*child, loop);
                    if (fromSlot<int64_t>(child->get<slot_t>(loop.roundSlot)) < 0) {
                        break; // the space ran out: this block had rounds the loop does not have
                    }
                }
                if (!skipped) {
                    runNodesInRange(plan, child, taskRegion, loop.condEnd, loop.position);
                }
                // The join of the round runs with the region held: `loopEnd` writes the round's
                // result into the node's value, and `joinEachRound` appends it to an array it reads
                // out of the frame slot -- a collection on another worker may move that array
                // between the two while this thread is outside every region, which a `--gc-check
                // poison` run reports as a pointer used after the object moved. The round's own
                // safepoint (the lambda) still leaves this region and re-enters it, so the
                // collector still starts between two rounds.
                bool more = false;
                {
                    const RegionHeld held(taskRegion);
                    // `arrived`: a round's result is in the block's array after the join, and a
                    // round that spreads a run puts a stretch of elements there, not one. The
                    // stretch is read around the join with the region held; its end is the moment
                    // the round finished, and the merge sorts by the number taken there. A round
                    // the condition skipped, an empty run, and a repetition with no value have no
                    // result to number.
                    const bool recordArrival =
                        loop.join == ExecLoop::Join::Arrived && !skipped && !eachGivesNothing;
                    size_t keptBefore = 0;
                    if (recordArrival) {
                        ::Array *before = child->get<::Array *>(loop.stateSlot);
                        keptBefore      = before == nullptr ? 0 : before->size();
                    }
                    more = camel::execute::loopEnd(
                        *child,
                        loop,
                        camel::execute::loopRoundSafepoint([&] {
                            // Left only when a collector wants the regions empty, as every other
                            // safepoint does: `TaskflowGcRegion::safepoint` keeps the same guard.
                            if (taskRegion.collectorWanted()) [[unlikely]] {
                                taskRegion.leave();
                                taskRegion.poll("taskflow each round");
                                taskRegion.enter();
                            }
                        }),
                        plan.shared);
                    // The round's answer is read out of the frame with the region still held: it is
                    // the slot the join has just written, and it is this read that reports the
                    // round the block kept.
                    if (!more && oneRound) {
                        const slot_t value = child->get<slot_t>(loop.stateSlot);
                        if (value != NullSlot) {
                            block.foundRound = true;
                            block.foundAt    = r;
                            publishHit(b, r);
                        }
                    }
                    if (recordArrival) {
                        ::Array *after         = child->get<::Array *>(loop.stateSlot);
                        const size_t keptAfter = after == nullptr ? 0 : after->size();
                        if (keptAfter > keptBefore) {
                            const uint64_t order =
                                shared.arrivalSequence.fetch_add(1, std::memory_order_relaxed);
                            block.arrivals.push_back(
                                Block::Arrival{order, keptBefore, keptAfter - keptBefore});
                        }
                    }
                }
                if (!more) {
                    break; // the one-round joins stop here
                }
            }
            if (collects && !eachGivesNothing) {
                const RegionHeld kept(taskRegion);
            }
        } catch (...) {
            block.error   = std::current_exception();
            block.faultAt = block.round;
            // A fault is a stop of its own for `first`: no round above the smallest round that
            // faulted starts (design principles 3.6, the rule the element calls already follow).
            // For `fastest`, a fault is an outcome beside a kept value: the first finish ends the
            // race, and a fault after the winner is not the race's (the concurrency rule for race).
            if (loop.join == ExecLoop::Join::First) {
                size_t before = shared.hitRound.load(std::memory_order_relaxed);
                while (block.faultAt < before &&
                       !shared.hitRound.compare_exchange_weak(before, block.faultAt)) {
                }
            } else if (loop.join == ExecLoop::Join::Fastest) {
                publishFastest(-static_cast<int64_t>(b) - 2);
            }
        }
    };

    for (size_t b = 0; b < blocks; ++b) {
        blockRecords[b].begin = std::min(rounds, b * grain);
        blockRecords[b].end   = std::min(rounds, blockRecords[b].begin + grain);
    }
    tf::Taskflow flow;
    flow.for_each_index(size_t{0}, blocks, size_t{1}, runBlock);
    region.leave();
    runOnExecutor(flow);
    region.enter();

    // `diag=true`: what this repetition was given and what it started. A round's start is not
    // otherwise visible -- `std::profile` counts the rounds of the thread that records, and these
    // ran on the pool's -- so the count is read here, from the blocks themselves.
    if (options_.diag) {
        size_t started = 0;
        for (const Block &block : blockRecords) {
            started += block.ran;
        }
        std::cerr << std::format(
            "[taskflow] each '{}' at origin {}: {} of {} round(s) started, {} block(s), {}\n",
            graph->name(),
            loop.origin,
            started,
            rounds,
            blocks,
            eachJoinWord(loop.join));
    }

    // For every join other than `fastest`, the smallest fault is the one propagated; for `first` it
    // is compared with the hit it may be behind -- a fault before the lowest keeping round is the
    // result, one after it is not (design principles 3.6 and the `find` rule). A collecting join
    // propagates any fault. For `fastest`, the first finish -- a kept value or a fault -- is the
    // event read below, so a fault is not selected by its round number and one after the winner is
    // not the race's result.
    size_t faultAt = std::numeric_limits<size_t>::max();
    std::exception_ptr fault;
    if (loop.join != ExecLoop::Join::Fastest) {
        for (const Block &block : blockRecords) {
            if (block.error && block.faultAt < faultAt) {
                faultAt = block.faultAt;
                fault   = block.error;
            }
        }
    }
    // Which block kept the round's value, and which round of it: the block, not a copy of the
    // value. A copy of the word is taken by the block's worker outside every region and then held
    // across the whole flow, so a collection another worker starts meanwhile moves the box the
    // round kept and the copy is left naming the space the collector evacuated -- which the heap
    // verifier reports as a stale pointer in the caller frame's slot after the merge. The merge
    // reads the value out of the block's own frame instead, with the region held: the frame is a
    // root and the collector keeps its slot current, the same read the `Keep`/`Arrived` merge below
    // makes of its array. The frame is not given back before this read.
    bool haveHit    = false;
    size_t hitAt    = std::numeric_limits<size_t>::max();
    size_t hitBlock = std::numeric_limits<size_t>::max();
    if (oneRound) {
        const int64_t event = shared.fastestEvent.load(std::memory_order_acquire);
        if (loop.join == ExecLoop::Join::Fastest) {
            if (event >= 0) {
                const auto at      = static_cast<size_t>(event);
                const Block &block = blockRecords[at];
                haveHit            = block.foundRound;
                hitAt              = block.foundAt;
                hitBlock           = at;
            } else if (event <= -2) {
                const auto at = static_cast<size_t>(-event - 2);
                fault         = blockRecords[at].error;
            }
        } else {
            for (size_t b = 0; b < blockRecords.size(); ++b) {
                const Block &block = blockRecords[b];
                if (block.foundRound && block.foundAt < hitAt) {
                    haveHit  = true;
                    hitAt    = block.foundAt;
                    hitBlock = b;
                }
            }
        }
    }

    const auto releaseFrames = [&](Frame *normalFrame) {
        for (Block &block : blockRecords) {
            if (block.frame != nullptr) {
                // The block whose state the loop keeps transfers that reference to the calling
                // frame; every other block, and every block on a fault, gives all it holds back.
                block.frame->releaseHeldCounts(block.frame == normalFrame);
                framePool_.release(block.frame);
                block.frame = nullptr;
            }
        }
    };

    if (fault && (!haveHit || faultAt < hitAt)) {
        releaseFrames(nullptr);
        std::rethrow_exception(fault);
    }
    if (haveHit) {
        Frame *won = blockRecords[hitBlock].frame;
        GUARD(
            won != nullptr,
            "Taskflow one-round join kept a value in a block whose frame is already given back.");
        const slot_t state = won->get<slot_t>(loop.stateSlot);
        // The value was a worker's until this copy: the block's frame is given back below, and the
        // mark is what tells every later write that it is not alone with the value. It is made
        // before the copy, so a writer never sees the copy without it.
        if (loop.stateSlot > 0) {
            markSlotHandedOver(state, won->typeAt<camel::core::type::Type>(loop.stateSlot));
        }
        frame->set(loop.stateSlot, state);
        releaseFrames(won);
        return true;
    }
    if (collects && !eachGivesNothing) {
        auto *arrayType = frame->typeAt<camel::core::type::ArrayType>(loop.stateSlot);
        ::Array *value  = frame->get<::Array *>(loop.stateSlot);
        // A value another name or another task can reach keeps its own storage: the merged blocks
        // are appended to a copy, and the slot is given the copy, so the object the other reader
        // holds is not rewritten under it. One copy for the whole merge -- every append below goes
        // to it -- and a value this name alone holds is appended to in place as before.
        if (!value->appendableInPlace()) {
            ::Array *copy = static_cast<::Array *>(
                value->clone(camel::core::mm::autoSpace(), arrayType, /* copyContents= */ true));
            value = copy;
            frame->set(loop.stateSlot, camel::core::rtdata::toSlot(copy));
        }
        if (loop.join == ExecLoop::Join::Arrived) {
            // The order the rounds finished in is the one thing the blocks' arrays do not keep, so
            // gather the completion records and sort them by the number each round took. A block's
            // array is read from its own frame here, with the region held -- never from a pointer
            // held across every region: a worker takes such a pointer outside every region and
            // holds it across the whole flow, so a collection another worker starts meanwhile may
            // move the array before this merge reads it.
            struct Entry {
                uint64_t order;
                size_t block;
                size_t index;
                size_t count;
            };
            std::vector<Entry> entries;
            for (size_t b = 0; b < blockRecords.size(); ++b) {
                for (const Block::Arrival &arrival : blockRecords[b].arrivals) {
                    entries.push_back(Entry{arrival.order, b, arrival.at, arrival.count});
                }
            }
            std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
                return a.order < b.order;
            });
            for (const Entry &entry : entries) {
                Frame *blockFrame = blockRecords[entry.block].frame;
                if (blockFrame == nullptr) {
                    continue;
                }
                ::Array *blockKept = blockFrame->get<::Array *>(loop.stateSlot);
                if (blockKept == nullptr) {
                    continue;
                }
                GUARD(
                    entry.index <= blockKept->size() &&
                        entry.count <= blockKept->size() - entry.index,
                    "Taskflow arrived merge named elements its block's array does not hold.");
                for (size_t i = 0; i < entry.count; ++i) {
                    value->appendSlot(blockKept->get<slot_t>(entry.index + i), arrayType);
                }
            }
        } else {
            for (const Block &block : blockRecords) {
                if (block.frame == nullptr) {
                    continue;
                }
                // The block's array is read from the block's own frame here, with the region held
                // -- never from a pointer held across every region: a worker takes such a pointer
                // outside every region and holds it across the whole flow, so a collection another
                // worker starts meanwhile may move the array before this merge reads it.
                ::Array *blockKept = block.frame->get<::Array *>(loop.stateSlot);
                if (blockKept == nullptr) {
                    continue;
                }
                const size_t kept = blockKept->size();
                for (size_t i = 0; i < kept; ++i) {
                    value->appendSlot(blockKept->get<slot_t>(i), arrayType);
                }
            }
        }
    }
    releaseFrames(nullptr);
    return true;
}

slot_t TaskflowExecSchedPass::runLinearOperator(
    const GraphPlan &plan, const LinearStep &step, uint32_t position, gc_node_ref_t nodeRef,
    Frame *frame) {
    auto *graph = plan.graph;
    // The function this node ran as before. Null the first time: then the operator is looked up
    // by its URI and recorded (executePreparedOperator), which is the same call this makes once
    // the pointer is there.
    const operator_t function = plan.resolvedOpers[nodeRef].load(std::memory_order_acquire);
    if (function == nullptr) [[unlikely]] {
        return executePreparedOperator(graph, nodeRef, position, frame, &plan);
    }
    const data_arr_t wargs{plan.operArgs.data() + step.withBegin, step.normBegin - step.withBegin};
    const data_arr_t nargs{plan.operArgs.data() + step.normBegin, step.end - step.normBegin};
    FrameArgsView withView(*frame, wargs);
    FrameArgsView normView(*frame, nargs);
    withView.setResultType(step.resultType);
    normView.setResultType(step.resultType);
    withView.setAttrs(step.attrs);
    normView.setAttrs(step.attrs);
    setCallOperator(withView, normView, step.oper);
    if (camel::core::effect_trace::enabled()) [[unlikely]] {
        camel::core::effect_trace::setSite(graph->nodeOrigin(nodeRef));
    }
    // The call, and the rows the plan has at its position. The scope is the one a caller that
    // runs element calls installs: an operator without callsGraphs masks it with an empty one so
    // a function invocation cannot reach it -- and with no scope around this thread at all there
    // is nothing to mask (`invokeFunction` refuses either way: function_call.cpp).
    const auto call = [&]() -> slot_t {
        const bool anchorWanted = camel::core::mm::allocatorChecks().printForeignResources;
        camel::runtime::CountedBoxesBracket boxes;
        if (anchorWanted) {
            boxes.begin();
        }
        // A fault the operator raises is described here, at this node, as every other path that
        // runs an operator describes it (executePreparedOperator): a round of a repetition run in
        // blocks reaches this function and no other.
        slot_t result = NullSlot;
        try {
            result = function(withView, normView, *context_);
        } catch (const RuntimeFault &fault) {
            raiseFault(fault, graph, nodeRef);
        }
        if (anchorWanted) {
            const camel::runtime::ExecPlan *anchorPlan = plan.execPlan.get();
            if (anchorPlan != nullptr) {
                camel::runtime::noteCountedCreationForNodeInPlan(
                    anchorPlan,
                    nodeRef,
                    boxes.sinceBegin());
            } else {
                camel::runtime::noteCountedCreationForNode(graph, nodeRef, boxes.sinceBegin());
            }
        }
        return result;
    };
    slot_t result = NullSlot;
    {
        // The permission this call's declaration gives its kernel, for this call alone: a kernel
        // that announces itself (mm/native_kernel.h) may then take the thread out of its region
        // while it computes, and it is back in it before the rows below touch any object.
        std::optional<camel::core::mm::NativeKernelPermission> outsideRegion;
        if (step.outsideRegionKernel) {
            outsideRegion.emplace(true);
        }
        if (camel::execute::hasCallScope()) {
            camel::execute::FunctionCallScope invocation(
                *context_,
                camel::execute::FunctionInvoker{});
            result = call();
        } else {
            result = call();
        }
    }
    // The rows run after the call and before the value is published, in this position's order --
    // the order `callOperator` gave them when every backend ran them itself.
    if (step.hasRows) {
        camel::runtime::applyRefEntriesAtPosition(*plan.execPlan, frame, position, result);
    }
    frame->set(step.resultSlot, result);
    return result;
}

void TaskflowExecSchedPass::runNodesInRange(
    GraphPlan &plan, Frame *frame, TaskflowGcRegion &region, size_t from, size_t to) {
    auto *graph = plan.graph;
    const std::span<const gc_node_ref_t> nodes(plan.topo);
    const std::span<const LinearStep> steps(plan.linearSteps);
    // Positions of the plan; kNoPosition is "not skipping".
    constexpr size_t kNoPosition = SIZE_MAX;
    size_t tillPos               = kNoPosition;
    size_t skipPos               = kNoPosition;
    size_t mergePos              = kNoPosition;
    // Same as the whole walk: the (tail, merge) pairs of the arms that enclose a nested branch.
    std::vector<std::pair<size_t, size_t>> enclosingArms;
    LinearRangePolicy
        policy(*this, plan, graph, frame, region, tillPos, skipPos, mergePos, enclosingArms);

    // The region is entered and left around each node's work, as it always was: when a node may be
    // collected is part of the scheduler's contract with the collector, not something a hoist
    // changes. What the plan saves here is the looking up, not the entering.
    for (size_t i = from; i < to; ++i) {
        const gc_node_ref_t nodeRef = nodes[i];
        const uint32_t position     = static_cast<uint32_t>(i);
        if (tillPos != kNoPosition) {
            if (tillPos == i) {
                tillPos = kNoPosition;
            } else {
                continue;
            }
        }
        if (skipPos == kNoPosition && !enclosingArms.empty() && i == mergePos) {
            skipPos  = enclosingArms.back().first;
            mergePos = enclosingArms.back().second;
            enclosingArms.pop_back();
        }
        if (skipPos != kNoPosition && skipPos == i) {
            skipPos = kNoPosition;
            tillPos = mergePos;
        }
        // What to do at this node was decided when the plan was built: the same nodes are met in
        // every round of an `each`, and looking the kind, the operator's declarations and the
        // places of its arguments up again in every round is what a repetition of tiny rounds
        // paid a node for. The action is the shared classifier's cached answer; the walk hands it
        // to its policy rather than switching on a kind or a private action table.
        const LinearStep &step = steps[i];
        policy.step            = &step;
        policy.position        = position;
        policy.nodeRef         = nodeRef;
        (void)dispatchNode(step.action, policy);
    }
}

void TaskflowExecSchedPass::raiseFault(
    const RuntimeFault &fault, GCGraph *graph, gc_node_ref_t nodeRef, uint64_t origin) {
    auto site = makeGraphExecutionSite(context_->sourceContext(), graph, 0, "taskflow");
    if (nodeRef != kInvalidNodeRef) {
        if (const uint64_t atNode = graph->nodeOrigin(nodeRef)) {
            site.cachedOrigin = atNode;
        }
    }
    // A repetition's bookkeeping has no node of its own: counting its rounds and binding an
    // element are the repetition's, and the place to report is where the repetition stands.
    if (site.cachedOrigin == 0 && origin != 0) {
        site.cachedOrigin = origin;
    }
    // The fault is described and thrown, not recorded: element functions that run
    // concurrently can fault together, and which of their faults is *the* fault is decided
    // where their repetition has waited for them (runEachInBlocks). What arrives at a
    // fault-isolation node becomes its error value; what arrives at the entry of the run is
    // recorded there (apply) and ends the program.
    if (auto reporter = context_->runtimeErrorReporter()) {
        throw reporter->describe(fault, site);
    }
    throw DiagnosticBuilder::of(fault.diag()).commit(fault.what());
}

// Out of line: the fault is a large temporary, and the frame of the caller is what every level
// of a recursion pays for.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void TaskflowExecSchedPass::requireCallRoom(
    TaskflowGcGate::ThreadState &thread, GCGraph *callerGraph, gc_node_ref_t callNode) {
    // callDepth includes the entry graph's call of main, which is not counted (kEntryCalls).
    const bool overLimit = maxRecursionDepth_ != 0 &&
                           thread.callDepth >= maxRecursionDepth_ + camel::execute::kEntryCalls;
    // Under the limit the native stack of the thread can still run out: what a thread can
    // nest depends on its stack and on what else the worker picked up while waiting.
    if (!overLimit && !nativeStackIsExhausted(thread)) [[likely]] {
        return;
    }
    try {
        if (overLimit) {
            camel::execute::throwRecursionLimitReached(callerGraph->name(), maxRecursionDepth_);
        }
        camel::execute::throwNativeStackExhausted(callerGraph->name(), thread.callDepth);
    } catch (const RuntimeFault &fault) {
        raiseFault(fault, callerGraph, callNode);
    }
}

void TaskflowExecSchedPass::executeCallNode(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame,
    TaskflowGcRegion &region, bool callerWaitsOnCall) {
    const auto *node = requireNode(graph, nodeRef);
    // The arguments move from the caller frame into the callee frame, and the result from the
    // callee frame into the caller frame, each inside one region.
    region.enter();
    GCGraph *targetGraph = nullptr;
    const camel::runtime::Program *calleeProgram = nullptr;
    if (node->kind == GCNodeKind::Func) {
        targetGraph = activeProgram(region.thread(), graph).calleeOf(*graph, nodeRef);
    } else {
        const auto withInputs = graph->withInputsOf(nodeRef);
        GUARD(!withInputs.empty(), "Taskflow CALL node must have function input.");
        Function *func = frame->get<Function *>(dataIndexOf(graph, withInputs.front()));
        targetGraph    = func ? programs_.graphOf(func) : nullptr;
        calleeProgram  = func != nullptr ? func->program() : nullptr;
    }
    // A call through a value names a graph this run never planned: the one wording every back end
    // shares. A FUNC node names its callee in the graph, so a null there is a different fault and
    // keeps its own message.
    if (targetGraph == nullptr && node->kind == GCNodeKind::Call) {
        camel::core::error::throwUnmaterializedCallTarget();
    }
    GUARD(targetGraph != nullptr, "Taskflow call target graph is null.");
    auto &thread = region.thread();
    requireCallRoom(thread, graph, nodeRef);
    OpenCall openCall(thread.callDepth);
    const bool indirect = node->kind == GCNodeKind::Call;
    const auto callerPlan = graph->execPlan();
    const slot_t result   = callGraph(
        targetGraph,
        nullptr,
        region,
        [&](Frame *dest) {
            const auto calleePlan = targetGraph->execPlan();
            if (indirect) {
                camel::execute::fillFrameForIndirectCall(frame, dest, graph, nodeRef);
            } else {
                camel::execute::fillFrameForDirectInvoke(frame, dest, graph, nodeRef);
            }
            camel::execute::prepareCallFrame(*callerPlan, frame, position, *calleePlan, dest);
        },
        callerWaitsOnCall,
        /*allowWait=*/false,
        calleeProgram);
    frame->set(node->dataIndex, result);
}

slot_t TaskflowExecSchedPass::executeCallNodeWithRows(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame,
    TaskflowGcRegion &region, bool callerWaitsOnCall) {
    // A FUNC and a CALL are nodes like every other one: the plan lays rows at their position, and
    // the rows are the one hook's (camel/execute/operator_call.h, `runNode`). std::nvm runs it
    // after every kind but an operator and a LOOP, and every call instruction of the two bytecode
    // back ends runs it; this scheduler called `executeCallNode` without it on the two paths that
    // actually run a plan (`runItems`, `runLinearBody`), so the rows were in the table, balanced,
    // and never run. The red that names it is a box a closure carries: `state::ref` makes it, a
    // lambda captures it, and its give-back is laid where the closure is last read -- a CALL's
    // position -- so `--gc-check foreign` read `released=0 live=1 disposed=1` on std::prl for a
    // program that keeps nothing, while the other three read `released=1 live=0 disposed=0`
    // (test/cases/para/core/closure_capture_gives_its_box_back.cml).
    //
    // The call leaves the region held (`executeCallNode` enters it and never leaves), so the rows
    // run inside it exactly where the hit of a `Leaf` item runs them, and the value a call made is
    // read back from its slot: `executeCallNode` has written it there before this returns.
    const GCNode *node = requireNode(graph, nodeRef);
    return camel::execute::runNode(
        camel::execute::siteOfNode(graph, *frame, nodeRef, position),
        [&] {
            executeCallNode(graph, nodeRef, position, frame, region, callerWaitsOnCall);
            return node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);
        });
}

namespace {

// The flow a handed-out activation runs in: a task submitted with `async` runs outside the flow of
// the thread that submits it, so it is announced to the gate itself. `flowStarted`/`flowEnded` are
// the gate's statistics only -- it does not decide by them (taskflow.h) -- so this is the safe side
// of that count: not registering the activation would leave one root of the run uncounted, while
// registering a root that is indeed running can only make the count larger.
struct PendingCallFlow {
    PendingCallFlow() { TaskflowGcGate::instance().flowStarted(); }
    ~PendingCallFlow() { TaskflowGcGate::instance().flowEnded(); }
    PendingCallFlow(const PendingCallFlow &)            = delete;
    PendingCallFlow &operator=(const PendingCallFlow &) = delete;
};

// The domain a boundary activation runs in: a fault raised while this thread is inside it is the
// fault of the activation -- it becomes the error of the value the callee's exit hands on -- and
// what the thread does after the activation is the enclosing domain's again.
struct TaskflowDomainScope {
    TaskflowDomainScope(TaskflowGcGate::ThreadState &t, TaskflowFaultDomain *d)
        : thread(t), saved(t.faultDomain) {
        thread.faultDomain = d;
    }
    ~TaskflowDomainScope() { thread.faultDomain = saved; }
    TaskflowDomainScope(const TaskflowDomainScope &)            = delete;
    TaskflowDomainScope &operator=(const TaskflowDomainScope &) = delete;
    TaskflowGcGate::ThreadState &thread;
    TaskflowFaultDomain *saved;
};

} // namespace

bool TaskflowExecSchedPass::startPendingCall(
    GraphPlan &plan, const PlanItem &item, Frame *frame, TaskflowGcRegion &region,
    PendingCall &pending) {
    GCGraph *graph     = plan.graph;
    const GCNode *node = requireNode(graph, item.node);
    // A call whose input carries a failure the callee does not take at that position does not run
    // (camel/execute/operator_call.h, `runNode`): asked here, before the call is handed out, so no
    // frame is filled for it and the callee is
    // never entered. The hand-out is refused, and the walk's inline path asks the same gate and
    // writes the failure into the call's slot and runs its rows (`executeCallNodeWithRows`).
    if (camel::execute::faultOfInputs(
            camel::execute::siteOfNode(graph, *frame, item.node, item.position))
            .has_value()) {
        return false;
    }
    // The arguments move into the callee frame here, on the caller's thread, while the caller's
    // frame is still stable: the thread that runs the activation fills its own frame and must not
    // read the caller's while the caller goes on (the same split the hand-off this replaces made).
    region.enter();
    GCGraph *targetGraph = nullptr;
    const camel::runtime::Program *calleeProgram = nullptr;
    if (node->kind == GCNodeKind::Func) {
        targetGraph   = activeProgram(region.thread(), graph).calleeOf(*graph, item.node);
        calleeProgram = &activeProgram(region.thread(), graph);
    } else {
        const auto withInputs = graph->withInputsOf(item.node);
        GUARD(!withInputs.empty(), "Taskflow CALL node must have function input.");
        Function *func = frame->get<Function *>(dataIndexOf(graph, withInputs.front()));
        targetGraph    = func ? programs_.graphOf(func) : nullptr;
        calleeProgram  = func != nullptr ? func->program() : nullptr;
    }
    // A call through a value names a graph this run never planned: the one wording every back end
    // shares. A FUNC node names its callee in the graph, so a null there is a different fault and
    // keeps its own message.
    if (targetGraph == nullptr && node->kind == GCNodeKind::Call) {
        camel::core::error::throwUnmaterializedCallTarget();
    }
    GUARD(targetGraph != nullptr, "Taskflow call target graph is null.");
    requireCallRoom(region.thread(), graph, item.node);
    // The plan of the callee is looked up before the reservation is taken: a failed lookup must not
    // leave one behind.
    GraphPlan *calleePlan = planFor(targetGraph);
    targetGraph           = calleePlan->graph;
    if (!reserveFreeWorker()) {
        return false;
    }
    Frame *callee = framePool_.acquire(targetGraph->frameLayout());
    if (node->kind == GCNodeKind::Func) {
        camel::execute::fillFrameForDirectInvoke(frame, callee, graph, item.node);
    } else {
        camel::execute::fillFrameForIndirectCall(frame, callee, graph, item.node);
    }
    camel::execute::prepareCallFrame(
        camel::execute::planOf(*frame),
        frame,
        item.position,
        *calleePlan->shared,
        callee);
    // The activation runs on a worker, so the parameters copied into its frame above are held by
    // two tasks from here on -- the caller's, in its own frame, and the worker's -- and neither of
    // them may write through a value believing it is alone with it. The hand-out is marked where it
    // is made, once per slot the fill wrote: the same mark a repetition's block frames get before
    // they start. The two fills do not write the same slots: a functor's call writes the target's
    // ports, a call through a value also writes the closure it carries -- and a slot nothing wrote
    // must not be marked, since that would name a holder that does not exist.
    const auto markHandedParam = [&](gc_node_ref_t ref) {
        const auto *record = targetGraph->node(ref);
        if (record == nullptr) {
            return;
        }
        markSlotHandedOver(
            callee->get<slot_t>(record->dataIndex),
            callee->typeAt<camel::core::type::Type>(record->dataIndex));
    };
    for (const gc_node_ref_t ref : targetGraph->normPorts()) {
        markHandedParam(ref);
    }
    for (const gc_node_ref_t ref : targetGraph->withPorts()) {
        markHandedParam(ref);
    }
    if (node->kind != GCNodeKind::Func) {
        for (const gc_node_ref_t ref : targetGraph->closureNodes()) {
            markHandedParam(ref);
        }
    }
    // The activation counts itself on top of the calls open here, so the recursion limit is reached
    // at the same call whether it runs in place or on a worker (executeCallNode counts the same
    // way). The caller keeps counting it while it is out: a call the caller makes next is one
    // deeper than it would be without the wait.
    const uint32_t depth        = region.thread().callDepth + 1;
    TaskflowFaultDomain *domain = region.thread().faultDomain;
    const bool inRound          = region.thread().inRound;
    const camel::runtime::Program *program = calleeProgram;
    // The activation runs on a worker, so a graph whose exit is a fault boundary opens its domain
    // there, on the thread that runs it: the domain is the piece's, not the submitting thread's
    // (design principles 3.9, `opensFaultBoundary`).
    const bool boundary = opensFaultBoundary(targetGraph);
    try {
        pending.value = executor_.async(
            [this, targetGraph, calleePlan, callee, depth, domain, inRound, boundary, program]()
                -> slot_t {
                const PendingCallFlow flow;
                TaskflowGcRegion taskRegion;
                const InheritedDepth inherited(taskRegion.thread(), depth, domain);
                // The activation is the one the caller's function value named, on the worker too.
                const InheritedProgram programScope(taskRegion.thread(), program);
                // The activation continues what the caller was running: a call the caller makes
                // inside a repetition's round is that round's work on the worker too, and the
                // scopes inside it are measured as such (`InheritedRound`, `runScope`).
                const InheritedRound round(taskRegion.thread(), inRound);
                // The worker that took the call has nothing else to run, so the activation's own
                // entry scope is not independent work of the thread that runs it. That is what the
                // answer is about and all it is about: the scopes inside the activation are work
                // that thread does run, and each of them asks the pool for itself (`runItems`, the
                // branch arm's answer).
                if (!boundary) {
                    return evalGraph(targetGraph, callee, taskRegion, calleePlan, true);
                }
                TaskflowFaultDomain pieceDomain;
                return camel::execute::runAcrossBoundary(
                    camel::execute::exitValueType(*targetGraph),
                    true,
                    [&] {
                        // The scope the layer opens is this worker's: a piece runs on the thread
                        // that took it, so the depth is read and the domain entered here, in the
                        // order they were read before.
                        pieceDomain.isolationDepth = faultIsolationDepth();
                        const TaskflowDomainScope domainScope(taskRegion.thread(), &pieceDomain);
                        const slot_t value =
                            evalGraph(targetGraph, callee, taskRegion, calleePlan, true);
                        // The exit's other outcome: the value came back, and the box the layer
                        // makes is the success of the type the graph hands on (design principles
                        // 3.9), in the region this activation entered -- so the region is entered
                        // before the value is handed back to be boxed.
                        taskRegion.enter();
                        return value;
                    });
            });
    } catch (...) {
        if (callee != nullptr) {
            callee->releaseHeldCounts(false);
            framePool_.release(callee);
        }
        taskGraphsInFlight_.fetch_sub(1, std::memory_order_relaxed);
        throw;
    }
    ++region.thread().callDepth;
    pending.callee = callee;
    pending.slot   = node->dataIndex;
    pending.live   = true;
    return true;
}

void TaskflowExecSchedPass::joinPendingCall(
    GraphPlan &plan, const PlanItem &item, Frame *frame, TaskflowGcRegion &region,
    PendingCall &pending) {
    if (!pending.live) {
        return;
    }
    pending.live   = false;
    Frame *callee  = pending.callee;
    pending.callee = nullptr;
    --region.thread().callDepth;
    // The reservation is given back when the piece is *done*, not when the wait starts. The rule
    // promises that a handed-out piece has a worker for it, and that promise is what the next
    // thread reads (`reserveFreeWorker`): a thread that gave its slot back and then parked would be
    // counted as a free worker while it is not one, and a pool of N threads would end up with N
    // parked waiters and a queue nothing runs.
    slot_t value = NullSlot;
    try {
        // The caller waits for the piece it handed out with its region still held, and a region
        // held across a wait is what a cooperative stop cannot get past. The wait is announced
        // (`mm::BlockingWaitScope`, the scheduler's hooks): the region is left for it and
        // re-entered after it, so a caller that waits is not what stops the world. The callee's
        // frame is the root that keeps the value alive until it is copied into the caller's frame
        // below, which is why leaving the region for the wait is safe.
        camel::core::mm::BlockingWaitScope wait;
        value = pending.value.get();
    } catch (...) {
        taskGraphsInFlight_.fetch_sub(1, std::memory_order_relaxed);
        if (callee != nullptr) {
            callee->releaseHeldCounts(false);
            framePool_.release(callee);
        }
        throw;
    }
    taskGraphsInFlight_.fetch_sub(1, std::memory_order_relaxed);
    // The rows of the call's position run here, not at the hand-out: the give-back of a box a
    // closure carries is laid where the closure is last read -- the call's position -- and must not
    // run before the value exists. `runNode` answers a call one of whose inputs carries a failure
    // the callee does not take at that position itself: it writes that failure into the call's slot
    // and runs the rows, and the lambda below
    // (the copy into the caller and its mark) does not run. The activation's frame therefore goes
    // back after the rows have run, whether that lambda ran or not -- the copy into the caller's
    // frame is what keeps the value alive until the frame is given back (a collection may run
    // between the worker's last write and this join), and where the lambda is skipped the failure
    // is already in the call's slot.
    const auto releaseCallee = [this, callee](bool resultTransferred) {
        if (callee != nullptr) {
            callee->releaseHeldCounts(resultTransferred);
            framePool_.release(callee);
        }
    };
    bool copied = false;
    try {
        (void)camel::execute::runNode(
            camel::execute::siteOfNode(plan.graph, *frame, item.node, item.position),
            [&] {
                copied = true;
                region.enter();
                // The activation ran on a worker: the value it returned is another task's until
                // this copy, and the caller goes on with it here. The mark is made before the copy,
                // so a writer never sees the copy without it.
                if (pending.slot > 0) {
                    markSlotHandedOver(value, frame->typeAt<camel::core::type::Type>(pending.slot));
                }
                frame->set(pending.slot, value);
                return pending.slot == 0 ? NullSlot : frame->get<slot_t>(pending.slot);
            });
    } catch (...) {
        releaseCallee(false);
        throw;
    }
    releaseCallee(copied);
}

void TaskflowExecSchedPass::abandonPendingCall(TaskflowGcRegion &region, PendingCall &pending) {
    if (!pending.live) {
        return;
    }
    pending.live   = false;
    Frame *callee  = pending.callee;
    pending.callee = nullptr;
    --region.thread().callDepth;
    // The slot is held across the wait, the same way the join holds it: a parked thread is not a
    // free worker, and giving the slot back before the wait would let the next piece be handed out
    // to a pool that has none left.
    // The wait still happens: the child of a handed-out call is running on a frame this pool owns,
    // and giving that frame back before the child is done would hand a frame another thread is
    // still writing to the next activation. Only the outcome is dropped -- a fault of the child is
    // not the fault that ends this run.
    try {
        (void)pending.value.get();
    } catch (...) {
    }
    taskGraphsInFlight_.fetch_sub(1, std::memory_order_relaxed);
    if (callee != nullptr) {
        callee->releaseHeldCounts(false);
        framePool_.release(callee);
    }
}

bool TaskflowExecSchedPass::opensFaultBoundary(const GCGraph *callee) {
    return callee != nullptr &&
           callee->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
}

template <typename Fill>
slot_t TaskflowExecSchedPass::callGraph(
    GCGraph *target, GraphPlan *plan, TaskflowGcRegion &region, Fill &&fill, bool callerWaitsOnCall,
    bool allowWait, const camel::runtime::Program *calleeProgram) {
    if (plan == nullptr) {
        plan = planFor(target);
    }
    target = plan->graph;
    // The activation runs in the program its caller named -- a function value's own program, for
    // a call through it -- and every by-name callee inside it is read in that table. Direct calls
    // stay in the caller's program; the root activation's program is set by `apply`.
    const camel::runtime::Program *activation = calleeProgram;
    if (activation == nullptr) {
        activation = region.thread().program;
    }
    if (activation == nullptr || !activation->contains(target)) {
        activation = &programs_.of(target);
    }
    const InheritedProgram programScope(region.thread(), activation);
    // The arguments move into the callee frame, and the value comes back to the caller, each
    // inside the region.
    region.enter();
    // A call that enters a graph whose exit is a fault boundary is one activation of a fault
    // domain (design principles 3.9): the graph, not a node of the caller, says where a domain is
    // -- a `try` block's body is such a graph, and the call of it is the ordinary call written
    // where the block stands. Everything the activation starts runs in this domain, so a fault
    // raised anywhere inside it arrives here, and this exit is where it becomes the error of the
    // value the callee's exit hands on.
    //
    // A boundary graph is never handed to an interpreter, whatever the plan says: the exit's two
    // outcomes are this activation's, and an interpreter has no domain to give them. The hand-off
    // refuses such a graph as well (`handoff.cpp`, "its own exit is a fault boundary"), so a
    // bytecode entry here is a plan this walk did not make.
    const bool boundary = opensFaultBoundary(target);
    // The image entry is this activation's program's. A plan built while the run's main program
    // was prepared names that program's entry; a call through a function value whose program has
    // no entry for the graph yet walks the graph instead of running another program's bytecode.
    size_t bytecodeEntry = plan->bytecodeEntry;
    if (handoff_ != nullptr) {
        if (const auto entry = handoff_->entryOf(target, activation)) {
            bytecodeEntry = *entry;
        } else if (bytecodeEntry != kNoBytecode) {
            bytecodeEntry = kNoBytecode;
        }
    }
    if (!boundary && bytecodeEntry != kNoBytecode) {
        return handoff_->call(bytecodeEntry, target, region, fill, allowWait, virtualClock());
    }
    Frame *callee = framePool_.acquire(target->frameLayout());
    fill(callee);
    slot_t result       = NullSlot;
    const auto evaluate = [&]() {
        return evalGraph(target, callee, region, plan, callerWaitsOnCall);
    };
    try {
        if (!boundary) {
            result = evaluate();
        } else {
            result = camel::execute::runAcrossBoundary(
                camel::execute::exitValueType(*target),
                true,
                [&] {
                    TaskflowFaultDomain domain;
                    domain.isolationDepth = faultIsolationDepth();
                    const TaskflowDomainScope domainScope(region.thread(), &domain);
                    try {
                        const slot_t value = evaluate();
                        // The box the layer makes is a value of the caller's, so it is made in the
                        // region entered: a callee's exit may have left the region on the way out
                        // (a tail call does), and the value it handed on was made before that.
                        region.enter();
                        return value;
                    } catch (...) {
                        // The graph's frame goes back with a loop still open: the run is
                        // unwinding past the loop's exit, so what the loop held comes home here,
                        // while the slots still name it (camel/runtime/exec_plan.h,
                        // `applyRefEntriesOfOpenLoops`). The fault itself is the boundary's to
                        // turn, and it is turned after the frame is given back.
                        camel::runtime::applyRefEntriesOfOpenLoops(callee);
                        callee->releaseHeldCounts(false);
                        framePool_.release(callee);
                        throw;
                    }
                },
                // The error value is built in the region as well, so the region is entered again
                // before the layer makes it.
                [&] { region.enter(); });
        }
    } catch (...) {
        // A call that crossed the boundary gave its frame back inside `run`; this is the call
        // that did not, and the box that could not be made.
        if (!boundary) {
            camel::runtime::applyRefEntriesOfOpenLoops(callee);
            callee->releaseHeldCounts(false);
            framePool_.release(callee);
        }
        throw;
    }
    // evalGraph returns inside the region and giving the frame back polls nothing: the value
    // is still safe when the caller stores it.
    callee->releaseHeldCounts(true);
    framePool_.release(callee);
    return result;
}

void TaskflowExecSchedPass::runOnExecutor(tf::Taskflow &flow) {
    // One executor for the whole run. A flow started from inside one of its tasks (a map in a
    // map element) is run cooperatively by the calling worker. A fresh executor per nested flow
    // meant a full set of worker threads for every inner map (thousands of threads) and
    // ignored the thread limit.
    struct RunningFlow {
        RunningFlow() { TaskflowGcGate::instance().flowStarted(); }
        ~RunningFlow() { TaskflowGcGate::instance().flowEnded(); }
    } runningFlow;
    if (executor_.this_worker_id() >= 0) {
        executor_.corun(flow);
    } else {
        // get(), not wait(): a failure inside a task (a runtime fault in a `map` element) is
        // rethrown here instead of being dropped.
        //
        // This thread waits for the whole flow, and the part of its life that was neither this
        // flow's work nor its own is the wait: in a profile build it is counted beside the handoff
        // wait (`counters.h` joinWaitNs). A taskflow program has no `handoff` wait, so without this
        // the reading was always zero there and could not say what the wait cost. The blocking
        // form of this wait (announcing it with `mm::BlockingWaitScope` so a collector can proceed
        // instead of giving up on this thread) is a separate change, not made here.
        if constexpr (camel::profile::kProfile) {
            const int64_t waitBegin = steadyNowNs();
            try {
                executor_.run(flow).get();
            } catch (...) {
                camel::profile::counters::thread().joinWaitNs +=
                    static_cast<std::uint64_t>(steadyNowNs() - waitBegin);
                throw;
            }
            camel::profile::counters::thread().joinWaitNs +=
                static_cast<std::uint64_t>(steadyNowNs() - waitBegin);
        } else {
            executor_.run(flow).get();
        }
    }
}

slot_t TaskflowExecSchedPass::runPreparedSubgraph(
    tf::Subflow &sf, GCGraph *graph, Frame *frame, const camel::runtime::Program *program) {
    graph = frame->runtimeGraph();
    GUARD(graph != nullptr, "Taskflow subgraph execution requires a runtime graph.");
    (void)sf;
    const InheritedProgram programScope(TaskflowGcGate::instance().self(), program);
    try {
        slot_t result = evalGraphTF(graph, frame);
        frame->releaseHeldCounts(true);
        framePool_.release(frame);
        return result;
    } catch (...) {
        camel::runtime::applyRefEntriesOfOpenLoops(frame);
        frame->releaseHeldCounts(false);
        framePool_.release(frame);
        throw;
    }
}

std::optional<slot_t>
TaskflowExecSchedPass::runMarkedOperator(GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    // How the operator calls its function is its declaration's (OperatorSemantics::
    // elementCalls); the property that lets the calls run at once is `independent`, the
    // operator's name does not matter.
    using camel::core::sem::ElementShape;
    const auto oper   = graph->nodeBodyAs<GCOperBody>(nodeRef)->oper;
    const auto *calls = OperatorTable::instance().elementCalls(oper);
    GUARD(calls != nullptr, "A marked operator declares how it calls its function.");
    // The one shape a marked operator had was the fault boundary (`ElementShape::Isolate`): a
    // `try` block's body is a graph whose exit carries it now, and this scheduler opens the
    // domain where it calls such a graph (`opensFaultBoundary`). No pass builds an operator of
    // that shape any more, so a graph that still held one was built by no pass.
    GUARD(
        calls->shape != ElementShape::Isolate,
        "A fault-isolation operator reached the scheduler: a fault boundary is a graph's exit.");
    const auto slot = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
    arrayAt(frame, slot)->requireHostElements(oper);
    return std::nullopt;
}

slot_t TaskflowExecSchedPass::executeLinearMarkedOperator(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame,
    const camel::runtime::ExecPlan *heldPlan) {
    // On the calling thread: an operator decides itself whether its elements are worth
    // tasks (runElements). A task graph per operator, as before, cost more than a `fold`
    // over a handful of elements.
    //
    // A marked operator is an operator node like any other, so it runs through the one hook every
    // back end calls an operator through (camel/execute/operator_call.h), and the count's rows are
    // run by it rather than here: the rows of the values it uses come due when it has run, and its
    // own value is a collection, so its own holds are filtered out by the slot's type -- the same
    // answer the other back ends give.
    const auto fallbackPlan =
        heldPlan == nullptr ? graph->execPlan() : std::shared_ptr<const camel::runtime::ExecPlan>{};
    return camel::execute::callOperator(
        {heldPlan != nullptr ? *heldPlan : *fallbackPlan, *frame, nodeRef, position},
        [&] {
            try {
                if (const auto value = runMarkedOperator(graph, nodeRef, frame))
                    return *value;
            } catch (const RuntimeFault &fault) {
                raiseFault(fault, graph, nodeRef);
            }
            const auto *node = requireNode(graph, nodeRef);
            return node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);
        });
}

slot_t TaskflowExecSchedPass::executeLinearNode(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame, const GraphPlan *plan,
    TaskflowGcRegion *region, const camel::runtime::ExecPlan *heldPlan) {
    // The same rows as the task path's, at the same place: the node, then its position's rows
    // (`executePreparedNode`). The kinds that keep theirs elsewhere are the same.
    const auto *node = requireNode(graph, nodeRef);
    if (camel::runtime::rowsRunAtRegionExit(node->kind)) {
        return executeLinearNodeBody(graph, nodeRef, position, frame, plan, region, heldPlan);
    }
    return camel::execute::runNode(
        camel::execute::siteOfNode(graph, *frame, nodeRef, position),
        [&] {
            return executeLinearNodeBody(graph, nodeRef, position, frame, plan, region, heldPlan);
        });
}

slot_t TaskflowExecSchedPass::executeLinearNodeBody(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame, const GraphPlan *plan,
    TaskflowGcRegion *region, const camel::runtime::ExecPlan *heldPlan) {
    (void)region; // the outer executeLinearNode owns the count and the region around this body
    const auto *node = requireNode(graph, nodeRef);

    const camel::runtime::ExecPlan *resolvedPlan =
        plan != nullptr && plan->shared != nullptr ? plan->shared : heldPlan;
    std::shared_ptr<const camel::runtime::ExecPlan> fallbackPlan;
    if (resolvedPlan == nullptr) {
        fallbackPlan = graph->execPlan();
        resolvedPlan = fallbackPlan.get();
    }
    const camel::runtime::ExecPlan &execPlan = *resolvedPlan;
    if (const camel::runtime::ExecBranch *merge =
            camel::execute::runtimeBranchOf(execPlan, nodeRef)) {
        return camel::execute::mergeRuntimeBranch(*graph, *merge, *node, *frame);
    }

    // The classifier takes an ExecNode, the shape is an ExecNode fact. The plan keeps one record a
    // topo index; the task path reaches here without the plan and asks the graph for the one fact
    // the classifier reads of its position (the shape), as the old body did before its early shape
    // branch. Its rows are the outer executeLinearNode's, not this body's.
    camel::runtime::ExecNode fallbackNode;
    const camel::runtime::ExecNode *execNode = nullptr;
    if (plan != nullptr && position < plan->execNodes.size()) {
        execNode = &plan->execNodes[position];
    } else {
        fallbackNode.ref   = nodeRef;
        fallbackNode.node  = node;
        fallbackNode.shape = camel::runtime::inlineShapeOf(*graph, nodeRef);
        execNode           = &fallbackNode;
    }
    const NodeAction action = nodeActionOf(*graph, *execNode, execPlan.step[position]);
    LinearNodeBodyPolicy policy(
        *this,
        plan,
        resolvedPlan,
        heldPlan,
        graph,
        nodeRef,
        position,
        frame,
        execNode->shape);
    (void)dispatchNode(action, policy);
    return policy.result;
}

Frame *TaskflowExecSchedPass::acquirePreparedRuntimeCallFrame(
    GCGraph *targetGraph, gc_node_ref_t callNodeRuntimeIndex, uint32_t callPosition,
    Frame *sourceFrame) {
    GUARD(targetGraph != nullptr, "Taskflow runtime call target graph is null.");
    GUARD(sourceFrame != nullptr, "Taskflow runtime source frame is null.");
    GUARD(sourceFrame->runtimeGraph() != nullptr, "Taskflow runtime source graph is null.");

    targetGraph            = planFor(targetGraph)->graph;
    Frame *dest            = framePool_.acquire(targetGraph->frameLayout());
    const auto *callRecord = requireNode(sourceFrame->runtimeGraph(), callNodeRuntimeIndex);
    if (callRecord->kind == GCNodeKind::Call) {
        camel::execute::fillFrameForIndirectCall(
            sourceFrame,
            dest,
            sourceFrame->runtimeGraph(),
            callNodeRuntimeIndex);
    } else {
        camel::execute::fillFrameForDirectInvoke(
            sourceFrame,
            dest,
            sourceFrame->runtimeGraph(),
            callNodeRuntimeIndex);
    }
    const auto callerPlan = sourceFrame->runtimeGraph()->execPlan();
    const auto targetPlan = targetGraph->execPlan();
    camel::execute::prepareCallFrame(*callerPlan, sourceFrame, callPosition, *targetPlan, dest);
    return dest;
}

Frame *TaskflowExecSchedPass::acquirePreparedClosureCallFrame(
    GCGraph *targetGraph, Tuple *closure, std::span<const slot_t> args) {
    GUARD(targetGraph != nullptr, "Taskflow closure call requires a runtime graph target.");
    targetGraph = planFor(targetGraph)->graph;
    Frame *dest = framePool_.acquire(targetGraph->frameLayout());
    fillClosureCallFrame(dest, targetGraph, closure, args);
    camel::runtime::shareCallArgumentsForSecondName(*dest->graph(), dest);
    return dest;
}

void TaskflowExecSchedPass::fillClosureCallFrame(
    Frame *dest, GCGraph *targetGraph, Tuple *closure, std::span<const slot_t> args) {
    // A dynamic source graph may have been privately lowered before allocating
    // this frame. Bind through the actual destination graph, not its source IDs.
    targetGraph          = dest->graph();
    const auto normPorts = targetGraph->normPorts();
    GUARD(args.size() == normPorts.size(), "Taskflow closure call norm-arg count mismatch.");
    for (size_t i = 0; i < args.size(); ++i) {
        dest->set(dataIndexOf(targetGraph, normPorts[i]), args[i]);
    }

    const auto closureNodes = targetGraph->closureNodes();
    if (closureNodes.empty()) {
        return;
    }

    GUARD(closure != nullptr, "Taskflow closure tuple is null.");
    GUARD(closure->size() == closureNodes.size(), "Taskflow closure size mismatch.");
    for (size_t i = 0; i < closureNodes.size(); ++i) {
        dest->set(dataIndexOf(targetGraph, closureNodes[i]), closure->get<slot_t>(i));
    }
}

slot_t TaskflowExecSchedPass::executePreparedOperator(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame, const GraphPlan *plan,
    const camel::runtime::ExecPlan *execPlan) {
    GUARD(graph != nullptr, "Taskflow operator execution requires a graph.");
    GUARD(frame != nullptr, "Taskflow operator execution requires a frame.");
    const camel::runtime::ExecPlan *resolvedPlan =
        plan != nullptr && plan->shared != nullptr ? plan->shared : execPlan;
    std::shared_ptr<const camel::runtime::ExecPlan> fallbackPlan;
    if (resolvedPlan == nullptr) {
        fallbackPlan = graph->execPlan();
        resolvedPlan = fallbackPlan.get();
    }
    // Graph-calling operators own the region so the callee can reach safepoints.
    TaskflowGcRegion region;
    region.enter();
    camel::execute::FunctionInvoker invoker;
    const auto *operatorBody = graph->nodeBodyAs<GCOperBody>(nodeRef);
    // Whether this node's kernel may leave the region, read once here from the plan's copy of the
    // declaration (or, on a graph with no plan, from the table itself).
    const bool operatorOutsideRegion =
        plan != nullptr && nodeRef < plan->opers.size()
            ? plan->opers[nodeRef].outsideRegionKernel
            : OperatorTable::instance().outsideRegionKernel(operatorBody->oper);
    if (OperatorTable::instance().callsGraphs(operatorBody->oper)) {
        invoker =
            [&](Function *function, std::span<const slot_t> with, std::span<const slot_t> normal) {
                requireCallRoom(region.thread(), graph, nodeRef);
                OpenCall openCall(region.thread().callDepth);
                auto *target = programs_.graphOf(function);
                try {
                    return callGraph(
                        target,
                        nullptr,
                        region,
                        [&](Frame *dest) {
                            fillClosureCallFrame(dest, target, function->tuple(), normal);
                            auto *executionTarget = dest->graph();
                            const auto ports      = executionTarget->withPorts();
                            for (size_t i = 0; i < ports.size(); ++i) {
                                dest->set(dataIndexOf(executionTarget, ports[i]), with[i]);
                            }
                            camel::runtime::shareCallArgumentsForSecondName(*executionTarget, dest);
                        },
                        /*callerWaitsOnCall=*/false,
                        /*allowWait=*/false,
                        function->program());
                } catch (...) {
                    // Native code may catch and inspect its rooted arguments before invoking again.
                    region.enter();
                    throw;
                }
            };
    }
    camel::execute::FunctionCallScope invocation(*context_, std::move(invoker));
    auto invoke = [&](operator_t function, ArgsView &with, ArgsView &normal) {
        with.setResultType(graph->node(nodeRef)->dataType());
        normal.setResultType(with.resultType());
        // The anchor's site, in the node form -- the same one NodeVM uses, because this scheduler
        // runs nodes too and this is where its operator runs. Bracketed per thread: this scheduler
        // runs nodes of one graph on several threads, and the program-wide counter's difference
        // around one call would also hold a neighbour's box.
        const bool anchorWanted = camel::core::mm::allocatorChecks().printForeignResources;
        camel::runtime::CountedBoxesBracket boxes;
        if (anchorWanted) {
            boxes.begin();
        }
        const slot_t result = [&]() -> slot_t {
            // The permission this call's declaration gives its kernel, for this call alone
            // (mm/native_kernel.h): outside the lambda the thread is back in its region, and the
            // publish below hands the value on from inside it.
            std::optional<camel::core::mm::NativeKernelPermission> outsideRegion;
            if (operatorOutsideRegion) {
                outsideRegion.emplace(true);
            }
            return camel::execute::callOperator({*resolvedPlan, *frame, nodeRef, position}, [&] {
                return function(with, normal, *context_);
            });
        }();
        if (anchorWanted) {
            camel::runtime::noteCountedCreationForNodeInPlan(
                resolvedPlan,
                nodeRef,
                boxes.sinceBegin());
        }
        // Publish before this region is released, including on the task-graph path.
        frame->set(dataIndexOf(graph, nodeRef), result);
        return result;
    };

    // An operator that ran before on this plan: its function and the places of its arguments
    // are known. Looking the operator up by URI on every execution (two string copies, two
    // hash lookups and the read lock of the executor table, which all workers share) cost more
    // than a built-in operator itself.
    const bool prepared =
        plan != nullptr && nodeRef < plan->opers.size() && plan->opers[nodeRef].prepared;
    if (prepared) {
        if (const operator_t resolved =
                plan->resolvedOpers[nodeRef].load(std::memory_order_acquire)) {
            const PreparedOper &oper = plan->opers[nodeRef];
            const data_arr_t wargs{
                plan->operArgs.data() + oper.withBegin,
                oper.normBegin - oper.withBegin};
            const data_arr_t nargs{
                plan->operArgs.data() + oper.normBegin,
                oper.end - oper.normBegin};
            FrameArgsView withView(*frame, wargs);
            FrameArgsView normView(*frame, nargs);
            // What a pass recorded about this node (design principles 9.6).
            const auto attrs = graph->nodeAttrs(nodeRef);
            withView.setAttrs(attrs);
            normView.setAttrs(attrs);
            // And which node it is: the operator this one names (camel/core/operator.h).
            setCallOperator(withView, normView, operatorBody->oper);
            if (camel::core::effect_trace::enabled()) [[unlikely]] {
                camel::core::effect_trace::setSite(graph->nodeOrigin(nodeRef));
            }
            try {
                return invoke(resolved, withView, normView);
            } catch (const RuntimeFault &fault) {
                raiseFault(fault, graph, nodeRef);
            }
        }
    }

    // The plan names the operator in both directions: an update node whose storage must not
    // be reused runs the plain form of the operator it names, and the copying form of an operator
    // that has an in-place one runs it where the plan handed over the value it was given
    // (docs/design/arrays-memory/README.cn.md 4.3.1).
    const std::string uri(resolvedPlan->operatorUriFor(nodeRef));
    auto opFunc = context_->execMgr().find(uri);
    if (!opFunc) {
        // The graph names an operator no loaded module implements: a compiler defect.
        raiseFault(
            RuntimeFault::make(
                RuntimeDiag::PassInternalError,
                "std::prl",
                "the operator '" + uri + "' has no implementation"),
            graph,
            nodeRef);
    }
    if (prepared) {
        plan->resolvedOpers[nodeRef].store(
            camel::profile::profiledOperator(uri, *opFunc),
            std::memory_order_release);
    }

    std::vector<runtime_data_idx_t> withIndices;
    std::vector<runtime_data_idx_t> normIndices;
    withIndices.reserve(graph->withInputsOf(nodeRef).size());
    normIndices.reserve(graph->normInputsOf(nodeRef).size());
    for (gc_node_ref_t inputRef : graph->withInputsOf(nodeRef)) {
        withIndices.push_back(dataIndexOf(graph, inputRef));
    }
    for (gc_node_ref_t inputRef : graph->normInputsOf(nodeRef)) {
        normIndices.push_back(dataIndexOf(graph, inputRef));
    }

    data_arr_t wargs{withIndices.data(), withIndices.size()};
    data_arr_t nargs{normIndices.data(), normIndices.size()};
    FrameArgsView withView(*frame, wargs);
    FrameArgsView normView(*frame, nargs);
    const auto attrs = graph->nodeAttrs(nodeRef);
    withView.setAttrs(attrs);
    normView.setAttrs(attrs);
    // And which node it is: the operator this one names (camel/core/operator.h).
    setCallOperator(withView, normView, operatorBody->oper);

    if (camel::core::effect_trace::enabled()) [[unlikely]] {
        camel::core::effect_trace::setSite(graph->nodeOrigin(nodeRef));
    }
    try {
        return invoke(camel::profile::profiledOperator(uri, *opFunc), withView, normView);
    } catch (const RuntimeFault &fault) {
        // Reported at the operator, as on the other back ends (not at the start of
        // the enclosing graph).
        raiseFault(fault, graph, nodeRef);
    }
}

slot_t TaskflowExecSchedPass::executePreparedBranchArm(
    GCGraph *graph, gc_node_ref_t pickRef, size_t armIndex, Frame *frame, tf::Subflow &sf,
    const RuntimeBuildInfo *buildInfo, const camel::runtime::ExecPlan *execPlan) {
    GUARD(graph != nullptr, "Taskflow branch execution requires a graph.");
    RuntimeBranchArmRegion ownedArm;
    const RuntimeBranchArmRegion *arm = nullptr;
    if (buildInfo != nullptr && pickRef < buildInfo->branchArms.size()) {
        const auto &arms = buildInfo->branchArms[pickRef];
        GUARD(armIndex < arms.size(), "Taskflow branch arm index is out of range.");
        arm = &arms[armIndex];
    } else {
        ownedArm = camel::execute::collectRuntimeBranchArmRegion(graph, pickRef, armIndex);
        arm      = &ownedArm;
    }
    GUARD(arm != nullptr, "Taskflow branch arm resolution failed.");
    for (size_t k = 0; k < arm->topoIndices.size(); ++k) {
        GUARD(k < arm->positions.size(), "Taskflow branch arm position is missing.");
        (void)executePreparedNode(
            graph,
            arm->topoIndices[k],
            arm->positions[k],
            frame,
            sf,
            buildInfo,
            execPlan);
    }

    GUARD(arm->tailIndex != kInvalidNodeRef, "Taskflow branch arm has no tail.");
    return frame->get<slot_t>(dataIndexOf(graph, arm->tailIndex));
}

slot_t TaskflowExecSchedPass::executePreparedNode(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame, tf::Subflow &sf,
    const RuntimeBuildInfo *buildInfo, const camel::runtime::ExecPlan *execPlan) {
    // One node, then the rows the plan has at that node's position (camel/execute/operator_call.h,
    // `runNode`): the same hook an operator reaches through `callOperator`, at the place this
    // scheduler runs every other kind of node. A CALL and a FILL are nodes here too, so the count a
    // value a call made is born with is taken where that call ran -- before every reader, because
    // the edge from the call to each reader is the graph's, and the task graph is built from those
    // edges alone (`connectRuntimeDependencies`). Three kinds keep their rows where they were: an
    // operator, because `callOperator` has already run them by the time the body returns, and a
    // LOOP or EACH node, whose position runs every round and whose rows run at its exit
    // (`loopEnd`).
    const GCNode *node = requireNode(graph, nodeRef);
    if (camel::runtime::rowsRunAtRegionExit(node->kind)) {
        return executePreparedNodeBody(graph, nodeRef, position, frame, sf, buildInfo, execPlan);
    }
    return camel::execute::runNode(
        camel::execute::siteOfNode(graph, *frame, nodeRef, position),
        [&] {
            return executePreparedNodeBody(
                graph,
                nodeRef,
                position,
                frame,
                sf,
                buildInfo,
                execPlan);
        });
}

slot_t TaskflowExecSchedPass::executePreparedNodeBody(
    GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame, tf::Subflow &sf,
    const RuntimeBuildInfo *buildInfo, const camel::runtime::ExecPlan *execPlan) {
    const GCNode *node = requireNode(graph, nodeRef);
    const camel::runtime::ExecPlan *resolvedPlan =
        execPlan != nullptr                                      ? execPlan
        : buildInfo != nullptr && buildInfo->execPlan != nullptr ? buildInfo->execPlan.get()
                                                                 : nullptr;
    std::shared_ptr<const camel::runtime::ExecPlan> fallbackPlan;
    if (resolvedPlan == nullptr) {
        fallbackPlan = graph->execPlan();
        resolvedPlan = fallbackPlan.get();
    }
    const camel::runtime::ExecPlan &plan = *resolvedPlan;

    if (const camel::runtime::ExecBranch *merge = camel::execute::runtimeBranchOf(plan, nodeRef)) {
        return camel::execute::mergeRuntimeBranch(*graph, *merge, *node, *frame);
    }

    // The classifier takes an ExecNode, the shape is an ExecNode fact. The prepared path reaches
    // the body with the plan's step but not its node records, so it builds the one record the
    // classifier reads; the rows belong to `executePreparedNode`, not to this body.
    camel::runtime::ExecNode fallbackNode;
    fallbackNode.ref        = nodeRef;
    fallbackNode.node       = node;
    fallbackNode.shape      = camel::runtime::inlineShapeOf(*graph, nodeRef);
    const NodeAction action = nodeActionOf(*graph, fallbackNode, plan.step[position]);
    PreparedPolicy
        policy(*this, resolvedPlan, graph, node, nodeRef, position, frame, sf, fallbackNode.shape);
    (void)dispatchNode(action, policy);
    return policy.result;
}

template <typename FlowT>
void TaskflowExecSchedPass::instantiate_graph_instance_generic(
    FlowT &flowLike, GCGraph *runtimeGraph, Frame *frame) {
    GUARD(runtimeGraph != nullptr, "Taskflow graph instantiation requires a runtime graph.");
    auto buildInfo = std::make_shared<RuntimeBuildInfo>(buildRuntimeBuildInfo(runtimeGraph));
    std::vector<tf::Task> taskMap(runtimeGraph->nodeCount());
    std::vector<uint8_t> taskBuilt(runtimeGraph->nodeCount(), 0);
    buildRuntimeNodeTasks(flowLike, runtimeGraph, frame, buildInfo, taskMap, taskBuilt);
    connectRuntimeDependencies(flowLike, runtimeGraph, frame, buildInfo, taskMap, taskBuilt);
}

template <typename FlowT> struct TaskflowExecSchedPass::TaskBuildPolicy {
    TaskflowExecSchedPass &pass;
    FlowT &flowLike;
    GCGraph *graph;
    Frame *frame;
    const std::shared_ptr<const RuntimeBuildInfo> &buildInfo;
    gc_node_ref_t nodeRef;
    uint32_t position;
    camel::execute::OperShape shape = camel::execute::OperShape::None;
    tf::Task task;
    bool hasTask = false;

    TaskBuildPolicy(
        TaskflowExecSchedPass &p, FlowT &flow, GCGraph *g, Frame *f,
        const std::shared_ptr<const RuntimeBuildInfo> &info, gc_node_ref_t ref, uint32_t pos,
        camel::execute::OperShape s)
        : pass(p), flowLike(flow), graph(g), frame(f), buildInfo(info), nodeRef(ref), position(pos),
          shape(s) {}

    NodeOutcome onBind() {
        task = pass.buildShapedTask(
            flowLike,
            graph,
            nodeRef,
            position,
            frame,
            "BIND",
            buildInfo->execPlan);
        hasTask = true;
        return NodeOutcome::Continue;
    }
    NodeOutcome onShaped() {
        task = pass.buildShapedTask(
            flowLike,
            graph,
            nodeRef,
            position,
            frame,
            camel::execute::shapeName(shape),
            buildInfo->execPlan);
        hasTask = true;
        return NodeOutcome::Continue;
    }
    NodeOutcome onCall() {
        task = pass.buildCallTask(flowLike, graph, nodeRef, position, frame, buildInfo->execPlan);
        hasTask = true;
        return NodeOutcome::Continue;
    }
    NodeOutcome onFunc() {
        task = pass.buildFuncTask(flowLike, graph, nodeRef, position, frame, buildInfo->execPlan);
        hasTask = true;
        return NodeOutcome::Continue;
    }
    NodeOutcome onOper() {
        task = pass.buildOperTask(flowLike, graph, nodeRef, position, frame, buildInfo->execPlan);
        hasTask = true;
        return NodeOutcome::Continue;
    }
    NodeOutcome onValue() {
        task = pass.buildValueTask(
            flowLike,
            graph,
            nodeRef,
            frame,
            camel::runtime::kindFactsOf(requireNode(graph, nodeRef)->kind).displayName);
        hasTask = true;
        return NodeOutcome::Continue;
    }
    NodeOutcome onGate() {
        GCGraph *gateGraph          = graph;
        const gc_node_ref_t gateRef = nodeRef;
        Frame *gateFrame            = frame;
        task                        = flowLike
                                          .emplace([gateGraph, gateRef, gateFrame]() {
                       const auto *node = requireNode(gateGraph, gateRef);
                       const slot_t value =
                           readForwardedRuntimeValue(gateGraph, gateRef, gateFrame);
                       if (node->dataIndex != 0) {
                           gateFrame->set(node->dataIndex, value);
                       }
                                          })
                                          .name("GATE");
        hasTask                     = true;
        return NodeOutcome::Continue;
    }
    // Branch positions belong to the PICK region, repetitions and joins to their plan events, and
    // an unsupported action to no task at all; none of them is a task of this flow.
    NodeOutcome onBranchHead() { return NodeOutcome::Continue; }
    NodeOutcome onBranchMerge() { return NodeOutcome::Continue; }
    NodeOutcome onLoop() { return NodeOutcome::Continue; }
    NodeOutcome onEach() { return NodeOutcome::Continue; }
    NodeOutcome onJoin() { return NodeOutcome::Continue; }
    NodeOutcome onUnsupported() { return NodeOutcome::Continue; }
};

template <typename FlowT>
void TaskflowExecSchedPass::buildRuntimeNodeTasks(
    FlowT &flowLike, GCGraph *graph, Frame *frame,
    const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
    std::vector<uint8_t> &taskBuilt) {
    const auto &topo = buildInfo->execPlan->topo;
    for (size_t position = 0; position < topo.size(); ++position) {
        const gc_node_ref_t nodeRef = topo[position];
        const uint32_t nodePosition = static_cast<uint32_t>(position);
        const auto *node = requireNode(graph, nodeRef);
        // A PICK is a task-graph region, not a task of its own: the region builder makes its
        // selector PICK and JOIN joiner and the arms' sub-graph. The node actions below therefore
        // see no branch head or merge.
        if (node->kind == GCNodeKind::Pick) {
            buildRuntimeBranchJoinRegion(
                flowLike,
                graph,
                frame,
                buildInfo,
                taskMap,
                taskBuilt,
                nodeRef);
            continue;
        }
        // An arm body is built by its region; it is not a task of this flow.
        if (nodeRef < buildInfo->skipNodes.size() && buildInfo->skipNodes[nodeRef] != 0) {
            continue;
        }

        camel::runtime::ExecNode fallbackNode;
        fallbackNode.ref   = nodeRef;
        fallbackNode.node  = node;
        fallbackNode.shape = camel::runtime::inlineShapeOf(*graph, nodeRef);
        const NodeAction action =
            nodeActionOf(*graph, fallbackNode, buildInfo->execPlan->step[nodePosition]);
        TaskBuildPolicy<FlowT> policy(
            *this,
            flowLike,
            graph,
            frame,
            buildInfo,
            nodeRef,
            nodePosition,
            fallbackNode.shape);
        (void)dispatchNode(action, policy);
        if (!policy.hasTask) {
            continue;
        }
        taskMap[nodeRef]   = policy.task;
        taskBuilt[nodeRef] = 1;
    }
}

template <typename FlowT>
void TaskflowExecSchedPass::connectRuntimeDependencies(
    FlowT &flowLike, GCGraph *graph, Frame *frame,
    const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
    std::vector<uint8_t> &taskBuilt) {
    (void)flowLike;
    (void)frame;
    auto addEdge = [&](gc_node_ref_t inputRef, tf::Task task) {
        if (inputRef >= taskBuilt.size() || taskBuilt[inputRef] == 0) {
            return;
        }
        if (inputRef < buildInfo->skipNodes.size() && buildInfo->skipNodes[inputRef] != 0 &&
            camel::execute::runtimeBranchOf(*buildInfo->execPlan, inputRef) == nullptr) {
            return;
        }
        taskMap[inputRef].precede(task);
    };
    for (gc_node_ref_t nodeRef : buildInfo->execPlan->topo) {
        const auto *node = requireNode(graph, nodeRef);
        if (node->kind == GCNodeKind::Pick) {
            continue;
        }
        if (nodeRef < taskBuilt.size() && taskBuilt[nodeRef] == 0) {
            continue;
        }
        if (nodeRef < buildInfo->skipNodes.size() && buildInfo->skipNodes[nodeRef] != 0) {
            continue;
        }
        // The whole precedence of the node, from the one function that says what it is
        // (camel::execute::executionPredecessorsOf): its control inputs, its data ports, the
        // statement a sync edge writes before it, and its order predecessors. An order edge is a
        // precedence between two tasks that both run; a predecessor that has no task of its own is
        // skipped by addEdge, so the order never creates work.
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(*graph, nodeRef)) {
            addEdge(predecessor.node, taskMap[nodeRef]);
        }
    }
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildValueTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, const char *label) {
    (void)graph;
    (void)nodeRef;
    (void)frame;
    return flowLike.emplace([]() {}).name(label);
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildShapedTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame,
    const char *operatorName, std::shared_ptr<const camel::runtime::ExecPlan> execPlan) {
    return flowLike
        .emplace([this, graph, nodeRef, position, frame, execPlan]() {
            (void)executeLinearNode(
                graph,
                nodeRef,
                position,
                frame,
                nullptr,
                nullptr,
                execPlan.get());
        })
        .name(operatorName);
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildFuncTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame,
    std::shared_ptr<const camel::runtime::ExecPlan> execPlan) {
    return flowLike
        .emplace([this, graph, nodeRef, position, frame, execPlan]() {
            (void)executeLinearNode(
                graph,
                nodeRef,
                position,
                frame,
                nullptr,
                nullptr,
                execPlan.get());
        })
        .name("FUNC");
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildCallTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame,
    std::shared_ptr<const camel::runtime::ExecPlan> execPlan) {
    return flowLike
        .emplace([this, graph, nodeRef, position, frame, execPlan]() {
            (void)executeLinearNode(
                graph,
                nodeRef,
                position,
                frame,
                nullptr,
                nullptr,
                execPlan.get());
        })
        .name("CALL");
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildOperTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, uint32_t position, Frame *frame,
    std::shared_ptr<const camel::runtime::ExecPlan> execPlan) {
    return flowLike
        .emplace([this, graph, nodeRef, position, frame, execPlan]() {
            (void)executeLinearNode(
                graph,
                nodeRef,
                position,
                frame,
                nullptr,
                nullptr,
                execPlan.get());
        })
        .name("OPER");
}

template <typename FlowT>
void TaskflowExecSchedPass::buildRuntimeBranchJoinRegion(
    FlowT &flowLike, GCGraph *runtimeGraph, Frame *frame,
    const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
    std::vector<uint8_t> &taskBuilt, gc_node_ref_t pickRuntimeIndex) {
    GUARD(runtimeGraph != nullptr, "Taskflow PICK region requires a runtime graph.");
    GUARD(pickRuntimeIndex < buildInfo->branchArms.size(), "Taskflow PICK ref is out of range.");
    const auto &arms = buildInfo->branchArms[pickRuntimeIndex];
    GUARD(!arms.empty(), "Taskflow PICK region has no branch arms.");
    const gc_node_ref_t joinRef = arms.front().joinIndex;
    GUARD(joinRef != kInvalidNodeRef, "Taskflow PICK region has no merge.");

    auto selector =
        flowLike
            .emplace([this, runtimeGraph, pickRuntimeIndex, frame, buildInfo](tf::Subflow &sf) {
                const auto pickSlot =
                    camel::execute::runtimeBranchOf(*buildInfo->execPlan, pickRuntimeIndex)
                        ->choiceSlot;
                const size_t jumpIdx =
                    camel::execute::selectRuntimeBranchArm(runtimeGraph, pickRuntimeIndex, frame);
                frame->set(pickSlot, static_cast<Int32>(jumpIdx));
                (void)executePreparedBranchArm(
                    runtimeGraph,
                    pickRuntimeIndex,
                    jumpIdx,
                    frame,
                    sf,
                    nullptr,
                    buildInfo->execPlan.get());
            })
            .name("PICK");

    const auto *joinBranch =
        camel::execute::runtimeBranchOf(*buildInfo->execPlan, pickRuntimeIndex);
    const uint32_t joinPosition =
        joinBranch != nullptr ? joinBranch->merge : camel::runtime::ExecPlan::kNotInPlan;
    auto joiner = flowLike
                      .emplace([this, runtimeGraph, joinRef, joinPosition, frame, buildInfo](
                                   tf::Subflow &sf) {
                          (void)executePreparedNode(
                              runtimeGraph,
                              joinRef,
                              joinPosition,
                              frame,
                              sf,
                              buildInfo.get(),
                              buildInfo->execPlan.get());
                      })
                      .name("JOIN");

    auto precedeFromInputs = [&](std::span<const gc_node_ref_t> inputs, tf::Task task) {
        for (gc_node_ref_t inputRef : inputs) {
            if (inputRef < buildInfo->skipNodes.size() && buildInfo->skipNodes[inputRef] != 0 &&
                camel::execute::runtimeBranchOf(*buildInfo->execPlan, inputRef) == nullptr) {
                continue;
            }
            if (inputRef < taskBuilt.size() && taskBuilt[inputRef] != 0) {
                taskMap[inputRef].precede(task);
            }
        }
    };

    // The PICK waits for what every node waits for, from the one function that says what that
    // is (camel::execute::executionPredecessorsOf): the condition it reads, its control inputs,
    // and the statement written before the branch (docs/design/effects/edges.cn.md 1.5), the
    // order edge among them.
    std::vector<gc_node_ref_t> pickPredecessors;
    for (const ExecutionPredecessor &predecessor :
         camel::execute::executionPredecessorsOf(*runtimeGraph, pickRuntimeIndex)) {
        pickPredecessors.push_back(predecessor.node);
    }
    precedeFromInputs(pickPredecessors, selector);

    selector.precede(joiner);

    // What reads the branch's value waits for the merge; the selector is the branch's own head.
    taskMap[pickRuntimeIndex]   = joiner;
    taskBuilt[pickRuntimeIndex] = 1;
}

// ---------------------------------------------------------------------------------------------
// The fault-isolation node
// ---------------------------------------------------------------------------------------------

template void TaskflowExecSchedPass::instantiate_graph_instance_generic<tf::Taskflow>(
    tf::Taskflow &flowLike, GCGraph *runtimeGraph, Frame *frame);

/// `std::prl`: the execution of `std::nvm` on a task graph, with the parameters the scheduler
/// declares in stdlib/std.cml.
CAMEL_PASS_KERNEL(
    taskflowKernel, "std:prl",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        TaskflowOptions options;
        options.linear         = args.getBool("linear");
        options.fanOutAll      = args.getBool("fanout_all");
        options.diag           = args.getBool("diag");
        options.segments       = args.getBool("segments");
        options.bytecode       = args.getBool("bytecode");
        options.gcStats        = static_cast<int>(args.getInt("gc_stats"));
        options.gcStress       = args.getBool("gc_stress");
        options.blockingLeaves = args.getBool("blocking_leaves");
        options.stats          = args.getBool("stats");
        options.waitStats      = args.getBool("wait_stats");
        options.planPrint      = args.getBool("plan_print");
        auto pass              = std::make_unique<TaskflowExecSchedPass>(ctx);
        pass->setOptions(options);
        pass->setVirtualClock(args.getString("clock") == "virtual");
        return pass;
    });
