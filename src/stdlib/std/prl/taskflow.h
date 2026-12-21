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
#include <taskflow/algorithm/for_each.hpp>
#include <taskflow/taskflow.hpp>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::core::context {

// Taskflow-specific concurrent frame allocator.
// Unlike the generic FramePool, this allocator tolerates concurrent
// acquire/release operations and out-of-order recycling across workers.
// Frames are kept per graph; every thread has its own short list of free frames of the graphs
// it runs, so a call takes and returns its frame without a lock (taskflow_frame_pool.cpp).
class TaskflowFramePool {
  public:
    explicit TaskflowFramePool(
        size_t chunkBytes = 1 * camel::core::mm::MB, size_t minChunkFrames = 8);
    ~TaskflowFramePool();

    TaskflowFramePool(const TaskflowFramePool &)            = delete;
    TaskflowFramePool &operator=(const TaskflowFramePool &) = delete;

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
// The part of a run that one fault ends (docs/technical/33_fault_isolation.md, 3.6). The run has
// a root domain; every fault-isolation node opens one for the call it makes. Tasks belong to
// the domain of the thread that started them (ThreadState::faultDomain). A fault is carried
// to the end of its domain as an exception; which of several concurrent faults that is, is
// decided where their operator waited for them (runEachInBlocks in taskflow.cpp).
struct TaskflowFaultDomain {
    // Fault-isolation boundaries open around the domain (0: the root domain).
    uint32_t isolationDepth = 0;
};

class TaskflowGcGate {
  public:
    struct alignas(64) ThreadState {
        // The fault domain of what this thread is running (nullptr: the root domain).
        TaskflowFaultDomain *faultDomain = nullptr;
        std::atomic<bool> active{false};
        uint32_t depth = 0;
        // Calls of graphs now open on this thread's native stack (for the diagnostic of a
        // recursion that is too deep).
        uint32_t callDepth = 0;
        // This thread is running a repetition's round -- one block of an EACH whose rounds the
        // pool split (`runEachInBlocks`, the only place a round runs). Set there, inherited by the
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

    static TaskflowGcGate &instance();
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
    // One line: "[taskflow] gc: pending_polls=.. collections=.. in_flow=.. ...".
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

/// One producer's walk over a region's nodes: where it stopped, the loop whose element it has to
/// hand out, and whether the round it just ran handed one out. A walk is resumed rather than
/// restarted, so the frames it holds keep what it computed before it stopped. The answer is a
/// field and not something a caller recomputes from `position`: a loop's rounds are run at the
/// events of the plan and the node only reads the state they left, so "did this round hand an
/// element out" is not the same question as "which node comes next".
class PrlRegionWalk {
  public:
    /// The node this walk goes on from.
    size_t position = 0;
    /// The loop whose element the next round hands out, or null between two producers.
    const camel::runtime::ExecLoop *producing = nullptr;
    /// The element the round just ran handed out; read only while `yielded` is true.
    slot_t answer{};
    /// Whether the round just ran handed an element out, as the loop's own pull answered.
    bool yielded = false;
    /// Whether the repetition was started in the frames this walk keeps. The first pull starts it
    /// -- `loopBegin` opens what the repetition reads through and sets its state -- and a pull
    /// after that goes on from the event the round it ended at handed back, so it must not start
    /// the repetition again.
    bool begun = false;

    /// Goes on from `from`, handing out the elements of `loop` when there is one.
    void resume(size_t from, const camel::runtime::ExecLoop *loop) {
        position  = from;
        producing = loop;
        yielded   = false;
        begun     = false;
    }
};

// A region of the constructing thread, entered and left any number of times; left on
// destruction.
class TaskflowGcRegion {
  public:
    TaskflowGcRegion() : gate_(TaskflowGcGate::instance()), ts_(gate_.self()) {}
    ~TaskflowGcRegion() { leave(); }
    TaskflowGcRegion(const TaskflowGcRegion &)            = delete;
    TaskflowGcRegion &operator=(const TaskflowGcRegion &) = delete;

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
    TaskflowGcGate::ThreadState &thread() { return ts_; }

  private:
    TaskflowGcGate &gate_;
    TaskflowGcGate::ThreadState &ts_;
    bool held_ = false;
};

class TaskflowBytecodeHandoff;

/// Settings of a run of std::prl, the parameters of the pass (`std::prl linear=true`).
struct TaskflowOptions {
    /// Evaluate every graph node by node, with no graph-level task. For comparison and diagnosis.
    bool linear = false;
    /// Hand every independent scope to the pool and ignore the free-worker answer: the comparison
    /// reading, for a test that must build task graphs whatever the pool happens to be doing.
    bool fanOutAll = false;
    /// Print the decision for every graph and the reason when a graph stays node by node.
    bool diag = false;
    /// Print the segments the plan cut (`segments=true`): how many items each holds, which
    /// segment depends on which, and where each operator lands. The plan is read, not changed.
    bool segments = false;
    /// Hand graphs that need no parallelism to the bytecode interpreter; off: every graph is
    /// evaluated by the scheduler itself.
    bool bytecode = true;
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
    /// A blocking operator leaves its GC region for the wait (`blocking_leaves=true`, the
    /// default), so that a worker inside a sleep or a device synchronise does not stop the
    /// world; off: the wait holds the region, the collector gives up waiting for it, and the
    /// escalation diagnostic reports the refusals.
    bool blockingLeaves = true;
    /// One line per repetition of the graph's plan, on stderr, when the plan is built
    /// (`plan_print=true`): the chains the rounds' body cuts into and whether the rounds may be
    /// arranged freely (`camel/execute/fork_points.h`). Off: nothing is written, so every other
    /// run's output stays as it was.
    bool planPrint = false;
};

class TaskflowExecSchedPass : public RuntimeGraphSchedulePass {
  public:
    void setOptions(const TaskflowOptions &options) { options_ = options; }
    const TaskflowOptions &options() const { return options_; }

