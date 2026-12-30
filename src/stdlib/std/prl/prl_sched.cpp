// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "prl_sched.h"
#include "camel/core/context/context.h"
#include "camel/execute/fork_points.h"
#include "camel/execute/function_call.h"
#include "camel/execute/loop_frame.h"
#include "handoff.h"
#include "resident_stream.h"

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
#include "camel/execute/work_pool.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/operators.h"
#include "camel/profile/profile.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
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

size_t PrlSchedPass::workerCount(const ctx::context_ptr_t &ctx, size_t requested) {
    const size_t permitted = std::max<size_t>(1, ctx::hardwareThreadCount());
    const size_t wanted    = requested != 0 ? requested : (ctx ? ctx->threadLimit() : permitted);
    return std::min(std::max<size_t>(1, wanted), permitted);
}

namespace {

// The domain a boundary activation runs in: a fault raised while this thread is inside it is the
// fault of the activation -- it becomes the error of the value the callee's exit hands on -- and
// what the thread does after the activation is the enclosing domain's again.
struct DomainScope {
    DomainScope(GcGate::ThreadState &t, FaultDomain *d) : thread(t), saved(t.faultDomain) {
        thread.faultDomain = d;
    }
    ~DomainScope() { thread.faultDomain = saved; }
    DomainScope(const DomainScope &)            = delete;
    DomainScope &operator=(const DomainScope &) = delete;
    GcGate::ThreadState &thread;
    FaultDomain *saved;
};
using camel::runtime::GCGraph;

} // namespace

// ---------------------------------------------------------------------------------------------
// Stop-the-world gate
// ---------------------------------------------------------------------------------------------

