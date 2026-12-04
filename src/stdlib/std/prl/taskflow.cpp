// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "taskflow.h"
#include "camel/execute/function_call.h"
#include "camel/execute/loop_frame.h"
#include "handoff.h"

#include "camel/core/effect_trace.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm/blocking.h"
#include "camel/core/mm/native_kernel.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/execute/atomic_locks.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/pass/registration.h"
#include "camel/execute/shaped_operators.h"
#include "camel/profile/operators.h"
#include "camel/profile/profile.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/log.h"
#include "graph/graph_view.h"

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

using camel::execute::ExecutionPredecessor;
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

struct TaskflowHigherOrderCallSite {
    GCGraph *runtimeGraph = nullptr;
    Tuple *closure        = nullptr;
};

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

/// What a FUNC node hands on: the callee's result alone, unless the callee writes captured
/// variables, and then the tuple of the result and the new version of each of them, in the
/// callee's capture order. The versions are the call's With inputs, which the caller passes after
/// the callee's declared `with` arguments; which captures those are is `GCFuncRef::reserved`.
inline slot_t funcValueOf(
    const GCGraph *graph, gc_node_ref_t nodeRef, const GCNode *node, GCGraph *calleeGraph,
    Frame *callerFrame, slot_t result) {
    if (node == nullptr || node->dataIndex == 0) {
        return result;
    }
    const uint32_t written = funcWriteMaskOf(*graph, nodeRef);
    if (written == 0) {
        return result;
    }
    std::vector<slot_t> withValues;
    const auto withInputs = graph->withInputsOf(nodeRef);
    withValues.reserve(withInputs.size());
    for (gc_node_ref_t input : withInputs) {
        withValues.push_back(callerFrame->get<slot_t>(dataIndexOf(graph, input)));
    }
    return camel::execute::runtimeFuncValue(
        node->dataType(),
        calleeGraph,
        written,
        withValues,
        result);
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
// array, the function value or a scratch array by address: it reads them, inside its region,
// from where the collector updates them (the frame of the operator's node, a root handle).
inline Array *arrayAt(Frame *frame, runtime_data_idx_t idx) { return frame->get<Array *>(idx); }
inline Tuple *closureAt(Frame *frame, runtime_data_idx_t idx) {
    Function *func = frame->get<Function *>(idx);
    return func ? func->tuple() : nullptr;
}

TaskflowHigherOrderCallSite
makeHigherOrderCallSite(camel::execute::RunPrograms &programs, Function *func) {
    auto *runtimeGraph = func ? programs.graphOf(func) : nullptr;
    GUARD(runtimeGraph != nullptr, "Taskflow higher-order call requires a runtime graph target.");
    return {
        .runtimeGraph = runtimeGraph,
        .closure      = func ? func->tuple() : nullptr,
    };
}

} // namespace