    /// `max_concurrent_tasks` = 0: the thread limit of the context (`-t`), else the number of
    /// hardware threads.
    // Constructor and destructor are out of line (handoff.cpp): the pass owns a
    // TaskflowBytecodeHandoff, which is an incomplete type here.
    TaskflowExecSchedPass(const ctx::context_ptr_t &ctx, size_t max_concurrent_tasks = 0);
    ~TaskflowExecSchedPass() override;

    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
    void buildAndDump(
        const camel::runtime::Program *program, camel::runtime::GCGraph *graph, std::ostream &os);
    /// One consumption of a region recipe, opened for the loop that pulls its elements: the pass
    /// that runs the producer (`camel::core::exec::RegionOpener`, stream_activity.h). The walk runs
    /// the plan of the graph the recipe names from where the last pull stopped, so the frames it
    /// holds keep what it computed between two pulls.
    std::unique_ptr<camel::core::exec::StreamActivity>
    openRegion(const ::Stream &recipe, std::shared_ptr<TaskflowExecSchedPass> owner);

    tf::Taskflow mainFlow_;
    ctx::TaskflowFramePool framePool_{1 * camel::core::mm::MB};

  private:
    struct RuntimeBuildInfo {
        /// The plan the arms' nodes and joins were read from, held for the tasks that still ask it.
        std::shared_ptr<const camel::runtime::ExecPlan> execPlan;
        std::vector<uint8_t> skipNodes;
        std::vector<std::vector<camel::execute::RuntimeBranchArmRegion>> branchArms;
    };

    /// The executor's worker count: what the run may use, capped by the cores it may run on.
    ///
    /// Two rules, both about a run that cannot use more threads than it has cores:
    ///
    /// - A request above the permitted cores starts workers that have nothing to run but still
    ///   take their turns on the cores that are left (`-t 40` under a mask of twenty started 41
    ///   threads before this). The pool is capped at `hardwareThreadCount()`, which is the mask's
    ///   count, not the machine's.
    /// - A count of one means the run is single-threaded: one worker and the thread that drives it,
    ///   which is what Taskflow requires (`Executor::corun` from a thread that is not one of its
    ///   workers needs at least one). That worker is cheap now that an idle steal sleeps after a
    ///   burst of four (`cmake/TaskflowWorkerStack.cmake`); before the spin was cut, it spent the
    ///   run's wall time stealing from the core the serial part was on.
    static size_t workerCount(const ctx::context_ptr_t &ctx, size_t requested) {
        const size_t permitted = std::max<size_t>(1, ctx::hardwareThreadCount());
        const size_t wanted = requested != 0 ? requested : (ctx ? ctx->threadLimit() : permitted);
        return std::min(std::max<size_t>(1, wanted), permitted);
    }
    /// Runs `flow` to completion on the pass's executor, from any thread.
    void runOnExecutor(tf::Taskflow &flow);

    tf::Executor executor_;

