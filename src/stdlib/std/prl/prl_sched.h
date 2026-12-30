// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/error/runtime.h"
#include "camel/core/exec/stream_activity.h"
#include "camel/core/mm.h"
#include "camel/core/operator.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/limits.h"
#include "camel/execute/node_dispatch.h"
#include "camel/execute/pass/runtime_sched.h"
#include "camel/profile/build_mode.h"
#include "camel/profile/counters.h"
#include "camel/runtime/freed_graph_watch.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <shared_mutex>
#include <span>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::core::context {

// Concurrent frame allocator for the frames an EACH round runs on.
// Unlike the generic FramePool, this allocator tolerates concurrent
// acquire/release operations and out-of-order recycling across workers.
// Frames are kept per graph; every thread has its own short list of free frames of the graphs
// it runs, so a call takes and returns its frame without a lock (each_frame_pool.cpp).
class EachFramePool {
  public:
    explicit EachFramePool(size_t chunkBytes = 1 * camel::core::mm::MB, size_t minChunkFrames = 8);
    ~EachFramePool();

    EachFramePool(const EachFramePool &)            = delete;
    EachFramePool &operator=(const EachFramePool &) = delete;

    /// The loop-activity table every frame acquired here belongs to: the table of the context whose
    /// pass owns this pool. The pass sets it before the scheduler acquires a frame; acquiring a
    /// frame writes it into the graph's record so the frame's loop activities reach that context.
    void setActivities(camel::core::context::FrameActivities *activities) {
        activities_ = activities;
    }

    /// `layout` is the graph's record (camel/core/frame_layout.h), the same value every other
    /// frame pool is entered with; the graph it describes is `layout->graph`.
    Frame *acquire(const camel::runtime::FrameLayout *layout);
    void release(Frame *frame);
    void warmup(camel::runtime::GCGraph *graph, size_t count);
    /// Drops the arena of `graph` once none of its frames is active, so a graph that is gone keeps
    /// nothing here and a graph that takes its address later gets an arena of its own. Returns
    /// false when a frame of the arena is still active: the caller keeps the graph and asks again
    /// later. Never false for a graph that has no arena. The arena's memory outlives the drop (a
    /// thread's list may still name its frames) and is freed with the pool.
    bool retireArena(camel::runtime::GCGraph *graph);

  private:
    struct GraphArena {
        camel::runtime::GCGraph *runtimeGraph{nullptr};
        /// Tells this arena apart from one that took its graph's address later.
        uint64_t arenaId{0};
        /// The graph's record (camel/core/frame_layout.h): what a frame of this arena is made
        /// with, and what keeps a frame from needing the graph's definition.
        const camel::runtime::FrameLayout *runtimeLayout{nullptr};
        size_t frameSize{0};
        const camel::core::type::TupleType *runtimeDataType{nullptr};
        ::Tuple *staticArea{nullptr};
        size_t chunkFrames{0};     // Frames of a full chunk.
        size_t nextChunkFrames{0}; // Frames of the next chunk: doubles up to chunkFrames.
        // Raised under `mutex` before the scan that decides a drop, and put down when that scan
        // finds a frame in use. A frame is marked active without this lock; a thread reads this
        // after its mark and takes the mark back when it is up, so a frame marked after the scan
        // is never carried into the drop with the arena. The flag and the frame marks are seq_cst
        // on both sides, so the scan and the marking thread cannot each miss the other.
        std::atomic<bool> retiring{false};
        // Guards the two lists below. Taken when a thread's own list of the graph runs empty
        // or over (LocalArena), not per call.
        std::mutex mutex;
        // Free frames that are in no thread's list.
        std::vector<Frame *> freeFrames;
        struct Chunk {
            std::byte *base = nullptr;
            size_t frames   = 0;
        };
        std::vector<Chunk> chunks;
    };
    struct LocalArena;
    struct ThreadCache;

