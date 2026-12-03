// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode side of the parallel scheduler: the image of the serial graphs of a run and one
// bytecode interpreter per thread that runs them.
//
// Which graphs are serial, and where the scheduler hands them over, is described at "Bytecode
// hand-off" in taskflow.h and decided in handoff.cpp. This class only holds what the hand-off
// runs on and makes one call.
//
// Ownership and lifetime
//   - One object per run, owned by the pass (TaskflowExecSchedPass::handoff_), created before
//     the run starts and replaced at the start of the next run.
//   - image_ is built once by the thread that starts the run and never written afterwards: the
//     workers read it without a lock.
//   - An interpreter belongs to the thread that created it, on that thread's first hosted call
//     of the run. The object owns all of them (interpreters_, guarded by a mutex that is taken
//     once per thread and run) and destroys them before the image. A thread finds its own
//     through a thread-local slot that names the run, so a slot left by an earlier run is never
//     used.
//   - The frames of an interpreter are GC roots through its frame pool (FramePool registers a
//     tracer with the allocator); they are only ever traced while their thread is stopped at a
//     safepoint (below).

#pragma once

#include "src/stdlib/std/fvm/hosted.h"
#include "taskflow.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

/// The fork hook a hosted call installs on its thread (handoff.cpp): every direct call of the
/// fragment is offered to it, and it answers whether a worker took the call. It answers "the
/// caller runs it" for now, and it is where the call will be handed to an idle worker.
void *hostedCallTake(void *host, const FastVmForkCall &call) noexcept;
slot_t hostedCallForkJoin(void *host, void *handle);

/// The region of the activation this thread is running, or null outside one.
///
/// A wait inside an activation -- the join of a taken fork -- leaves the region for the wait and
/// enters again after it, as every other wait of the scheduler does (taskflow.h: a thread never
/// waits for another task while it holds one). A join has no region of its own to leave: the
/// activation's region belongs to the hosted call or to the fork body, so it publishes it here for
/// the wait to find.
extern thread_local TaskflowGcRegion *tActiveHandoffRegion;

/// Sets `tActiveHandoffRegion` for one activation and puts the previous value back on the way out.
/// A scope, not an assignment at the two entries, for the reason `FastVmForkScope` is one there: an
/// early return or a fault restores it, and a nested activation puts the outer region back.
class ScopedActiveHandoffRegion final {
  public:
    explicit ScopedActiveHandoffRegion(TaskflowGcRegion &region) noexcept
        : previous_(tActiveHandoffRegion) {
        tActiveHandoffRegion = &region;
    }
    ~ScopedActiveHandoffRegion() { tActiveHandoffRegion = previous_; }
    ScopedActiveHandoffRegion(const ScopedActiveHandoffRegion &)            = delete;
    ScopedActiveHandoffRegion &operator=(const ScopedActiveHandoffRegion &) = delete;

  private:
    TaskflowGcRegion *previous_ = nullptr;
};

class TaskflowBytecodeHandoff {
  public:
    explicit TaskflowBytecodeHandoff(ctx::context_ptr_t context);
    ~TaskflowBytecodeHandoff();
    TaskflowBytecodeHandoff(const TaskflowBytecodeHandoff &)            = delete;
    TaskflowBytecodeHandoff &operator=(const TaskflowBytecodeHandoff &) = delete;

    /// Compiles `serialGraphs` (closed under direct calls) into the image. Once, before the run.
    void build(
        const camel::runtime::Program &program,
        std::span<camel::runtime::GCGraph *const> serialGraphs);
    /// Graph -> entry pc, for the graphs build() compiled.
    const std::unordered_map<camel::runtime::GCGraph *, size_t> &entries() const {
        return image_.entries();
    }

