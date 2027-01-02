// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode side of the parallel scheduler: the image of the graphs a run hands to bytecode
// and one bytecode interpreter per thread that runs them. At every P the image holds every graph
// the run reaches and admits graphs created while it runs; at P > 1 the chain instructions are
// wired to the work pool, so a forked chain runs on whichever worker takes its token.
//
// Which graphs the run compiles, and where the scheduler hands them over, is described at
// "Bytecode hand-off" in prl_sched.h and decided in handoff.cpp. This class holds what the hand-off
// runs on (the image, the interpreters and the chain pool) and makes one call.
//
// Ownership and lifetime
//   - One object per run, owned by the pass (PrlSchedPass::handoff_), created before
//     the run starts and replaced at the start of the next run.
//   - image_ is built once by the thread that starts the run. It admits graphs created at run
//     time, which are appended under the image's own lock; all other reads are of an image that
//     does not change.
//   - An interpreter belongs to the thread that created it, on that thread's first hosted call
//     of the run. The object owns all of them (interpreters_, guarded by a mutex that is taken
//     once per thread and run) and destroys them before the image. A thread finds its own
//     through a thread-local slot that names the run, so a slot left by an earlier run is never
//     used.
//   - The frames of an interpreter are GC roots through its frame pool (FramePool registers a
//     tracer with the allocator); they are only ever traced while their thread is stopped at a
//     safepoint (below).

#pragma once

#include "camel/execute/atomic_locks.h"
#include "camel/execute/stream_runtime.h"
#include "camel/execute/work_pool.h"
#include "camel/utils/assert.h"
#include "prl_sched.h"
#include "src/stdlib/std/fvm/hosted.h"

#include <array>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

class BytecodeHandoff {
  public:
    explicit BytecodeHandoff(ctx::context_ptr_t context, bool jit = false);
    ~BytecodeHandoff();
    BytecodeHandoff(const BytecodeHandoff &)            = delete;
    BytecodeHandoff &operator=(const BytecodeHandoff &) = delete;

    /// Compiles `graphs` (closed under direct calls) into the image. Once, before the run. With
    /// `allowRuntimeGraphs`, the image may also append a graph created at run time. `closures` are
    /// the closure programs of the function values the entry program reaches; their graphs are
    /// compiled under those programs with the entry program's, not as runtime appends.
    void build(
        const camel::runtime::Program &program, std::span<camel::runtime::GCGraph *const> graphs,
        bool allowRuntimeGraphs = false, bool emitWaits = false,
        std::span<const camel::runtime::Program *const> closures = {});
    /// Graph -> entry pc, for the graphs build() compiled.
    const std::unordered_map<camel::runtime::GCGraph *, size_t> &entries() const {
        return image_.entries();
    }
    /// The entry pc of `graph` for `program`, when the image has one. A version held by more than
    /// one program has one image entry per program; another program's entry is not this call's.
    std::optional<size_t>
    entryOf(const camel::runtime::GCGraph *graph, const camel::runtime::Program *program) const {
        return image_.entryOf(graph, program);
    }
    /// The entry pc of `graph` for `program`, compiling and appending it when the image was
    /// built open to runtime graphs. A function value names a program of its own; a graph the
    /// value reached before the run was compiled under that program with the entry image, and a
    /// graph the value reaches for the first time after the run began is compiled for the
    /// program's tables when a call reaches it, as the interpreter does for the same call.
    std::optional<size_t>
    entryFor(camel::runtime::GCGraph *graph, const camel::runtime::Program *program) {
        if (const auto entry = image_.entryOf(graph, program)) {
            return entry;
        }
        if (program != nullptr && image_.appendAllowed()) {
            return image_.appendGraph(context_, *program, graph);
        }
        return std::nullopt;
    }

    /// The pool the chain instructions of the image are wired to, and whether every offered chain
    /// is to run on another thread (`fanout_all`). Null: the image runs in plan order (P = 1).
    void setChainPool(camel::execute::WorkPool *pool, bool fanOutAll) {
        chainPool_ = pool;
        fanOutAll_ = fanOutAll;
    }

    /// Runs one stream work item on the calling worker's interpreter with the pass and region
    /// opener installed. `faultDepth` is the fault boundary the consumer was in when it asked for
    /// the work; the worker resumes the producer's rounds in that same domain.
    using StreamWork = void (*)(void *);
    void runStreamWork(StreamWork work, void *context, uint32_t faultDepth);