    static ThreadCache &threadCache();
    static void giveBack(LocalArena &local);
    static bool isActive(Frame *frame);
    static void setActive(Frame *frame, bool active);
    static void checkNoActiveFrames(const GraphArena &arena);
    LocalArena &
    localArena(camel::runtime::GCGraph *graph, const camel::runtime::FrameLayout *layout);
    GraphArena &
    getOrCreateArena(camel::runtime::GCGraph *graph, const camel::runtime::FrameLayout *layout);
    void allocateChunk(GraphArena &arena, size_t minFrameCount);
    static void freeChunks(GraphArena &arena);
    void clearGcSlots(Frame *frame) const;
    void
    traceActiveFrames(const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate);
    static uintptr_t arenaKey(camel::runtime::GCGraph *graph);

    static uint64_t nextPoolId();

    size_t chunkBytes_;
    size_t minChunkFrames_;
    camel::core::context::FrameActivities *activities_ = nullptr;
    // Distinguishes this pool in the per-thread frame lists (localArena); never 0.
    uint64_t poolId_;
    std::mutex arenasMutex_;
    std::unordered_map<uintptr_t, std::unique_ptr<GraphArena>> arenas_;
    /// Arenas of graphs that are gone. Kept until the pool is: a thread's own list of a dropped
    /// arena may still name frames of it, and that thread may never come back to give them up.
    std::vector<std::unique_ptr<GraphArena>> retiredArenas_;
    /// Bumped when an arena is dropped, so a thread's own entry (keyed by the graph's address)
    /// stops being used and the graph's address is looked up again.
    std::atomic<uint64_t> arenaGeneration_{0};
};

} // namespace camel::core::context

namespace ctx = camel::core::context;

// Stop-the-world handshake between the threads of the parallel scheduler and the collector.
//
// The allocator collects on whichever thread polls a safepoint. With one thread that is safe:
// between two nodes every live value sits in a frame, and frames are GC roots. With several
// workers it is not: a worker in the middle of an operator holds values (a freshly allocated
// result, the return value of a call on its way into the caller frame) that no root reaches.
//
// So every piece of work that can hold such a value runs inside a *region*, and a deferred
// collection runs only while no other thread is inside one. Regions are leaf work (a few
// operators, a frame fill, a result store): a thread never waits for another task while it
// holds one, so the collector waits no longer than the longest operator. An operator that does
// wait (a sleep, a device synchronise) says so around the wait (`mm::BlockingWaitScope`) and the
// scheduler leaves the thread's region for it: the wait runs outside the world, so a blocked
// worker does not stop the world. A thread that stays inside a region anyway (native code that
// does not announce its wait) still blocks the collector, which gives up after 500 ms and retries
// at a later poll, so the tasks such an operator may be waiting for keep running -- and once that
// refusal repeats, it is reported as what it is (`consecutiveGiveUps_`: the heap is not being
// collected). After a collection the next one starts no sooner than twice the time it took.
//
// A full birth space only asks for a collection and lets the object be born old, so one runs only
// where a thread polls a safepoint -- and graph work polls through this handshake, not straight
// into the allocator, or the world is not stopped while it collects.
// The part of a run that one fault ends (docs/design/evaluation/evaluation.cn.md, 6). The run has
// a root domain; every fault-isolation node opens one for the call it makes. Tasks belong to
// the domain of the thread that started them (ThreadState::faultDomain). A fault is carried
// to the end of its domain as an exception; which of several concurrent faults that is, is
// decided where their repetition waited for them (the split range's join in handoff.cpp).
struct FaultDomain {
    // Fault-isolation boundaries open around the domain (0: the root domain).
    uint32_t isolationDepth = 0;
};