    /// One call of the serial graph `graph` (compiled at `pc`) on the calling thread.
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
    ///   Calls back  None. A serial graph reaches serial graphs only, so the interpreter never
    ///               needs the scheduler, never waits for a task and is never entered twice on
    ///               a thread.
    template <typename Fill>
    slot_t call(size_t pc, camel::runtime::GCGraph *graph, TaskflowGcRegion &region, Fill &&fill) {
        Interpreter &interpreter = interpreterOfThisThread();
        region.enter();
        const ScopedActiveHandoffRegion activeRegion(region);
        ctx::Frame *frame = interpreter.vm.acquireHostedFrame(graph);
        fill(frame);
        ++interpreter.calls;
        const FastVmSafepointScope safepoints({&pollSafepoint, &region});
        // The fork hook is installed only where an offer can be taken: a run of one worker, or one
        // whose image has no call a worker could be given, runs the bytecode std::fvm compiles and
        // the interpreter sees no hook at all (gotovm.cpp, `fastVmForkInstalled`). The safepoints
        // above stay installed either way: the safepoint flag is read whether or not a call forks.
        const FastVmForkScope forks(forksUseful()
                                        ? FastVmForkHook{&hostedCallTake, &hostedCallForkJoin, this}
                                        : FastVmForkHook{});
        // Every fork offered from here on belongs to this hosted call: the join of this activation
        // weighs its own forks against its own, not against the forks of the run.
        beginHostedCall();
        const camel::core::error::DescribedFaultScope describedFaults;
        return interpreter.vm.callHosted(pc, frame, region.thread().callDepth);
    }

    /// What the fork hook of this run has seen: every direct call the interpreters of the hosted
    /// fragments made, how many of them are calls whose cost the argument decides, and how many
    /// had a worker idle enough to take them.
    struct ForkStats {
        uint64_t calls     = 0;
        uint64_t unbounded = 0;
        uint64_t idle      = 0;
        uint64_t taken     = 0;
        uint64_t busy      = 0;
        size_t workers     = 1;
    };
    /// Called once, before the run: the pool whose idle workers a call is offered to, and the way
    /// to put one task on it (a forked call runs on a thread that is not the caller).
    void setForkWorkers(size_t workers) noexcept {
        forkWorkers_.store(workers, std::memory_order_relaxed);
    }
    /// Whether this run can ever offer a call to another thread (see forksUseful_): set once,
    /// before the run, from the pool's width and the image.
    void setForksUseful(bool useful) noexcept {
        forksUseful_.store(useful, std::memory_order_relaxed);
    }
    bool forksUseful() const noexcept {
        return forksUseful_.load(std::memory_order_relaxed);
    }
    void setForkSubmit(std::function<void(std::function<void()>)> submit) {
        forkSubmit_ = std::move(submit);
    }
    ForkStats forkStats() const;
    /// One call the interpreters offered to the fork hook (hostedCallTake, handoff.cpp). The
    /// counting exists only in the profile build and adds to the calling thread's own record there
    /// (camel/profile/counters.h): a Release build compiles the body away, the call site with it
    /// (`if constexpr`), and the linker leaves no symbol behind -- which is why the body is here,
    /// inline, and not in the .cpp.
    void noteForkCall(const FastVmForkCall &call) noexcept {
        if constexpr (!camel::profile::kProfile) {
            return;
        } else {
            camel::profile::counters::ThreadCounts &counts = camel::profile::counters::thread();
            ++counts.forkCalls;
            if (!call.costIsUnbounded) {
                return;
            }
            ++counts.forkUnbounded;
            // A worker can take the call when there is one that is not the caller: the caller waits
            // for the activation and helps with it, so the last worker keeps its own work. With one
            // worker no call is ever offered to another thread, which is why -t 1 pays for the rule
            // and not for it.
            const size_t workers = forkWorkers_.load(std::memory_order_relaxed);
            if (workers > 1) {
                ++counts.forkIdle;
            }
        }
    }
    /// Tells a run that asked for the fork counts whether this build can answer. A profile build
    /// answers; a Release build has no counter to turn on, and says so once rather than printing
    /// zeros -- the same rule the operator-call counts follow.
    void setForkCountsAsked(bool asked) noexcept;
    /// Takes a call for another thread, or answers nullptr when the caller runs it.
    void *takeCallForFork(const FastVmForkCall &call) noexcept;
    /// Waits for a taken call and gives back its value (hostedCallForkJoin). A call the pool has
    /// not picked up is run by this thread instead, and the task submitted for it becomes a no-op.
    slot_t joinFork(void *handle);
    /// Runs a taken call on this thread, where the caller put it (a task of the pool). A handle
    /// another thread has claimed -- or has already run -- is left alone: an activation runs once.
    void runFork(void *handle);