    // ---- Graph-level task execution -------------------------------------------------------
    //
    // A graph is evaluated as the task graph its edges describe: two nodes run concurrently
    // unless a path of NORM, WITH or CTRL edges orders them. The static shape is a GraphPlan,
    // built once per graph from the same linear order and the same branch-arm ranges that the
    // node-by-node evaluator (and NodeVM) execute:
    //
    //   scope   the top level of a graph, or one arm of a branch
    //   item    one executable node of a scope, or a whole PICK..merge region (the PICK picks
    //           an arm at run time and that arm's scope runs inside the item)
    //   chain   a maximal run of items between which no concurrency is possible; one task
    //
    // An edge between nodes of different items orders the two items in their innermost common
    // scope. A scope whose items are totally ordered runs inline on the calling thread; any
    // other scope runs as a Taskflow graph (one task per chain) on the shared executor.
    enum class ItemKind : uint8_t { Leaf, Call, Mark, NativeCall, Branch };
    struct PlanItem {
        camel::runtime::gc_node_ref_t node = camel::runtime::kInvalidNodeRef;
        // The topo position the item starts at: the node's own for a leaf, call, mark or native
        // call, and the branch head for a branch item (whose items of the chosen arm run from
        // there and whose merge runs at the branch's merge position).
        uint32_t position                  = camel::runtime::ExecPlan::kNotInPlan;
        uint32_t branch                    = 0; // index into GraphPlan::branches (Branch items)
        ItemKind kind                      = ItemKind::Leaf;
        // FUNC in tail position: evaluated by the loop of evalGraph, not by a nested call.
        bool tailCall = false;
        // Comes after the tail value in the linear order (forwarding GATEs), or is the tail
        // merge: skipped once a tail call has replaced the rest of the graph.
        bool afterTail = false;
        // An operator of a module (not one of the built-in `:...` operators): it can run for
        // long or block, so the region is left after it and a waiting collector gets in. After
        // a built-in operator the region stays held until the next safepoint.
        bool leaveAfter = false;
        // The item the plan puts after this one *in the list this item is run from* waits for it:
        // a join. That next step is what the thread doing this item runs, so the work of this item
        // is not independent of the thread -- the caller can only wait for it, and design
        // principles 3.6 hands out only work the caller has something else to run beside
        // (`runScope`). Filled from the same edges the planner ordered the items with, once per
        // list: `PlanScope::items`, and again for the copies a chain holds (a chain's next item is
        // not the scope's next item). The ordered operators are the shape that makes it true every
        // round: `fold` and `foreach` start step i + 1 only after step i's value is in.
        bool nextWaits = false;
        // The item, in the list this item is run from, that first reads this item's value; the
        // list's size when nothing there does. A call handed to a worker is joined there, which is
        // where its value is first needed -- not at a fixed distance from the call. An argument
        // computed between two calls is an item of its own (the two children of a node are
        // `depth - 1`, then the call, twice over), and a join placed on it would take the first
        // child back before the second went out: the two children of one node would run one at a
        // time, which is the shape the two slots are there to avoid.
        uint32_t valueReadAt = 0;
    };
    struct FlowInstance {
        tf::Taskflow flow;
        ctx::Frame *frame                   = nullptr;
        std::atomic<uint32_t> *tailNode     = nullptr;
        std::atomic<uint32_t> *tailPosition = nullptr;
        std::mutex errorMutex;
        std::exception_ptr error;
        // A task of the flow has failed: its tasks that have not started do not start (they
        // may depend on what the failed one did not produce).
        std::atomic<bool> failed{false};
        // Calls open on the thread that runs the scope; its tasks continue from there.
        uint32_t parentDepth = 0;
        // The fault domain of the thread that runs the scope.
        TaskflowFaultDomain *parentDomain = nullptr;
        // Whether the scope is the work of a repetition's round: its tasks continue that answer
        // with it, like the depth and the domain above.
        bool parentInRound = false;
        // The program whose table this activation reads: its tasks continue that answer too.
        const camel::runtime::Program *parentProgram = nullptr;
    };
    struct PlanScope {
        std::vector<PlanItem> items; // linear order
        // Runs inline on the calling thread, in linear order: its items are totally ordered. Only
        // the dependency structure says this -- a scope whose items form a total order has no two
        // items to run beside each other, whatever the machine is -- and it says the same thing for
        // every step of it: the item after a step waits for that step (`PlanItem::nextWaits`), so
        // no step here is work the calling thread has something else to run beside. Read by the
        // run's scope question (it is the one-chain case) and by the plan's own print.
        bool sequential = true;
        std::vector<std::vector<PlanItem>> chains;             // parallel scopes only
        std::vector<std::pair<uint32_t, uint32_t>> chainEdges; // chain -> chain
        int32_t parentScope = -1;
        uint32_t parentItem = 0;
        uint32_t depth      = 0;
        // Prebuilt task graphs of this scope, reused by successive runs.
        std::mutex poolMutex;
        std::vector<std::unique_ptr<FlowInstance>> idle;
    };
    struct PlanBranch {
        camel::runtime::gc_node_ref_t pick = camel::runtime::kInvalidNodeRef;
        camel::runtime::gc_node_ref_t join = camel::runtime::kInvalidNodeRef;
        std::vector<int32_t> armScopes; // -1: the arm runs nothing
    };
    // An operator node: where its with and norm arguments are in GraphPlan::operArgs.
    struct PreparedOper {
        uint32_t withBegin = 0;
        uint32_t normBegin = 0;
        uint32_t end       = 0;
        bool prepared      = false;
        // Its declaration says the kernel may run outside the GC region
        // (`sem::OperatorSemantics::outsideRegionKernel`). A fact of the graph version, read once
        // here like the two declarations above so the call itself asks nobody.
        bool outsideRegionKernel = false;
        // Its declaration says the result arrives later (`sem::OperatorSemantics::arrivesLater`):
        // the node is complete when the runtime's table takes the arrival, not when a kernel
        // returns. Read once here, like the declaration above, so the walk asks nobody and the
        // structured path can refuse the graph while it is being planned.
        bool arrivesLater = false;
    };
    static constexpr size_t kNoBytecode = std::numeric_limits<size_t>::max();
    /// How an operator's declaration says it is run, cached beside the operator facts: a plain
    /// kernel the prepared call owns, a marked operator whose element calls the scheduler runs
    /// itself (`:mark/...`), or one that calls graphs and owns the region around the call. These
    /// are the two declarations `isMarked` and `callsGraphs`; the cache is a fact of the graph
    /// version, not a second kind table.
    enum class LinearOperMode : uint8_t {
        Plain,
        Marked,
        CallsGraphs,
    };
    /// One topo index, prepared: what the walk does there and everything the call needs, read
    /// from the graph version once when the plan is built rather than once per node per round.
    /// `action` is the shared classifier's answer (`nodeActionOf`), so the linear paths dispatch
    /// through `dispatchNode` rather than a kind switch of their own. A data or port node is
    /// `Value` and its step is left empty; the walk still meets it in `topo` (the arms' till/skip
    /// bookkeeping counts positions), so there is one step a topo index.
    ///
    /// What the operator call would otherwise re-derive per call, per round: the data slot the
    /// result is published in (`dataIndexOf`), the two argument spans (`plan.opers`), the result
    /// type and the node's attributes (two `GCGraph` chunk lookups), the operator's id
    /// (`setCallOperator`), whether the operator calls graphs (a table lookup -- a fact of the
    /// version) and whether its position has rows to apply (two plan vectors). `operMode` keeps
    /// the marked/callsGraphs classification the old linear action table carried; the range path
    /// still reads it for a `Shaped` operator, which it runs by its declarations, while the whole
    /// walk and the node body run the shape fast path.
    struct LinearStep {
        camel::core::type::Type *resultType = nullptr; // setResultType, from the graph version
        uint32_t resultSlot                 = 0;       // where the call's value is published
        uint32_t withBegin                  = 0;       // indexes into plan.operArgs
        uint32_t normBegin                  = 0;
        uint32_t end                        = 0;
        uint32_t attrs                      = 0; // the node's attributes, as read then
        camel::core::OperId oper            = camel::core::kNoOper;
        camel::execute::NodeAction action   = camel::execute::NodeAction::Value;
        LinearOperMode operMode             = LinearOperMode::Plain;
        bool hasRows                        = false; // refActionsAt its position is not empty
        // Its declaration says the kernel may run outside the GC region
        // (`sem::OperatorSemantics::outsideRegionKernel`), read once with the rest of the facts.
        bool outsideRegionKernel = false;
    };
    struct GraphPlan {
        camel::runtime::GCGraph *graph = nullptr;
        // The execution plan of the graph version, shared with the other back ends. Held here,
        // not borrowed: the store that keeps the fact may let it go while this plan still runs on
        // it -- two workers that meet a graph for the first time both compute the plan, and the
        // second to publish replaces the entry and releases the first -- and a bare pointer would
        // then read a released plan (`shared`, below, is the reader's view of it).
        std::shared_ptr<const camel::runtime::ExecPlan> execPlan;
        const camel::runtime::ExecPlan *shared = nullptr;
        // False: the graph does not fit the scope model (or task graphs are switched off); it
        // is evaluated node by node in linear order, its calls still as task graphs.
        bool structured = false;
        // Why the graph stayed node by node ("it has a loop", "an edge runs against the linear
        // order", ...); empty while it is structured.
        std::string refusal;
        std::vector<std::unique_ptr<PlanScope>> scopes; // [0]: top level
        std::vector<PlanBranch> branches;
        std::vector<camel::runtime::gc_node_ref_t> topo;
        /// Per repetition of the execution plan: 1 when its rounds may run in blocks on the pool
        /// (an EACH whose regions hold no other repetition and no tail call), 0 when it must run
        /// the linear way. Filled when the plan is built, read by the linear walk without a lock.
        std::vector<uint8_t> eachInBlocks;
        camel::runtime::gc_node_ref_t lastNode = camel::runtime::kInvalidNodeRef;
        bool lastNodeIsBranchValue             = false;
        bool anchorOk                          = false;
        // The FUNC nodes in tail position (sorted): the tail value itself, or a call whose
        // result reaches the tail merge only through forwarding GATEs and nested merges, with
        // nothing of its arm running after it (the rule NodeVM and FastVM use).
        std::vector<camel::runtime::gc_node_ref_t> tailCalls;
        // Per node ref: where an operator reads its arguments. The function the operator resolves
        // to is kept beside it, in this scheduler's own table for the graph version
        // (`resolvedOpers`), once the node has run.
        std::vector<PreparedOper> opers;
        std::vector<camel::runtime::gc_data_idx_t> operArgs;
        /// Per topo index: what the linear walk does there. The walk meets the same nodes every
        /// round of an `each`; looking their kind and their operator's declarations up again in
        /// each round is what a repetition of tiny rounds paid for 55-60 ns a node (see
        /// runNodesInRange). One step a topo index, filled in buildGraphPlan: the action, and
        /// everything the operator's call needs read from the same graph version.
        std::vector<LinearStep> linearSteps;
        /// The `ExecNode` records the shared classifier reads, by topo index, built once with the
        /// plan instead of once per node: the linear and range paths take their action from
        /// `linearSteps`, and the node body reads the record here instead of rebuilding it per
        /// task. They borrow the graph and this plan's shared arrays, which the plan holds for as
        /// long as it lives.
        std::vector<camel::runtime::ExecNode> execNodes;
        /// The function of each operator node, by node reference, resolved the first time the node
        /// runs: null until then. A plan is a value and keeps no table a back end writes in place,
        /// so the table a run fills in is the run's, kept with the graph version it belongs to.
        std::unique_ptr<std::atomic<operator_t>[]> resolvedOpers;
        // As an element function of a higher-order operator: 1 when everything the graph can
        // reach is built-in operators and direct calls without recursion (the work of an
        // element is then bounded by the size of the graphs), 0 when not, -1 until asked
        // (boundedLight).
        std::atomic<int8_t> boundedLightState{-1};
        // Where the bytecode of the graph starts when the graph is *serial* and is handed to
        // the bytecode interpreter ("Bytecode hand-off" below); kNoBytecode when the scheduler
        // evaluates it. Written once before the run starts, never after.
        size_t bytecodeEntry = kNoBytecode;
        bool isTailCall(camel::runtime::gc_node_ref_t ref) const {
            return std::binary_search(tailCalls.begin(), tailCalls.end(), ref);
        }
    };