class GcGate {
  public:
    struct alignas(64) ThreadState {
        // The fault domain of what this thread is running (nullptr: the root domain).
        FaultDomain *faultDomain = nullptr;
        std::atomic<bool> active{false};
        uint32_t depth = 0;
        // Calls of graphs now open on this thread's native stack (for the diagnostic of a
        // recursion that is too deep).
        uint32_t callDepth = 0;
        // This thread is running a repetition's round -- one range of an EACH or LOOP whose rounds
        // the pool split (`runEachRangeTask` in handoff.cpp, the only place a round runs). Set
        // there, inherited by the
        // tasks the round starts, and read by the run's scope question: a round is already the
        // answer a repetition got from the pool, and the scopes inside it are that round's work,
        // so they are measured by their own size (the floor) rather than by the presence of a call
        // the way a scope of the caller's own walk is.
        bool inRound = false;
        // The program whose environment table this activation reads: a call through a function
        // value enters the program the value names, and every by-name callee inside that
        // activation is read in the same table. Inherited by tasks and handed-out calls, like
        // the depth above. nullptr: the run's main program, or the program that holds the graph.
        const camel::runtime::Program *program = nullptr;
        // Bounds of this thread's native stack (0: unknown).
        uintptr_t stackLow  = 0;
        uintptr_t stackHigh = 0;
    };

    static GcGate &instance();
    // The calling thread's state, registered on first use and kept for the process lifetime.
    ThreadState &self();

    void enter(ThreadState &ts) {
        if (ts.depth++ != 0) {
            return;
        }
        for (;;) {
            ts.active.store(true, std::memory_order_seq_cst);
            if (!stopRequested_.load(std::memory_order_seq_cst)) [[likely]] {
                return;
            }
            ts.active.store(false, std::memory_order_seq_cst);
            waitForCollector();
        }
    }
    void leave(ThreadState &ts) {
        if (--ts.depth == 0) {
            ts.active.store(false, std::memory_order_release);
        }
    }
    // True when a collection is pending or a collector is waiting for the regions to empty:
    // a thread inside a region should leave it at its next safepoint. Two plain loads.
    bool collectorWanted() const {
        return stopRequested_.load(std::memory_order_relaxed) ||
               camel::core::mm::detail::autoSpaceSafepointSlowPath.load(std::memory_order_relaxed);
    }
    // Safepoint poll; the calling thread must be outside every region.
    void poll(ThreadState &ts, std::string_view reason) {
        if (camel::core::mm::detail::autoSpaceSafepointSlowPath.load(std::memory_order_acquire))
            [[unlikely]] {
            collect(ts, reason);
        }
    }

    // What the gate did since the last resetStats(). Printed at the end of a run of the
    // scheduler when CAMEL_TF_GC_STATS is set (see reportStats), so that a test can check that
    // collections really ran while flows were running.
    struct Stats {
        std::atomic<uint64_t> pendingPolls{0};      // polls that found work for the collector
        std::atomic<uint64_t> collections{0};       // collections the allocator performed
        std::atomic<uint64_t> collectionsInFlow{0}; // ... while a flow was running
        std::atomic<uint64_t> emptySafepoints{0};   // world stopped, allocator had nothing to do
        std::atomic<uint64_t> cappedPolls{0};       // skipped: too soon after the last collection
        std::atomic<uint64_t> gaveUp{0};            // another thread stayed in a region for 500 ms
        std::atomic<uint64_t> backoffPolls{0};      // skipped: backing off after giving up
        std::atomic<int64_t> waitNs{0};             // time spent waiting for the other threads
        std::atomic<int64_t> maxWaitNs{0};
        std::atomic<int64_t> collectNs{0}; // time spent inside the allocator's safepoint
    };
    void resetStats();
    // One line: "[prl] gc: pending_polls=.. collections=.. in_flow=.. ...".
    void reportStats(std::ostream &os) const;
    // Whether this run's collections may be paced (the gate's default; the `gc_stress`
    // parameter of the pass turns the pacing off). Set where a run starts; read by every poll.
    void setCollectionsPaced(bool paced) {
        collectionsPaced_.store(paced, std::memory_order_relaxed);
    }
    bool collectionsPaced() const { return collectionsPaced_.load(std::memory_order_relaxed); }
    // A flow is running on the executor (nested flows count once each). Statistics only: the
    // gate does not decide by it.
    void flowStarted() { flowsRunning_.fetch_add(1, std::memory_order_relaxed); }
    void flowEnded() { flowsRunning_.fetch_sub(1, std::memory_order_relaxed); }

