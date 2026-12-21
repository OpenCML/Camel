// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode side of the parallel scheduler: the image of the graphs a run hands to bytecode
// and one bytecode interpreter per thread that runs them. At P = 1 that image holds every graph
// the run reaches and admits graphs created while it runs; at P > 1 it holds the serial graphs
// and the loop graphs of the classification in handoff.cpp.
//
// Which graphs are serial, and where the scheduler hands them over, is described at "Bytecode
// hand-off" in taskflow.h and decided in handoff.cpp. This class only holds what the hand-off
// runs on and makes one call.
//
// Ownership and lifetime
//   - One object per run, owned by the pass (TaskflowExecSchedPass::handoff_), created before
//     the run starts and replaced at the start of the next run.
//   - image_ is built once by the thread that starts the run. With the single-threaded path it
//     admits graphs created at run time, which are appended under the image's own lock; all other
//     reads are of an image that does not change.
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

#include <memory>
#include <mutex>
#include <span>
#include <vector>

class TaskflowBytecodeHandoff {
  public:
    explicit TaskflowBytecodeHandoff(ctx::context_ptr_t context);
    ~TaskflowBytecodeHandoff();
    TaskflowBytecodeHandoff(const TaskflowBytecodeHandoff &)            = delete;
    TaskflowBytecodeHandoff &operator=(const TaskflowBytecodeHandoff &) = delete;

    /// Compiles `graphs` (closed under direct calls) into the image. Once, before the run. With
    /// `allowRuntimeGraphs`, the image may also append a graph created at run time.
    void build(
        const camel::runtime::Program &program, std::span<camel::runtime::GCGraph *const> graphs,
        bool allowRuntimeGraphs = false, bool emitWaits = false);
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
        size_t pc, camel::runtime::GCGraph *graph, TaskflowGcRegion &region, Fill &&fill,
        bool allowWait = false, bool virtualClock = false) {
        Interpreter &interpreter = interpreterOfThisThread();
        region.enter();
        ctx::Frame *frame = interpreter.vm.acquireHostedFrame(graph);
        fill(frame);
        ++interpreter.calls;
        const FastVmSafepointScope safepoints({&pollSafepoint, &region});
        const camel::core::error::DescribedFaultScope describedFaults;
        FastVMSchedPass::CallResult result =
            interpreter.vm.callHosted(pc, frame, region.thread().callDepth, allowWait);
        while (result.waiting) {
            // The activation's frames are GC roots and stay on this thread; leaving the region
            // lets the collector run while the host thread waits, and entering it again makes
            // the resumed interpreter a leaf of this scheduler once more.
            region.leave();
            interpreter.vm.waitForHostedWait(virtualClock);
            region.enter();
            result = interpreter.vm.resumeHostedWait();
        }
        return result.result;
    }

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
        Interpreter(const ctx::context_ptr_t &context, FastVMHostImage &image)
            : vm(context, FastVMConfig{}, &image.codes()) {
            vm.setHostImage(&image);
            if (image.appendAllowed() && image.program() != nullptr) {
                vm.beginHostedRun(*image.program());
            }
        }
        FastVMSchedPass vm;
        uint64_t calls = 0;
    };

    Interpreter &interpreterOfThisThread();
    /// FastVmSafepointHook::poll; `host` is the region of the thread's hosted call.
    static void pollSafepoint(void *host, std::string_view reason);
    static uint64_t nextRunId();

    ctx::context_ptr_t context_;
    // Tells this run's interpreters apart from an earlier run's in the thread-local slots.
    const uint64_t runId_ = nextRunId();
    FastVMHostImage image_;
    std::mutex interpretersMutex_;
    std::vector<std::unique_ptr<Interpreter>> interpreters_;
};