    /// The producer-segment wrapper and prefetcher a worker installs while it runs a chain or a
    /// repetition range, so a stream such a task opens is a segment of the same run and its pure
    /// producer can be produced ahead on another idle worker.
    void setStreamThreadRuntime(
        camel::execute::ProducerActivityWrapper wrapper,
        camel::execute::ResidentStreamPrefetcher *prefetcher) {
        streamWrapper_    = wrapper;
        streamPrefetcher_ = prefetcher;
    }

    /// The collector region the current thread is running under, if any. A stream consumer that
    /// waits for a prefetch batch leaves this region first, as a chain join does, so a collection
    /// can stop the world while the consumer waits and the tokens it helps run outside it.
    static GcRegion *currentRegion() noexcept;
    static void setCurrentRegion(GcRegion *region) noexcept;

    /// Installs this thread's current region for one hosted entry and restores the outer one on
    /// every exit, including an exception.
    struct RegionScope {
        explicit RegionScope(GcRegion &region);
        ~RegionScope();
        RegionScope(const RegionScope &)            = delete;
        RegionScope &operator=(const RegionScope &) = delete;

      private:
        GcRegion *previous_ = nullptr;
    };

    /// The concurrent frame pool the scheduler lends the rounds of a split repetition: their frames
    /// must outlive the worker that filled them until the repeating thread joins the results. Null
    /// keeps every repetition on its own thread.
    void setEachFramePool(camel::core::context::EachFramePool *pool) { eachFramePool_ = pool; }

    struct ChainTask;
    class ChainScope;
    class EachScope;

    /// One call of the graph `graph` (compiled at `pc`) on the calling thread.
    ///
    /// The boundary between the scheduler and the interpreter:
    ///
    ///   Arguments   `fill(frame)` writes them into a frame of the interpreter's own pool,
    ///               inside the region. The value comes back as a slot, still inside the
    ///               region: the caller stores it before a collection can run, as after
    ///               evalGraph.
    ///   Collector   The interpreter runs inside `region`, like any leaf work of the
    ///               scheduler. Its safepoints (every FUNC and TAIL) do what the scheduler's
    ///               graph boundary does: when a collector wants in, leave the region, poll,
    ///               enter again (pollSafepoint). All live values of the thread are then in
    ///               frames: the scheduler's below the call, the interpreter's above it.
    ///   Depth       The interpreter counts its calls on top of the calls open on the thread
    ///               (ThreadState::callDepth, which includes this one), so the recursion limit
    ///               is reached at the same call as on the scheduler.
    ///   Faults      A fault leaves as a located Diagnostic that nothing has recorded
    ///               (DescribedFaultScope), exactly like one from raiseFault: the scheduler
    ///               chooses among concurrent faults and records the one that ends the run.
    ///               A fault-isolation boundary open on the thread is seen by the interpreter
    ///               too (it is thread-local state).
    ///   Calls back  None. A hosted graph reaches graphs through FUNC, TAIL and CALL; at P = 1 a
    ///               graph created while the run runs is compiled and appended by the interpreter
    ///               (fvm/hosted.cpp#FastVMHostImage::appendGraph), so the interpreter never
    ///               needs the scheduler, never waits for a task and is never entered twice on
    ///               a thread.
    template <typename Fill>
    slot_t call(
        size_t pc, camel::runtime::GCGraph *graph, GcRegion &region, Fill &&fill,
        bool allowWait = false, bool virtualClock = false);

    /// Hosted calls made and interpreters created so far. Exact only once the run has ended
    /// (the counters are per thread and unsynchronised).
    struct Stats {
        uint64_t calls        = 0;
        size_t interpreters   = 0;
        size_t graphs         = 0;
        size_t bytecodes      = 0;
        /// Graphs compiled and appended by an interpreter at run time (0 when the run never
        /// executes a graph created while it runs).
        size_t appended = 0;
        /// Counts of the hosted wait path (`wait_stats=true`); collected only by a profile build
        /// (`camel/profile/build_mode.h`), and left zero by a Release build, which never reads
        /// them. All zero when no operator stopped the activation. `fallbackOther` includes a
        /// non-root call, an operator without a hook declaration and a table that refused to
        /// hold the wait.
        uint64_t suspends         = 0;
        uint64_t resumes          = 0;
        uint64_t dueNow           = 0;
        uint64_t fallbackNested   = 0;
        uint64_t fallbackProducer = 0;
        uint64_t fallbackOther    = 0;
    };
    Stats stats();