    std::shared_mutex plansMutex_;
    std::unordered_map<camel::runtime::GCGraph *, std::unique_ptr<GraphPlan>> plans_;
    // Tells the plans of this run apart from those of an earlier run (or another pass) in the
    // per-thread plan caches of planFor; never 0.
    std::atomic<uint64_t> planEpoch_{nextPlanEpoch()};
    /// The graphs the context freed since the plans and the heavy answers were kept: both are keyed
    /// by the graph's address, which the space hands to the next graph it builds.
    std::unique_ptr<camel::runtime::FreedGraphWatch> freedGraphs_;
    /// Graphs whose frame arena could not be dropped when they were freed (a frame of it was still
    /// active). Asked again on the next entry into the drop; a pointer here is only a key.
    std::vector<camel::runtime::GCGraph *> pendingArenaRetire_;
    /// Drops what the plans and the heavy answers hold for the graphs freed since the last call.
    void dropFreedGraphs();
    static uint64_t nextPlanEpoch();
    /// The programs whose graphs the run executes: the one it started from, and those of the
    /// function values it meets.
    camel::execute::RunPrograms programs_;

    /// The program an activation runs in: the one its function value named, when that program
    /// holds the graph, else the run's answer for a graph no value names. Every by-name callee in
    /// the activation is read in this table.
    const camel::runtime::Program &activeProgram(
        const TaskflowGcGate::ThreadState &thread, const camel::runtime::GCGraph *graph) const;
    // The fault domain of everything outside a fault-isolation boundary. A failure in it ends
    // the run.
    TaskflowFaultDomain rootDomain_;
    TaskflowFaultDomain &domainOf(const TaskflowGcGate::ThreadState &thread) {
        return thread.faultDomain ? *thread.faultDomain : rootDomain_;
    }
    // What a failure stops, for a fault that is isolated and for one that ends the run alike
    // (design principles 3.6): tasks that have started run to their end (with everything
    // they start), tasks that have not started do not start, and whoever started the flow
    // waits for all that started before the failure goes on. There is no preemption and no
    // flag polled by running code: a scope skips its remaining chains (FlowInstance::failed),
    // and a repetition skips the rounds after the smallest faulting index it
    // knows (runEachInBlocks).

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
    // element index is reported (design principles 3.6; runEachInBlocks), by the outer index
    // first for nested operators. The fault that arrives at the entry of the run is recorded
    // there; the one that arrives at a fault-isolation node becomes its error value.
    [[noreturn]] void raiseFault(
        const camel::core::error::RuntimeFault &fault, camel::runtime::GCGraph *graph,
        camel::runtime::gc_node_ref_t nodeRef, uint64_t origin = 0);
    // Raises MaxRecursionDepthExceeded at the call `callNode` of `callerGraph` when one more
    // open call would exceed the limit or the native stack of the thread.
    void requireCallRoom(
        TaskflowGcGate::ThreadState &thread, camel::runtime::GCGraph *callerGraph,
        camel::runtime::gc_node_ref_t callNode);
    TaskflowOptions options_;
    // options_.linear for the run in progress.
    bool forceLinear_ = false;