namespace {

void nativeStackBounds(uintptr_t &low, uintptr_t &high) {
    camel::execute::nativeStackBounds(low, high);
}

// The program whose environment table this activation reads, carried the way the depth and the
// round answer are: a call through a function value enters the program the value names, a worker
// that takes the call starts from that program, and when the activation returns the thread has
// what it had. A by-name callee inside an activation is read in this program's table.
struct InheritedProgram {
    InheritedProgram(GcGate::ThreadState &thread, const camel::runtime::Program *program)
        : thread_(thread), saved_(thread.program) {
        thread.program = program;
    }
    ~InheritedProgram() { thread_.program = saved_; }
    GcGate::ThreadState &thread_;
    // program-holder-exempt: borrow-or-foreign-type -- the thread's previous program, put back
    // when the scope ends; the run or activation that installed it holds it for the scope.
    const camel::runtime::Program *saved_;
};

int64_t steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace

const camel::runtime::Program &PrlSchedPass::activeProgram(
    const GcGate::ThreadState &thread, const camel::runtime::GCGraph *graph) const {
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

void GcGate::resetStats() {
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

void GcGate::reportStats(std::ostream &os) const {
    const auto heap = camel::core::mm::autoSpace().stats();
    os << std::format(
        "[prl] gc: pending_polls={} collections={} in_flow={} empty={} capped={} "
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

void gcRegionEscapeEnter() {
    if (regionEscapeNesting++ != 0) {
        return;
    }
    GcGate &gate            = GcGate::instance();
    GcGate::ThreadState &ts = gate.self();
    regionEscapeSavedDepth  = ts.depth;
    while (ts.depth > 0) {
        gate.leave(ts);
    }
}

void gcRegionEscapeLeave() {
    if (regionEscapeNesting == 0 || --regionEscapeNesting != 0) {
        return;
    }
    GcGate &gate            = GcGate::instance();
    GcGate::ThreadState &ts = gate.self();
    for (uint32_t i = 0; i < regionEscapeSavedDepth; ++i) {
        // Re-entering waits for a collector already in, as every region entry does: the thread
        // joins the world at a safepoint, not in the middle of a collection.
        gate.enter(ts);
    }
    regionEscapeSavedDepth = 0;
}

} // namespace

GcGate &GcGate::instance() {
    // Never destroyed: worker threads may still hold their state while statics are torn down.
    static GcGate *gate = new GcGate();
    return *gate;
}

GcGate::ThreadState &GcGate::self() {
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

void GcGate::waitForCollector() {
    // The collector holds this mutex for as long as it keeps the world stopped.
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().gcGateWaits;
    }
    std::lock_guard lock(collectorMutex_);
}

void GcGate::collect(ThreadState &ts, std::string_view reason) {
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
    // A collection the program asked for itself (`std::mem::collect()`, `requestMajorCollection`)
    // is not the collector's own budget: the caller reads the counters after its next safepoint,
    // so the cap does not hold that request back -- it runs at the first safepoint that can
    // collect, as the operator's documentation promises. The backoff above still applies.
    const bool paced   = collectionsPaced();
    const auto tooSoon = [this, paced]() {
        const int64_t now = steadyNowNs();
        if (paced && now < capUntilNs_.load(std::memory_order_relaxed) &&
            !camel::core::mm::autoSpace().explicitCollectionPending()) {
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
                        "[prl] gc collection: flows={} waited_ms={:.2f} took_ms={:.2f} "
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
                    "[prl] gc gave up: flows={} rss_mb={}\n",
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
                    "[prl] gc: no collection for {} polls in a row: a thread has been inside "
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

void PrlSchedPass::dropFreedGraphs() {
    // Under the freed-graph lock, so two threads that meet the notice do not both take the list
    // and retire the same arenas.
    std::unique_lock lock(freedMutex_);
    // An arena is dropped only while no frame of it is active. The graphs that were still busy
    // when they were freed wait here and are asked again on this entry.
    std::erase_if(pendingArenaRetire_, [this](camel::runtime::GCGraph *graph) {
        return framePool_.retireArena(graph);
    });
    const std::vector<const GCGraph *> freed = freedGraphs_->take();
    // Everything keyed by the graph's address goes with the graph: an arena is made for one
    // graph's layout, and a graph that comes to hold the same address later would otherwise be
    // handed the frames of the one before it.
    for (const GCGraph *graph : freed) {
        auto *runtimeGraph = const_cast<camel::runtime::GCGraph *>(graph);
        if (!framePool_.retireArena(runtimeGraph)) {
            pendingArenaRetire_.push_back(runtimeGraph);
        }
    }
    freedGraphs_->settled();
}

const Function *PrlSchedPass::applyWithFunction(
    const camel::runtime::Program *program, const Function *function, std::ostream &os) {
    if (function == nullptr) {
        return apply(program, os);
    }
    // The value lives on the heap and can move while the run is prepared; keep its root and
    // read the entry value through that root at the fill. The caller's own root ends with this
    // call.
    struct ClearOnExit {
        std::shared_ptr<camel::core::mm::RootHandle> *field;
        ~ClearOnExit() { *field = nullptr; }
    } clearOnExit{&entryFunctionRoot_};
    entryFunctionRoot_ = std::make_shared<camel::core::mm::RootHandle>(
        camel::core::mm::autoSpace(),
        const_cast<Function *>(function),
        nullptr,
        "camel.pass.entry");
    return apply(program, os);
}

const Function *PrlSchedPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph = program->root();
    GUARD(graph != nullptr, "The prl scheduler requires a non-null runtime root graph.");
    // The run's clock: this pass's virtual mode is the run's until the run ends. The fallback to
    // the node VM below runs inside this scope, so it inherits the mode instead of inventing one.
    camel::execute::ClockRunScope clockScope(context_->arrivalTable(), virtualClock());
    // A JOIN's segments are run by the consumer that pulls the join, one segment at a time and
    // with a stop at the segment's end. This scheduler has no join activity yet, so a program whose
    // reachable graphs hold one runs on the node VM's interpreter: the same program, the same
    // values, the same order of segments -- the join is simply pulled on the one thread that runs
    // it. The fallback is decided before any plan or thread state is built.
    {
        bool hasJoin      = false;
        bool hasKeyedEach = false;
        for (camel::runtime::GCGraph *reachable :
             camel::runtime::collectReachableGraphs(*program, graph)) {
            const camel::runtime::ExecPlan &reachablePlan = camel::execute::planOf(*reachable);
            // The plan's own print of its fork points, when the run asks for it: what a scheduler
            // reads about the rounds of every repetition (camel/execute/fork_points.h). Off by
            // default, so every other run's output stays as it was.
            if (options_.planPrint) {
                camel::runtime::printForkPoints(reachablePlan, stderr);
            }
            if (!reachablePlan.joins.empty()) {
                hasJoin = true;
            }
            for (const camel::runtime::ExecLoop &loop : reachablePlan.loops) {
                if (loop.keyed) {
                    hasKeyedEach = true;
                }
            }
        }
        if (hasJoin || hasKeyedEach) {
            NodeVMSchedPass fallback(context_);
            // The fallback's construction can collect; read the entry value from its root
            // after it, at the call into the node VM.
            const Function *entryFunction =
                entryFunctionRoot_ != nullptr ? entryFunctionRoot_->getAs<Function>() : nullptr;
            return entryFunction != nullptr ? fallback.applyWithFunction(program, entryFunction, os)
                                            : fallback.apply(program, os);
        }
    }
    // Every stream producer this run opens is a segment with a bounded queue between it and the
    // consumer; the producer's rounds stay inside the activity the bytecode interpreter opened.
    camel::execute::ResidentStreamScope residentStreams;
    if (camel::profile::enabled()) {
        camel::profile::setBackend("std::prl");
    }
    camel::execute::RunScope runScope(programs_, *context_, program);
    // The root activation reads the tables of the program the run was given; a call through a
    // function value changes this for the activation it enters and restores it on return.
    const InheritedProgram runProgram(GcGate::instance().self(), program);

    fanOutAll_ = options_.fanOutAll;
    gcTraceFlag().store(options_.gcStats >= 2, std::memory_order_relaxed);
    // A run whose work is the collection stress asks for its collections one for one
    // (`gc_stress=true`); every other run keeps the gate's pacing.
    GcGate::instance().setCollectionsPaced(!options_.gcStress);
    if constexpr (camel::profile::kProfile) {
        taskGraphBaseline_   = camel::profile::counters::totals();
        threadReportStartNs_ = steadyNowNs();
        threadCpuStartNs_    = camel::execute::threadCpuNanos();
    }
    freedGraphs_       = context_->watchFreedGraphs();
    const bool gcStats = options_.gcStats > 0;
    GcGate::instance().resetStats();
    // The one scheduler of the process says how a wait announces itself, so that a blocking
    // operator can take its thread out of its region for the wait. A run that
    // asks for the old behaviour (`blocking_leaves=false`) clears the pair instead: the wait then
    // holds the region and a collector that finds it gives up, which is the path the escalation
    // diagnostic reports on.
    if (options_.blockingLeaves) {
        camel::core::mm::setBlockingWaitHooks(gcRegionEscapeEnter, gcRegionEscapeLeave);
    } else {
        camel::core::mm::setBlockingWaitHooks(nullptr, nullptr);
    }
    // And how a long native kernel announces itself, so that an operator whose declaration says
    // its kernel may run outside the region can take its thread out for it (mm/native_kernel.h).
    // The permission is per call and comes from that declaration, so a kernel of an operator that
    // declared nothing stays inside whatever this pair says: the pair only opens the door.
    camel::core::mm::setNativeKernelHooks(gcRegionEscapeEnter, gcRegionEscapeLeave);
    prepareBytecodeHandoff(graph);
    // The work pool the chain instructions of the image run on. The calling thread participates as
    // a worker of its own, so a chain it offers goes to its own queue and it can take it back at
    // the join; a pool of one has no second thread and no chain instructions to offer.
    struct ChainPool {
        std::unique_ptr<camel::execute::WorkPool> pool;
        bool attached = false;
        ~ChainPool() {
            if (pool != nullptr && attached) {
                pool->detachCurrentThread();
            }
        }
    } chainPool;
    if (handoff_ != nullptr && workers_ > 1) {
        chainPool.pool     = std::make_unique<camel::execute::WorkPool>(workers_);
        chainPool.attached = chainPool.pool->attachCurrentThread();
    }
    if (handoff_ != nullptr) {
        handoff_->setChainPool(chainPool.pool.get(), fanOutAll_);
    }
    // Prefetch marks go into the same pool as the fork tokens; at P = 1 there is no pool and a
    // segment keeps to the consumer's pull.
    residentStreams.attach(handoff_.get(), chainPool.pool.get());
    // The bytecode side of the run, on the line after the collector's.
    const auto reportHandoff = [this]() {
        if (handoff_) {
            const auto stats = handoff_->stats();
            std::cerr << std::format(
                "[prl] bytecode: graphs={} bytecodes={} calls={} interpreters={} "
                "appended={}\n",
                stats.graphs,
                stats.bytecodes,
                stats.calls,
                stats.interpreters,
                stats.appended);
        } else {
            std::cerr << "[prl] bytecode: off\n";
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
            BytecodeHandoff::Stats stats;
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
            // parallelise runs as bytecode from here.
            GcRegion region;
            // The entry function value's captures are filled by the same rule the other back
            // ends use, reading the value through its root at the fill; the root frame belongs
            // to the interpreter and is available here.
            const auto fillEntry = [this, graph](Frame *frame) {
                const Function *entry =
                    entryFunctionRoot_ != nullptr ? entryFunctionRoot_->getAs<Function>() : nullptr;
                camel::execute::bindEntryFunctionCaptures(entry, *graph, *frame);
            };
            result = callGraph(graph, region, fillEntry, /*allowWait=*/workers_ == 1);
        }
        context_->captureProcessExitCode(graph, result);
    } catch (Diagnostic &fault) {
        if (gcStats) {
            GcGate::instance().reportStats(std::cerr);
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
            GcGate::instance().reportStats(std::cerr);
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
                "[prl] grain: asked={} taken={} in_place={} forced={} workers={} mask={} "
                "each_asked={} each_taken={} each_split={}\n",
                total.grainAsked,
                total.grainTaken,
                total.grainInPlace,
                total.grainForced,
                workers_,
                ctx::hardwareThreadCount(),
                total.eachAsked,
                total.eachTaken,
                total.eachSplit);
        } else {
            std::cerr << "[prl] grain counts not recorded: asked, taken, in_place, forced, "
                         "each_asked, each_taken and each_split are kept only by a profile build "
                         "(`npm run profile`), and this build is not one.\n";
        }
        // The stream readings: how many elements the producers executed, how many consumers
        // attached to a producer segment that was already open, and how many readers left the
        // shared history to replay a producer of their own. They are observations of the run's
        // shape, not limits it was held to.
        if constexpr (camel::profile::kProfile) {
            std::cerr << std::format(
                "[prl-stream] producer_elements={} shared_attaches={} detached={}\n",
                residentStreams.producerElements(),
                residentStreams.sharedAttaches(),
                residentStreams.sharedDetaches());
        } else {
            std::cerr
                << "[prl-stream] counts not recorded: producer_elements, shared_attaches and "
                   "detached are kept only by a profile build (`npm run profile`), and this build "
                   "is not one.\n";
        }
    }
    if (gcStats) {
        GcGate::instance().reportStats(std::cerr);
        if constexpr (camel::profile::kProfile) {
            const camel::profile::counters::ThreadCounts total = camel::profile::counters::since(
                taskGraphBaseline_,
                camel::profile::counters::totals());
            reportHandoff();
            // The count means what it says and nothing more: it is how often the reservation was
            // taken, which is a number about the run's shape and the pool, not a limit the run was
            // held to. `workers` is printed beside it for the same reason the grain line prints it.
            std::cerr << std::format(
                "[prl] run: task_graphs={} workers={}\n",
                total.taskGraphs,
                workers_);
            // What each participant of the run did with its time: its own work, its help with a
            // token taken from another's queue, the time it was stopped, and its CPU time.
            reportThreads(chainPool.pool.get());
        } else {
            // A Release build has the numbers nowhere: saying which diagnosis is missing is what
            // keeps the line from reading as "the run started no task graphs".
            std::cerr
                << "[prl] counts not recorded: task_graphs is kept only "
                   "by a profile build (`npm run profile`), and this build is not one; `gc_stats` "
                   "printed the allocator's statistics above and nothing else.\n";
            std::cerr << "[prl] counts not recorded: the per-thread own, help and stopped time "
                         "with CPU time, the frame pool's takes and gives and the GC gate's wait "
                         "count are kept only by a profile build (`npm run profile`), and this "
                         "build is not one.\n";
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

void PrlSchedPass::reportThreads(camel::execute::WorkPool *pool) {
    if constexpr (!camel::profile::kProfile) {
        return;
    }
    const int64_t nowNs = steadyNowNs();
    // The run's own clock, from the moment its records were taken.
    const double wallMs = static_cast<double>(nowNs - threadReportStartNs_) / 1e6;
    const std::uint64_t wallNs =
        static_cast<std::uint64_t>(std::max<int64_t>(0, nowNs - threadReportStartNs_));
    // One row per participant of the run's work pool, in its slot order (the calling thread is the
    // last one when it took the last slot), or the calling thread alone when the run had no pool (a
    // pool of one worker has no chain to hand off): its own work, its help with a token taken from
    // another's queue, its stopped time (looking for work, waiting for one, waiting at a join), and
    // its CPU time. The three time columns are one partition of the time the participant was in the
    // pool; `wall_ms` is the run's wall, and the calling thread's row includes what it did before
    // the pool opened. The pool's own counters follow on `WORK_POOL_STATS`
    // (`WorkPool::printStats`): the tokens it was asked to run and where they went, with the sums
    // of the three time columns.
    const auto append = [](std::string &column, std::size_t i, double ms) {
        if (i != 0) {
            column += ',';
        }
        column += std::format("{:.1f}", ms);
    };
    std::string own, help, stop, cpu;
    std::size_t count = 1;
    if (pool != nullptr) {
        const camel::execute::WorkPoolStats numbers = pool->stats();
        count                                       = numbers.ownNs.size();
        const std::uint64_t prepNs = wallNs > numbers.windowNs ? wallNs - numbers.windowNs : 0;
        for (std::size_t i = 0; i < count; ++i) {
            const bool calling = i + 1 == count;
            append(own, i, static_cast<double>(numbers.ownNs[i] + (calling ? prepNs : 0)) / 1e6);
            append(help, i, static_cast<double>(numbers.helpNs[i]) / 1e6);
            append(stop, i, static_cast<double>(numbers.idleNs[i]) / 1e6);
            append(cpu, i, static_cast<double>(numbers.cpuNs[i]) / 1e6);
        }
    } else {
        const std::uint64_t cpuNow = camel::execute::threadCpuNanos();
        const double cpuMs         = cpuNow >= threadCpuStartNs_
                                         ? static_cast<double>(cpuNow - threadCpuStartNs_) / 1e6
                                         : 0.0;
        own                        = std::format("{:.1f}", wallMs);
        help                       = "0.0";
        stop                       = "0.0";
        cpu                        = std::format("{:.1f}", cpuMs);
    }
    std::cerr << std::format(
        "[prl] threads: count={} wall_ms={:.1f} own_ms=[{}] help_ms=[{}] stop_ms=[{}] "
        "cpu_ms=[{}]\n",
        count,
        wallMs,
        own,
        help,
        stop,
        cpu);
    const auto total =
        camel::profile::counters::since(taskGraphBaseline_, camel::profile::counters::totals());
    std::cerr << std::format(
        "[prl] pool: take={} give={} empty={} over={}\n",
        total.frameTake,
        total.frameGive,
        total.frameListEmpty,
        total.frameListOver);
    std::cerr << std::format("[prl] waits: gc_gate={}\n", total.gcGateWaits);
    // The work pool's own counters, one line: the tokens it was asked to run, the tokens its own
    // workers popped and the tokens another worker took, and the sums of the time columns above
    // (`src/stdlib/std/exec/include/camel/execute/work_pool.h#WorkPool::printStats`). A run of one
    // worker has no pool to count, and the line says so instead of reading as an empty pool.
    if (pool != nullptr) {
        pool->printStats("prl");
    } else {
        std::cerr << "WORK_POOL_STATS pool=prl none: the run had no work pool (one worker), so no "
                     "token was pushed, popped or taken\n";
    }
}

void PrlSchedPass::reportJoinWait() {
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
    const std::uint64_t workers = static_cast<std::uint64_t>(workers_);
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

bool PrlSchedPass::opensFaultBoundary(const GCGraph *callee) {
    return callee != nullptr &&
           callee->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
}

template <typename Fill>
slot_t PrlSchedPass::callGraph(
    GCGraph *target, GcRegion &region, Fill &&fill, bool allowWait,
    const camel::runtime::Program *calleeProgram) {
    // The activation runs in the program its caller named -- a function value's own program, for
    // a call through it -- and every by-name callee inside it is read in that table. Direct calls
    // stay in the caller's program; the root activation's program is set by `apply`.
    if (freedGraphs_ != nullptr && freedGraphs_->pending()) [[unlikely]] {
        dropFreedGraphs();
    }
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
    // domain (design principles 3.6): the graph, not a node of the caller, says where a domain is
    // -- a `try` block's body is such a graph, and the call of it is the ordinary call written
    // where the block stands. Everything the activation starts runs in this domain, so a fault
    // raised anywhere inside it arrives here, and this exit is where it becomes the error of the
    // value the callee's exit hands on.
    const bool boundary = opensFaultBoundary(target);
    GUARD(handoff_ != nullptr, "prl bytecode handoff is unavailable.");
    // The image entry is this activation's program's. A call through a function value names a
    // program of its own, and its graph is compiled for that program the first time the call
    // reaches it. The image is the only execution path.
    const auto entry = handoff_->entryFor(target, activation);
    GUARD(entry.has_value(), "prl bytecode image has no entry for a reachable graph.");
    if (!boundary) {
        return handoff_->call(*entry, target, region, fill, allowWait, virtualClock());
    }
    // A fault boundary's exit is this activation's: the interpreter's root activation hands the
    // diagnostic here, the boundary turns it into the error value of the graph's exit (or
    // rethrows a fault it does not turn), and the normal value is boxed at the exit's type.
    return camel::execute::runAcrossBoundary(
        camel::execute::exitValueType(*target),
        true,
        [&] {
            FaultDomain domain;
            domain.isolationDepth = faultIsolationDepth();
            const DomainScope domainScope(region.thread(), &domain);
            return handoff_->call(*entry, target, region, fill, allowWait, virtualClock());
        },
        // The error value is built in the region as well.
        [&] { region.enter(); });
}

/// `std::prl`: the execution of `std::nvm` on a task graph, with the parameters the scheduler
/// declares in stdlib/std.cml.
CAMEL_PASS_KERNEL(
    prlKernel, "std:prl", [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        PrlOptions options;
        options.fanOutAll      = args.getBool("fanout_all");
        options.gcStats        = static_cast<int>(args.getInt("gc_stats"));
        options.gcStress       = args.getBool("gc_stress");
        options.blockingLeaves = args.getBool("blocking_leaves");
        options.stats          = args.getBool("stats");
        options.waitStats      = args.getBool("wait_stats");
        options.planPrint      = args.getBool("plan_print");
        options.jit            = args.getBool("jit");
        auto pass              = std::make_unique<PrlSchedPass>(ctx);
        pass->setOptions(options);
        pass->setVirtualClock(args.getString("clock") == "virtual");
        return pass;
    });