  private:
    // On a line of its own: `calls` is written at every hosted call of its thread.
    struct alignas(64) Interpreter {
        Interpreter(
            const ctx::context_ptr_t &context, FastVMHostImage &image, bool opensRun,
            const FastVMConfig &config)
            : vm(context, config, &image.codes()) {
            vm.setHostImage(&image);
            if (image.appendAllowed() && image.program() != nullptr) {
                if (opensRun) {
                    vm.beginHostedRun(*image.program());
                } else {
                    vm.borrowHostedRun(*image.program());
                }
            }
        }
        FastVMSchedPass vm;
        uint64_t calls = 0;
    };

    /// WorkToken::run for a forked chain; `raw` is its ChainTask.
    static void runChainToken(void *raw);
    /// Runs a taken chain on this thread: its interpreter, a region and the chain hooks.
    void runChain(ChainTask &task);
    /// Whether the work this thread is running (the activation or chain of the hooks installed on
    /// it) already runs inside a block; false at the top of a run, where no work encloses it.
    static bool enclosingAtomicHeld();
    /// The thread's interpreter. `opensRun` is true only for the thread that initiated the call:
    /// it opens the one run every participating thread shares; the others borrow it.
    Interpreter &interpreterOfThisThread(bool opensRun);
    /// FastVmSafepointHook::poll; `host` is the region of the thread's hosted call.
    static void pollSafepoint(void *host, std::string_view reason);
    /// Marks the values the offered chain reads but did not produce before the chain can run.
    void markSharedValues(ctx::Frame &frame, uint32_t offeredChain);
    static uint64_t nextRunId();

    struct EachRun;
    struct EachRange;
    /// Runs a cuttable repetition's rounds in ranges on the pool and joins them into `frame`. Each
    /// range -- the one this thread runs and the ones a worker takes -- runs its rounds under an
    /// `EachScope` of its own, paired with the chain scope that runs it, so a repetition written
    /// inside those rounds asks the work it is in and never the work of the thread it started on.
    bool runEach(
        GcRegion &region, ctx::Frame &frame, const camel::runtime::ExecLoop &loop,
        const LoopPc &pcs);
    /// Runs one range, from its owner's current `next` until its `end` or a lower fault.
    void runEachRange(EachRun &run, EachRange &range, FastVmEachHook eachHook);
    /// A range that runs on a pool worker: its own region, chain activation and fault scope.
    void runEachRangeTask(EachRun &run, EachRange &range);
    /// One offer of a range: takes its upper half when another round is left to take.
    void runEachSnatch(EachRun &run, EachRange &range);

    camel::execute::WorkPool *chainPool_ = nullptr;
    camel::execute::ProducerActivityWrapper streamWrapper_      = nullptr;
    camel::execute::ResidentStreamPrefetcher *streamPrefetcher_ = nullptr;
    camel::core::context::EachFramePool *eachFramePool_ = nullptr;
    bool fanOutAll_                      = false;
    /// The run asked for native code (`jit=true`): interpreters are made with the JIT policy
    /// `std::jit` uses instead of the interpreter-only default.
    bool jit_ = false;

    ctx::context_ptr_t context_;
    // Tells this run's interpreters apart from an earlier run's in the thread-local slots.
    const uint64_t runId_ = nextRunId();
    FastVMHostImage image_;
    std::mutex interpretersMutex_;
    std::vector<std::unique_ptr<Interpreter>> interpreters_;
};

/// One forked chain: its token's payload, and where the taker enters.
struct BytecodeHandoff::ChainTask {
    BytecodeHandoff *owner         = nullptr;
    ctx::Frame *frame              = nullptr;
    /// The plan's chain index this task was offered for, so a join can find its own fork.
    uint32_t chain = UINT32_MAX;
    size_t entryPc = 0;
    /// The offering thread's open graph calls (the recursion limit's floor) and fault-isolation
    /// depth: the token carries them to the thread that takes the chain (spec 1.8).
    size_t openCalls    = 0;
    uint32_t faultDepth = 0;
    /// False when the fork was kept on its own thread because the native stack was tight; the
    /// owner then runs it inline at its join, as a P = 1 run would.
    bool offered = true;
    /// Whether the work that forked the chain runs inside a block: the taker's own scope runs in
    /// that block too, so a block it reaches asks its own work and is refused as a nesting.
    bool atomicHeld = false;
    camel::execute::WorkPool::JoinGroup group;
    /// A fault the taker propagated out of the activation; the waiter rethrows it.
    std::exception_ptr error;
    /// Links a returned task on the activation's free list; a task is never handed to a second
    /// fork while a token still names it.
    ChainTask *nextFree = nullptr;
};