    /// Hosted calls made and interpreters created so far. Exact only once the run has ended
    /// (the counters are per thread and unsynchronised).
    struct Stats {
        uint64_t calls        = 0;
        size_t interpreters   = 0;
        size_t graphs         = 0;
        size_t bytecodes      = 0;
    };
    Stats stats();

  private:
    // On a line of its own: `calls` is written at every hosted call of its thread.
    struct alignas(64) Interpreter {
        Interpreter(
            const ctx::context_ptr_t &context, bytecode_vec_t &image,
            const camel::runtime::Program *program)
            : vm(context, FastVMConfig{}, &image, program) {}
        FastVMSchedPass vm;
        uint64_t calls = 0;
    };

    Interpreter &interpreterOfThisThread();
    /// Numbers this thread's hosted call and answers with the number: every fork offered from it
    /// carries that number, and a join compares only the forks that carry its own. A number is
    /// never reused inside a run, so no fork of an earlier element or an earlier run shares one.
    static uint64_t beginHostedCall() noexcept;
    /// The activation of a handle this thread has claimed: the body of runFork, once the claim has
    /// said that this thread is the one that runs it (a task of the pool, or the join itself).
    void runForkBody(void *handle);
    /// The way to put one task on the pool (setForkSubmit).
    std::function<void(std::function<void()>)> forkSubmit_;
    /// Calls this run has on another thread right now: the pool keeps the caller a worker to run
    /// what it kept, so it never hands out more than one fewer than it has.
    std::atomic<int> forksInFlight_{0};
    /// Fork tasks put on the pool that have not looked at their handle yet. A task reads the handle
    /// once -- the claim, at its start -- and the handles are freed only after every one of them
    /// has said so: the handle lives as long as the last thing that touches it.
    std::atomic<int> tasksPending_{0};
    /// Every activation this run handed on, in submission order: the join reads it to find the
    /// children that come before a faulted one. The handle type is the one handoff.cpp keeps
    /// opaque behind the hook, so it is held as void *. A call is taken on whichever thread made
    /// it and a join is made on whichever thread wanted the value, so both lists and the order
    /// below are guarded: the activations of one run do not share a thread.
    std::mutex handlesMutex_;
    /// Every handle of the run, in submission order: freed at the end of it, after the pool has
    /// been drained. Nothing carried on the pool may still reach it when it goes.
    std::vector<void *> handles_;
    /// Handles whose join has finished: held until the handoff dies, so a join that drains the
    /// siblings submitted before it never reads a freed one. The same handles as `handles_`, kept
    /// apart because a join reads this list's meaning, not a second owner of the allocation.
    std::vector<void *> retired_;
    /// Submission order, which is program order: the first call taken in a run is 1.
    uint64_t seqCounter_ = 0;
    /// FastVmSafepointHook::poll; `host` is the region of the thread's hosted call.
    static void pollSafepoint(void *host, std::string_view reason);
    static uint64_t nextRunId();

    ctx::context_ptr_t context_;
    // Tells this run's interpreters apart from an earlier run's in the thread-local slots.
    const uint64_t runId_ = nextRunId();
    // The program the image was compiled from: the graph version each id in it is read in.
    const camel::runtime::Program *program_ = nullptr;
    FastVMHostImage image_;
    std::mutex interpretersMutex_;
    std::vector<std::unique_ptr<Interpreter>> interpreters_;
    // What the registry held when this run started recording: forkStats() reports what the run did
    // itself, and a process that runs several programs in a row keeps one registry.
    camel::profile::counters::ThreadCounts forkBaseline_;
    std::atomic<size_t> forkWorkers_{1};
    // Whether an offer of a call to another thread can lead anywhere in this run: a pool with a
    // worker that is not the caller, and an image with a call whose cost its argument decides. When
    // it cannot, the fragment runs on the bytecode as std::fvm runs it, without the hook: the hook
    // is one indirect call and a reading of the call site per activation, and a run that can never
    // take a call must not pay for the asking. The two facts are of the run, not of a program: a
    // graph the run cannot split and a run of one worker take the same path as a program with
    // nothing to split in it.
    std::atomic<bool> forksUseful_{false};
};