    // ---- Granularity ----------------------------------------------------------------------
    //
    // One rule decides both width and depth: a piece of work is handed to the pool when the thread
    // that would hand it out has a step of its own to run while the piece is out -- the caller does
    // not wait for it -- and a worker is free at that moment; otherwise it runs where it is (design
    // principles 3.6, work-first). Nothing about the piece is read to answer it -- not how deep in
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
    // (`[taskflow] grain`, taskflow.cpp). There is no other place a piece of work is asked about.
    //
    // `fanout_all` is the comparison reading, not a second rule: it hands every independent scope
    // out and ignores the free-worker answer, so a test can make the scheduler build task graphs
    // without depending on how busy the pool happens to be.
    bool fanOutAll_ = false;
    std::mutex heavyMutex_;
    std::unordered_map<camel::runtime::GCGraph *, bool> heavyGraphs_;
    // Whether a graph's body, or the body of a graph it calls, holds a higher-order operator, a
    // module operator or a call of a function value. Not a granularity judgement: it decides
    // whether a graph is a leaf the bytecode hand-off may run whole (`boundedLight`), which is a
    // question about what the graph does, not about how much of it there is.
    bool graphIsHeavy(camel::runtime::GCGraph *graph);
    bool boundedLight(GraphPlan &plan);
    // Task graphs run since the pass started: scopes, and unordered operators that asked for
    // helpers (reported with CAMEL_TF_GC_STATS). Counted in the profile build only, one record per
    // thread (camel/profile/counters.h) and summed when the line is printed: a Release build has no
    // counter here at all, and the run's line says so instead of printing a zero.
    camel::profile::counters::ThreadCounts taskGraphBaseline_;
    // The same records one per thread, and the run's own clock: what `reportThreads` needs to print
    // each thread's busy time for this run and what is left of the run's wall after it.
    std::vector<camel::profile::counters::ThreadCounts> threadBaseline_;
    int64_t threadReportStartNs_ = 0;
    // What each thread did with its time and where a run can wait: one line per reading group the
    // profile build keeps (per-thread busy time against the run's wall, the frame pool's traffic,
    // the GC gate's waits). A Release build prints the line that says these are not recorded
    // instead of a zero.
    void reportThreads();
    // The wait for a handed-off activation, in the shape the workstation's runner reads it:
    // `[prl-join] join_wait_ns=<n> workers=<n> wall_ns=<n>` and the reporting thread's own
    // `[prl-join-main] join_wait_ns=<n> wall_ns=<n>`. Printed by every profile run of this pass,
    // not only by the ones that ask for `gc_stats`: it is the reading, not a diagnostic counter.
    void reportJoinWait();
    // Task graphs this run has on the pool right now: the reservation behind the granularity rule.
    // A scope is handed out only while this is below `workers - 1` (the caller keeps its own share
    // and waits for the rest), and a scope whose reservation is refused runs inline on the thread
    // that reached it. The reservation is the fetch_add itself, so two threads that read the count
    // before either wrote it cannot both take a task.
    std::atomic<uint64_t> taskGraphsInFlight_{0};
    // Reserves one worker for a task graph: false when every worker but the caller's own share is
    // already committed (the scope then runs inline).
    bool reserveFreeWorker();
    // How many blocks a repetition may be cut into right now: the workers that are free, the
    // caller's own share included. Read where a repetition is handed to the pool (runEachInBlocks),
    // never stored as a limit.
    size_t freeWorkerSlots() const;