/// The chain state of one activation: its offered tasks, the chain segments it is itself running,
/// and the locks of an atomic block. One scope per hosted call or taken-chain entry; nested graph
/// calls get their own.
class BytecodeHandoff::ChainScope : public camel::execute::AtomicWork {
  public:
    /// `inheritedAtomic`: the scope stands for work that was handed over from inside a block (a
    /// taken chain) or that continues the work of the hooks installed on this thread (a nested
    /// call, an inline range). A scope whose rounds a worker runs keeps none: its rounds are its
    /// own work, not the work of the thread that happened to take them.
    ChainScope(
        BytecodeHandoff &owner, GcRegion &region, bool workerEntry,
        ctx::Frame *entryFrame = nullptr, uint32_t entryChain = UINT32_MAX,
        bool inheritedAtomic = false);
    ~ChainScope();
    ChainScope(const ChainScope &)            = delete;
    ChainScope &operator=(const ChainScope &) = delete;

    FastVmChainHook hook();
    /// Whether this work runs inside an atomic block: its own lock is held, or the work it
    /// continues already ran inside one when it was handed over.
    bool holdsAtomicBlock() const noexcept override {
        return atomic_ != nullptr || inheritedAtomic_;
    }
    /// Waits for every task still pending and lets whatever error they hold out after all of them
    /// have finished, so no worker writes a frame the activation is unwinding.
    void drain();
    /// Drops the guard this work holds: a fault that ended a round left the block without its
    /// ATOMICUNLOCK. A round run by a worker drops the guard as its scope unwinds; the scope of
    /// the range this thread runs outlives the join that follows the range, so the range drops it
    /// before it joins.
    void releaseAtomic() noexcept;

  private:
    static void onFork(
        void *host, size_t entryPc, ctx::Frame *frame, size_t openCalls, uint32_t faultDepth,
        std::optional<uint32_t> offeredChain, uint8_t flags);
    static bool onJoin(void *host, ctx::Frame *frame, uint32_t chain, bool *faulted);
    static bool onEnd(void *host, ctx::Frame *frame, uint32_t chain);
    static void onUnwind(void *host);
    /// Runs on the normal return path, before a frame's held counts go back: asserts that every
    /// chain this scope offered on that frame has reached its join.
    static void onFrameReturn(void *host, ctx::Frame *frame);
    static void onAtomicLock(void *host, uint32_t block, ctx::Frame *frame);
    static void onAtomicUnlock(void *host);

    /// Tasks this activation forks live in its own storage and are reused by later forks: a fork
    /// takes a ready task when one has come back, otherwise the next slot of the inline block,
    /// then of a larger block, so a repeated fork does not allocate and a task's address never
    /// moves while a token names it. Most activations fork once or twice; the inline block keeps
    /// those out of the allocator entirely.
    static constexpr std::size_t kInlineTasks = 4;
    static constexpr std::size_t kTaskBlock   = 64;
    static constexpr std::size_t kInlineForks = 4;
    ChainTask *acquireTask();
    void releaseTask(ChainTask *task);
    std::size_t forkCount() const { return forkInlineCount_ + forkOverflow_.size(); }
    ChainTask *forkAt(std::size_t index) {
        return index < forkInlineCount_ ? forkInline_[index]
                                        : forkOverflow_[index - forkInlineCount_];
    }
    void pushFork(ChainTask *task) {
        if (forkInlineCount_ < kInlineForks) {
            forkInline_[forkInlineCount_++] = task;
        } else {
            forkOverflow_.push_back(task);
        }
    }
    void popFork() {
        if (!forkOverflow_.empty()) {
            forkOverflow_.pop_back();
        } else {
            --forkInlineCount_;
        }
    }
    void eraseFork(ChainTask *task);
    std::array<ChainTask, kInlineTasks> inlineTasks_;
    std::size_t inlineTaskNext_ = 0;
    std::vector<std::unique_ptr<ChainTask[]>> taskBlocks_;
    ChainTask *freeHead_  = nullptr;
    std::size_t taskNext_ = 0;
    std::array<ChainTask *, kInlineForks> forkInline_;
    std::size_t forkInlineCount_ = 0;
    std::vector<ChainTask *> forkOverflow_;