  private:
    void collect(ThreadState &ts, std::string_view reason);
    void waitForCollector();

    std::atomic<bool> stopRequested_{false};
    // No poll before this time: backing off after the collector gave up.
    std::atomic<int64_t> retryAfterNs_{0};
    // No collection before this time: the cap after a collection.
    std::atomic<int64_t> capUntilNs_{0};
    // Pacing is the default of every run; a run whose work *is* the collection stress turns it
    // off (`gc_stress=true`; the head of test/plans/stress/mm/gc_collections.plan.toml says what
    // that cost).
    std::atomic<bool> collectionsPaced_{true};
    // Give-ups in a row: reset by a collection, raised by every refusal. The escalation
    // diagnostic reads it.
    std::atomic<uint64_t> consecutiveGiveUps_{0};
    std::atomic<int64_t> flowsRunning_{0};
    Stats stats_;
    std::mutex collectorMutex_;
    std::mutex registryMutex_;
    std::vector<std::unique_ptr<ThreadState>> threads_;
};

// A region of the constructing thread, entered and left any number of times; left on
// destruction.
class GcRegion {
  public:
    GcRegion() : gate_(GcGate::instance()), ts_(gate_.self()) {}
    ~GcRegion() { leave(); }
    GcRegion(const GcRegion &)            = delete;
    GcRegion &operator=(const GcRegion &) = delete;

    void enter() {
        if (!held_) {
            gate_.enter(ts_);
            held_ = true;
        }
    }
    void leave() {
        if (held_) {
            gate_.leave(ts_);
            held_ = false;
        }
    }
    void poll(std::string_view reason) {
        if (!held_ && ts_.depth == 0) {
            gate_.poll(ts_, reason);
        }
    }
    // Whether a collector wants the regions empty: two plain loads, and the question a region asks
    // before it pays for leaving and entering at a safepoint (`safepoint` below).
    bool collectorWanted() const { return gate_.collectorWanted(); }
    // A safepoint between two pieces of leaf work, where every live value is in a frame. The
    // region stays held unless a collector wants in: entering and leaving it are sequentially
    // consistent stores, and a graph that does a few built-in operators between two
    // safepoints paid for them at every call and every branch. The collector waits no longer
    // than before for a thread that runs calls and branches (it gives up after 500 ms).
    void safepoint(std::string_view reason) {
        if (!held_) {
            poll(reason);
        } else if (gate_.collectorWanted()) [[unlikely]] {
            leave();
            poll(reason);
        }
    }
    GcGate::ThreadState &thread() { return ts_; }

  private:
    GcGate &gate_;
    GcGate::ThreadState &ts_;
    bool held_ = false;
};

class BytecodeHandoff;

namespace camel::execute {
class WorkPool;
}

/// Settings of a run of std::prl, the parameters of the pass (`std::prl fanout_all=true`).
struct PrlOptions {
    /// Hand every independent chain to the pool and ignore whether a worker is free: the comparison
    /// reading, for a test that must hand chains out whatever the pool happens to be doing.
    bool fanOutAll = false;
    /// 1: print the task graphs and collections of the run when it ends; 2: also one line per
    /// collection.
    int gcStats = 0;
    /// This run's work is the collection stress (`gc_stress=true`): serve every collection it
    /// asks for one for one, instead of letting the gate pace them. The gate otherwise starts
    /// the next collection no sooner than twice the time the last one took, which holds the
    /// collector at a third of a production run.
    bool gcStress = false;
    /// One line about the hand-off of this run's calls, on stderr, when it ends (`stats=true`):
    /// how many were offered to a worker, how many a worker took, and how many were therefore run
    /// by the thread that offered them.
    bool stats = false;
    /// One line about the hosted wait path, on stderr, when the run ends (`wait_stats=true`):
    /// the counts in a profile build, the line that names them as not recorded in a Release one.
    bool waitStats = false;
    /// One line per repetition of the graph's plan, on stderr, when the plan is built
    /// (`plan_print=true`): the chains the rounds' body cuts into and whether the rounds may be
    /// arranged freely (`camel/execute/fork_points.h`). Off: nothing is written, so every other
    /// run's output stays as it was.
    bool planPrint = false;
    /// Run the graphs' hot paths as native code (`jit=true`): the same on-demand JIT as
    /// `std::jit`, on the bytecode this scheduler's image holds. Off: every graph stays on the
    /// interpreter.
    bool jit = false;
    /// A blocking operator leaves its GC region for the wait (`blocking_leaves=true`, the
    /// default), so that a worker inside a sleep or a device synchronise does not stop the
    /// world; off: the wait holds the region, the collector gives up waiting for it, and the
    /// escalation diagnostic reports the refusals.
    bool blockingLeaves = true;
};