    // ---- Bytecode hand-off (handoff.h, handoff.cpp) ---------------------------------------
    //
    // Design principles 9.10: the parallel scheduler hands subgraphs that have nothing to
    // parallelise to the bytecode interpreter. Walking a graph node by node costs 4 to 6 times
    // what its bytecode costs, and where no two things can run at once that is all the
    // scheduler adds.
    //
    // A graph is *serial* when the scheduler would run all of it, and everything it calls, on
    // the calling thread in the linear order. Precisely, G is serial when every graph H that G
    // reaches through direct calls (G included) satisfies all of:
    //
    //   1. H has no higher-order operator (`:mark/...`: map, apply, filter, fold, scan,
    //      pairwise_fold, pairwise_scan, foreach, and the fault-isolation node). The unordered
    //      ones are where the scheduler runs elements concurrently; all of them call a function
    //      value.
    //   2. H has no call of a function value (CALL): the callee is not known before the run and
    //      may be a graph that is not serial.
    //   3. No scope of H's plan runs as a task graph (PlanScope::sequential holds for all):
    //      H has no two unordered items the granularity rule would hand out.
    //   4. Every operator of H is found without importing a module, and H has a frame layout:
    //      what the bytecode compiler needs. (An operator of a module that is imported only
    //      when first used, like `exit`, keeps its graph on the scheduler.)
    //
    // The property is closed under direct calls by definition, so bytecode never has to call
    // back into the scheduler: a serial graph reaches serial graphs only, through FUNC and TAIL
    // bytecodes that the interpreter runs itself. It is decided for every graph reachable from
    // the entry graph before the run starts (prepareBytecodeHandoff), and the serial graphs are
    // compiled then, once, into one image that is read-only while the workers run. A graph
    // created during the run (a gradient built at run time) is not in the image and stays on
    // the scheduler.
    //
    // P = 1 is the single execution path (prl-single-path 407): every graph the run can reach is
    // compiled into the image and the entry graph runs on the calling thread's interpreter; there
    // is no classification and no walk to fall back to. A graph created while the run runs is
    // appended to the same image by the interpreter that meets it, under the image's own lock,
    // and its entry is looked up in the image rather than in process-shared version state
    // (fvm/hosted.cpp, fvm/fastvm.cpp#FastVMSchedPass::graphEntryPc). P > 1 keeps the
    // classification above until the scheduler runs every graph that way.
    //
    // One kind of graph is added to the image although it is not serial: a body with a LOOP in it
    // cannot be cut into scopes at all, so a graph with a loop and nothing to split has no parallel
    // work to justify a walk, and walking it costs four to six times its bytecode (design
    // principles 9.10). Such a graph is compiled as one sequential run when conditions 1 to 4 hold
    // for it and its direct callees, with "an operator has no body" not asked: a CAST, a COPY, a
    // FILL and an ACCS are compiled by the compiler itself. It is the strict rule that decides
    // what else stays; the addition is stated at "A loop with nothing to split" in handoff.cpp.
    //
    // The scheduler reaches a graph in two places: a call (callGraph: FUNC, CALL, an element
    // call of a higher-order operator, the call of the fault-isolation node, the entry graph)
    // and a tail call (the loop of evalGraph). Both look at GraphPlan::bytecodeEntry and enter
    // the interpreter of the calling thread instead of evalGraph. What the two sides agree on
    // at that boundary is written at TaskflowBytecodeHandoff::call.
    //
    // The pass parameters switch it: `std::prl bytecode=false` turns the hand-off off (every
    // graph is evaluated by the scheduler, as before 4.3.3), `linear=true` asks for the
    // node-by-node evaluator, and `diag=true` prints the decision per graph. It is also off while
    // an execution observer or the inspection mode is active. (The environment variables these
    // three names once were -- CAMEL_TF_BYTECODE, CAMEL_TF_LINEAR, CAMEL_TF_DIAG -- are gone:
    // pass settings are pass parameters since the standard library declares them, std.cml.)
    std::unique_ptr<TaskflowBytecodeHandoff> handoff_;
    /// P = 1 compiles every graph reachable from `root` into one image that admits graphs created
    /// at run time, and records the entry of every compiled graph in its plan. P > 1 classifies
    /// the graphs reachable from `root`, compiles the serial ones -- and the graphs of a loop
    /// with nothing to split, which run as one sequential call of the same image -- and records
    /// their entry in their plans. On the thread that starts the run, before any graph is
    /// evaluated.
    void prepareBytecodeHandoff(camel::runtime::GCGraph *root);
    /// Why `plan`'s graph cannot be serial by its own body (conditions 1 to 4 for H = the
    /// graph); empty when its body allows it.
    std::string_view serialObstacle(const GraphPlan &plan) const;
    /// Why `plan`'s graph cannot be one sequential bytecode run of its own: conditions 1 to 4
    /// again, except that a body-less operator (a CAST, a COPY, a FILL or an ACCS) is not an
    /// obstacle, because the compiler compiles those nodes itself. Asked of the graphs a loop
    /// adds to the image ("A loop with nothing to split", handoff.cpp), never of the serial set.
    std::string_view compilableObstacle(const GraphPlan &plan) const;
    /// The two above, with the rule about a body-less operator chosen by `requireOperatorBodies`.
    std::string_view obstacleOf(const GraphPlan &plan, bool requireOperatorBodies) const;
    /// Calls `target` on the calling thread and returns its value, inside `region`: on the
    /// bytecode interpreter when the graph is serial, else on a frame of the pool with
    /// evalGraph. `fill(frame)` writes the arguments into the callee's frame (inside the
    /// region). The caller has counted the call (OpenCall). `plan`: of `target`, when known.
    // `callerWaitsOnCall`: the step the calling thread runs after this call waits for it, read by
    // `runScope` for the callee graph's entry scope (design principles 3.6).
    template <typename Fill>
    slot_t callGraph(
        camel::runtime::GCGraph *target, GraphPlan *plan, TaskflowGcRegion &region, Fill &&fill,
        bool callerWaitsOnCall = false, bool allowWait = false,
        const camel::runtime::Program *calleeProgram = nullptr);

    GraphPlan *planFor(camel::runtime::GCGraph *graph);
    std::unique_ptr<GraphPlan> buildGraphPlan(camel::runtime::GCGraph *graph);
    void buildStructuredPlan(GraphPlan &plan);
    /// `segments=true`: print what buildStructuredPlan cut, one line per segment, per chain and
    /// per edge between chains, then one line per operator saying where it landed.
    void printSegments(const GraphPlan &plan) const;