TaskflowExecSchedPass::RuntimeBuildInfo
TaskflowExecSchedPass::buildRuntimeBuildInfo(GCGraph *graph) {
    GUARD(graph != nullptr, "Taskflow build info requires a runtime graph.");

    RuntimeBuildInfo info;
    info.skipNodes.resize(graph->nodeCount(), 0);
    info.branchArms.resize(graph->nodeCount());

    for (gc_node_ref_t nodeRef : graph->execPlan().topo) {
        const auto *node = requireNode(graph, nodeRef);
        if (node->kind != GCNodeKind::Brch) {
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

// The fork level a task continues at: how many forked scopes the activation it runs is below. While
// the object lives the running thread counts from `level`; afterwards it has what it had (a worker
// that picked the task up runs other scopes next, and each of them is at the level its own caller
// reached, not at this one).
struct InheritedForkLevel {
    InheritedForkLevel(TaskflowGcGate::ThreadState &thread, uint32_t level)
        : thread_(thread), saved_(thread.forkLevel) {
        thread.forkLevel = level;
    }
    ~InheritedForkLevel() { thread_.forkLevel = saved_; }
    TaskflowGcGate::ThreadState &thread_;
    uint32_t saved_;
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
        "heap_major={} heap_requested={} heap_deferred={} heap_elder_overflow={} rss_mb={}\n",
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
        heap.elderOverflowAllocations,
        residentMegabytes());
}

namespace {

// Something that is not region work runs outside every GC region (C24, MG/R5/BE/6): a wait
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
    // what it is: the heap is not being collected while it lasts (C24, MG/R5/BE/6).
    constexpr uint64_t kEscalateAfterGiveUps = 3;
    static std::atomic<int64_t> backoffNs{kFirstBackoffNs};

    stats_.pendingPolls.fetch_add(1, std::memory_order_relaxed);
    // The pacing below is for a production run: it keeps the collector at a third of the run
    // however often the workers poll. A run whose work *is* the collections -- an arm under
    // collection stress, where the stress asked for a collection at every safepoint -- asks for
    // them unpaced (`std::prl gc_stress=true`), because pacing them skipped 3,525 of the 3,532
    // polls of the `_prl` arms of test/plans/feat/mm/gc_collections.plan.toml and left them with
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
                return heap.minorCollections + heap.majorCollections;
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
                // Built-in operators have an empty protocol (":op/add_l"); the marked ones
                // (":mark/...") are the higher-order ones.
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

bool TaskflowExecSchedPass::takeTaskGraphBudget() {
    uint64_t left = taskGraphBudget_.load(std::memory_order_relaxed);
    while (left != 0) {
        if (taskGraphBudget_.compare_exchange_weak(left, left - 1, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

uint64_t TaskflowExecSchedPass::nextPlanEpoch() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

void TaskflowExecSchedPass::dropFreedGraphs() {
    // Under the plans' lock, so a thread that meets the notice while another drops what it names
    // waits for the drop instead of reading a plan that is about to go.
    std::unique_lock lock(plansMutex_);
    const std::vector<const GCGraph *> freed = freedGraphs_->take();
    if (!freed.empty()) {
        for (const GCGraph *graph : freed) {
            plans_.erase(const_cast<GCGraph *>(graph));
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

TaskflowExecSchedPass::LinearAction TaskflowExecSchedPass::linearActionOf(
    GCGraph *graph, gc_node_ref_t ref, camel::runtime::ExecStep step) {
    const auto *node = requireNode(graph, ref);
    switch (node->kind) {
    case GCNodeKind::Func:
    case GCNodeKind::Call:
        return LinearAction::Call;
    case GCNodeKind::Data:
    case GCNodeKind::Port:
    case GCNodeKind::Loop:
    case GCNodeKind::Each:
        return LinearAction::Skip;
    case GCNodeKind::Brch:
        // The head chooses the arm; the merge is an ordinary node that takes the arm's value.
        return step == camel::runtime::ExecStep::BranchHead ? LinearAction::Brch
                                                            : LinearAction::LinearNode;
    case GCNodeKind::Oper: {
        const auto &table              = OperatorTable::instance();
        const camel::core::OperId oper = graph->nodeBodyAs<GCOperBody>(ref)->oper;
        if (table.isMarked(oper)) {
            return LinearAction::MarkedOper;
        }
        if (table.callsGraphs(oper)) {
            return LinearAction::CallsGraphsOper;
        }
        return LinearAction::LinearOper;
    }
    default:
        return LinearAction::LinearNode;
    }
}

std::unique_ptr<TaskflowExecSchedPass::GraphPlan>
TaskflowExecSchedPass::buildGraphPlan(GCGraph *graph) {
    auto plan      = std::make_unique<GraphPlan>();
    plan->graph    = graph;
    plan->execPlan = camel::runtime::execPlanOf(*graph);
    plan->shared   = plan->execPlan.get();
    plan->topo     = plan->shared->topo;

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
    }

    // What the walk does at each node of the linear order, and -- for an operator whose function is
    // a plain pointer -- everything its call needs. Both are facts of this graph version, so they
    // are read once here: an `each` round used to look them up again in every round (see
    // runNodesInRange). The `opers` table above is filled by this loop, so the steps that copy
    // from it come after it.
    plan->linearSteps.resize(plan->topo.size());
    for (size_t i = 0; i < plan->topo.size(); ++i) {
        const gc_node_ref_t ref   = plan->topo[i];
        LinearStep &step          = plan->linearSteps[i];
        const LinearAction action = linearActionOf(graph, ref, plan->shared->step[i]);
        step.action               = static_cast<uint8_t>(action);
        if (action != LinearAction::LinearOper && action != LinearAction::CallsGraphsOper &&
            action != LinearAction::MarkedOper) {
            continue;
        }
        const size_t position = ref < plan->shared->topoIndexByRef.size()
                                    ? plan->shared->topoIndexByRef[ref]
                                    : camel::runtime::ExecPlan::kNotInPlan;
        step.resultSlot       = static_cast<uint32_t>(dataIndexOf(graph, ref));
        step.resultType       = graph->node(ref)->dataType();
        step.attrs            = graph->nodeAttrs(ref);
        step.oper             = graph->nodeBodyAs<GCOperBody>(ref)->oper;
        // A row at this position is a counted handle's hold or give-back (exec_plan.cpp,
        // applyRefEntriesAtPosition). Most positions have none, and a call with none is not one:
        // the table is the one `applyRefEntriesForNode` would walk, so skipping the call when it is
        // empty skips nothing that would have run.
        step.hasRows = !plan->shared->refActionsAt(position).empty();
        if (ref < plan->opers.size() && plan->opers[ref].prepared) {
            step.withBegin = plan->opers[ref].withBegin;
            step.normBegin = plan->opers[ref].normBegin;
            step.end       = plan->opers[ref].end;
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
        const gc_node_ref_t brch =
            scope.parentItem < parent.items.size() &&
                    parent.items[scope.parentItem].branch < plan.branches.size()
                ? plan.branches[parent.items[scope.parentItem].branch].brch
                : kInvalidNodeRef;
        std::cerr << std::format(
            "[taskflow] segments '{}' segment {} (arm of #{}): {} item(s), {} chain(s), {}, after "
            "segment {} item {}\n",
            name,
            s,
            brch,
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

void TaskflowExecSchedPass::buildStructuredPlan(GraphPlan &plan) {
    auto *graph            = plan.graph;
    const auto &topo       = plan.topo;
    const size_t blocks    = graph->nodeCount();
    constexpr uint32_t kNo = std::numeric_limits<uint32_t>::max();

    // The rounds of a loop run in the frame, in the order of the plan: a graph with one is
    // evaluated node by node (and, when it is serial, as bytecode).
    if (!plan.shared->loops.empty()) {
        throw PlanMismatch{"it has a loop"};
    }
    // An atomic block takes its locks around the nodes of its region, which one activation runs on
    // one thread: the node-by-node evaluator does that (runLinearBody), the scopes do not.
    if (graphHasAtomicRegion(graph)) {
        throw PlanMismatch{"it has an atomic block"};
    }
    std::vector<uint32_t> pos(blocks, kNo);
    for (size_t i = 0; i < topo.size(); ++i) {
        if (topo[i] >= blocks) {
            throw PlanMismatch{"a node ref lies outside the node table"};
        }
        pos[topo[i]] = static_cast<uint32_t>(i);
    }
    const uint32_t anchorPos = plan.anchorOk && plan.lastNode < blocks ? pos[plan.lastNode] : kNo;

    const auto isElided = [](GCNodeKind kind) {
        return kind == GCNodeKind::Data || kind == GCNodeKind::Port;
    };

    // Where each executable node lives: its scope and its item there. BRCH and its merge map to the
    // item of their region.
    struct Loc {
        int32_t scope = -1;
        uint32_t item = 0;
    };
    std::vector<Loc> loc(blocks);

    const auto newScope = [&](int32_t parent, uint32_t parentItem) {
        auto scope         = std::make_unique<PlanScope>();
        scope->parentScope = parent;
        scope->parentItem  = parentItem;
        scope->depth       = parent < 0 ? 0 : plan.scopes[static_cast<size_t>(parent)]->depth + 1;
        plan.scopes.push_back(std::move(scope));
        return static_cast<int32_t>(plan.scopes.size() - 1);
    };
    const auto place = [&](gc_node_ref_t ref, int32_t scope, uint32_t item) {
        if (loc[ref].scope >= 0) {
            throw PlanMismatch{"a node belongs to two branch arms"};
        }
        loc[ref] = Loc{scope, item};
    };

    // The scope tree, read off the linear order exactly as the node-by-node evaluator walks
    // it: an arm is the range from its entry to its tail, the merge follows the arms, and what
    // lies between a BRCH and its merge outside every arm range never runs.
    std::function<void(int32_t, size_t, size_t)> parse = [&](int32_t scopeIdx,
                                                             size_t lo,
                                                             size_t hi) {
        for (size_t i = lo; i < hi;) {
            const gc_node_ref_t ref = topo[i];
            const auto *node        = requireNode(graph, ref);
            if (isElided(node->kind)) {
                ++i;
                continue;
            }
            PlanItem item;
            item.node          = ref;
            auto &items        = plan.scopes[static_cast<size_t>(scopeIdx)]->items;
            const auto itemIdx = static_cast<uint32_t>(items.size());

            if (graph->execPlan().step[i] == camel::runtime::ExecStep::BranchMerge) {
                throw PlanMismatch{"the merge of a branch is reached outside its branch region"};
            }
            if (node->kind == GCNodeKind::Brch) {
                const camel::runtime::ExecBranch *branch =
                    camel::execute::runtimeBranchOf(*graph, ref);
                const gc_node_ref_t join = branch ? branch->value : kInvalidNodeRef;
                if (join >= blocks || pos[join] == kNo) {
                    throw PlanMismatch{"a BRCH has no reachable merge"};
                }
                const size_t joinPos = pos[join];
                if (joinPos <= i || joinPos >= hi) {
                    throw PlanMismatch{"a merge lies outside the range of its BRCH"};
                }
                const auto branchIdx = static_cast<uint32_t>(plan.branches.size());
                plan.branches.push_back(PlanBranch{.brch = ref, .join = join, .armScopes = {}});
                item.kind      = ItemKind::Branch;
                item.branch    = branchIdx;
                item.afterTail = plan.anchorOk && join == plan.lastNode;
                items.push_back(item);
                place(ref, scopeIdx, itemIdx);

                const size_t armCount = graph->armCountOf(ref);
                std::vector<int32_t> armScopes;
                armScopes.reserve(armCount);
                for (size_t arm = 0; arm < armCount; ++arm) {
                    const gc_node_ref_t entry = topo[graph->execPlan().armEntriesOf(*branch)[arm]];
                    if (entry == join) {
                        armScopes.push_back(-1);
                        continue;
                    }
                    const gc_node_ref_t tail = topo[graph->execPlan().armTailsOf(*branch)[arm]];
                    if (entry >= blocks || tail >= blocks || pos[entry] == kNo ||
                        pos[tail] == kNo) {
                        throw PlanMismatch{"a branch arm is not in the linear order"};
                    }
                    const size_t entryPos = pos[entry];
                    const size_t tailPos  = pos[tail];
                    if (!(i < entryPos && entryPos <= tailPos && tailPos < joinPos)) {
                        throw PlanMismatch{
                            "a branch arm is not a range between the head and merge of a BRCH"};
                    }
                    const int32_t armScope = newScope(scopeIdx, itemIdx);
                    parse(armScope, entryPos, tailPos + 1);
                    armScopes.push_back(armScope);
                }
                plan.branches[branchIdx].armScopes = std::move(armScopes);
                i                                  = joinPos + 1;
                continue;
            }

            switch (node->kind) {
            case GCNodeKind::Func:
                item.kind     = ItemKind::Call;
                item.tailCall = plan.isTailCall(ref);
                break;
            case GCNodeKind::Call:
                item.kind = ItemKind::Call;
                break;
            case GCNodeKind::Oper: {
                const auto *body  = graph->nodeBodyAs<GCOperBody>(ref);
                const auto &table = OperatorTable::instance();
                item.kind         = table.isMarked(body->oper)      ? ItemKind::Mark
                                    : table.callsGraphs(body->oper) ? ItemKind::NativeCall
                                                                    : ItemKind::Leaf;
                item.leaveAfter   = !table.isBuiltin(body->oper);
                break;
            }
            default:
                item.kind = ItemKind::Leaf;
                break;
            }
            item.afterTail = anchorPos != kNo && i > anchorPos;
            items.push_back(item);
            place(ref, scopeIdx, itemIdx);
            ++i;
        }
    };
    (void)newScope(-1, 0);
    parse(0, 0, topo.size());

    // What lies behind a tail call (the GATEs that forward its value, the JOINs of the nested
    // branches it sits in) is skipped once that call has been taken: the frame is refilled for
    // the callee and there is no value to forward or join.
    {
        std::vector<gc_node_ref_t> work(plan.tailCalls.begin(), plan.tailCalls.end());
        std::vector<uint8_t> seen(blocks, 0);
        while (!work.empty()) {
            const gc_node_ref_t ref = work.back();
            work.pop_back();
            for (auto outputs :
                 {graph->normOutputsOf(ref),
                  graph->withOutputsOf(ref),
                  graph->uses().sync(ref)}) {
                for (gc_node_ref_t out : outputs) {
                    if (out >= blocks || seen[out] != 0) {
                        continue;
                    }
                    seen[out] = 1;
                    work.push_back(out);
                    if (loc[out].scope >= 0) {
                        plan.scopes[static_cast<size_t>(loc[out].scope)]
                            ->items[loc[out].item]
                            .afterTail = true;
                    }
                }
            }
        }
    }

    // The executable nodes a node waits for, seen through the nodes that execute nothing.
    std::vector<std::vector<gc_node_ref_t>> waitsFor(blocks);
    std::vector<uint8_t> waitsForDone(blocks, 0);
    std::function<const std::vector<gc_node_ref_t> &(gc_node_ref_t)> collectWaits =
        [&](gc_node_ref_t ref) -> const std::vector<gc_node_ref_t> & {
        if (waitsForDone[ref] != 0) {
            return waitsFor[ref];
        }
        waitsForDone[ref] = 1;
        std::vector<gc_node_ref_t> out;
        const auto addWait = [&](gc_node_ref_t input) {
            if (input >= blocks) {
                return;
            }
            if (loc[input].scope >= 0) {
                out.push_back(input);
            } else if (graph->node(input) != nullptr) {
                // A node that executes nothing: one of the elided kinds, or a node in the
                // range of a branch that no arm covers. The second kind matters: an arm
                // reads a value of the enclosing scope through a GATE placed there (the
                // GATE never runs; its reader resolves the forwarded value), so the
                // reader waits for whatever the GATE waits for.
                const auto &inner = collectWaits(input);
                out.insert(out.end(), inner.begin(), inner.end());
            }
        };
        // What the node waits for is read from the one function that says it
        // (camel::execute::executionPredecessorsOf), every kind of edge included: the order edge
        // orders two nodes that both run, and a plan that ignored it would run them at once.
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(*graph, ref)) {
            addWait(predecessor.node);
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        waitsFor[ref] = std::move(out);
        return waitsFor[ref];
    };

    // The halves of a divide-and-conquer recursion are siblings whose values do not feed each
    // other, and a graph with no heavy body is otherwise light: the language says such halves
    // run concurrently (design 3.6, the `reduce` tree), so two self calls of this graph that
    // feed neither each other and receive a piece of a value are worth a task each. Granularity
    // above that split is the depth ceiling's business, not this test's: a recursion with one
    // call, or a chain where one call feeds the next, still feeds the other call and stays light,
    // and so does a recursion that passes scalars (`fib`), whose per-call work does not shrink
    // with anything.
    //
    // "Feed" means a value or a control input. The statement order (`Sync`) and an edge that only
    // orders (`Order`) say which of two items runs first, not which reads whose result: the two
    // calls of `let lhs = ... ; let rhs = ...` are halves even though the block writes them in
    // sequence, and the order edge between them must not then chain them either.
    std::unordered_map<gc_node_ref_t, std::unordered_set<gc_node_ref_t>> feeds;
    for (gc_node_ref_t ref : topo) {
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(*graph, ref)) {
            if (predecessor.kind == camel::execute::ExecutionPredecessor::Kind::Sync ||
                predecessor.kind == camel::execute::ExecutionPredecessor::Kind::Order) {
                continue;
            }
            feeds[predecessor.node].insert(ref);
        }
    }
    // The pairs of calls this rule split (both directions), so that the order edge between them
    // can be left out of the item graph below.
    std::unordered_set<uint64_t> halvedPairs;
    const auto pairKey = [](gc_node_ref_t from, gc_node_ref_t to) {
        return (static_cast<uint64_t>(from) << 32) | static_cast<uint64_t>(to);
    };
    // A divide hands each half a piece of a value: a `map` or a `reduce` splits its collection, and
    // each half receives a piece of it -- that is what this judgement reads. A recursion whose two
    // calls pass scalars -- `fib` is the canonical one -- offers no such piece and no static size:
    // how much work an activation holds is a function of its argument, which only the run knows. Its
    // granularity is therefore not decided here; it is decided while the run happens, by an idle
    // worker and the split's depth ceiling (handoff.cpp, `takeCallForFork`), and below that ceiling
    // the recursion runs in order. One task per call is never made, which is what
    // docs/design-principles.cn.md 231 asks for.
    const auto takesAPiece = [&](gc_node_ref_t callRef) {
        for (const camel::execute::ExecutionPredecessor &predecessor :
             camel::execute::executionPredecessorsOf(*graph, callRef)) {
            if (predecessor.kind != camel::execute::ExecutionPredecessor::Kind::Data) {
                continue;
            }
            if (predecessor.node >= graph->nodeCount()) {
                continue;
            }
            const camel::graph::NodeRef piece = predecessor.node;
            if (graph->view().kindOf(piece) != camel::graph::NodeKind::Oper ||
                !graph->view().isOperRecord(piece)) {
                continue;
            }
            const camel::core::OperId oper = graph->view().operatorOf(piece);
            // The core's slice node, asked as the fact it is: a call that receives a slice of a
            // value receives a piece of it, and the piece is what makes a divide worth two tasks
            // (see above). Which form the operator is, is stated where it is registered.
            if (OperatorTable::instance().subscriptFormOf(oper) ==
                camel::ops::SubscriptForm::Slice) {
                return true;
            }
        }
        return false;
    };
    std::vector<std::vector<uint8_t>> selfCallSplit(plan.scopes.size());
    for (size_t s = 0; s < plan.scopes.size(); ++s) {
        const PlanScope &scope = *plan.scopes[s];
        const size_t n         = scope.items.size();
        selfCallSplit[s].assign(n, 0);
        std::vector<uint32_t> selfCalls;
        for (size_t i = 0; i < n; ++i) {
            const PlanItem &item = scope.items[i];
            if (item.kind != ItemKind::Call) {
                continue;
            }
            if (requireNode(graph, item.node)->kind != GCNodeKind::Func) {
                continue; // an indirect call is worth a task whether or not it recurses
            }
            if (programs_.of(graph).calleeOf(*graph, item.node) == graph) {
                selfCalls.push_back(static_cast<uint32_t>(i));
            }
        }
        if (selfCalls.size() < 2) {
            continue;
        }
        // Which self calls feed which: two that feed neither way are halves that can run at the
        // same time.
        std::unordered_set<gc_node_ref_t> reached;
        std::vector<gc_node_ref_t> stack;
        for (const uint32_t from : selfCalls) {
            reached.clear();
            const gc_node_ref_t fromNode = scope.items[from].node;
            reached.insert(fromNode);
            stack.assign(1, fromNode);
            while (!stack.empty()) {
                const gc_node_ref_t at = stack.back();
                stack.pop_back();
                if (auto it = feeds.find(at); it != feeds.end()) {
                    for (const gc_node_ref_t next : it->second) {
                        if (reached.insert(next).second) {
                            stack.push_back(next);
                        }
                    }
                }
            }
            for (const uint32_t other : selfCalls) {
                if (other == from) {
                    continue;
                }
                const gc_node_ref_t otherNode = scope.items[other].node;
                if (reached.contains(otherNode)) {
                    continue;
                }
                if (!takesAPiece(fromNode) || !takesAPiece(otherNode)) {
                    continue; // a scalar recursion: nothing is divided, the calls stay inline
                }
                selfCallSplit[s][from]  = 1;
                selfCallSplit[s][other] = 1;
                halvedPairs.insert(pairKey(fromNode, otherNode));
                halvedPairs.insert(pairKey(otherNode, fromNode));
            }
        }
    }

    // Every edge orders two items of the innermost scope that contains both of its ends.
    std::vector<std::vector<std::vector<uint32_t>>> succs(plan.scopes.size());
    for (size_t s = 0; s < plan.scopes.size(); ++s) {
        succs[s].resize(plan.scopes[s]->items.size());
    }
    const auto parentOf = [&](Loc at) {
        const auto &scope = *plan.scopes[static_cast<size_t>(at.scope)];
        return Loc{scope.parentScope, scope.parentItem};
    };
    const auto depthOf = [&](Loc at) { return plan.scopes[static_cast<size_t>(at.scope)]->depth; };
    for (gc_node_ref_t ref : topo) {
        if (loc[ref].scope < 0) {
            continue;
        }
        for (gc_node_ref_t input : collectWaits(ref)) {
            // Two halves of a recursion are independent by value, so the record of the block's
            // statement order between them must not chain them: it says which is written first,
            // not which reads whose result. A value or a control input between them is kept.
            if (halvedPairs.contains(pairKey(input, ref))) {
                bool fed = false;
                if (auto it = feeds.find(input); it != feeds.end()) {
                    fed = it->second.contains(ref);
                }
                if (!fed) {
                    continue;
                }
            }
            Loc from = loc[input];
            Loc to   = loc[ref];
            while (depthOf(from) > depthOf(to)) {
                from = parentOf(from);
            }
            while (depthOf(to) > depthOf(from)) {
                to = parentOf(to);
            }
            while (from.scope != to.scope) {
                from = parentOf(from);
                to   = parentOf(to);
            }
            if (from.item == to.item) {
                continue; // inside one item: BRCH -> arm, arm -> merge, or two arms of one branch
            }
            if (from.item > to.item) {
                throw PlanMismatch{"an edge runs against the linear order"};
            }
            succs[static_cast<size_t>(from.scope)][from.item].push_back(to.item);
        }
    }

    // Granularity (see graphIsHeavy in the header): which items are worth a task. Arm scopes
    // have larger indices than the scope of their branch, so they are decided first.
    //
    // The split budget is the number of divide-and-conquer calls this plan may split off as tasks:
    // two per worker, the same multiple the hand-off already spends on calls in flight
    // (handoff.cpp, `call.openCalls > 2 * workers`). It bounds *tasks in flight*, not the depth of
    // a recursion: the plan is built once per graph, so the count is static and spent in scope
    // order, and a plan that runs out of it falls back to the judgement that was there before
    // (kind, selfCallSplit, graphIsHeavy) with nothing added -- a leaf is never split to fill the
    // budget up.
    size_t splitBudget = 2 * std::max<size_t>(1, executor_.num_workers());
    std::vector<std::vector<uint8_t>> worthTask(plan.scopes.size());
    std::vector<uint8_t> scopeHasWorthyItem(plan.scopes.size(), 0);
    for (size_t s = plan.scopes.size(); s-- > 0;) {
        const PlanScope &scope = *plan.scopes[s];
        worthTask[s].resize(scope.items.size(), 0);
        for (size_t i = 0; i < scope.items.size(); ++i) {
            const PlanItem &item = scope.items[i];
            bool worth           = false;
            switch (item.kind) {
            case ItemKind::Mark:
            case ItemKind::NativeCall:
                worth = true;
                break;
            case ItemKind::Call:
                worth = requireNode(graph, item.node)->kind != GCNodeKind::Func ||
                        selfCallSplit[s][i] != 0 ||
                        graphIsHeavy(programs_.of(graph).calleeOf(*graph, item.node));
                // A divide-and-conquer recursion is light by construction (graphIsHeavy: "a cycle
                // of light graphs stays light"), so the judgement above never splits it, and both
                // halves of every divide run on one thread. A call that received a piece of a
                // value does divide the work (takesAPiece, above), and spending the budget on the
                // first of those is what gives the halves of the first few levels to two workers.
                if (!worth && splitBudget > 0 && takesAPiece(item.node)) {
                    worth = true;
                    --splitBudget;
                }
                break;
            case ItemKind::Branch:
                for (int32_t armScope : plan.branches[item.branch].armScopes) {
                    worth = worth ||
                            (armScope >= 0 && scopeHasWorthyItem[static_cast<size_t>(armScope)]);
                }
                break;
            case ItemKind::Leaf:
                break;
            }
            worthTask[s][i]       = worth ? 1 : 0;
            scopeHasWorthyItem[s] = scopeHasWorthyItem[s] || worth;
        }
    }

    for (size_t s = 0; s < plan.scopes.size(); ++s) {
        PlanScope &scope = *plan.scopes[s];
        auto &next       = succs[s];
        const size_t n   = scope.items.size();
        for (auto &list : next) {
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        }
        // Totally ordered: each item is ordered before the one that follows it.
        scope.sequential = true;
        for (size_t i = 0; i + 1 < n; ++i) {
            if (!std::binary_search(next[i].begin(), next[i].end(), static_cast<uint32_t>(i + 1))) {
                scope.sequential = false;
                break;
            }
        }
        if (scope.sequential) {
            continue;
        }

        // Transitive reduction, so that a chain is recognised as one even when the graph also
        // carries the edges its path implies.
        bool twoUnorderedWorthyItems = n > 4096 || fanOutAll_;
        if (n <= 4096) {
            const size_t words = (n + 63) / 64;
            std::vector<uint64_t> reach(n * words, 0);
            for (size_t i = n; i-- > 0;) {
                uint64_t *mine = reach.data() + i * words;
                std::vector<uint32_t> kept;
                for (uint32_t succ : next[i]) {
                    if ((mine[succ / 64] >> (succ % 64)) & 1U) {
                        continue;
                    }
                    kept.push_back(succ);
                    mine[succ / 64] |= uint64_t{1} << (succ % 64);
                    const uint64_t *theirs = reach.data() + static_cast<size_t>(succ) * words;
                    for (size_t w = 0; w < words; ++w) {
                        mine[w] |= theirs[w];
                    }
                }
                next[i] = std::move(kept);
            }
            // reach[i] now holds everything ordered after item i.
            std::vector<uint32_t> worthy;
            for (size_t i = 0; i < n && !twoUnorderedWorthyItems; ++i) {
                if (worthTask[s][i] == 0) {
                    continue;
                }
                for (uint32_t earlier : worthy) {
                    const uint64_t *after = reach.data() + static_cast<size_t>(earlier) * words;
                    if (((after[i / 64] >> (i % 64)) & 1U) == 0) {
                        twoUnorderedWorthyItems = true;
                        break;
                    }
                }
                worthy.push_back(static_cast<uint32_t>(i));
            }
        }
        if (!twoUnorderedWorthyItems) {
            // Nothing here is worth a task of its own next to another: run inline.
            scope.sequential = true;
            continue;
        }

        std::vector<uint32_t> predCount(n, 0);
        std::vector<uint32_t> onlyPred(n, kNo);
        for (size_t i = 0; i < n; ++i) {
            for (uint32_t succ : next[i]) {
                ++predCount[succ];
                onlyPred[succ] = static_cast<uint32_t>(i);
            }
        }
        std::vector<uint32_t> chainOf(n, kNo);
        for (size_t i = 0; i < n; ++i) {
            if (predCount[i] == 1 && next[onlyPred[i]].size() == 1) {
                chainOf[i] = chainOf[onlyPred[i]];
            } else {
                chainOf[i] = static_cast<uint32_t>(scope.chains.size());
                scope.chains.emplace_back();
            }
            scope.chains[chainOf[i]].push_back(scope.items[i]);
        }
        for (size_t i = 0; i < n; ++i) {
            for (uint32_t succ : next[i]) {
                if (chainOf[i] != chainOf[succ]) {
                    scope.chainEdges.emplace_back(chainOf[i], chainOf[succ]);
                }
            }
        }
        std::sort(scope.chainEdges.begin(), scope.chainEdges.end());
        scope.chainEdges.erase(
            std::unique(scope.chainEdges.begin(), scope.chainEdges.end()),
            scope.chainEdges.end());
    }
}

// ---------------------------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------------------------

const camel::runtime::Program *
TaskflowExecSchedPass::apply(const camel::runtime::Program *program, std::ostream & /*os*/) {
    auto *graph = program->root();
    GUARD(graph != nullptr, "Taskflow requires a non-null runtime root graph.");
    if (camel::profile::enabled()) {
        camel::profile::setBackend("std::prl");
    }
    camel::execute::RunScope runScope(programs_, *context_, program);

    forceLinear_ = options_.linear;
    fanOutAll_   = options_.fanOutAll;
    // The depth a scope splits at, from the shape of the machine and not from a measurement: two
    // leaves per worker, the reading `takeCallForFork` states on the bytecode side, so a recursion
    // that halves its work per level splits until the leaves are about two per worker. One worker
    // splits nothing: a task it has to run itself costs a region and a submission and saves no
    // time. The count is a call-nest level, so the ceiling is a level too: the entry graph's own
    // activation is already below one forked scope (the run starts the root scope from a task).
    {
        const size_t workers = executor_.num_workers();
        uint32_t ceiling     = 0;
        if (workers > 1) {
            ceiling = 2;
            for (size_t lanes = 2; lanes < workers; lanes <<= 1) {
                ++ceiling;
            }
        }
        forkDepthCeiling_ = ceiling;
        // The same reading bounds the total: a few task graphs per worker for the split, plus room
        // for the scopes a program opens one after another. Past it a scope runs inline, so the
        // count of task graphs a run can start is a function of the machine, never of n.
        taskGraphBudget_.store(
            workers > 1 ? static_cast<uint64_t>(workers) * 4 + 16 : 0,
            std::memory_order_relaxed);
    }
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
    // operator can take its thread out of its region for the wait (C24, MG/R5/BE/6). A run that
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
                "[taskflow] bytecode: graphs={} bytecodes={} calls={} interpreters={}\n",
                stats.graphs,
                stats.bytecodes,
                stats.calls,
                stats.interpreters);
            // The granularity rule, as the interpreters saw it: every direct call of a hosted
            // fragment, the ones whose callee reaches itself (whose cost the argument decides),
            // and the ones that had a worker to take them.
            const auto forks = handoff_->forkStats();
            std::cerr << std::format(
                "[taskflow] fork: calls={} unbounded={} idle={} taken={} busy={} workers={}\n",
                forks.calls,
                forks.unbounded,
                forks.idle,
                forks.taken,
                forks.busy,
                forks.workers);
        } else {
            std::cerr << "[taskflow] bytecode: off\n";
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
            result = callGraph(graph, nullptr, region, [](Frame *) {});
        }
        context_->captureProcessExitCode(graph, result);
    } catch (Diagnostic &fault) {
        if (gcStats) {
            TaskflowGcGate::instance().reportStats(std::cerr);
            reportHandoff();
        }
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
        throw;
    }
    if (options_.stats) {
        // How the calls of a hosted fragment were offered, taken and inlined: one line, written
        // only when the run asks for it, so the output of every other run stays as it was. The
        // numbers are a diagnostic and exist only in the profile build
        // (camel/profile/build_mode.h); a Release build says which reading is missing instead of
        // printing three zeros.
        if constexpr (camel::profile::kProfile) {
            uint64_t offered = 0;
            uint64_t taken   = 0;
            if (handoff_) {
                const auto forks = handoff_->forkStats();
                offered          = forks.calls;
                taken            = forks.taken;
            }
            std::cerr << std::format(
                "[prl] offered={} taken={} inlined={}\n",
                offered,
                taken,
                offered - taken);
        } else {
            std::cerr << "[prl] counts not recorded: offered, taken and inlined are kept only by a "
                         "profile build (`npm run profile`), and this build is not one.\n";
        }
    }
    if (gcStats) {
        TaskflowGcGate::instance().reportStats(std::cerr);
        if constexpr (camel::profile::kProfile) {
            const camel::profile::counters::ThreadCounts total = camel::profile::counters::since(
                taskGraphBaseline_,
                camel::profile::counters::totals());
            reportHandoff();
            std::cerr << std::format(
                "[taskflow] run: task_graphs={} workers={}\n",
                total.taskGraphs,
                executor_.num_workers());
            // The count above means nothing on its own: a recursion splits only to a depth the
            // shape of the machine fixes, and the run may start only so many graphs in all. Printed
            // beside it, so 63 against a ceiling of 6 reads as the depth the shape allows rather
            // than as a size that stopped growing.
            std::cerr << std::format(
                "[taskflow] run: fork_ceiling={} task_graph_budget_left={}\n",
                forkDepthCeiling_,
                taskGraphBudget_.load(std::memory_order_relaxed));
            // What each thread did with its time and where it could have waited. Busy is what the
            // work itself recorded (element chunks and hosted calls); what is left of the run is
            // time in the executor's own queue, which this tree does not own and cannot count.
            reportThreads();
        } else {
            // A Release build has the numbers nowhere: saying which diagnosis is missing is what
            // keeps the line from reading as "the run started no task graphs".
            std::cerr
                << "[taskflow] counts not recorded: task_graphs, fork_ceiling and the fork counts "
                   "are kept only by a profile build (`npm run profile`), and this build is not "
                   "one; `gc_stats` printed the allocator's statistics above and nothing else.\n";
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
    std::cerr << std::format(
        "[taskflow] waits: gc_gate={} inline_runs={}\n",
        total.gcGateWaits,
        total.forkInlineRuns);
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
    GCGraph *graph, Frame *frame, TaskflowGcRegion &region, GraphPlan *plan) {
    GUARD(graph != nullptr, "Taskflow evaluation requires a runtime graph.");
    Frame *currFrame = frame;
    if (plan == nullptr) {
        plan = planFor(graph);
    }
    std::atomic<uint32_t> tailNode{kInvalidNodeRef};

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
        ~TailFrames() {
            for (size_t i = 1; i < count; ++i) {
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
            runScope(*plan, *plan->scopes.front(), currFrame, tailNode, region);
        } else {
            runLinearBody(*plan, currFrame, tailNode, region);
        }

        const gc_node_ref_t tailRef = tailNode.load(std::memory_order_acquire);
        if (tailRef == kInvalidNodeRef) {
            break;
        }
        tailNode.store(kInvalidNodeRef, std::memory_order_relaxed);

        // Tail call: the frame protocol of the node-by-node evaluator. A self call refills
        // the frame in place; two graphs calling each other alternate between two frames.
        region.enter();
        auto *callerGraph = plan->graph;
        auto *target      = programs_.of(callerGraph).calleeOf(*callerGraph, tailRef);
        GUARD(target != nullptr, "Taskflow tail FUNC target graph is null.");
        GraphPlan *targetPlan = planFor(target);
        target                = targetPlan->graph;
        Frame *lastFrame      = currFrame;
        if (target == callerGraph) {
            camel::execute::fillFrameForDirectInvoke(lastFrame, currFrame, callerGraph, tailRef);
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
            if (targetPlan->bytecodeEntry != kNoBytecode) {
                // A tail call of a serial graph: the rest of this activation is the callee, and
                // the callee runs as bytecode. Its value is this activation's value. The call
                // replaces the one open for this activation, so the count is the thread's as
                // it stands. (A serial graph tail-calls serial graphs only: nothing comes back
                // here.)
                return handoff_->call(targetPlan->bytecodeEntry, target, region, [&](Frame *dest) {
                    camel::execute::fillFrameForDirectInvoke(lastFrame, dest, callerGraph, tailRef);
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
        camel::execute::fillFrameForDirectInvoke(lastFrame, currFrame, callerGraph, tailRef);
    }

    region.enter();
    return camel::execute::readRuntimeGraphReturn(plan->graph, currFrame);
}

void TaskflowExecSchedPass::runScope(
    GraphPlan &plan, PlanScope &scope, Frame *frame, std::atomic<uint32_t> &tailNode,
    TaskflowGcRegion &region) {
    // A scope splits into task graphs only while its activation is still near the top of the split:
    // deeper than the ceiling a task per level costs more than the level's own work, and a
    // recursion that forked at every level of its own tree would run one task graph per node of it
    // (design principles 3.6 and 9.10: a shape with nothing coarse left to split runs inline, and
    // the same call is one activation on one thread, not a thread of its own). The run's budget is
    // the same rule for the whole program: it is what keeps the count of task graphs a function of
    // the machine rather than of n. `fanout_all` turns the rule off on purpose -- a reading that
    // has to come from the program rather than from the rule -- so it splits at every level as it
    // always did.
    //
    // The budget counts task graphs for the program, not for one activation: a scope a call opened
    // is where the work is, and charging it against the same counter spends the budget on the first
    // level of a recursion, after which every deeper scope runs inline however much work is left to
    // split. So the budget keeps its meaning for the entry graph's own top-level scope (callDepth
    // == kEntryCalls), and a scope a call opened is refused only by the depth ceiling above.
    // takeTaskGraphBudget() decrements a counter, so the short circuit has to reach it only when
    // the scope is not such a call scope.
    const bool nestedCallScope = region.thread().callDepth > camel::execute::kEntryCalls &&
                                 region.thread().forkLevel < forkDepthCeiling_;
    // A scope that came out as one chain has nothing to split: the task graph it would build is a
    // single task, and the run pays a submission and a wait for the chain the calling thread would
    // run itself (`runOnExecutor`'s `run(flow).get()`). That is the same rule as the ceiling below
    // -- a shape with nothing coarse left to split runs inline (design principles 3.6 and 9.10) --
    // and it is what keeps a serial scope inside a parallel run from costing one task graph per
    // activation: `benchmarks/rq1/matrix/c1_monte_carlo.cml` (`streams=1`, `m=40000`) built 40 000
    // of them, one per activation, and its `-t 8` run was 855.9 ms of wait in a 1059.9 ms wall,
    // against 227.0 ms on `-t 1`, where no task graph is built at all.
    //
    // One chain means the planner found no two items to put in parallel here, so this asks for
    // nothing the planner did not already say: `runItems` runs the items in linear order, which is
    // what the single chain is. It is checked before the budget so that a scope nothing is split
    // from does not spend one.
    const bool oneChain = scope.chains.size() <= 1;
    if (oneChain || scope.sequential || nativeStackIsTight(region.thread()) ||
        (!fanOutAll_ && (region.thread().forkLevel >= forkDepthCeiling_ ||
                         (!nestedCallScope && !takeTaskGraphBudget())))) {
        runItems(plan, scope.items, frame, tailNode, region);
        return;
    }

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
                                        InheritedForkLevel forked(
                                            taskRegion.thread(),
                                            self->parentForkLevel);
                                        runItems(
                                            *planPtr,
                                            scopePtr->chains[chain],
                                            self->frame,
                                            *self->tailNode,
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
    instance->parentDepth     = region.thread().callDepth;
    instance->parentForkLevel = region.thread().forkLevel + 1;
    instance->parentDomain    = region.thread().faultDomain;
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
    TaskflowGcRegion &region) {
    // The work one thread does for one chain of a scope: the stretch a scope task is counted by. A
    // chain run inside another stretch (the entry graph's own items, a nested call) counts nothing
    // here.
    const camel::profile::counters::BusyScope busy;
    auto *graph = plan.graph;
    for (const PlanItem &item : items) {
        switch (item.kind) {
        case ItemKind::Leaf: {
            if (item.afterTail && tailNode.load(std::memory_order_acquire) != kInvalidNodeRef) {
                continue;
            }
            region.enter();
            (void)executeLinearNode(graph, item.node, frame, &plan, &region);
            if (item.leaveAfter) {
                // An operator of a module can run for long; do not keep a collector waiting
                // for the next one as well.
                region.leave();
            }
            break;
        }
        case ItemKind::Call:
            if (item.tailCall) {
                tailNode.store(item.node, std::memory_order_release);
                break;
            }
            (void)executeCallNodeWithRows(graph, item.node, frame, region);
            break;
        case ItemKind::NativeCall:
            if (item.afterTail && tailNode.load(std::memory_order_acquire) != kInvalidNodeRef) {
                continue;
            }
            region.leave();
            (void)executePreparedOperator(graph, item.node, frame, &plan);
            break;
        case ItemKind::Mark:
            region.leave();
            (void)executeLinearMarkedOperator(graph, item.node, frame);
            break;
        case ItemKind::Branch: {
            const PlanBranch &branch = plan.branches[item.branch];
            region.safepoint("taskflow branch boundary");
            region.enter();
            const size_t arm = camel::execute::selectRuntimeBranchArm(graph, branch.brch, frame);
            frame->set(
                camel::execute::runtimeBranchOf(*graph, branch.brch)->choiceSlot,
                static_cast<Int32>(arm));
            if (arm >= branch.armScopes.size()) {
                throw std::runtime_error("Taskflow BRCH arm index is out of range.");
            }
            if (const int32_t armScope = branch.armScopes[arm]; armScope >= 0) {
                runScope(
                    plan,
                    *plan.scopes[static_cast<size_t>(armScope)],
                    frame,
                    tailNode,
                    region);
            }
            if (item.afterTail && tailNode.load(std::memory_order_acquire) != kInvalidNodeRef) {
                break; // the arm ended in a tail call: there is no value to join
            }
            region.enter();
            (void)executeLinearNode(graph, branch.join, frame, nullptr, &region);
            break;
        }
        }
    }
}

namespace {

/// The rounds `frame` says the repetition `loop` has: the length of its array, or the difference of
/// the two bounds of its range (taken the way the round loop takes them, so no array of a range is
/// ever built).
size_t eachRoundCount(Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (loop.intervalIterates) {
        const int64_t from = camel::execute::detail::intervalBoundValue(frame, loop.intervalFrom);
        const int64_t to   = camel::execute::detail::intervalBoundValue(frame, loop.intervalTo);
        return to > from
                   ? static_cast<size_t>(static_cast<uint64_t>(to) - static_cast<uint64_t>(from))
                   : size_t{0};
    }
    ::Array *iterated = frame.get<::Array *>(loop.iterableSlot);
    camel::execute::requireFirstDimension(iterated, loop.origin);
    iterated->requireHostElements("each");
    return iterated->size();
}

/// The index of the repetition whose Begin event is at topo index `at`, or SIZE_MAX.
size_t eachStartingAt(const camel::runtime::ExecPlan &plan, size_t at) {
    for (const uint32_t code : plan.loopEventsAt(at)) {
        if (static_cast<camel::runtime::ExecLoopEvent>(code % 3) ==
            camel::runtime::ExecLoopEvent::Begin) {
            return code / 3;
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

void TaskflowExecSchedPass::runLinearBody(
    GraphPlan &plan, Frame *frame, std::atomic<uint32_t> &tailNode, TaskflowGcRegion &region) {
    auto *graph = plan.graph;
    const std::span<const gc_node_ref_t> nodes(plan.topo);

    // Positions of the plan, as in NodeVM; kNoPosition is "not skipping".
    constexpr size_t kNoPosition = SIZE_MAX;
    size_t tillPos               = kNoPosition;
    size_t skipPos               = kNoPosition;
    size_t mergePos              = kNoPosition;
    // Same as NodeVM: the (tail, merge) pairs of the arms that enclose a nested branch.
    std::vector<std::pair<size_t, size_t>> enclosingArms;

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
        auto *handle = camel::core::rtdata::fromSlot<camel::core::rtdata::ForeignResourceObject *>(
            frame->get<slot_t>(dataIndexOf(graph, ref)));
        return handle == nullptr || handle->disposed() ? nullptr : handle->resource();
    };

    const auto &shared   = *plan.shared;
    uint32_t resumedLoop = camel::execute::kNoLoop;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const gc_node_ref_t nodeRef = nodes[i];
        const auto *node            = requireNode(graph, nodeRef);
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
        if (!shared.loops.empty() && !plan.eachInBlocks.empty()) {
            const size_t loopIndex = eachStartingAt(shared, i);
            if (loopIndex != SIZE_MAX && plan.eachInBlocks[loopIndex] != 0 &&
                runEachInBlocks(plan, shared.loops[loopIndex], frame, region)) {
                i = static_cast<size_t>(shared.loops[loopIndex].position) - 1;
                continue;
            }
        }
        // A loop of the graph starts, tests its round, or ends one here (stepLoops).
        if (!shared.loops.empty()) {
            const size_t resume = camel::execute::stepLoops(
                shared,
                i,
                *frame,
                resumedLoop,
                camel::execute::loopRoundSafepoint([&] {
                    // The region is left only when a collector wants the regions empty: leaving and
                    // entering it are sequentially consistent stores, and a round that pays for
                    // them pays for them on every round of a repetition. The poll below finds
                    // nothing to do when nobody is waiting, so the guard moves no wait -- it is the
                    // same one the call and branch safepoints keep (`TaskflowGcRegion::safepoint`).
                    if (region.collectorWanted()) [[unlikely]] {
                        region.leave();
                        region.poll("taskflow loop round");
                        region.enter();
                    }
                }));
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

        if (shared.step[i] == camel::runtime::ExecStep::BranchHead) {
            region.leave();
            region.poll("taskflow branch boundary");
            region.enter();
            const size_t jumpIdx = camel::execute::selectRuntimeBranchArm(graph, nodeRef, frame);
            const camel::runtime::ExecBranch *branch =
                camel::execute::runtimeBranchOf(*graph, nodeRef);
            frame->set(branch->choiceSlot, static_cast<Int32>(jumpIdx));

            GUARD(
                branch != nullptr && jumpIdx < branch->armCount,
                "Taskflow linear BRCH arm index is out of range.");
            // Same arm range as NodeVM: from the arm's first executable node in the linear
            // order (nodes of an inlined arm can precede its recorded head) through its tail.
            if (skipPos != kNoPosition) {
                enclosingArms.emplace_back(skipPos, mergePos);
            }
            mergePos = branch->merge;
            tillPos  = shared.armEntriesOf(*branch)[jumpIdx];
            skipPos  = tillPos == mergePos ? kNoPosition : shared.armTailsOf(*branch)[jumpIdx];
            continue;
        }

        switch (node->kind) {
        case GCNodeKind::Func:
            if (plan.isTailCall(nodeRef)) {
                tailNode.store(nodeRef, std::memory_order_release);
                return;
            }
            (void)executeCallNodeWithRows(graph, nodeRef, frame, region);
            break;
        case GCNodeKind::Call:
            (void)executeCallNodeWithRows(graph, nodeRef, frame, region);
            break;
        case GCNodeKind::Data:
        case GCNodeKind::Port:
            break;
        case GCNodeKind::Loop:
        case GCNodeKind::Each:
            // The rounds ran at the events of the plan; the state is the value.
            break;
        case GCNodeKind::Oper:
            if (OperatorTable::instance().isMarked(graph->nodeBodyAs<GCOperBody>(nodeRef)->oper)) {
                region.leave();
                (void)executeLinearMarkedOperator(graph, nodeRef, frame);
                break;
            }
            if (OperatorTable::instance().callsGraphs(
                    graph->nodeBodyAs<GCOperBody>(nodeRef)->oper)) {
                region.leave();
                (void)executePreparedOperator(graph, nodeRef, frame, &plan);
                break;
            }
            region.enter();
            (void)executeLinearNode(graph, nodeRef, frame, &plan, &region);
            region.leave();
            break;
        default:
            region.enter();
            (void)executeLinearNode(graph, nodeRef, frame, &plan, &region);
            break;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// An EACH run in blocks
// ---------------------------------------------------------------------------------------------
//
// An EACH's rounds have no order against each other (exec_plan.h, ExecLoop::Join), so the rounds
// of one repetition may run in several frames at once. The linear walk hands the whole repetition
// here when it reaches the loop's `begin`: the rounds are cut into blocks, a block runs in a frame
// of its own on a task of the pool, and the join the node carries decides what the rounds' results
// become.
//
//   Position  a round writes its result at its own position of the value array the parent started,
//             so the blocks write into that array and no merge and no order remain.
//   Keep      a block appends what its rounds keep to an array of its own (a shared length is the
//             one thing parallel appends cannot have), and the parent appends the blocks' arrays
//             in the order of their rounds.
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

    region.enter();
    // The value starts once, here: positions for `Position`, an empty array for `Keep`, the null
    // slot for the two one-round joins.
    camel::execute::detail::startEachValue(*frame, loop);
    // The repetition is over as far as the walk is concerned: it resumes at the node that ends it,
    // whose End event closes the loop on the stop written here (loopEnd's `round < 0` branch), so
    // the value's leave rule -- the trim of a `Keep`, the give-back of a loop's exit -- runs there
    // as it does after a linear run.
    frame->set(loop.roundSlot, toSlot(int64_t{-1}));
    const size_t rounds = eachRoundCount(*frame, loop);
    if (rounds == 0) {
        return true;
    }

    const bool keep     = loop.join == ExecLoop::Join::Keep;
    const bool oneRound = eachJoinsOneRound(loop.join);

    const size_t workers = std::max<size_t>(1, executor_.num_workers());
    const size_t blocks  = std::min(rounds, std::max<size_t>(1, workers * 4));
    const size_t grain   = (rounds + blocks - 1) / blocks;

    // One block's record: the rounds it ran, what it kept or found, the frame it ran in (which also
    // keeps the array or the box it produced alive until the merge) and its fault, with the round
    // it happened in -- the round, not the block, is the index a fault is reported by.
    struct Block {
        size_t begin    = 0;
        size_t end      = 0;
        size_t round    = 0;
        size_t ran      = 0; // rounds this block started
        Frame *frame    = nullptr;
        ::Array *kept   = nullptr;
        slot_t found    = NullSlot;
        bool foundRound = false;
        size_t foundAt  = 0;
        std::exception_ptr error;
        size_t faultAt = 0;
    };
    std::vector<Block> blockRecords(blocks);
    struct Shared {
        // The two stops of the one-round joins, and they are different stops. `first` stops only at
        // a round: no round above the lowest round that kept a value or faulted starts, and the
        // rounds below it must still run -- one of them may keep a lower value. `fastest` stops the
        // whole repetition: a race has a winner and the rounds not started are abandoned.
        std::atomic<size_t> hitRound{std::numeric_limits<size_t>::max()};
        std::atomic<bool> won{false};
        std::atomic<int64_t> winner{-1};
    } shared;

    const uint32_t parentDepth = region.thread().callDepth;
    const auto parentDomain    = region.thread().faultDomain;

    // Publishes a hit at once: the rounds that have not started must not, and they read this before
    // each round rather than after the block that found it is over.
    const auto publishHit = [&](size_t blockIndex, size_t round) {
        if (loop.join == ExecLoop::Join::Fastest) {
            int64_t expected = -1;
            if (shared.winner.compare_exchange_strong(expected, static_cast<int64_t>(blockIndex))) {
                shared.won.store(true, std::memory_order_release);
            }
            return;
        }
        size_t before = shared.hitRound.load(std::memory_order_relaxed);
        while (round < before && !shared.hitRound.compare_exchange_weak(before, round)) {
        }
    };

    const auto runBlock = [&](size_t b) {
        Block &block = blockRecords[b];
        try {
            Frame *child = framePool_.acquire(graph->frameLayout());
            block.frame  = child;
            // The values the rounds read from outside the repetition: the slots the loop's own
            // nodes read and that no node of the loop writes in the round, copied before the block
            // starts. The static area is the graph's and is shared, not copied.
            //
            // Not the whole dynamic area: a slot of a node inside the loop has no value when a
            // block starts -- nothing has run it -- and copying every slot read it as one. A Debug
            // pool fills a frame with the marker of a slot never written, so that read was the
            // guarantee's error (`camel/core/context/frame.h#Frame::get`, "Accessing uninitialized
            // slot"), and a Release build read whatever the frame held before instead.
            const size_t loopEnd =
                std::min<size_t>(static_cast<size_t>(loop.position) + 1, plan.topo.size());
            const auto loopSlot = [&](size_t i) {
                const auto *node = requireNode(graph, plan.topo[i]);
                return static_cast<camel::runtime::gc_data_idx_t>(node->dataIndex);
            };
            // What the round writes: the condition's and the body's nodes. The loop node's own
            // slot is not one of them -- its value is carried in from before the loop.
            const auto writtenInRound = [&](camel::runtime::gc_data_idx_t slotIdx) {
                for (size_t i = loop.begin; i < loop.position; ++i) {
                    if (loopSlot(i) == slotIdx) {
                        return true;
                    }
                }
                return false;
            };
            const auto slotCount =
                static_cast<camel::runtime::gc_data_idx_t>(child->runtimeDataLayout()->size());
            std::vector<camel::runtime::gc_data_idx_t> carried;
            const auto carryInput = [&](const gc_node_ref_t inputRef) {
                const auto slotIdx = dataIndexOf(graph, inputRef);
                if (slotIdx <= 0 || slotIdx >= slotCount || writtenInRound(slotIdx)) {
                    return;
                }
                if (std::find(carried.begin(), carried.end(), slotIdx) != carried.end()) {
                    return;
                }
                carried.push_back(slotIdx);
                child->set(slotIdx, frame->get<slot_t>(slotIdx));
            };
            for (size_t i = loop.begin; i < loopEnd; ++i) {
                const gc_node_ref_t nodeRef = plan.topo[i];
                for (const gc_node_ref_t inputRef : graph->normInputsOf(nodeRef)) {
                    carryInput(inputRef);
                }
                for (const gc_node_ref_t inputRef : graph->withInputsOf(nodeRef)) {
                    carryInput(inputRef);
                }
            }
            // The repetition's own slot: the value it carries across rounds. No node of the loop
            // reads it as an input -- it is the plan's field (`ExecLoop::stateSlot`), not an edge
            // of the graph -- so a set of slots gathered from the loop nodes' inputs cannot reach
            // it, and this copy looks redundant beside them and is not. A block that starts
            // without it starts with nothing to fill; with this line gone the run does not fail
            // at the fan-out, it fails later in the rounds, on the value this slot should hold.
            TaskflowGcRegion taskRegion;
            InheritedDepth inherited(taskRegion.thread(), parentDepth, parentDomain);
            // The block's own value is made and stored with the region held: the stop-the-world
            // handshake may run between the array being made and its slot being set, and the array
            // is young, so a collection in that window reaches it through no root and leaves a
            // moved pointer in the slot.
            {
                const RegionHeld setupHeld(taskRegion);
                if (loop.stateSlot > 0 && loop.stateSlot < slotCount) {
                    child->set(loop.stateSlot, frame->get<slot_t>(loop.stateSlot));
                }
                if (keep) {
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
            camel::execute::detail::bindEachRound(*child, loop, block.begin, 0, loop.condPortCount);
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
                const bool skipped = camel::execute::loopTest(*child, loop);
                if (fromSlot<int64_t>(child->get<slot_t>(loop.roundSlot)) < 0) {
                    break; // the space ran out: this block had rounds the loop does not have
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
                        }));
                }
                if (!more) {
                    if (oneRound) {
                        const slot_t value = child->get<slot_t>(loop.stateSlot);
                        if (value != NullSlot) {
                            block.found      = value;
                            block.foundRound = true;
                            block.foundAt    = r;
                            publishHit(b, r);
                        }
                    }
                    break; // the one-round joins stop here
                }
            }
            if (keep) {
                block.kept = child->get<::Array *>(loop.stateSlot);
            }
        } catch (...) {
            block.error   = std::current_exception();
            block.faultAt = block.round;
            // A fault is a stop of its own for `first`: no round above the smallest round that
            // faulted starts (design principles 3.6, the rule the element calls already follow).
            if (loop.join == ExecLoop::Join::First) {
                size_t before = shared.hitRound.load(std::memory_order_relaxed);
                while (block.faultAt < before &&
                       !shared.hitRound.compare_exchange_weak(before, block.faultAt)) {
                }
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

    // The smallest fault, and the hit it may be behind: a fault before the lowest keeping round is
    // the result, one after it is not (design principles 3.6 and the `find` rule).
    size_t faultAt = std::numeric_limits<size_t>::max();
    std::exception_ptr fault;
    for (const Block &block : blockRecords) {
        if (block.error && block.faultAt < faultAt) {
            faultAt = block.faultAt;
            fault   = block.error;
        }
    }
    bool haveHit    = false;
    size_t hitAt    = std::numeric_limits<size_t>::max();
    slot_t hitValue = NullSlot;
    if (oneRound) {
        const int64_t winner = shared.winner.load(std::memory_order_acquire);
        if (loop.join == ExecLoop::Join::Fastest && winner >= 0) {
            const Block &block = blockRecords[static_cast<size_t>(winner)];
            haveHit            = block.foundRound;
            hitAt              = block.foundAt;
            hitValue           = block.found;
        } else {
            for (const Block &block : blockRecords) {
                if (block.foundRound && block.foundAt < hitAt) {
                    haveHit  = true;
                    hitAt    = block.foundAt;
                    hitValue = block.found;
                }
            }
        }
    }

    const auto releaseFrames = [&] {
        for (Block &block : blockRecords) {
            if (block.frame != nullptr) {
                framePool_.release(block.frame);
                block.frame = nullptr;
            }
        }
    };

    if (fault && (!haveHit || faultAt < hitAt)) {
        releaseFrames();
        std::rethrow_exception(fault);
    }
    if (haveHit) {
        frame->set(loop.stateSlot, hitValue);
        releaseFrames();
        return true;
    }
    if (keep) {
        auto *arrayType = frame->typeAt<camel::core::type::ArrayType>(loop.stateSlot);
        ::Array *value  = frame->get<::Array *>(loop.stateSlot);
        for (const Block &block : blockRecords) {
            if (block.frame == nullptr) {
                continue;
            }
            // The block's array is read from the block's own frame here, with the region held,
            // not from `block.kept`: a worker takes that pointer outside every region and holds it
            // across the whole flow, so a collection another worker starts meanwhile may move the
            // array before this merge reads it.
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
    releaseFrames();
    return true;
}

slot_t TaskflowExecSchedPass::runLinearOperator(
    const GraphPlan &plan, const LinearStep &step, gc_node_ref_t nodeRef, Frame *frame) {
    auto *graph = plan.graph;
    // The function this node ran as before. Null the first time: then the operator is looked up
    // by its URI and recorded (executePreparedOperator), which is the same call this makes once
    // the pointer is there.
    const operator_t function = plan.resolvedOpers[nodeRef].load(std::memory_order_acquire);
    if (function == nullptr) [[unlikely]] {
        return executePreparedOperator(graph, nodeRef, frame, &plan);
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
            camel::runtime::noteCountedCreationForNode(graph, nodeRef, boxes.sinceBegin());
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
        camel::runtime::applyRefEntriesForNode(
            plan.shared != nullptr ? *plan.shared : graph->execPlan(),
            frame,
            nodeRef,
            result);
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

    // The region is entered and left around each node's work, as it always was: when a node may be
    // collected is part of the scheduler's contract with the collector, not something a hoist
    // changes. What the plan saves here is the looking up, not the entering.
    for (size_t i = from; i < to; ++i) {
        const gc_node_ref_t nodeRef = nodes[i];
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
        // paid a node for.
        const LinearStep &step = steps[i];
        switch (static_cast<LinearAction>(step.action)) {
        case LinearAction::Skip:
            // A data node's value is in its slot already; a repetition inside this one is refused
            // when the plan is built, so the only LOOP node met here is this one's own.
            break;
        case LinearAction::Call:
            (void)executeCallNodeWithRows(graph, nodeRef, frame, region);
            break;
        case LinearAction::MarkedOper:
            region.leave();
            (void)executeLinearMarkedOperator(graph, nodeRef, frame);
            break;
        case LinearAction::CallsGraphsOper:
            region.leave();
            (void)executePreparedOperator(graph, nodeRef, frame, &plan);
            break;
        case LinearAction::LinearOper:
            // Neither marked nor graph-calling: the prepared call is the whole of the work, done
            // with what the plan already knows (runLinearOperator).
            region.enter();
            (void)runLinearOperator(plan, step, nodeRef, frame);
            region.leave();
            break;
        case LinearAction::LinearNode:
            region.enter();
            (void)executeLinearNode(graph, nodeRef, frame, &plan, &region);
            region.leave();
            break;
        case LinearAction::Brch: {
            region.leave();
            region.poll("taskflow each branch boundary");
            region.enter();
            const size_t jumpIdx = camel::execute::selectRuntimeBranchArm(graph, nodeRef, frame);
            const camel::runtime::ExecBranch *branch =
                camel::execute::runtimeBranchOf(*graph, nodeRef);
            frame->set(branch->choiceSlot, static_cast<Int32>(jumpIdx));
            GUARD(
                branch != nullptr && jumpIdx < branch->armCount,
                "Taskflow each BRCH arm index is out of range.");
            if (skipPos != kNoPosition) {
                enclosingArms.emplace_back(skipPos, mergePos);
            }
            mergePos = branch->merge;
            tillPos  = plan.shared->armEntriesOf(*branch)[jumpIdx];
            skipPos = tillPos == mergePos ? kNoPosition : plan.shared->armTailsOf(*branch)[jumpIdx];
            break;
        }
        }
    }
}

void TaskflowExecSchedPass::raiseFault(
    const RuntimeFault &fault, GCGraph *graph, gc_node_ref_t nodeRef) {
    auto site = makeGraphExecutionSite(context_->sourceContext(), graph, 0, "taskflow");
    if (nodeRef != kInvalidNodeRef) {
        if (const uint64_t origin = graph->nodeOrigin(nodeRef)) {
            site.cachedOrigin = origin;
        }
    }
    // The fault is described and thrown, not recorded: element functions that run
    // concurrently can fault together, and which of their faults is *the* fault is decided
    // where their operator has waited for them (ElementFaults). What arrives at a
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
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, TaskflowGcRegion &region) {
    const auto *node = requireNode(graph, nodeRef);
    // The arguments move from the caller frame into the callee frame, and the result from the
    // callee frame into the caller frame, each inside one region.
    region.enter();
    GCGraph *targetGraph = nullptr;
    if (node->kind == GCNodeKind::Func) {
        targetGraph = programs_.of(graph).calleeOf(*graph, nodeRef);
    } else {
        const auto withInputs = graph->withInputsOf(nodeRef);
        GUARD(!withInputs.empty(), "Taskflow CALL node must have function input.");
        Function *func = frame->get<Function *>(dataIndexOf(graph, withInputs.front()));
        targetGraph    = func ? programs_.graphOf(func) : nullptr;
    }
    GUARD(targetGraph != nullptr, "Taskflow call target graph is null.");
    auto &thread = region.thread();
    requireCallRoom(thread, graph, nodeRef);
    OpenCall openCall(thread.callDepth);
    const bool indirect = node->kind == GCNodeKind::Call;
    const slot_t result = callGraph(targetGraph, nullptr, region, [&](Frame *dest) {
        if (indirect) {
            camel::execute::fillFrameForIndirectCall(frame, dest, graph, nodeRef);
        } else {
            camel::execute::fillFrameForDirectInvoke(frame, dest, graph, nodeRef);
        }
    });
    frame->set(node->dataIndex, funcValueOf(graph, nodeRef, node, targetGraph, frame, result));
}

slot_t TaskflowExecSchedPass::executeCallNodeWithRows(
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, TaskflowGcRegion &region) {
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
    return camel::execute::runNode(camel::execute::siteOfNode(graph, *frame, nodeRef), [&] {
        executeCallNode(graph, nodeRef, frame, region);
        return node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);
    });
}

template <typename Fill>
slot_t TaskflowExecSchedPass::callGraph(
    GCGraph *target, GraphPlan *plan, TaskflowGcRegion &region, Fill &&fill) {
    if (plan == nullptr) {
        plan = planFor(target);
    }
    target = plan->graph;
    // The arguments move into the callee frame, and the value comes back to the caller, each
    // inside the region.
    region.enter();
    if (plan->bytecodeEntry != kNoBytecode) {
        return handoff_->call(plan->bytecodeEntry, target, region, fill);
    }
    Frame *callee = framePool_.acquire(target->frameLayout());
    fill(callee);
    slot_t result = NullSlot;
    try {
        result = evalGraph(target, callee, region, plan);
    } catch (...) {
        // The graph's frame goes back with a loop still open: the run is unwinding past the loop's
        // exit, so what the loop held comes home here, while the slots still name it
        // (camel/runtime/exec_plan.h, `applyRefEntriesOfOpenLoops`).
        camel::runtime::applyRefEntriesOfOpenLoops(callee);
        framePool_.release(callee);
        throw;
    }
    // evalGraph returns inside the region and giving the frame back polls nothing: the value
    // is still safe when the caller stores it.
    framePool_.release(callee);
    return result;
}

template <typename FillArgs, typename Sink>
void TaskflowExecSchedPass::callClosure(
    TaskflowGcRegion &region, const ElementCallSite &site, GCGraph *targetGraph,
    GraphPlan *targetPlan, Frame *funcFrame, camel::runtime::gc_data_idx_t funcIdx, size_t argCount,
    FillArgs &&fillArgs, Sink &&sink) {
    std::array<slot_t, 2> args{NullSlot, NullSlot};
    GUARD(argCount <= args.size(), "Taskflow closure call takes at most two arguments.");
    requireCallRoom(region.thread(), site.graph, site.node);
    OpenCall openCall(region.thread().callDepth);
    region.enter();
    fillArgs(std::span<slot_t>(args.data(), argCount));
    const slot_t result = callGraph(targetGraph, targetPlan, region, [&](Frame *dest) {
        fillClosureCallFrame(
            dest,
            targetGraph,
            closureAt(funcFrame, funcIdx),
            std::span<const slot_t>(args.data(), argCount));
    });
    sink(result);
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

slot_t TaskflowExecSchedPass::runPreparedSubgraph(tf::Subflow &sf, GCGraph *graph, Frame *frame) {
    graph = frame->runtimeGraph();
    GUARD(graph != nullptr, "Taskflow subgraph execution requires a runtime graph.");
    (void)sf;
    try {
        slot_t result = evalGraphTF(graph, frame);
        framePool_.release(frame);
        return result;
    } catch (...) {
        camel::runtime::applyRefEntriesOfOpenLoops(frame);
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
    if (calls->shape != ElementShape::Isolate) {
        const auto slot = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
        arrayAt(frame, slot)->requireHostElements(oper);
    }
    switch (calls->shape) {
    case ElementShape::Isolate:
        return executeIsolateNode(graph, nodeRef, frame);
    case ElementShape::Map: // `apply` returns a new array like `map` (design principles 11.3)
        mark_map_arr(graph, nodeRef, frame);
        break;
    case ElementShape::Filter:
        mark_filter_arr(graph, nodeRef, frame);
        break;
    case ElementShape::Fold:
        calls->independent ? mark_unordered_reduce_arr(graph, nodeRef, frame)
                           : mark_reduce_arr(graph, nodeRef, frame);
        break;
    case ElementShape::Foreach:
        calls->independent ? mark_unordered_foreach_arr(graph, nodeRef, frame)
                           : mark_foreach_arr(graph, nodeRef, frame);
        break;
    }
    return std::nullopt;
}

slot_t TaskflowExecSchedPass::executeLinearMarkedOperator(
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    // On the calling thread: an operator decides itself whether its elements are worth
    // tasks (runElements). A task graph per operator, as before, cost more than a `reduce`
    // over a handful of elements.
    //
    // A marked operator is an operator node like any other, so it runs through the one hook every
    // back end calls an operator through (camel/execute/operator_call.h), and the count's rows are
    // run by it rather than here: the rows of the values it uses come due when it has run, and its
    // own value is a collection, so its own holds are filtered out by the slot's type -- the same
    // answer the other back ends give.
    return camel::execute::callOperator({graph->execPlan(), *frame, nodeRef}, [&] {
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
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, const GraphPlan *plan,
    TaskflowGcRegion *region) {
    // The same rows as the task path's, at the same place: the node, then its position's rows
    // (`executePreparedNode`). The kinds that keep theirs elsewhere are the same.
    const auto *node = requireNode(graph, nodeRef);
    if (camel::runtime::rowsRunAtRegionExit(node->kind)) {
        return executeLinearNodeBody(graph, nodeRef, frame, plan, region);
    }
    return camel::execute::runNode(camel::execute::siteOfNode(graph, *frame, nodeRef), [&] {
        return executeLinearNodeBody(graph, nodeRef, frame, plan, region);
    });
}

slot_t TaskflowExecSchedPass::executeLinearNodeBody(
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, const GraphPlan *plan,
    TaskflowGcRegion *region) {
    const auto *node = requireNode(graph, nodeRef);

    if (node->kind == GCNodeKind::Bind) {
        return camel::execute::runBind(programs_.of(graph), *graph, nodeRef, *frame);
    }

    // The shaped operators run through their own fast path, and this scheduler reads no node
    // kind for them (camel/execute/shaped_operators.h). The path writes the node's slot itself, so
    // its value goes to the count's rows here, at the node's own position, exactly as an
    // operator's does through `callOperator`: a member read is a further holder of what it read
    // (`takesTheReferenceForItsValue`), and a hold the plan laid at a position no back end applies
    // is a box released while a later read still names it.
    if (const camel::execute::OperShape shape = camel::runtime::inlineShapeOf(*graph, nodeRef);
        shape != camel::execute::OperShape::None) {
        return camel::execute::callOperator(
            camel::execute::siteOfNode(graph, *frame, nodeRef),
            [&]() -> slot_t {
                if (shape == camel::execute::OperShape::Conversion) {
                    // A checked conversion (`x as T` into a module type) that fails is an error of
                    // the program, reported at the conversion like the fault of an operator: the
                    // failure model is this back end's, so it stays here and not in the operator.
                    try {
                        return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
                    } catch (const RuntimeFault &fault) {
                        raiseFault(fault, graph, nodeRef);
                    }
                }
                return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
            });
    }

    if (const camel::runtime::ExecBranch *merge =
            camel::execute::runtimeBranchOf(*graph, nodeRef)) {
        return camel::execute::mergeRuntimeBranch(*graph, *merge, *node, *frame);
    }

    switch (node->kind) {
    case GCNodeKind::Data:
    case GCNodeKind::Port:
        return node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);

    case GCNodeKind::Gate: {
        const slot_t value = readForwardedRuntimeValue(graph, nodeRef, frame);
        if (node->dataIndex != 0) {
            frame->set(node->dataIndex, value);
        }
        return value;
    }

    case GCNodeKind::Func:
    case GCNodeKind::Call: {
        // The schedulers below run calls themselves (executeCallNode); this path serves the
        // task-graph builder kept for the dump pass.
        TaskflowGcRegion region;
        executeCallNode(graph, nodeRef, frame, region);
        return node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);
    }

    case GCNodeKind::Oper: {
        const auto *body = graph->nodeBodyAs<GCOperBody>(nodeRef);
        if (OperatorTable::instance().isMarked(body->oper)) {
            return executeLinearMarkedOperator(graph, nodeRef, frame);
        }
        return executePreparedOperator(graph, nodeRef, frame, plan);
    }

    case GCNodeKind::Brch:
        return NullSlot;

    default: {
        // The body runs as a flow on the executor and this thread waits for it. What that body
        // produces is already in the node's own slot -- executePreparedNodeBody stores it there
        // before every branch that has a value returns -- and every caller of executeLinearNode
        // discards the answer, so no copy is carried across the wait here. Carrying one is what a
        // raw `slot_t` on this thread's stack was: the wait is made with no region held (the
        // callers leave theirs, see runItems and runLinearBody), so a collection can run while the
        // other thread fills it in, and a stack no root reaches is exactly the value a poisoned
        // collection moves out from under -- a silently wrong answer, not a crash. It does not blow
        // up today only because the wait still holds the region, which is what this stops doing.
        tf::Taskflow flow;
        flow.emplace([this, graph, nodeRef, frame](tf::Subflow &sf) {
            (void)executePreparedNode(graph, nodeRef, frame, sf, nullptr);
        });
        // The wait itself, made the way every wait of the scheduler is: the region is left for it
        // and entered again after it. Holding the region is what kept a collector out until it gave
        // up (gave_up) -- and what made the stack copy of the value safe, which is why that copy is
        // gone above and the value is only where the node put it.
        if (region != nullptr) {
            region->leave();
        }
        runOnExecutor(flow);
        if (region != nullptr) {
            region->enter();
        }
        return NullSlot;
    }
    }
}

Frame *TaskflowExecSchedPass::acquirePreparedRuntimeCallFrame(
    GCGraph *targetGraph, gc_node_ref_t callNodeRuntimeIndex, Frame *sourceFrame) {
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
    return dest;
}

Frame *TaskflowExecSchedPass::acquirePreparedClosureCallFrame(
    GCGraph *targetGraph, Tuple *closure, std::span<const slot_t> args) {
    GUARD(targetGraph != nullptr, "Taskflow closure call requires a runtime graph target.");
    targetGraph = planFor(targetGraph)->graph;
    Frame *dest = framePool_.acquire(targetGraph->frameLayout());
    fillClosureCallFrame(dest, targetGraph, closure, args);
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
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, const GraphPlan *plan) {
    GUARD(graph != nullptr, "Taskflow operator execution requires a graph.");
    GUARD(frame != nullptr, "Taskflow operator execution requires a frame.");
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
                    return callGraph(target, nullptr, region, [&](Frame *dest) {
                        fillClosureCallFrame(dest, target, function->tuple(), normal);
                        auto *executionTarget = dest->graph();
                        const auto ports      = executionTarget->withPorts();
                        for (size_t i = 0; i < ports.size(); ++i) {
                            dest->set(dataIndexOf(executionTarget, ports[i]), with[i]);
                        }
                    });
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
            return camel::execute::callOperator(
                {plan != nullptr && plan->shared != nullptr ? *plan->shared : graph->execPlan(),
                 *frame,
                 nodeRef},
                [&] { return function(with, normal, *context_); });
        }();
        if (anchorWanted) {
            camel::runtime::noteCountedCreationForNode(graph, nodeRef, boxes.sinceBegin());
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
    const std::string uri(
        plan != nullptr && plan->shared != nullptr ? plan->shared->operatorUriFor(nodeRef)
                                                   : graph->execPlan().operatorUriFor(nodeRef));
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
    GCGraph *graph, gc_node_ref_t brchRef, size_t armIndex, Frame *frame, tf::Subflow &sf,
    const RuntimeBuildInfo *buildInfo) {
    GUARD(graph != nullptr, "Taskflow branch execution requires a graph.");
    RuntimeBranchArmRegion ownedArm;
    const RuntimeBranchArmRegion *arm = nullptr;
    if (buildInfo != nullptr && brchRef < buildInfo->branchArms.size()) {
        const auto &arms = buildInfo->branchArms[brchRef];
        GUARD(armIndex < arms.size(), "Taskflow branch arm index is out of range.");
        arm = &arms[armIndex];
    } else {
        ownedArm = camel::execute::collectRuntimeBranchArmRegion(graph, brchRef, armIndex);
        arm      = &ownedArm;
    }
    GUARD(arm != nullptr, "Taskflow branch arm resolution failed.");
    for (gc_node_ref_t nodeRef : arm->topoIndices) {
        (void)executePreparedNode(graph, nodeRef, frame, sf, buildInfo);
    }

    GUARD(arm->tailIndex != kInvalidNodeRef, "Taskflow branch arm has no tail.");
    return frame->get<slot_t>(dataIndexOf(graph, arm->tailIndex));
}

slot_t TaskflowExecSchedPass::executePreparedNode(
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, tf::Subflow &sf,
    const RuntimeBuildInfo *buildInfo) {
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
        return executePreparedNodeBody(graph, nodeRef, frame, sf, buildInfo);
    }
    return camel::execute::runNode(camel::execute::siteOfNode(graph, *frame, nodeRef), [&] {
        return executePreparedNodeBody(graph, nodeRef, frame, sf, buildInfo);
    });
}

slot_t TaskflowExecSchedPass::executePreparedNodeBody(
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame, tf::Subflow &sf,
    const RuntimeBuildInfo *buildInfo) {
    const GCNode *node = requireNode(graph, nodeRef);

    if (node->kind == GCNodeKind::Bind) {
        return camel::execute::runBind(programs_.of(graph), *graph, nodeRef, *frame);
    }

    // The shaped operators run through their own fast path; this scheduler reads no node kind
    // for them (camel/execute/shaped_operators.h). The failure model of a conversion
    // stays here, as it does on the linear path.
    if (const camel::execute::OperShape shape = camel::runtime::inlineShapeOf(*graph, nodeRef);
        shape != camel::execute::OperShape::None) {
        if (shape == camel::execute::OperShape::Conversion) {
            try {
                return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
            } catch (const RuntimeFault &fault) {
                raiseFault(fault, graph, nodeRef);
            }
        }
        return camel::execute::runShapedOperator(*graph, nodeRef, *frame);
    }

    if (const camel::runtime::ExecBranch *merge =
            camel::execute::runtimeBranchOf(*graph, nodeRef)) {
        return camel::execute::mergeRuntimeBranch(*graph, *merge, *node, *frame);
    }

    switch (node->kind) {
    case GCNodeKind::Data:
    case GCNodeKind::Port:
        return node->dataIndex == 0 ? NullSlot : frame->get<slot_t>(node->dataIndex);

    case GCNodeKind::Gate: {
        const slot_t value = readForwardedRuntimeValue(graph, nodeRef, frame);
        if (node->dataIndex != 0) {
            frame->set(node->dataIndex, value);
        }
        return value;
    }

    case GCNodeKind::Func: {
        auto *targetGraph = programs_.of(graph).calleeOf(*graph, nodeRef);
        GUARD(targetGraph != nullptr, "Taskflow FUNC target graph is null.");
        Frame *calleeFrame = acquirePreparedRuntimeCallFrame(targetGraph, nodeRef, frame);
        slot_t result      = runPreparedSubgraph(sf, targetGraph, calleeFrame);
        result             = funcValueOf(graph, nodeRef, node, targetGraph, frame, result);
        frame->set(node->dataIndex, result);
        return result;
    }

    case GCNodeKind::Call: {
        const auto withInputs = graph->withInputsOf(nodeRef);
        GUARD(!withInputs.empty(), "Taskflow CALL node must have function input.");
        Function *func    = frame->get<Function *>(dataIndexOf(graph, withInputs.front()));
        auto *targetGraph = func ? programs_.graphOf(func) : nullptr;
        GUARD(targetGraph != nullptr, "Taskflow CALL target graph is null.");
        Frame *calleeFrame = acquirePreparedRuntimeCallFrame(targetGraph, nodeRef, frame);
        slot_t result      = runPreparedSubgraph(sf, targetGraph, calleeFrame);
        frame->set(node->dataIndex, result);
        return result;
    }

    case GCNodeKind::Oper: {
        const auto *body = graph->nodeBodyAs<GCOperBody>(nodeRef);
        if (!OperatorTable::instance().isMarked(body->oper)) {
            return executePreparedOperator(graph, nodeRef, frame);
        }
        // A marked operator on the prepared path is the linear form, which runs it through the one
        // hook (camel/execute/operator_call.h) and so counts it like every other operator call. No
        // program reaches this branch today -- its three callers cannot reach an Oper, and the only
        // task graph that is built is the one std::tfdump prints -- and it is written this way so
        // that a path that did have a trigger could not reach the count by a second route.
        return executeLinearMarkedOperator(graph, nodeRef, frame);
    }

    case GCNodeKind::Brch: {
        const size_t jumpIdx = camel::execute::selectRuntimeBranchArm(graph, nodeRef, frame);
        frame->set(
            camel::execute::runtimeBranchOf(*graph, nodeRef)->choiceSlot,
            static_cast<Int32>(jumpIdx));
        return executePreparedBranchArm(graph, nodeRef, jumpIdx, frame, sf, buildInfo);
    }

    case GCNodeKind::Bind:
    case GCNodeKind::Dead:
        // Reserved kinds: never part of a frozen graph (see GCNodeKind). Listed only to keep
        // this switch exhaustive.
        return NullSlot;

    default:
        // The four shaped operators returned above, and a LOOP node's rounds are the instructions
        // of the plan's events, so neither reaches a body of its own here.
        return NullSlot;
    }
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

template <typename FlowT>
void TaskflowExecSchedPass::buildRuntimeNodeTasks(
    FlowT &flowLike, GCGraph *graph, Frame *frame,
    const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
    std::vector<uint8_t> &taskBuilt) {
    for (gc_node_ref_t nodeRef : graph->execPlan().topo) {
        const auto *node = requireNode(graph, nodeRef);
        if (node->kind == GCNodeKind::Brch) {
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
        if (nodeRef < buildInfo->skipNodes.size() && buildInfo->skipNodes[nodeRef] != 0) {
            continue;
        }

        tf::Task task;
        // The shaped operators are one task each, named by the operator they run; this
        // builder reads no node kind for them. A bind is one task as well.
        if (node->kind == GCNodeKind::Bind) {
            task = buildShapedTask(flowLike, graph, nodeRef, frame, "BIND");
        } else if (
            const camel::execute::OperShape shape = camel::runtime::inlineShapeOf(*graph, nodeRef);
            shape != camel::execute::OperShape::None) {
            task =
                buildShapedTask(flowLike, graph, nodeRef, frame, camel::execute::shapeName(shape));
        } else if (camel::execute::runtimeBranchOf(*graph, nodeRef) != nullptr) {
            task = flowLike.emplace([]() {}).name("JOIN");
        } else
            switch (node->kind) {
            case GCNodeKind::Data:
                task = buildDataTask(flowLike, graph, nodeRef, frame);
                break;
            case GCNodeKind::Port:
                task = buildPortTask(flowLike, graph, nodeRef, frame);
                break;
            case GCNodeKind::Func:
                task = buildFuncTask(flowLike, graph, nodeRef, frame);
                break;
            case GCNodeKind::Call:
                task = buildCallTask(flowLike, graph, nodeRef, frame);
                break;
            case GCNodeKind::Oper:
                task = buildOperTask(flowLike, graph, nodeRef, frame);
                break;
            case GCNodeKind::Gate:
                task = flowLike
                           .emplace([graph, nodeRef, frame]() {
                               const auto *node = requireNode(graph, nodeRef);
                               const slot_t value =
                                   readForwardedRuntimeValue(graph, nodeRef, frame);
                               if (node->dataIndex != 0) {
                                   frame->set(node->dataIndex, value);
                               }
                           })
                           .name("GATE");
                break;
            default:
                continue;
            }
        taskMap[nodeRef]   = task;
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
            camel::execute::runtimeBranchOf(*graph, inputRef) == nullptr) {
            return;
        }
        taskMap[inputRef].precede(task);
    };
    for (gc_node_ref_t nodeRef : graph->execPlan().topo) {
        const auto *node = requireNode(graph, nodeRef);
        if (node->kind == GCNodeKind::Brch) {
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
tf::Task TaskflowExecSchedPass::buildDataTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    (void)graph;
    (void)nodeRef;
    (void)frame;
    return flowLike.emplace([]() {}).name("DATA");
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildPortTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    (void)graph;
    (void)nodeRef;
    (void)frame;
    return flowLike.emplace([]() {}).name("PORT");
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildShapedTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame,
    const char *operatorName) {
    return flowLike
        .emplace(
            [this, graph, nodeRef, frame]() { (void)executeLinearNode(graph, nodeRef, frame); })
        .name(operatorName);
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildFuncTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    return flowLike
        .emplace(
            [this, graph, nodeRef, frame]() { (void)executeLinearNode(graph, nodeRef, frame); })
        .name("FUNC");
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildCallTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    return flowLike
        .emplace(
            [this, graph, nodeRef, frame]() { (void)executeLinearNode(graph, nodeRef, frame); })
        .name("CALL");
}

template <typename FlowT>
tf::Task TaskflowExecSchedPass::buildOperTask(
    FlowT &flowLike, GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    return flowLike
        .emplace(
            [this, graph, nodeRef, frame]() { (void)executeLinearNode(graph, nodeRef, frame); })
        .name("OPER");
}

template <typename FlowT>
void TaskflowExecSchedPass::buildRuntimeBranchJoinRegion(
    FlowT &flowLike, GCGraph *runtimeGraph, Frame *frame,
    const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
    std::vector<uint8_t> &taskBuilt, gc_node_ref_t brchRuntimeIndex) {
    GUARD(runtimeGraph != nullptr, "Taskflow BRCH region requires a runtime graph.");
    GUARD(brchRuntimeIndex < buildInfo->branchArms.size(), "Taskflow BRCH ref is out of range.");
    const auto &arms = buildInfo->branchArms[brchRuntimeIndex];
    GUARD(!arms.empty(), "Taskflow BRCH region has no branch arms.");
    const gc_node_ref_t joinRef = arms.front().joinIndex;
    GUARD(joinRef != kInvalidNodeRef, "Taskflow BRCH region has no merge.");

    auto selector =
        flowLike
            .emplace([this, runtimeGraph, brchRuntimeIndex, frame](tf::Subflow &sf) {
                const auto brchSlot =
                    camel::execute::runtimeBranchOf(*runtimeGraph, brchRuntimeIndex)->choiceSlot;
                const size_t jumpIdx =
                    camel::execute::selectRuntimeBranchArm(runtimeGraph, brchRuntimeIndex, frame);
                frame->set(brchSlot, static_cast<Int32>(jumpIdx));
                (void)executePreparedBranchArm(
                    runtimeGraph,
                    brchRuntimeIndex,
                    jumpIdx,
                    frame,
                    sf,
                    nullptr);
            })
            .name("BRCH");

    auto joiner = flowLike
                      .emplace([this, runtimeGraph, joinRef, frame](tf::Subflow &sf) {
                          (void)executePreparedNode(runtimeGraph, joinRef, frame, sf, nullptr);
                      })
                      .name("JOIN");

    auto precedeFromInputs = [&](std::span<const gc_node_ref_t> inputs, tf::Task task) {
        for (gc_node_ref_t inputRef : inputs) {
            if (inputRef < buildInfo->skipNodes.size() && buildInfo->skipNodes[inputRef] != 0 &&
                camel::execute::runtimeBranchOf(*runtimeGraph, inputRef) == nullptr) {
                continue;
            }
            if (inputRef < taskBuilt.size() && taskBuilt[inputRef] != 0) {
                taskMap[inputRef].precede(task);
            }
        }
    };

    // The BRCH waits for what every node waits for, from the one function that says what that
    // is (camel::execute::executionPredecessorsOf): the condition it reads, its control inputs,
    // and the statement written before the branch (docs/design/effects/edges.cn.md 1.5), the
    // order edge among them.
    std::vector<gc_node_ref_t> brchPredecessors;
    for (const ExecutionPredecessor &predecessor :
         camel::execute::executionPredecessorsOf(*runtimeGraph, brchRuntimeIndex)) {
        brchPredecessors.push_back(predecessor.node);
    }
    precedeFromInputs(brchPredecessors, selector);

    selector.precede(joiner);

    // What reads the branch's value waits for the merge; the selector is the branch's own head.
    taskMap[brchRuntimeIndex]   = joiner;
    taskBuilt[brchRuntimeIndex] = 1;
}

// ---------------------------------------------------------------------------------------------
// Higher-order operators
//
// An operator runs on the thread that reaches it. What an element produces is stored where
// the collector finds it before the element's region is left: in the result array, in the
// node's own slot, or in a rooted scratch array.
//
// The ordered operators (`reduce`, `foreach`) call their function element after element on
// that thread: a chain of tasks, one per element, was the same order at the price of a task
// each.
//
// The unordered ones (`map`, `apply`, `filter`, `unordered_foreach`) go through runElements.
// A task per element is right when an element is a module operator of milliseconds and wrong
// when it is three built-in operators; which it is cannot be read off the graph (a light graph
// can recurse for seconds, a built-in operator can build a large array), so it is measured:
//
//   - The elements are claimed in chunks from a shared counter by whoever works on the
//     operator. A chunk starts at one element; every finished chunk sets the size of the next
//     ones to what fits kChunkNs at the pace just measured (at most four times the last size,
//     at most an eighth of an even share, so that the last chunks cannot leave one worker
//     with much more than the others).
//   - When the element function is bounded and light (boundedLight: built-in operators and
//     calls without recursion), the calling thread starts alone and asks for help only when
//     what it has measured says the rest is worth it (kSpawnNs). A `map` over a few small
//     elements then never leaves its thread.
//   - Otherwise the helpers start at once, so that elements of seconds each run side by side
//     from the first one on.
//   - With one worker, or one element, everything runs on the calling thread.
//
// Helpers are tasks of the shared executor; the thread that started the operator waits for
// them (running one itself when it is a worker).
// ---------------------------------------------------------------------------------------------

namespace {

// Whether the operator's declaration lets the calls on different elements run at once
// (OperatorSemantics::elementCalls). It asks the face for the operator the node names
// (`operatorOf`): the payload it was read out of is the representation's, not a reader's.
bool elementsIndependent(const camel::graph::GraphView &graph, gc_node_ref_t nodeRef) {
    const auto *calls = OperatorTable::instance().elementCalls(graph.operatorOf(nodeRef));
    return calls != nullptr && calls->independent;
}

// The faults of the element calls of one unordered operator (map, apply, filter,
// unordered_foreach; the chunks of unordered_reduce), which run concurrently and can fault
// together. Design principles 3.6: elements that have started run to their
// end; of the elements that have not started, those above the smallest fault known do not
// start and those below it still do; the fault of the smallest index is reported. So "do not
// start" is applied to the elements *after* the smallest faulting index known: an element
// before it still runs, as it would have run first on a back end that takes the elements in
// order, and the fault reported is the one the linear back ends report. The elements that run
// beyond what "start nothing after a fault" would allow are all below the reported index, and
// 3.6 does not order effects between elements, so a program cannot observe the difference.
//
// Nothing escapes into the executor (it would cancel the whole flow, lower elements included):
// the element's task keeps its failure here, and the thread that started the operator
// rethrows the chosen one after it has waited for all that started. A nested operator has
// chosen its own smallest index before its fault arrives here as the fault of the outer
// element, so the order is by the outer index first, then by the inner one.
struct ElementFaults {
    std::atomic<size_t> lowest{std::numeric_limits<size_t>::max()};
    std::mutex mutex;
    std::exception_ptr error;

    template <typename Body> void run(size_t index, Body &&body) {
        if (lowest.load(std::memory_order_acquire) < index) [[unlikely]] {
            return;
        }
        try {
            body();
        } catch (...) {
            std::lock_guard lock(mutex);
            if (index < lowest.load(std::memory_order_relaxed)) {
                error = std::current_exception();
                lowest.store(index, std::memory_order_release);
            }
        }
    }
    void rethrow() {
        if (error) {
            std::rethrow_exception(error);
        }
    }
};

// Aim for chunks of this long: long against the cost of claiming one (a shared counter and
// two clock reads), short against what one worker may be left with at the end.
constexpr int64_t kChunkNs = 50'000;
// A bounded light element function: how long the calling thread works alone before it
// considers help, and how much work must be left (at the measured pace) to ask for it.
constexpr int64_t kProbeNs = 20'000;
constexpr int64_t kSpawnNs = 200'000;

} // namespace

template <typename Body>
void TaskflowExecSchedPass::runElements(
    const ElementCallSite &site, GraphPlan *targetPlan, size_t n, Body &&body) {
    if (n == 0) {
        return;
    }
    // The counter every worker of the operator writes and the chunk size they mostly read, on
    // lines of their own.
    struct Shared {
        alignas(64) std::atomic<size_t> next{0};
        alignas(64) std::atomic<size_t> grain{1};
    } shared;
    // Elements are claimed in rising order, so once a claim starts above the smallest
    // faulting index nothing that may still start is left.
    ElementFaults faults;
    const size_t workers  = executor_.num_workers();
    const size_t maxGrain = std::max<size_t>(1, n / (workers * 8));

    // What the calling thread measured while it worked alone: the time and the chunks so far,
    // and how long the rest would take at the pace of the last chunk. The first chunk is not
    // taken as the pace (it pays for whatever the element function does once: resolving its
    // operators, building the plans of the graphs it calls) unless it took milliseconds.
    int64_t probedNs    = 0;
    size_t probedChunks = 0;
    int64_t probedLeft  = 0;

    // Claims and runs chunks on the calling thread until none is left. With `probing`,
    // returns false as soon as the rest is worth helpers.
    const auto drain = [&](bool probing) {
        // The elements this thread runs are its own stretch of work; the helpers below run one
        // `drain` per task, so each of them counts the chunks it took. On the thread that started
        // the operator this scope is inside the run's own, and counts nothing there.
        const camel::profile::counters::BusyScope busy;
        TaskflowGcRegion region;
        InheritedDepth inherited(region.thread(), site.depth, site.domain);
        for (;;) {
            const size_t grain = shared.grain.load(std::memory_order_relaxed);
            const size_t begin = shared.next.fetch_add(grain, std::memory_order_relaxed);
            if (begin >= n || faults.lowest.load(std::memory_order_acquire) < begin) {
                return true;
            }
            const size_t end   = std::min(n, begin + grain);
            const int64_t from = steadyNowNs();
            for (size_t i = begin; i < end; ++i) {
                // Nothing escapes: an element that faults is kept in `faults`, and the
                // elements after it in this chunk are skipped there.
                faults.run(i, [&] { body(region, i); });
            }
            const int64_t took = std::max<int64_t>(1, steadyNowNs() - from);
            const size_t count = end - begin;
            const auto fits    = static_cast<size_t>(
                std::min<int64_t>(kChunkNs * static_cast<int64_t>(count) / took, 1 << 20));
            shared.grain.store(
                std::clamp<size_t>(fits, 1, std::min(maxGrain, grain * 4)),
                std::memory_order_relaxed);
            if (probing) {
                probedNs += took;
                ++probedChunks;
                const size_t claimed = shared.next.load(std::memory_order_relaxed);
                if (claimed >= n) {
                    return true;
                }
                probedLeft = took * static_cast<int64_t>(n - claimed) / static_cast<int64_t>(count);
                if (probedLeft >= kSpawnNs && probedNs >= kProbeNs &&
                    (probedChunks >= 2 || took >= 10 * kSpawnNs)) {
                    return false;
                }
            }
        }
    };

    bool done = false;
    if (workers <= 1 || n == 1 || !site.independent) {
        done = drain(false);
    } else if (boundedLight(*targetPlan)) {
        done = drain(true);
    }
    if (!done) {
        const size_t claimed = std::min(n, shared.next.load(std::memory_order_relaxed));
        size_t helpers       = std::min(workers, n - claimed);
        if (probedChunks != 0) {
            // As many as the work left can keep busy for kSpawnNs each.
            helpers =
                std::min(helpers, static_cast<size_t>(std::max<int64_t>(2, probedLeft / kSpawnNs)));
        }
        tf::Taskflow flow;
        for (size_t helper = 0; helper < helpers; ++helper) {
            flow.emplace([&drain]() { (void)drain(false); }).name("ELEMENTS");
        }
        if constexpr (camel::profile::kProfile) {
            ++camel::profile::counters::thread().taskGraphs;
        }
        // A fault that comes out of a task here is not the operator's answer: the answer is the
        // fault of the smallest index, and an element that faults is kept in `faults` -- but a
        // fault can also leave a task without passing through that keeper (a call that faults
        // while the executor unwinds it carries it out of the flow), and the one that leaves first
        // is the one tf reports, whatever index it is. So the flow's own failure is held, the
        // executor is drained as `.get()` would have drained it, and the keeper decides: an element
        // that started runs to its end and reports through `faults`, so this wait ends with the
        // elements, not before them.
        std::exception_ptr escaped;
        try {
            runOnExecutor(flow);
        } catch (...) {
            escaped = std::current_exception();
        }
        if (escaped) {
            executor_.wait_for_all();
            if (faults.error) {
                faults.rethrow();
            }
            std::rethrow_exception(escaped);
        }
    }
    faults.rethrow();
}

void TaskflowExecSchedPass::mark_map_arr(GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    TaskflowGcRegion region;
    const ElementCallSite site{
        graph,
        nodeRef,
        region.thread().callDepth,
        region.thread().faultDomain,
        elementsIndependent(graph->view(), nodeRef)};
    region.enter();
    const auto arrIdx  = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
    const auto funcIdx = dataIndexOf(graph, graph->withInputsOf(nodeRef).front());
    const auto resIdx  = dataIndexOf(graph, nodeRef);
    auto *target = makeHigherOrderCallSite(programs_, frame->get<Function *>(funcIdx)).runtimeGraph;
    GraphPlan *plan  = planFor(target);
    const size_t n   = arrayAt(frame, arrIdx)->size();
    auto *resultType = frame->typeAt<ArrayType>(resIdx);
    {
        Array *res = Array::create(camel::core::mm::autoSpace(), resultType, n);
        // The result array is reachable from the node's slot from here on; each element stores
        // its value at its own position.
        frame->set(resIdx, res);
    }
    region.leave();

    runElements(site, plan, n, [&](TaskflowGcRegion &elementRegion, size_t i) {
        callClosure(
            elementRegion,
            site,
            target,
            plan,
            frame,
            funcIdx,
            1,
            [&](std::span<slot_t> args) { args[0] = arrayAt(frame, arrIdx)->get<slot_t>(i); },
            [&](slot_t value) { arrayAt(frame, resIdx)->set<slot_t>(i, value, resultType); });
    });
}

void TaskflowExecSchedPass::mark_filter_arr(GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    TaskflowGcRegion region;
    const ElementCallSite site{
        graph,
        nodeRef,
        region.thread().callDepth,
        region.thread().faultDomain,
        elementsIndependent(graph->view(), nodeRef)};
    region.enter();
    const auto arrIdx  = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
    const auto funcIdx = dataIndexOf(graph, graph->withInputsOf(nodeRef).front());
    auto *target = makeHigherOrderCallSite(programs_, frame->get<Function *>(funcIdx)).runtimeGraph;
    GraphPlan *plan = planFor(target);
    const size_t n  = arrayAt(frame, arrIdx)->size();
    region.leave();

    // One byte per element: the predicates run concurrently, and the bits of a
    // std::vector<bool> share words.
    std::vector<uint8_t> keep(n, 0);
    runElements(site, plan, n, [&](TaskflowGcRegion &elementRegion, size_t i) {
        callClosure(
            elementRegion,
            site,
            target,
            plan,
            frame,
            funcIdx,
            1,
            [&](std::span<slot_t> args) { args[0] = arrayAt(frame, arrIdx)->get<slot_t>(i); },
            [&](slot_t value) { keep[i] = fromSlot<bool>(value) ? 1 : 0; });
    });

    region.enter();
    Array *arr       = arrayAt(frame, arrIdx);
    auto *resultType = frame->typeAt<ArrayType>(dataIndexOf(graph, nodeRef));
    Array *filtered  = Array::create(camel::core::mm::autoSpace(), resultType, 0);
    // Rooted before it grows: appending allocates.
    frame->set(dataIndexOf(graph, nodeRef), filtered);
    for (size_t i = 0; i < n; ++i) {
        if (keep[i] != 0) {
            filtered->append(arr->get<slot_t>(i), resultType);
        }
    }
    filtered->shrinkToFit(resultType);
}

void TaskflowExecSchedPass::mark_reduce_arr(GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    TaskflowGcRegion region;
    const ElementCallSite site{
        graph,
        nodeRef,
        region.thread().callDepth,
        region.thread().faultDomain,
        elementsIndependent(graph->view(), nodeRef)};
    region.enter();
    const auto arrIdx     = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
    const auto withInputs = graph->withInputsOf(nodeRef);
    const auto funcIdx    = dataIndexOf(graph, withInputs[0]);
    auto *target = makeHigherOrderCallSite(programs_, frame->get<Function *>(funcIdx)).runtimeGraph;
    GraphPlan *plan   = planFor(target);
    const auto accIdx = dataIndexOf(graph, nodeRef);
    const size_t n    = arrayAt(frame, arrIdx)->size();
    // The accumulator lives in the node's own slot between two steps.
    frame->set(accIdx, frame->get<slot_t>(dataIndexOf(graph, withInputs[1])));

    for (size_t i = 0; i < n; ++i) {
        callClosure(
            region,
            site,
            target,
            plan,
            frame,
            funcIdx,
            2,
            [&](std::span<slot_t> args) {
                args[0] = frame->get<slot_t>(accIdx);
                args[1] = arrayAt(frame, arrIdx)->get<slot_t>(i);
            },
            [&](slot_t value) { frame->set(accIdx, value); });
    }
}

void TaskflowExecSchedPass::mark_unordered_reduce_arr(
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    TaskflowGcRegion region;
    const uint32_t depth        = region.thread().callDepth;
    TaskflowFaultDomain *domain = region.thread().faultDomain;
    region.enter();
    const auto arrIdx     = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
    const auto withInputs = graph->withInputsOf(nodeRef);
    const auto funcIdx    = dataIndexOf(graph, withInputs[0]);
    const auto initIdx    = dataIndexOf(graph, withInputs[1]);
    auto *target = makeHigherOrderCallSite(programs_, frame->get<Function *>(funcIdx)).runtimeGraph;
    const size_t n = arrayAt(frame, arrIdx)->size();
    if (n == 0) {
        frame->set(dataIndexOf(graph, nodeRef), frame->get<slot_t>(initIdx));
        return;
    }

    const size_t workerHint = std::max<size_t>(2, executor_.num_workers());
    const size_t chunkGoal  = n <= 1 ? size_t(1) : std::max<size_t>(2, std::min(workerHint, n / 2));
    const size_t chunkCount = std::min(n, chunkGoal);
    const size_t chunkSize  = (n + chunkCount - 1) / chunkCount;
    // The partial results wait in a rooted scratch array (its elements have the array's
    // element type). A chunk past the end of the array has no partial.
    auto *arrType = frame->typeAt<ArrayType>(arrIdx);
    camel::core::mm::RootHandle partialsRoot(
        camel::core::mm::autoSpace(),
        "Taskflow.unordered_reduce.partials");
    {
        Array *partials = Array::create(camel::core::mm::autoSpace(), chunkCount);
        for (size_t chunk = 0; chunk < chunkCount; ++chunk) {
            partials->set<slot_t>(chunk, NullSlot);
        }
        partialsRoot.reset(partials, arrType);
    }
    std::vector<uint8_t> hasPartial(chunkCount, 0);
    region.leave();

    // Folds `count` values into `acc` inside the caller's region: between two calls the
    // accumulator is in no frame, so the region is not left in between.
    const auto fold = [this, graph, nodeRef, target, frame, funcIdx](
                          TaskflowGcRegion &foldRegion,
                          slot_t acc,
                          size_t count,
                          const std::function<slot_t(size_t)> &valueAt) {
        for (size_t i = 0; i < count; ++i) {
            requireCallRoom(foldRegion.thread(), graph, nodeRef);
            OpenCall openCall(foldRegion.thread().callDepth);
            foldRegion.enter();
            std::array<slot_t, 2> args{acc, valueAt(i)};
            acc = callGraph(target, nullptr, foldRegion, [&](Frame *dest) {
                fillClosureCallFrame(dest, target, closureAt(frame, funcIdx), args);
            });
        }
        return acc;
    };

    // A chunk is a run of consecutive elements folded in order: the smallest faulting chunk
    // holds the smallest faulting element.
    ElementFaults faults;
    tf::Taskflow level;
    for (size_t chunk = 0; chunk < chunkCount; ++chunk) {
        const size_t begin = chunk * chunkSize;
        const size_t end   = std::min(n, begin + chunkSize);
        if (begin >= end) {
            continue;
        }
        level
            .emplace([frame,
                      arrIdx,
                      begin,
                      end,
                      chunk,
                      arrType,
                      depth,
                      domain,
                      &partialsRoot,
                      &hasPartial,
                      &fold,
                      &faults]() {
                faults.run(chunk, [&] {
                    TaskflowGcRegion chunkRegion;
                    InheritedDepth inherited(chunkRegion.thread(), depth, domain);
                    chunkRegion.enter();
                    const slot_t acc = fold(
                        chunkRegion,
                        arrayAt(frame, arrIdx)->get<slot_t>(begin),
                        end - begin - 1,
                        [frame, arrIdx, begin](size_t i) {
                            return arrayAt(frame, arrIdx)->get<slot_t>(begin + 1 + i);
                        });
                    chunkRegion.enter();
                    partialsRoot.getAs<Array>()->set<slot_t>(chunk, acc, arrType);
                    hasPartial[chunk] = 1;
                });
            })
            .name("UNORDERED_REDUCE_CHUNK");
    }
    runOnExecutor(level);
    faults.rethrow();

    region.enter();
    std::vector<size_t> filled;
    for (size_t chunk = 0; chunk < chunkCount; ++chunk) {
        if (hasPartial[chunk] != 0) {
            filled.push_back(chunk);
        }
    }
    const slot_t acc = fold(
        region,
        frame->get<slot_t>(initIdx),
        filled.size(),
        [&partialsRoot, &filled](size_t i) {
            return partialsRoot.getAs<Array>()->get<slot_t>(filled[i]);
        });
    region.enter();
    frame->set(dataIndexOf(graph, nodeRef), acc);
}

void TaskflowExecSchedPass::mark_foreach_arr(GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    TaskflowGcRegion region;
    const ElementCallSite site{
        graph,
        nodeRef,
        region.thread().callDepth,
        region.thread().faultDomain,
        elementsIndependent(graph->view(), nodeRef)};
    region.enter();
    const auto arrIdx  = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
    const auto funcIdx = dataIndexOf(graph, graph->withInputsOf(nodeRef).front());
    auto *target = makeHigherOrderCallSite(programs_, frame->get<Function *>(funcIdx)).runtimeGraph;
    GraphPlan *plan = planFor(target);
    const size_t n  = arrayAt(frame, arrIdx)->size();

    for (size_t i = 0; i < n; ++i) {
        callClosure(
            region,
            site,
            target,
            plan,
            frame,
            funcIdx,
            1,
            [&](std::span<slot_t> args) { args[0] = arrayAt(frame, arrIdx)->get<slot_t>(i); },
            [](slot_t) {});
    }
    region.enter();
    frame->set(dataIndexOf(graph, nodeRef), NullSlot);
}

void TaskflowExecSchedPass::mark_unordered_foreach_arr(
    GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    TaskflowGcRegion region;
    const ElementCallSite site{
        graph,
        nodeRef,
        region.thread().callDepth,
        region.thread().faultDomain,
        elementsIndependent(graph->view(), nodeRef)};
    region.enter();
    const auto arrIdx  = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
    const auto funcIdx = dataIndexOf(graph, graph->withInputsOf(nodeRef).front());
    auto *target = makeHigherOrderCallSite(programs_, frame->get<Function *>(funcIdx)).runtimeGraph;
    GraphPlan *plan = planFor(target);
    const size_t n  = arrayAt(frame, arrIdx)->size();
    region.leave();

    runElements(site, plan, n, [&](TaskflowGcRegion &elementRegion, size_t i) {
        callClosure(
            elementRegion,
            site,
            target,
            plan,
            frame,
            funcIdx,
            1,
            [&](std::span<slot_t> args) { args[0] = arrayAt(frame, arrIdx)->get<slot_t>(i); },
            [](slot_t) {});
    });
    region.enter();
    frame->set(dataIndexOf(graph, nodeRef), NullSlot);
}

// The fault-isolation node (docs/technical/33_fault_isolation.md, 3.6).
//
// The callee runs on the calling thread, like any call, in a fault domain of its own. Tasks it
// starts inherit the domain. Every flow is joined by the thread that started it, so when a
// fault arrives here as an exception, no task of the boundary is still running: the node gives
// its error value only after everything that had started inside the boundary has ended.
slot_t
TaskflowExecSchedPass::executeIsolateNode(GCGraph *graph, gc_node_ref_t nodeRef, Frame *frame) {
    const auto *node = requireNode(graph, nodeRef);
    TaskflowGcRegion region;
    auto &thread = region.thread();
    region.enter();
    const auto normInputs = graph->normInputsOf(nodeRef);
    GUARD(!normInputs.empty(), "The fault-isolation node requires a function input.");
    Function *func = frame->get<Function *>(dataIndexOf(graph, normInputs.front()));
    GUARD(func != nullptr && func->graph() != nullptr, "Fault-isolation callee is null.");
    auto *target = programs_.graphOf(func);

    // The room for the call is the caller's: a recursion limit reached here is a fault of the
    // enclosing graph, outside the boundary.
    requireCallRoom(thread, graph, nodeRef);
    OpenCall openCall(thread.callDepth);

    std::vector<slot_t> args;
    args.reserve(normInputs.size() - 1);
    for (size_t i = 1; i < normInputs.size(); ++i) {
        args.push_back(frame->get<slot_t>(dataIndexOf(graph, normInputs[i])));
    }
    Tuple *closure = func->tuple();

    TaskflowFaultDomain domain;

    slot_t value = NullSlot;
    try {
        FaultIsolationScope boundary;
        domain.isolationDepth = faultIsolationDepth();
        struct DomainScope {
            DomainScope(TaskflowGcGate::ThreadState &t, TaskflowFaultDomain *d)
                : thread(t), saved(t.faultDomain) {
                thread.faultDomain = d;
            }
            ~DomainScope() { thread.faultDomain = saved; }
            TaskflowGcGate::ThreadState &thread;
            TaskflowFaultDomain *saved;
        } domainScope(thread, &domain);
        // Nothing polls between reading `closure` above and filling the callee frame here.
        value = callGraph(target, nullptr, region, [&](Frame *dest) {
            fillClosureCallFrame(dest, target, closure, args);
        });
    } catch (const Diagnostic &fault) {
        if (!isIsolatedFault(fault)) {
            throw;
        }
        region.enter();
        const slot_t failed = camel::execute::isolatedFaultToError(fault);
        frame->set(node->dataIndex, failed);
        return failed;
    }
    region.enter();
    const auto *calleeType   = target->funcType();
    const Type *calleeResult = calleeType ? calleeType->loweredExitType() : nullptr;
    const slot_t result      = camel::execute::wrapIsolatedResult(
        value,
        calleeResult,
        frame->typeAt<Type>(node->dataIndex));
    frame->set(node->dataIndex, result);
    return result;
}

template void TaskflowExecSchedPass::instantiate_graph_instance_generic<tf::Taskflow>(
    tf::Taskflow &flowLike, GCGraph *runtimeGraph, Frame *frame);

namespace {

using camel::execute::PassKernel;

/// `std::prl`: the execution of `std::nvm` on a task graph, with the parameters the scheduler
/// declares in stdlib/std.cml.
const PassKernel taskflowKernel(
    "std:prl", [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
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
        auto pass              = std::make_unique<TaskflowExecSchedPass>(ctx);
        pass->setOptions(options);
        return pass;
    });

} // namespace