class PrlSchedPass : public RuntimeGraphSchedulePass {
  public:
    void setOptions(const PrlOptions &options) { options_ = options; }
    const PrlOptions &options() const { return options_; }

    /// `max_concurrent_tasks` = 0: the thread limit of the context (`-t`), else the number of
    /// hardware threads.
    // Constructor and destructor are out of line (handoff.cpp): the pass owns a
    // BytecodeHandoff, which is an incomplete type here.
    PrlSchedPass(const ctx::context_ptr_t &ctx, size_t max_concurrent_tasks = 0);
    ~PrlSchedPass() override;

    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;

    /// Runs the pipeline's function value as the entry, with the captures the value carries
    /// bound into the root frame of the graph it names. `std::prl` as an entry takes this path:
    /// its bytecode interpreter fills the frame from the value, and a program with a JOIN or a
    /// keyed repetition falls back to the node VM's same entry. The fill is
    /// `camel::execute::bindEntryFunctionCaptures`, shared with `std::nvm`, `std::fvm` and
    /// `std::jit`.
    const Function *applyWithFunction(
        const camel::runtime::Program *program, const Function *function,
        std::ostream &os) override;

    ctx::EachFramePool framePool_{1 * camel::core::mm::MB};
    /// The run's worker count, from workerCount; the WorkPool of the chains uses it.
    size_t workers_ = 1;

  private:
    /// The executor's worker count: what the run may use, capped by the cores it may run on.
    ///
    /// Two rules, both about a run that cannot use more threads than it has cores:
    ///
    /// - A request above the permitted cores starts workers that have nothing to run but still
    ///   take their turns on the cores that are left (`-t 40` under a mask of twenty started 41
    ///   threads before this). The pool is capped at `hardwareThreadCount()`, which is the mask's
    ///   count, not the machine's.
    /// - A count of one means the run is single-threaded: one worker and the thread that drives
    ///   it. Worker stacks are sized by `BigStackThread` (`work_pool.cpp`); an idle worker sleeps
    ///   after a burst of four, so it no longer spends the run's wall time stealing from the core
    ///   the serial part is on.
    static size_t workerCount(const ctx::context_ptr_t &ctx, size_t requested) {
        const size_t permitted = std::max<size_t>(1, ctx::hardwareThreadCount());
        const size_t wanted = requested != 0 ? requested : (ctx ? ctx->threadLimit() : permitted);
        return std::min(std::max<size_t>(1, wanted), permitted);
    }

    std::mutex freedMutex_;
    std::unique_ptr<camel::runtime::FreedGraphWatch> freedGraphs_;
    /// Graphs whose frame arena could not be dropped when they were freed (a frame of it was still
    /// active). Asked again on the next entry into the drop; a pointer here is only a key.
    std::vector<camel::runtime::GCGraph *> pendingArenaRetire_;
    void dropFreedGraphs();
    /// The programs whose graphs the run executes: the one it started from, and those of the
    /// function values it meets.
    camel::execute::RunPrograms programs_;