    slot_t evalGraphTF(camel::runtime::GCGraph *graph, ctx::Frame *frame);
    // Evaluates `graph` on `frame`, tail calls included. May be entered inside `region`;
    // returns inside it, so the caller stores the result before a collection can run.
    // `plan`: the plan of `graph` when the caller has it. `callerWaitsOnCall`: the step the calling
    // thread runs after this call waits for it (there is nothing else for that thread to run),
    // which `runScope` reads for the graph's entry scope.
    slot_t evalGraph(
        camel::runtime::GCGraph *graph, ctx::Frame *frame, TaskflowGcRegion &region,
        GraphPlan *plan = nullptr, bool callerWaitsOnCall = false);
    // The three below take the calling thread's region in whatever state it is and leave it in
    // whatever state their last step needed. `tailNode` receives the FUNC node of a tail call and
    // `tailPosition` the position it was chosen at; the position is stored before the node, so a
    // reader that sees the node also sees the position.
    // `callerWaitsOnThisItem`: for a graph's entry scope, whether the step the calling thread runs
    // after the call that entered it waits for this scope. It is the entry scope's own answer and
    // is not handed on to the scopes inside the activation: the caller of a branch's arm has the
    // join of the branch to run, which is what the arm is told, and the chains of an arm are that
    // thread's own work whatever it has after the arm.
    void runScope(
        GraphPlan &plan, PlanScope &scope, ctx::Frame *frame, std::atomic<uint32_t> &tailNode,
        std::atomic<uint32_t> &tailPosition, TaskflowGcRegion &region,
        bool callerWaitsOnThisItem = false);
    // `walkIsScopeItems`: the span is a scope's own item list, in the order the plan ordered it, so
    // an item's `nextWaits` is about the item the walk reaches next. A chain's list is a
    // subsequence of it and the answer would be about another item, so a chain walk hands nothing
    // out.
    void runItems(
        GraphPlan &plan, std::span<const PlanItem> items, ctx::Frame *frame,
        std::atomic<uint32_t> &tailNode, std::atomic<uint32_t> &tailPosition,
        TaskflowGcRegion &region, bool walkIsScopeItems = false);
    // A call the walk handed to a worker while the caller runs the item after it (design principles
    // 3.6). The walk holds two of them, because the two child calls of a node are independent
    // pieces of the same rule: handing out the first and running the second in place makes a thread
    // dive into one subtree while the other waits for a reservation, and a reservation that is
    // refused then runs two calls in a row on that one thread, so their waits add up instead of
    // their work.
    struct PendingCall {
        std::future<slot_t> value;
        // The activation's frame: filled on the caller's thread, run on the worker's, and a GC root
        // (through the pool's tracer) until the caller has copied the value out of its return slot.
        ctx::Frame *callee = nullptr;
        // The caller frame's slot the value belongs in, the item it was handed out at, and the item
        // the walk joins it before: the step after it when that step waits for it, else the one
        // after that, where the plan stops promising that the value is not needed.
        camel::runtime::gc_slot_idx_t slot = 0;
        size_t item                        = 0;
        size_t joinAt                      = 0;
        // The activation's frame is out and the call is counted open on the caller.
        bool live = false;
    };
    // How many calls one walk may have out: the two children of a node.
    static constexpr size_t kMaxPendingCalls = 2;
    // Hands the call `item` names to a worker and returns true when a worker was free; false leaves
    // everything as it was (the caller runs the call).
    bool startPendingCall(
        GraphPlan &plan, const PlanItem &item, ctx::Frame *frame, TaskflowGcRegion &region,
        PendingCall &pending);
    // Waits for the activation, stores its value in the caller's slot at the item's position (the
    // rows of that position run here: a closure's give-back is laid at the call's position and must
    // not run before the value exists), and gives the frame and the reservation back.
    void joinPendingCall(
        GraphPlan &plan, const PlanItem &item, ctx::Frame *frame, TaskflowGcRegion &region,
        PendingCall &pending);
    // The run is unwinding past a handed-out call: waits for it, drops its value, and gives the
    // frame and the reservation back. A fault of the activation is not the fault that ends this
    // run.
    void abandonPendingCall(TaskflowGcRegion &region, PendingCall &pending);
    /// The nodes of `plan` in `frame`, from `from`: a run of the whole graph starts at 0, and a
    /// producer's walk starts where its last pull stopped (`walk->position`).
    /// `walk`: the producer whose elements this run makes, when the run is a pull. The walk stops
    /// at the event that ends a round of the repetition it produces, with that round's element in
    /// `walk->answer` and the place the next round starts at in `walk->position`; a repetition with
    /// no round left ends the run with `walk->yielded` false, which is the stream's end.
    void runLinearBody(
        GraphPlan &plan, ctx::Frame *frame, std::atomic<uint32_t> &tailNode,
        std::atomic<uint32_t> &tailPosition, TaskflowGcRegion &region, size_t from = 0,
        PrlRegionWalk *walk = nullptr);
    /// Runs the repeating chain of `plan` that starts at `loop.begin` on the pool: the rounds are
    /// given out in blocks, each block runs in a frame of its own, and the join the loop's payload
    /// names decides what the rounds' results become (exec_plan.h, ExecLoop::Join). `false` when
    /// this repetition must run the linear way after all.
    bool runEachInBlocks(
        GraphPlan &plan, const camel::runtime::ExecLoop &loop, ctx::Frame *frame,
        TaskflowGcRegion &region);
    /// The nodes of the linear order in [from, to), run in `frame` on the calling thread: one
    /// region of a graph whose whole order is not walked. A branch inside the range takes its arm
    /// the way the whole walk takes it, and a repetition in it is refused (the caller has checked).
    void runNodesInRange(
        GraphPlan &plan, ctx::Frame *frame, TaskflowGcRegion &region, size_t from, size_t to,
        const std::atomic<size_t> *stopAbove = nullptr, size_t stopRound = 0);
    /// The five policies `dispatchNode` hands the shared classifier's action to, defined in
    /// taskflow.cpp: the whole linear walk, a range an `each` runs, the body of one node run on
    /// its own or as a task, the body of one node run by the prepared path, and the task one node
    /// becomes in the task graph. They keep the walks' region, plan and task state here so the
    /// walks themselves keep no node-kind switch.
    struct LinearWalkPolicy;
    struct LinearRangePolicy;
    struct LinearNodeBodyPolicy;
    struct PreparedPolicy;
    template <typename FlowT> struct TaskBuildPolicy;
    /// The whole work of an operator node that is neither marked nor calls graphs: the function
    /// the plan resolved it to, called with the argument spans the plan prepared, its rows
    /// applied, and its value published in the slot the step names. Falls back to
    /// `executePreparedOperator` the first time the node runs (the operator is looked up by URI
    /// then). The region is the caller's: this enters none.
    slot_t runLinearOperator(
        const GraphPlan &plan, const LinearStep &step, uint32_t position,
        camel::runtime::gc_node_ref_t nodeRef, ctx::Frame *frame);
    void executeCallNode(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, TaskflowGcRegion &region, bool callerWaitsOnCall = false);
    /// The call *and* the rows the plan has at its node's position: `executeCallNode` is the call
    /// itself, and a FUNC or a CALL is a node like every other one whose position may hold rows --
    /// the give-back of a box a closure carries is laid where the closure is last read, which is a
    /// call's position. `executeLinearNode` and `executePreparedNode` already run the rows around
    /// these two kinds; this is the same answer for the two paths that run a plan (see the
    /// definition). A tail call never reaches here: it does not come back to run anything.
    slot_t executeCallNodeWithRows(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, TaskflowGcRegion &region, bool callerWaitsOnCall = false);
    slot_t runPreparedSubgraph(
        tf::Subflow &sf, camel::runtime::GCGraph *graph, ctx::Frame *frame,
        const camel::runtime::Program *program = nullptr);
    // `plan`: the plan of `graph` when the caller has it (operators are then resolved once).
    // The answer is the node's value for a caller that runs the node on its own thread: a copy of
    // what the node left in its own slot. A node whose body waits for a flow it put on the executor
    // answers NullSlot instead -- its value is only in the slot, because nothing may cross that
    // wait on the waiting thread's stack (executeLinearNodeBody, the default branch).
    // `region`: the region the caller holds, when it holds one. A node that waits for a flow leaves
    // it for the wait and enters again after it: a thread never waits for another task while it
    // holds a region (taskflow.h, "Regions and the gate"), so the wait is made with none.
    slot_t executeLinearNode(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, const GraphPlan *plan = nullptr, TaskflowGcRegion *region = nullptr,
        const camel::runtime::ExecPlan *execPlan = nullptr);
    /// The node itself, with no count around it: `executeLinearNode` runs its position's rows after
    /// it, the way `executePreparedNode` does for the task path.
    slot_t executeLinearNodeBody(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, const GraphPlan *plan = nullptr, TaskflowGcRegion *region = nullptr,
        const camel::runtime::ExecPlan *execPlan = nullptr);
    /// Runs a marked operator by the way its declaration says it calls its function; the value of
    /// `attempt` (which the scheduler runs itself), nullopt for the others (their result is in
    /// the node's slot).
    std::optional<slot_t> runMarkedOperator(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, ctx::Frame *frame);
    slot_t executeLinearMarkedOperator(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, const camel::runtime::ExecPlan *execPlan = nullptr);