    BytecodeHandoff &owner_;
    GcRegion &region_;
    /// The number of exceptions already unwinding when this scope was constructed. The scope
    /// leaves by an exception only when that count has grown; a normal return made while an outer
    /// exception is in flight is still a normal return and must assert on an unjoined chain.
    int uncaughtAtCtor_ = 0;
    /// One marker per chain segment this thread runs itself: `entry` for the entry of a taken chain
    /// and `frame`/`chain` for the chain and activation it belongs to. A chain taken back at its
    /// own join pushes its own marker (entry false). An ENDCHAIN ends a segment only when both
    /// match: a nested call's chain, and a chain that was never offered (the tail chain), have no
    /// marker here and must not end the entry's.
    struct Segment {
        ctx::Frame *frame = nullptr;
        uint32_t chain    = UINT32_MAX;
        bool entry        = false;
    };
    std::vector<Segment> segments_;
    /// The block this work is in, from the work it continues: a chain offered inside a block, an
    /// activation called from inside one, a range taken from one. A repetition split out under it
    /// could not run its rounds on other threads (they would wait for locks this work holds while
    /// this work waits for them), and a block reached under it is refused as a nesting.
    bool inheritedAtomic_ = false;
    std::unique_ptr<camel::execute::AtomicGuard> atomic_;
};

/// The repetition hook of one activation: a cuttable EACH or LOOP the plan allows to split is run
/// by `runEach` on the pool, with the calling thread's region and depth as its parent.
class BytecodeHandoff::EachScope {
  public:
    EachScope(BytecodeHandoff &owner, GcRegion &region, ChainScope *chains = nullptr)
        : owner_(owner), region_(region), chains_(chains) {}
    FastVmEachHook hook();
    static bool
    onBegin(void *host, ctx::Frame &frame, const camel::runtime::ExecLoop &loop, const LoopPc &pcs);

  private:
    BytecodeHandoff &owner_;
    GcRegion &region_;
    ChainScope *chains_ = nullptr;
};

template <typename Fill>
slot_t BytecodeHandoff::call(
    size_t pc, camel::runtime::GCGraph *graph, GcRegion &region, Fill &&fill, bool allowWait,
    bool virtualClock) {
    Interpreter &interpreter = interpreterOfThisThread(/*opensRun=*/true);
    region.enter();
    RegionScope currentRegionScope(region);
    ctx::Frame *frame = interpreter.vm.acquireHostedFrame(graph);
    fill(frame);
    ++interpreter.calls;
    const FastVmSafepointScope safepoints({&pollSafepoint, &region});
    const camel::core::error::DescribedFaultScope describedFaults;
    std::unique_ptr<ChainScope> chains;
    std::unique_ptr<FastVmChainScope> chainHook;
    std::unique_ptr<EachScope> eachScope;
    // A block's locks are taken by the chain hook's ATOMICLOCK arm, and its nesting refused there.
    // Without a chain pool (P = 1) the run takes no lock at all: the block is an ordinary block
    // and no hook is installed. Under P > 1 every activation, with or without a block of its own,
    // runs under these hooks, so a block reached through a call is still taken by the activation
    // that reaches it.
    if (chainPool_ != nullptr) {
        chains = std::make_unique<ChainScope>(
            *this,
            region,
            false,
            nullptr,
            UINT32_MAX,
            enclosingAtomicHeld());
        chainHook = std::make_unique<FastVmChainScope>(chains->hook());
        eachScope = std::make_unique<EachScope>(*this, region, chains.get());
    }
    const FastVmEachHook eachHook = eachScope ? eachScope->hook() : FastVmEachHook{};
    FastVMSchedPass::CallResult result =
        interpreter.vm.callHosted(pc, frame, region.thread().callDepth, allowWait, eachHook);
    while (result.waiting) {
        // The activation's frames are GC roots and stay on this thread; leaving the region lets
        // the collector run while the host thread waits, and entering it again makes the resumed
        // interpreter a leaf of this scheduler once more.
        region.leave();
        interpreter.vm.waitForHostedWait(virtualClock);
        region.enter();
        result = interpreter.vm.resumeHostedWait(eachHook);
    }
    return result.result;
}