    /// The program an activation runs in: the one its function value named, when that program
    /// holds the graph, else the run's answer for a graph no value names. Every by-name callee in
    /// the activation is read in this table.
    const camel::runtime::Program &
    activeProgram(const GcGate::ThreadState &thread, const camel::runtime::GCGraph *graph) const;
    // The fault domain of everything outside a fault-isolation boundary. A failure in it ends
    // the run.
    FaultDomain rootDomain_;
    FaultDomain &domainOf(const GcGate::ThreadState &thread) {
        return thread.faultDomain ? *thread.faultDomain : rootDomain_;
    }
    // What a failure stops, for a fault that is isolated and for one that ends the run alike
    // (design principles 4.2): tasks that have started run to their end (with everything
    // they start), tasks that have not started do not start, and whoever started the flow
    // waits for all that started before the failure goes on. There is no preemption and no
    // flag polled by running code: a scope skips its remaining chains (FlowInstance::failed),
    // and a repetition skips the rounds after the smallest faulting index it
    // knows (the split range's join in handoff.cpp).

    // The limit on calls open at once that are not tail calls: the option, the environment
    // or the default, as on the other schedulers (camel/execute/limits.h). 0 only without a
    // context: the native stack alone then bounds a recursion. The count follows a call
    // across threads: a task continues from the open calls of the thread that started it
    // (ThreadState::callDepth).
    size_t maxRecursionDepth_ = 0;
    // Describes `fault` at node `nodeRef` of `graph` (at the graph when the node has no source
    // position) and throws the diagnostic. `origin`, when the node says nothing, is the place to
    // report instead: a repetition's own bookkeeping -- counting its rounds, binding an element --
    // raises a fault with no node behind it (`requireHostElements("each")`), and that place is the
    // repetition's own. Nothing is recorded here: element functions that
    // run concurrently can fault together, and of their faults the one of the smallest
    // element index is reported (design principles 4.2; the split range's join), by the outer index
    // first for nested operators. The fault that arrives at the entry of the run is recorded
    // there; the one that arrives at a fault-isolation node becomes its error value.
    PrlOptions options_;

    // ---- Granularity ----------------------------------------------------------------------
    //
    // One rule decides both width and depth: a piece of work is handed to the pool when the thread
    // that would hand it out has a step of its own to run while the piece is out -- the caller does
    // not wait for it -- and a worker is free at that moment; otherwise it runs where it is (design
    // principles 4.2, work-first). Nothing about the piece is read to answer it -- not how deep in
    // a recursion it sits, not where it was entered from, not how much the plan guessed it costs.
    //
    // The first half is the plan's own dependency and no other place asks it: a scope runs as a
    // task graph when its planner chains leave at least two with no path between them (the
    // structure the plan already reports), the step that called it does not wait for it
    // (`PlanItem::nextWaits`, the item the caller's list puts after it), and a worker is free. The
    // ordered operators are the shape that always fails the middle test, not a case of their own:
    // the join of their step is the step after it. The reservation (`reserveFreeWorker`) is the
    // other half: one question about the pool, asked once, and the counters it reports are the same
    // question's answers
    // (`[prl] grain`, prl_sched.cpp). There is no other place a piece of work is asked about.
    //
    // `fanout_all` is the comparison reading, not a second rule: it hands every independent scope
    // out and ignores the free-worker answer, so a test can make the scheduler build task graphs
    // without depending on how busy the pool happens to be.
    bool fanOutAll_ = false;
    // Task graphs run since the pass started: scopes, and unordered operators that asked for
    // helpers (reported with CAMEL_TF_GC_STATS). Counted in the profile build only, one record per
    // thread (camel/profile/counters.h) and summed when the line is printed: a Release build has no
    // counter here at all, and the run's line says so instead of printing a zero.
    camel::profile::counters::ThreadCounts taskGraphBaseline_;
    // The run's own clock: what `reportThreads` prints the run's wall and the per-participant time
    // columns from, and what `reportJoinWait` divides by; and the calling thread's CPU clock when
    // that clock started, for the row a run without a pool reads from it.
    int64_t threadReportStartNs_ = 0;
    std::uint64_t threadCpuStartNs_ = 0;
    // What each thread did with its time and where a run can wait: one line per reading group the
    // profile build keeps (per thread, the pool's own/help/stopped times and CPU time against the
    // run's wall; the frame pool's traffic; the GC gate's waits). `pool` is the run's work pool, or
    // null when the run has none (one worker, no chain to hand off). A Release build prints the
    // line that says these are not recorded instead of a zero.
    void reportThreads(camel::execute::WorkPool *pool);
    // The wait for a handed-off activation, in the shape the workstation's runner reads it:
    // `[prl-join] join_wait_ns=<n> workers=<n> wall_ns=<n>` and the reporting thread's own
    // `[prl-join-main] join_wait_ns=<n> wall_ns=<n>`. Printed by every profile run of this pass,
    // not only by the ones that ask for `gc_stats`: it is the reading, not a diagnostic counter.
    void reportJoinWait();