    ctx::Frame *acquirePreparedRuntimeCallFrame(
        camel::runtime::GCGraph *targetGraph, camel::runtime::gc_node_ref_t callNodeRuntimeIndex,
        uint32_t callPosition, ctx::Frame *sourceFrame);
    ctx::Frame *acquirePreparedClosureCallFrame(
        camel::runtime::GCGraph *targetGraph, ::Tuple *closure, std::span<const slot_t> args);
    /// Writes the arguments `args` and the captured values of `closure` into `dest`, a frame of
    /// `targetGraph` from any pool.
    static void fillClosureCallFrame(
        ctx::Frame *dest, camel::runtime::GCGraph *targetGraph, ::Tuple *closure,
        std::span<const slot_t> args);

    slot_t executePreparedOperator(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, const GraphPlan *plan = nullptr,
        const camel::runtime::ExecPlan *execPlan = nullptr);
    slot_t executePreparedNode(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, tf::Subflow &sf, const RuntimeBuildInfo *buildInfo,
        const camel::runtime::ExecPlan *execPlan = nullptr);
    /// The node itself, with no count around it: `executePreparedNode` runs its position's rows
    /// after it (camel/execute/operator_call.h, `runNode`), and this is what one node does when it
    /// runs.
    slot_t executePreparedNodeBody(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef, uint32_t position,
        ctx::Frame *frame, tf::Subflow &sf, const RuntimeBuildInfo *buildInfo,
        const camel::runtime::ExecPlan *execPlan = nullptr);
    slot_t executePreparedBranchArm(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t pickRef, size_t armIndex,
        ctx::Frame *frame, tf::Subflow &sf, const RuntimeBuildInfo *buildInfo,
        const camel::runtime::ExecPlan *execPlan = nullptr);

    template <typename FlowT>
    void instantiate_graph_instance_generic(
        FlowT &flowLike, camel::runtime::GCGraph *runtimeGraph, ctx::Frame *frame);

    RuntimeBuildInfo buildRuntimeBuildInfo(camel::runtime::GCGraph *graph);

    template <typename FlowT>
    void buildRuntimeNodeTasks(
        FlowT &flowLike, camel::runtime::GCGraph *graph, ctx::Frame *frame,
        const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
        std::vector<uint8_t> &taskBuilt);

    template <typename FlowT>
    void connectRuntimeDependencies(
        FlowT &flowLike, camel::runtime::GCGraph *graph, ctx::Frame *frame,
        const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
        std::vector<uint8_t> &taskBuilt);

    template <typename FlowT>
    tf::Task buildValueTask(
        FlowT &flowLike, camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        ctx::Frame *frame, const char *label);

    /// The task of one of the four shaped operators (CAST, COPY, FILL, ACCS): one builder, named by
    /// the operator, because how the scheduler runs them is the same and the name a dump shows is
    /// the operator's (camel/execute/shaped_operators.h).
    template <typename FlowT>
    tf::Task buildShapedTask(
        FlowT &flowLike, camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        uint32_t position, ctx::Frame *frame, const char *operatorName,
        std::shared_ptr<const camel::runtime::ExecPlan> execPlan = nullptr);

    template <typename FlowT>
    tf::Task buildFuncTask(
        FlowT &flowLike, camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        uint32_t position, ctx::Frame *frame,
        std::shared_ptr<const camel::runtime::ExecPlan> execPlan = nullptr);

    template <typename FlowT>
    tf::Task buildCallTask(
        FlowT &flowLike, camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        uint32_t position, ctx::Frame *frame,
        std::shared_ptr<const camel::runtime::ExecPlan> execPlan = nullptr);

    template <typename FlowT>
    tf::Task buildOperTask(
        FlowT &flowLike, camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        uint32_t position, ctx::Frame *frame,
        std::shared_ptr<const camel::runtime::ExecPlan> execPlan = nullptr);

    template <typename FlowT>
    void buildRuntimeBranchJoinRegion(
        FlowT &flowLike, camel::runtime::GCGraph *runtimeGraph, ctx::Frame *frame,
        const std::shared_ptr<const RuntimeBuildInfo> &buildInfo, std::vector<tf::Task> &taskMap,
        std::vector<uint8_t> &taskBuilt, camel::runtime::gc_node_ref_t pickRuntimeIndex);

    // A fault boundary is a property of a graph, not of a node: a call that enters a graph whose
    // exit turns a fault into the error of the value it hands on (`GraphExitBehavior::
    // FaultsBecomeErrors`, a `try` block's body) is one activation of a fault domain, and a fault
    // that arises in it -- its own work and everything it starts -- becomes that error value
    // (design principles 3.9).
    static bool opensFaultBoundary(const camel::runtime::GCGraph *callee);
};

class TfDumpPass : public GraphIRPass {
  public:
    TfDumpPass(const ctx::context_ptr_t &ctx) : GraphIRPass(ctx) {}
    ~TfDumpPass() override = default;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};