    // ---- Bytecode hand-off (handoff.h, handoff.cpp) ---------------------------------------
    //
    // Every graph the run can reach is compiled into one image before the run starts
    // (prepareBytecodeHandoff): there is no classification of serial and non-serial graphs and no
    // fallback to the node-by-node walk. The entry graph runs on the calling thread's interpreter
    // and each graph call enters the interpreter of the thread that makes it. At P > 1 the image's
    // chain instructions (FORK, JOINCHAIN, ENDCHAIN) hand the independent chains of a region to a
    // WorkPool of the run's width, and an atomic region takes its locks, with the same plan's
    // forks as the other back ends; at P = 1 those instructions fall through and the image runs
    // the plan's order. A graph created during the run is appended to the image by the interpreter
    // that meets it, under the image's own lock, and its entry is looked up in the image rather
    // than in process-shared version state (fvm/hosted.cpp, fvm/fastvm.cpp#FastVMSchedPass::
    // graphEntryPc). A graph with a JOIN is still run by the node VM (PrlSchedPass::apply
    // refuses the hand-off for it): FastVM does not run joins yet.
    //
    // The pass parameters switch it: `std::prl bytecode=false` turns the hand-off off (every
    // graph is evaluated by the scheduler, as before 4.3.3), `linear=true` asks for the
    // node-by-node evaluator, and `diag=true` prints the plan's decision per graph. It is also off
    // while an execution observer or the inspection mode is active. (The environment variables
    // these three names once were -- CAMEL_TF_BYTECODE, CAMEL_TF_LINEAR, CAMEL_TF_DIAG -- are
    // gone: pass settings are pass parameters since the standard library declares them, std.cml.)
    std::unique_ptr<BytecodeHandoff> handoff_;
    /// The entry function value `applyWithFunction` was asked for, rooted for this run because
    /// it lives on the heap and moves at safepoints. The root frame's captures are read from
    /// this root at the fill, never from a pointer kept across a safepoint.
    std::shared_ptr<camel::core::mm::RootHandle> entryFunctionRoot_;
    /// Compiles every graph reachable from `root` into one image that admits graphs created at run
    /// time, and records the entry of every compiled graph in its plan. On the thread that starts
    /// the run, before any graph is evaluated.
    void prepareBytecodeHandoff(camel::runtime::GCGraph *root);
    /// Calls `target` on the calling thread and returns its value, inside `region`: on the bytecode
    /// interpreter. `fill(frame)` writes the arguments into the callee's frame (inside the region).
    template <typename Fill>
    slot_t callGraph(
        camel::runtime::GCGraph *target, GcRegion &region, Fill &&fill, bool allowWait = false,
        const camel::runtime::Program *calleeProgram = nullptr);

    // A fault boundary is a property of a graph, not of a node: a call that enters a graph whose
    // exit turns a fault into the error of the value it hands on (`GraphExitBehavior::
    // FaultsBecomeErrors`, a `try` block's body) is one activation of a fault domain, and a fault
    // that arises in it -- its own work and everything it starts -- becomes that error value
    // (design principles 3.6).
    static bool opensFaultBoundary(const camel::runtime::GCGraph *callee);
};
