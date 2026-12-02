// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "fastvm.h"
#include "camel/core/mm.h"
#include "camel/core/module/module.h"
#include "camel/core/rtdata/aggregate.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/view.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/loop_driver.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/observer.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/pass/registration.h"
#include "camel/profile/build_mode.h"
#include "camel/profile/profile.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/formal_slot.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"
#include "graph/graph_view.h"
#include "opperf.h"
#include "runtime_support.h"
#include "version_state.h"

#include <algorithm>
#include <limits>

#if ENABLE_FASTVM_JIT
#include "jit/backend/backend.h"
#include "jit/runtime/trampoline.h"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#endif

using namespace std;
using namespace camel::core::error;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using namespace camel::core::context;

#if ENABLE_FASTVM_JIT
using namespace camel::jit;
#endif

namespace {

// Framed code reads the collector's request for a safepoint as one byte.
static_assert(sizeof(camel::core::mm::detail::autoSpaceSafepointSlowPath) == 1);

constexpr uintptr_t kFastVmFlagCompileFailed   = 1u << 0;
constexpr uintptr_t kFastVmFlagFailureReported = 1u << 1;

inline std::optional<size_t> fastVmEntryPcOf(camel::runtime::GCGraph *graph) {
    if (!graph)
        return std::nullopt;
    uintptr_t raw = camel::runtime::fastVmStateOf(*graph).entryPc;
    if (raw == 0)
        return std::nullopt;
    return static_cast<size_t>(raw - 1);
}

inline void setFastVmEntryPcOf(camel::runtime::GCGraph *graph, size_t pc) {
    if (graph)
        camel::runtime::fastVmStateOf(*graph).entryPc = static_cast<uintptr_t>(pc) + 1;
}

inline std::optional<size_t> fastVmGraphLengthOf(camel::runtime::GCGraph *graph) {
    if (!graph)
        return std::nullopt;
    uintptr_t raw = camel::runtime::fastVmStateOf(*graph).graphLength;
    if (raw == 0)
        return std::nullopt;
    return static_cast<size_t>(raw - 1);
}

inline void setFastVmGraphLengthOf(camel::runtime::GCGraph *graph, size_t length) {
    if (graph)
        camel::runtime::fastVmStateOf(*graph).graphLength = static_cast<uintptr_t>(length) + 1;
}

#if ENABLE_FASTVM_JIT
inline jit::JitEntryFn fastVmJitEntryOf(camel::runtime::GCGraph *graph) {
    return graph ? reinterpret_cast<jit::JitEntryFn>(camel::runtime::fastVmStateOf(*graph).jitEntry)
                 : nullptr;
}

inline void setFastVmJitEntryOf(camel::runtime::GCGraph *graph, jit::JitEntryFn fn) {
    if (graph)
        camel::runtime::fastVmStateOf(*graph).jitEntry = reinterpret_cast<uintptr_t>(fn);
}
#endif

inline uintptr_t fastVmFlagsOf(camel::runtime::GCGraph *graph) {
    return graph ? camel::runtime::fastVmStateOf(*graph).flags : 0;
}

inline bool fastVmJitCompileFailedOf(camel::runtime::GCGraph *graph) {
    return (fastVmFlagsOf(graph) & kFastVmFlagCompileFailed) != 0;
}

inline void setFastVmJitCompileFailedOf(camel::runtime::GCGraph *graph, bool failed) {
    if (!graph)
        return;
    uintptr_t flags = fastVmFlagsOf(graph);
    flags = failed ? (flags | kFastVmFlagCompileFailed) : (flags & ~kFastVmFlagCompileFailed);
    camel::runtime::fastVmStateOf(*graph).flags = flags;
}

inline bool fastVmJitFailureReportedOf(camel::runtime::GCGraph *graph) {
    return (fastVmFlagsOf(graph) & kFastVmFlagFailureReported) != 0;
}

inline void setFastVmJitFailureReportedOf(camel::runtime::GCGraph *graph, bool reported) {
    if (!graph)
        return;
    uintptr_t flags = fastVmFlagsOf(graph);
    flags = reported ? (flags | kFastVmFlagFailureReported) : (flags & ~kFastVmFlagFailureReported);
    camel::runtime::fastVmStateOf(*graph).flags = flags;
}

#if ENABLE_FASTVM_JIT
constexpr uintptr_t kFastVmFlagJitFramed = 1u << 2; // the JIT entry is framed code

inline bool fastVmJitFramedOf(camel::runtime::GCGraph *graph) {
    return (fastVmFlagsOf(graph) & kFastVmFlagJitFramed) != 0;
}

inline void setFastVmJitFramedOf(camel::runtime::GCGraph *graph, bool framed) {
    if (!graph)
        return;
    uintptr_t flags = fastVmFlagsOf(graph);
    flags           = framed ? (flags | kFastVmFlagJitFramed) : (flags & ~kFastVmFlagJitFramed);
    camel::runtime::fastVmStateOf(*graph).flags = flags;
}

/// Whether the graph runs a loop of regions (`39_loops.md`, section 4; ExecPlan::loops). Such a
/// graph is compiled at its first call even under the on-demand threshold: its cost is the
/// rounds, which a call count cannot see, and the entry function of a program — entered once —
/// can be where a ten-million-round loop is written.
inline bool graphHasLoopRegions(const camel::runtime::GCGraph *graph) {
    return graph != nullptr && !graph->execPlan().loops.empty();
}

/// The call count the tier rule is given for an entry graph. An entry graph is not called: the
/// program enters it once, so it has no call site to count (`invokeCallOrJit`'s `callCount`). Zero
/// is what that is, and it keeps the rule's own answer for such a graph: the eager-loop arm is the
/// one an entry graph can take (`tier_policy.h`).
constexpr uint32_t kEntryGraphCalls = 0;
#endif

inline uint32_t incFastVmIndirectCallCountOf(camel::runtime::GCGraph *graph) {
    if (!graph) {
        return 0;
    }
    const uintptr_t raw = camel::runtime::fastVmStateOf(*graph).indirectCallCount;
    const uint32_t next = raw >= static_cast<uintptr_t>(std::numeric_limits<uint32_t>::max())
                              ? std::numeric_limits<uint32_t>::max()
                              : static_cast<uint32_t>(raw) + 1;
    camel::runtime::fastVmStateOf(*graph).indirectCallCount = static_cast<uintptr_t>(next);
    return next;
}

// Direct-call layouts encode callee port slots during bytecode linking. Most calls move scalar
// values between positive dynamic slots, so copying through slotBase() avoids the generic
// Frame::get/set routing while preserving static-slot fallback for closures and constants.
inline slot_t readCallSlot(Frame *frame, data_idx_t index) {
    return LIKELY(index > 0) ? frame->slotBase()[static_cast<size_t>(index)]
                             : frame->get<slot_t>(index);
}

inline void writeCallSlot(Frame *frame, data_idx_t index, slot_t value) {
    if (LIKELY(index > 0)) {
        frame->slotBase()[static_cast<size_t>(index)] = value;
        return;
    }
    frame->set(index, value);
}

} // namespace

FastVMSchedPass::~FastVMSchedPass() = default;

bool FastVMSchedPass::offerCallForFork(const Bytecode *site, ctx::Frame *callerFrame) {
    const FastVmForkHook &hook      = fastVmForkHook();
    const bool direct               = site->opcode == OpCode::FUNC || site->opcode == OpCode::TAIL;
    camel::runtime::GCGraph *callee = direct ? getFuncExtraRuntimeGraph(site) : nullptr;
    // One waiting call per thread: a second call is run by its caller, which is what keeps a thread
    // from chaining one wait after another and, with it, from doing any work of its own
    // (work-first, design principles 3.6). And only in the shallow part of the recursion: a fork
    // costs a task and a region, so it is worth taking only where the activation below it is still
    // large -- the half that stays is run here, the half that goes out is the one offered.
    constexpr uint64_t kForkDepthCeiling = 64;
    const uint64_t openCalls             = static_cast<uint64_t>(stackDepth_ + nestedCalls_);
    const bool worth = direct && callerFrame->pendingFork() == nullptr &&
                       openCalls <= kForkDepthCeiling && costIsUnbounded(callee);
    FastVmForkCall call{
        callee,
        direct ? getFuncExtraTargetPc(site) : 0,
        site,
        callerFrame,
        openCalls,
        worth,
        site->result,
        {}};
    if (worth) {
        // The arguments are taken where they are stable: this frame is this thread's, and it goes
        // on running the caller after the offer. The thread that runs the activation fills a frame
        // of its own from these values and gives it back to the pool it came from.
        captureCallArgValues(callerFrame, site->directCallSrcArgs(), call.argValues);
    }
    void *handle = hook.took(hook.host, call);
    if (handle == nullptr) {
        // The caller runs the call, in the order a run without a hook had.
        if (worth) {
            // The hook was there and said no: the pool had no thread for this call, or the
            // recursion is past the level where a task is worth making. That answer is about the
            // subtree below the call, and the subtree runs here, in order, on the thread that
            // already has it (3.6, work-first). Asking again for every call under it would pay one
            // offer per call of the recursion and move no work: a run inside the ceiling, or inside
            // a pool with every thread spoken for, offered 2 692 537 times to be refused each time.
            // The hook is the activation's (FastVmForkScope), and that scope puts back what it
            // saved when the activation ends: what stops here is this subtree's offering, not the
            // thread's.
            fastVmForkHook() = FastVmForkHook{};
        }
        return false;
    }
    callerFrame->setPendingFork(handle, site, call.resultSlot);
    return true;
}

slot_t FastVMSchedPass::callPrepared(
    const Bytecode *site, camel::runtime::GCGraph *graph, size_t entryPc,
    std::span<const slot_t> argValues, size_t hostOpenCalls) {
    // The entry a worker uses for an activation whose frame the caller owns and keeps: as
    // callHosted, but nothing is acquired or released here.
    const size_t savedNested = nestedCalls_;
    const size_t savedDepth  = stackDepth_;
    // The activation counts itself: the caller's count at the offer does not include the callee's
    // frame, and a recursion that crosses the fork must reach its limit at the same call as one
    // that does not.
    nestedCalls_ = hostOpenCalls + 1 > stackDepth_ ? hostOpenCalls + 1 - stackDepth_ : 0;
    // The frame is this thread's, from its own pool: the caller that offered the call never made
    // one, so there is no frame of another pool to give back here.
    ctx::Frame *frame = acquireFrameForCall(graph);
    populateDirectCallFrameFromValues(
        frame,
        site->directCallDstSlots(),
        site->directCallArgTypes(),
        argValues);
    try {
        const CallResult result = callBorrowed(entryPc, frame);
        nestedCalls_            = savedNested;
        releaseFrameForCall(frame);
        return result.result;
    } catch (...) {
        stackDepth_  = savedDepth;
        nestedCalls_ = savedNested;
        // A fault left the activation with every frame it held released already (the loop unwinds
        // its own stack); `releaseFrameForCall` asks the pool first, so a frame already given back
        // is not given back twice.
        releaseFrameForCall(frame);
        throw;
    }
}
// The waiting side of a fork. Every slot read asks the frame own word first, so a run that forks
// nothing pays one load of a field it is already reading from. One write path for a slot,
// whichever of the two places the frame keeps it in.
namespace {

inline void forkWriteSlot(ctx::Frame *frame, data_idx_t index, slot_t value) {
    if (LIKELY(index > 0)) {
        frame->slotBase()[static_cast<size_t>(index)] = value;
    } else {
        frame->set<slot_t>(index, value);
    }
}

/// The interpreter of this thread run. A slot read reaches the wait without knowing its
/// interpreter, and the frame of a forked call goes back to the pool it came from, so the wait asks
/// this one word. It is read on the slow path only, and a thread that forks nothing never has one.
thread_local FastVMSchedPass *tlsCurrentPass = nullptr;

} // namespace

FastVMSchedPass *fastVmRunningPass() noexcept { return tlsCurrentPass; }

void fastVmSetRunningPass(FastVMSchedPass *pass) noexcept { tlsCurrentPass = pass; }

slot_t FastVMSchedPass::takePendingFork(ctx::Frame *frame) {
    // One wait, in the one place: the child is done when the join returns (a fault of the child
    // comes out of the join), and the waiting on the caller's frame ends. The frame the child runs
    // on is the child thread's own, taken and given back there: the caller never had it, so there
    // is nothing to give back here -- only the handle, whose lifetime the host owns.
    void *handle               = frame->pendingFork();
    const FastVmForkHook &hook = fastVmForkHook();
    slot_t raw;
    try {
        raw = hook.join(hook.host, handle);
    } catch (...) {
        frame->clearPendingFork();
        throw;
    }
    frame->clearPendingFork();
    return raw;
}

void FastVMSchedPass::joinPendingFork(ctx::Frame *frame, data_idx_t index) {
    if (frame->pendingFork() == nullptr || frame->pendingForkSlot() != index) {
        return;
    }
    const auto *site   = static_cast<const BytecodeHeader *>(frame->pendingForkSite());
    const slot_t raw   = takePendingFork(frame);
    forkWriteSlot(frame, index, raw);
}

void FastVMSchedPass::drainPendingFork(ctx::Frame *frame) {
    if (frame == nullptr || frame->pendingFork() == nullptr) {
        return;
    }
    const data_idx_t slot = frame->pendingForkSlot();
    const auto *site      = static_cast<const BytecodeHeader *>(frame->pendingForkSite());
    const slot_t raw      = takePendingFork(frame);
    forkWriteSlot(frame, slot, raw);
}

void FastVMSchedPass::abandonPendingFork(ctx::Frame *frame) {
    // The value is dropped; the waiting is not. A fault ends the run the frame belonged to, but the
    // child of a taken call is still running on the frame the caller kept for it, and that frame is
    // in this pool: giving it back before the child is done would hand a frame another thread is
    // still writing to the next activation. So the wait happens here too, and only its outcome is
    // thrown away -- a fault of the child is not the fault that ends this run.
    if (frame == nullptr || frame->pendingFork() == nullptr) {
        return;
    }
    try {
        (void)takePendingFork(frame);
    } catch (...) {
    }
}

void fastVmJoinForkSlot(ctx::Frame *frame, data_idx_t index) {
    if (FastVMSchedPass *pass = fastVmRunningPass()) {
        pass->joinPendingFork(frame, index);
    }
}

void fastVmDrainPendingFork(ctx::Frame *frame) {
    if (FastVMSchedPass *pass = fastVmRunningPass()) {
        pass->drainPendingFork(frame);
    }
}

void fastVmAbandonPendingFork(ctx::Frame *frame) {
    // Without the interpreter of the thread the frame's pool belongs to there is no way to give the
    // frame back, so the waiting is only ended here: the caller clears it on the frame it owns, and
    // the pool goes with the run.
    if (frame == nullptr) {
        return;
    }
    if (FastVMSchedPass *pass = fastVmRunningPass()) {
        pass->abandonPendingFork(frame);
        return;
    }
    frame->clearPendingFork();
}

bool FastVMSchedPass::costIsUnbounded(camel::runtime::GCGraph *graph) {
    if (graph == nullptr) {
        return false;
    }
    if (freedGraphs_ == nullptr) {
        freedGraphs_ = context_->watchFreedGraphs();
    }
    if (freedGraphs_->pending()) [[unlikely]] {
        for (const camel::runtime::GCGraph *freed : freedGraphs_->take()) {
            costIsUnbounded_.erase(const_cast<camel::runtime::GCGraph *>(freed));
        }
        freedGraphs_->settled();
    }
    const auto known = costIsUnbounded_.find(graph);
    if (known != costIsUnbounded_.end()) [[likely]] {
        return known->second;
    }
    // Direct callees, walked out from `graph`: the cost of a call of it is what its argument
    // decides exactly when the walk comes back to it. The walk is bounded -- a program too large
    // to settle the question this way is not worth the answer -- and a graph that cannot be
    // placed in a program (a version from a run-time table) is not claimed to be unbounded.
    bool unbounded = false;
    size_t budget  = 512;
    std::vector<camel::runtime::GCGraph *> pending{graph};
    std::vector<camel::runtime::GCGraph *> seen;
    while (!pending.empty() && !unbounded && budget-- > 0) {
        camel::runtime::GCGraph *current = pending.back();
        pending.pop_back();
        if (std::find(seen.begin(), seen.end(), current) != seen.end()) {
            continue;
        }
        seen.push_back(current);
        try {
            // A hosted interpreter runs an image compiled from one program, and that program is
            // what the graph ids in the image are read in. A pass that runs programs itself has
            // its own registry instead.
            const camel::runtime::Program &program =
                (hostProgram_ != nullptr && hostProgram_->contains(current))
                    ? *hostProgram_
                    : programs_.of(current);
            const camel::graph::GraphView &view = current->view();
            for (const camel::graph::NodeRef ref : view.nodes()) {
                if (view.kindOf(ref) != camel::graph::NodeKind::Func) {
                    continue;
                }
                camel::runtime::GCGraph *called = program.calleeOf(*current, ref);
                if (called == graph) {
                    unbounded = true;
                    break;
                }
                if (called != nullptr) {
                    pending.push_back(called);
                }
            }
        } catch (const std::exception &) {
            // Not a graph the back end can place: nothing is claimed about its cost.
        }
    }
    costIsUnbounded_.emplace(graph, unbounded);
    return unbounded;
}

void FastVMSchedPass::populateDirectCallFrame(
    Frame *callerFrame, Frame *calleeFrame, data_arr_t srcArgs, data_arr_t dstSlots,
    data_arr_t argTypes) {
    GUARD(callerFrame != nullptr && calleeFrame != nullptr, "FastVM call frame is null.");
    GUARD(
        srcArgs.size() == dstSlots.size(),
        "FastVM encoded direct-call layout is arity-mismatched.");
    GUARD(
        argTypes.size() == dstSlots.size(),
        "FastVM encoded direct-call layout has no declared type for every destination slot.");
    // The slot's declaration decides how the argument is written (rtdata/base.h,
    // narrowSlotByType): the word the caller holds is not the slot's value until it is the
    // encoding the declaration names.
    if (srcArgs.size() == 1) {
        writeCallSlot(
            calleeFrame,
            dstSlots[0],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[0]),
                readCallSlot(callerFrame, srcArgs[0])));
        return;
    }
    for (size_t argIndex = 0; argIndex < srcArgs.size(); ++argIndex) {
        writeCallSlot(
            calleeFrame,
            dstSlots[argIndex],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[argIndex]),
                readCallSlot(callerFrame, srcArgs[argIndex])));
    }
}

void FastVMSchedPass::captureCallArgValues(
    Frame *callerFrame, data_arr_t srcArgs, std::vector<slot_t> &out) {
    GUARD(callerFrame != nullptr, "FastVM direct call source frame is null.");
    out.resize(srcArgs.size());
    if (srcArgs.size() == 1) {
        out[0] = readCallSlot(callerFrame, srcArgs[0]);
        return;
    }
    for (size_t argIndex = 0; argIndex < srcArgs.size(); ++argIndex) {
        out[argIndex] = readCallSlot(callerFrame, srcArgs[argIndex]);
    }
}

void FastVMSchedPass::populateDirectCallFrameFromValues(
    Frame *calleeFrame, data_arr_t dstSlots, data_arr_t argTypes,
    std::span<const slot_t> argValues) {
    GUARD(calleeFrame != nullptr, "FastVM direct call target frame is null.");
    GUARD(
        argValues.size() == dstSlots.size(),
        "FastVM encoded direct-call layout is arity-mismatched.");
    GUARD(
        argTypes.size() == dstSlots.size(),
        "FastVM encoded direct-call layout has no declared type for every destination slot.");
    if (argValues.size() == 1) {
        writeCallSlot(
            calleeFrame,
            dstSlots[0],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[0]),
                argValues[0]));
        return;
    }
    for (size_t argIndex = 0; argIndex < argValues.size(); ++argIndex) {
        writeCallSlot(
            calleeFrame,
            dstSlots[argIndex],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[argIndex]),
                argValues[argIndex]));
    }
}

void FastVMSchedPass::populateFunctionClosureFrame(Frame *calleeFrame, Function *func) {
    GUARD(calleeFrame != nullptr, "FastVM closure target frame is null.");
    GUARD(func != nullptr, "FastVM closure Function is null.");
    auto *targetGraph = func->graph();
    GUARD(targetGraph != nullptr, "FastVM closure target graph is null.");

    const auto closureNodes = targetGraph->closureNodes();
    if (closureNodes.empty()) {
        return;
    }

    Tuple *closure = func->tuple();
    GUARD(closure != nullptr, "FastVM closure tuple is null.");
    GUARD(
        closure->size() == closureNodes.size(),
        std::format(
            "FastVM closure-arity mismatch for graph '{}': expected {}, got {}.",
            targetGraph->name(),
            closureNodes.size(),
            closure->size()));
    for (size_t i = 0; i < closureNodes.size(); ++i) {
        const auto *port = targetGraph->node(closureNodes[i]);
        GUARD(port != nullptr, "FastVM closure port is null.");
        calleeFrame->set(
            port->dataIndex,
            camel::runtime::formalSlotValue(port->dataType()->code(), closure->get<slot_t>(i)));
    }
}

void FastVMSchedPass::populateIndirectCallFrame(
    Frame *callerFrame, Frame *calleeFrame, Function *func, data_arr_t nargs, data_arr_t wargs,
    camel::runtime::gc_data_idx_t callResult) {
    GUARD(callerFrame != nullptr, "FastVM indirect call source frame is null.");
    GUARD(calleeFrame != nullptr, "FastVM indirect call target frame is null.");
    GUARD(func != nullptr, "FastVM indirect call callee Function is null.");
    auto *targetGraph = func->graph();
    GUARD(targetGraph != nullptr, "FastVM indirect call target graph is null.");
    GUARD(!wargs.empty(), "FastVM indirect CALL requires with-arg[0] as Function.");

    const auto *callerGraph = callerFrame->graph();
    GUARD(callerGraph != nullptr, "FastVM indirect call source frame has no runtime graph.");

    // The caller's position of the call: the node whose result slot the instruction writes. The
    // plan's row table is the translation the node-form back ends share, but the framed JIT exit
    // runs instructions that table does not carry, so the graph is asked directly -- and only when
    // a check fails, so the call path pays nothing for a message it usually does not write.
    const auto callPosition = [&] {
        for (camel::runtime::gc_cnt_t at = 0; at < callerGraph->nodeCount(); ++at) {
            const auto *one = callerGraph->node(at);
            if (one != nullptr && one->kind == camel::runtime::GCNodeKind::Call &&
                one->dataIndex == callResult) {
                return std::format("node {}", at);
            }
        }
        return std::format("node ? (result slot {})", callResult);
    };

    // A call site whose arguments and target ports disagree is a defect of the *rewrite* that wrote
    // the call: the program is wrong, the machine is not. It is reported the way the node VM
    // reports it (`fillFrameForIndirectCall`, src/stdlib/std/exec/graph_runtime_support.cpp) -- the
    // pass fails with the caller's position and the counts -- and never as an abort: an abort
    // answers the disagreement with this machine's own verdict, in place of the caller's.
    const auto normPorts = targetGraph->normPorts();
    if (nargs.size() != normPorts.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call norm-arity mismatch: caller graph '{}' {} has {} args, "
                "target graph '{}' has {} norm ports.",
                callerGraph->name(),
                callPosition(),
                nargs.size(),
                targetGraph->name(),
                normPorts.size()));
    }
    for (size_t i = 0; i < normPorts.size(); ++i) {
        const auto *port = targetGraph->node(normPorts[i]);
        GUARD(port != nullptr, "FastVM indirect call norm port is null.");
        calleeFrame->set(
            port->dataIndex,
            camel::runtime::formalSlotValue(
                port->dataType()->code(),
                callerFrame->get<slot_t>(nargs[i])));
    }

    const auto withPorts = targetGraph->withPorts();
    if (wargs.size() - 1 != withPorts.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call with-arity mismatch: caller graph '{}' {} has {} "
                "explicit with args, target graph '{}' has {} with ports.",
                callerGraph->name(),
                callPosition(),
                wargs.size() - 1,
                targetGraph->name(),
                withPorts.size()));
    }
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const auto *port = targetGraph->node(withPorts[i]);
        GUARD(port != nullptr, "FastVM indirect call with port is null.");
        calleeFrame->set(
            port->dataIndex,
            camel::runtime::formalSlotValue(
                port->dataType()->code(),
                callerFrame->get<slot_t>(wargs[i + 1])));
    }

    populateFunctionClosureFrame(calleeFrame, func);
}

void FastVMSchedPass::populateMarkedCallFrame(
    Frame *calleeFrame, Function *func, std::span<const slot_t> normArgs,
    std::span<const slot_t> withArgs) {
    GUARD(calleeFrame != nullptr, "FastVM marked call target frame is null.");
    GUARD(func != nullptr, "FastVM marked call Function is null.");
    auto *targetGraph = func->graph();
    GUARD(targetGraph != nullptr, "FastVM marked call target graph is null.");

    const auto normPorts = targetGraph->normPorts();
    const auto withPorts = targetGraph->withPorts();
    GUARD(
        normArgs.size() == normPorts.size(),
        std::format(
            "FastVM marked call norm-arity mismatch for graph '{}': expected {}, got {}.",
            targetGraph->name(),
            normPorts.size(),
            normArgs.size()));
    GUARD(
        withArgs.size() == withPorts.size(),
        std::format(
            "FastVM marked call with-arity mismatch for graph '{}': expected {}, got {}.",
            targetGraph->name(),
            withPorts.size(),
            withArgs.size()));

    for (size_t i = 0; i < normPorts.size(); ++i) {
        const auto *port = targetGraph->node(normPorts[i]);
        GUARD(port != nullptr, "FastVM marked call norm port is null.");
        calleeFrame->set(port->dataIndex, normArgs[i]);
    }
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const auto *port = targetGraph->node(withPorts[i]);
        GUARD(port != nullptr, "FastVM marked call with port is null.");
        calleeFrame->set(port->dataIndex, withArgs[i]);
    }

    populateFunctionClosureFrame(calleeFrame, func);
}

namespace {

const CompileStrategy kFastVmCompileStrategy{
    .enableTailCallDetection = true,
    .enableInlineOperators   = true,
    .optimizationStrategies  = OptimizationStrategyCode::All,
};

// Graphs created while the program runs are compiled into the same bytecode vector, which the
// interpreter and the JIT address by pointer while frames are active: it must never move. Its
// capacity is reserved up front (untouched pages cost no memory).
constexpr size_t kLateBytecodeReserve = size_t{1} << 22; // 4M bytecodes, 32 MiB

} // namespace

void FastVMSchedPass::precompile(
    const camel::runtime::Program &program, camel::runtime::GCGraph *runtimeRoot) {
    GUARD(runtimeRoot != nullptr, "Runtime root graph is null.");
    const camel::profile::PhaseScope timed("fvm:bytecode");
    auto linked = compileAndLink(context_, program, runtimeRoot, kFastVmCompileStrategy);
    codeSpace_  = std::make_shared<CodeSpace>();
    bytecodes_  = std::move(linked.codes);
    bytecodes_.reserve(bytecodes_.size() + std::max(kLateBytecodeReserve, bytecodes_.size() * 4));
    offsetMap_ = std::move(linked.offsetMap);
    loopPcs_   = std::move(linked.loopPcs);
    for (const auto &[offset, length, runtimeGraph] : linked.graphs) {
        if (!runtimeGraph) {
            continue;
        }
        setFastVmEntryPcOf(runtimeGraph, offset);
        setFastVmGraphLengthOf(runtimeGraph, length);
        leaseCode(runtimeGraph, offset, length);
    }
}

void FastVMSchedPass::leaseCode(camel::runtime::GCGraph *graph, size_t start, size_t length) {
    if (&bytecodes_ != &ownBytecodes_) {
        return; // a host's image
    }
    camel::runtime::fastVmStateOf(*graph).codeLease =
        std::make_shared<CodeLease>(codeSpace_, start, length);
#if ENABLE_FASTVM_JIT
    // A version that already has its JIT entry (a second lease of the same graph) keeps the entry
    // cleared with the new lease.
    attachJitEntry(graph, fastVmJitEntryOf(graph));
#endif
}

void FastVMSchedPass::compileLate(camel::runtime::GCGraph *graph) {
    const camel::profile::PhaseScope timed("fvm:bytecode");
    // What is compiled is read from the graphs themselves, not from a table keyed by address: a
    // graph created at run time can be collected and its address reused by a new one.
    // Bytecode a freed graph version left is used first. The size is not known before the graph
    // is compiled, so with a free range to try, it is compiled once to be measured (nothing
    // registered), then again where it goes.
    const bool own = &bytecodes_ == &ownBytecodes_;
    size_t at      = bytecodes_.size();
    bool inGap     = false;
    if (own && codeSpace_->hasFree()) {
        const auto probe = compileAndLinkFrom(
            context_,
            programs_.of(graph),
            graph,
            kFastVmCompileStrategy,
            fastVmEntryPcOf,
            at,
            /*registerOrigins=*/false);
        if (const auto start = codeSpace_->allocate(probe.codes.size())) {
            at    = *start;
            inGap = true;
        }
    }
    auto linked = compileAndLinkFrom(
        context_,
        programs_.of(graph),
        graph,
        kFastVmCompileStrategy,
        fastVmEntryPcOf,
        at);
    if (inGap) {
        std::copy(linked.codes.begin(), linked.codes.end(), bytecodes_.begin() + at);
    } else if (bytecodes_.size() + linked.codes.size() > bytecodes_.capacity()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "FastVM: no room left to compile graph '{}' created at run time ({} bytecodes in "
                "use)",
                graph->name(),
                bytecodes_.size()));
    }
    if (!inGap) {
        bytecodes_.insert(bytecodes_.end(), linked.codes.begin(), linked.codes.end());
    }
    for (const auto &[offset, length, runtimeGraph] : linked.graphs) {
        setFastVmEntryPcOf(runtimeGraph, offset);
        setFastVmGraphLengthOf(runtimeGraph, length);
        leaseCode(runtimeGraph, offset, length);
#if ENABLE_FASTVM_JIT
        setJitCompileFailedOf(runtimeGraph, false, true);
        {
            // A version leased here has no entry and no refusal: both belong to the code an earlier
            // version of it was given, and the entry pc on the version is what makes the next call
            // compile it.
            std::lock_guard lock(jitCacheMutex_);
            jitRefusals_.erase(runtimeGraph);
        }
#endif
        statsNoteGraph(runtimeGraph, offset);
    }
}

void FastVMSchedPass::push(size_t pc, Frame *frame) {
    if (stackDepth_ + nestedCalls_ >= maxRecursionDepth_ + camel::execute::kEntryCalls) {
        camel::execute::throwRecursionLimitReached(frame->graphName(), maxRecursionDepth_);
    }
    if (stackDepth_ == pcStack_.size()) [[unlikely]] {
        const size_t grown =
            std::min(pcStack_.size() * 2, maxRecursionDepth_ + camel::execute::kEntryCalls);
        pcStack_.resize(grown);
        frameStack_.resize(grown);
    }
    pcStack_[stackDepth_]    = pc;
    frameStack_[stackDepth_] = frame;
    ++stackDepth_;
}

std::pair<size_t, Frame *> FastVMSchedPass::pop() {
    GUARD(stackDepth_ > 0, "FastVM call stack underflow.");
    --stackDepth_;
    size_t pc    = pcStack_[stackDepth_];
    Frame *frame = frameStack_[stackDepth_];
    return {pc, frame};
}

void FastVMSchedPass::requireNestedCallRoom(const Frame *caller) const {
    // The entry graph's call of main is open too and is not counted (kEntryCalls).
    const size_t openCalls = stackDepth_ + nestedCalls_;
    if (openCalls >= maxRecursionDepth_ + camel::execute::kEntryCalls) {
        camel::execute::throwRecursionLimitReached(caller->graphName(), maxRecursionDepth_);
    }
    if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
        camel::execute::throwNativeStackExhausted(caller->graphName(), openCalls);
    }
}

slot_t FastVMSchedPass::callElement(const HigherOrderCallSite &site, Frame *frame) {
    ++nestedCalls_;
#if ENABLE_FASTVM_JIT
    slot_t result = invokeCallOrJit(site.entryPc, site.runtimeGraph, frame, currentJitCtx_);
#else
    slot_t result = call(site.entryPc, frame);
#endif
    --nestedCalls_;
    // The result is handed straight to its store: `map` copies the element bytes into the output
    // array, `filter` reads a boolean, `foreach` drops it. A view is therefore harmless here; the
    // stores where a value outlives the element materialise it.
    return result;
}

void FastVMSchedPass::inspectInstruction(size_t pc, Frame *frame) {
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    if (auto sourceContext = context_->sourceContext()) {
        origin = sourceContext->debugMap().pcOrigin(pc);
        sourceContext->setCurrentRuntimeOrigin(origin);
    }
    auto *observer = camel::execute::executionObserver();
    if (observer == nullptr) {
        return;
    }
    const Bytecode &bc = bytecodes_[pc];
    camel::execute::InstructionSite site;
    site.pc     = pc;
    site.frame  = frame;
    site.origin = origin;
    switch (bc.opcode) {
    case OpCode::FUNC:
        site.effect     = camel::execute::InstructionEffect::Call;
        site.resultSlot = bc.result;
        break;
    case OpCode::RETN:
        site.effect = camel::execute::InstructionEffect::Return;
        break;
    case OpCode::TAIL:
        site.effect = camel::execute::InstructionEffect::TailCall;
        break;
    case OpCode::JUMP:
    case OpCode::LTST:
    case OpCode::LEND:
        site.effect = camel::execute::InstructionEffect::Jump; // its result field is no slot
        break;
    default:
        site.resultSlot = bc.result;
        break;
    }
    observer->beforeInstruction(site);
}

void FastVMSchedPass::observeFault(const camel::core::error::RuntimeFault &fault) {
    if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
        observer->faultRaised(fault, faultIsolationDepth() != 0 && isIsolatableFault(fault.diag()));
    }
}

void FastVMSchedPass::reportConfig(std::ostream &os) const {
    // The settings the run got, not the ones the declaration offers. The one place the two can
    // differ is the mode: `ENABLE_FASTVM_JIT` is x86-64 only, so a build without a code generator
    // compiles nothing whichever mode its declaration asked for, and the MIR the JIT would keep
    // is kept by nobody. Everything else is what the constructor mapped in.
#if ENABLE_FASTVM_JIT
    const char *mode =
        jitConfig_.policy == jit::JitPolicy::Always
            ? "Always"
            : (jitConfig_.policy == jit::JitPolicy::OnDemand ? "OnDemand" : "Disabled");
    const size_t threshold = jitConfig_.hotThreshold;
    const bool traceMir    = enableJitTraceMir_;
#else
    const char *mode       = "Disabled";
    const size_t threshold = config_.jitHotThreshold;
    const bool traceMir    = false;
#endif
    os << "[fastvm] config jit=" << mode << " hot_threshold=" << threshold
       << " trace_mir=" << (traceMir ? "on" : "off")
       << " stats=" << (statsPath_.empty() ? std::string("(none)") : statsPath_) << '\n';
}

const camel::runtime::Program *FastVMSchedPass::applyFrom(
    const camel::runtime::Program *program, const camel::runtime::GCGraph *entry,
    std::ostream &os) {
    if (entry == nullptr) {
        return apply(program, os);
    }
    // The graph this run starts from, handed to `apply` the way its own body reads it; `apply`
    // clears it, so a later run of this pass starts at the program's entry again.
    // Held for the length of the call and cleared on the way out, including through an exception:
    // the member is read by `apply`, and a throw out of it must not leave a later run starting from
    // a graph this call named.
    struct ClearOnExit {
        const camel::runtime::GCGraph **field;
        ~ClearOnExit() { *field = nullptr; }
    } clearOnExit{&entryGraph_};
    entryGraph_ = entry;
    return apply(program, os);
}

const camel::runtime::Program *
FastVMSchedPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    (void)os;
    GUARD(
        entryGraph_ != nullptr || program->root() != nullptr,
        "FastVM requires a non-null runtime root graph.");

#if !ENABLE_FASTVM_JIT
    // `std::jit` in a build whose JIT has no code generator for this processor: the pass is
    // accepted and runs the bytecode interpreter. The pass says so itself, at the moment it runs,
    // and not from a table of names in the pipeline: the sentence is a warning the run reports,
    // and it names the pass, not a back end the pipeline picked.
    if (config_.jitMode != FastVMConfig::JitMode::Disabled && !saidNoCodeGenerator_) {
        saidNoCodeGenerator_ = true;
        if (context_) {
            auto warning  = camel::core::error::DiagnosticBuilder::of(
                                camel::core::error::RuntimeDiag::JitWithoutCodeGenerator)
                                .commit();
            warning.stage = "pass:std::jit";
            auto sink     = context_->runtimeDiagSink();
            if (sink) {
                try {
                    sink->add(std::move(warning));
                } catch (const camel::core::error::DiagnosticsLimitExceededBaseException &) {
                    // The run's sink already holds an error; its own report is the one that
                    // matters.
                }
                sink->dump(std::cerr, false);
            }
        }
    }
#endif

    if (config_.reportConfig) {
        reportConfig(std::cerr);
    }

    if (camel::profile::enabled()) {
#if ENABLE_FASTVM_JIT
        camel::profile::setBackend(
            jitConfig_.policy == jit::JitPolicy::Disabled ? "std::fvm" : "std::jit");
#else
        // A build without the JIT runs this pass as `std::fvm`, whichever name it was given.
        camel::profile::setBackend("std::fvm");
#endif
    }

    auto *runtimeRoot = entryGraph_ != nullptr ? const_cast<camel::runtime::GCGraph *>(entryGraph_)
                                               : program->root();
    entryGraph_       = nullptr;
    camel::execute::RunScope runScope(programs_, *context_, program);
    precompile(*program, runtimeRoot);

    stackDepth_  = 0;
    nestedCalls_ = 0;
    // Written however the run ends (no-op unless std::fvm is given stats="file").
    struct StatsAtExit {
        FastVMSchedPass *vm;
        ~StatsAtExit() {
            vm->statsWrite();
            if (camel::core::mm::statsReportEnabled()) {
                std::cerr << "fvm_code_bytecodes=" << vm->bytecodes_.size() << '\n';
#if ENABLE_FASTVM_JIT
                // The entries name the graph versions that were compiled on the way; one whose
                // version the collector freed must not be here (it would name a dead graph and
                // the map would grow with every run-time specialization).
                std::cerr << "fvm_jit_entries=" << vm->jitEntryCount() << '\n';
#endif
            }
        }
    } statsAtExit{this};

#if ENABLE_FASTVM_JIT
    // The code generator is made in every release that has one, also for the pass whose policy
    // compiles none of its own call sites: `jit:exec` is the operator that runs a function's
    // machine code (`src/stdlib/jit.cml`), so the graphs it names are compiled whatever the
    // scheduling pass was asked to do. Under `Disabled` nothing else is compiled -- the tier policy
    // still refuses every call site, and `compileTaggedGraphs` below is the one caller that asks
    // for a graph -- so `std::fvm` runs exactly the program it ran before, and only the functions a
    // `#jit` call names are machine code.
    if (!jitBackend_) {
        jitBackend_ = createBackend();
    }
    for (const auto &[g, _] : offsetMap_) {
        if (g) {
            setJitCompileFailedOf(g, false, true);
            std::lock_guard lock(jitCacheMutex_);
            jitRefusals_.erase(g);
        }
    }
    JitContext jitCtx{this, bytecodes_.data()};
    currentJitCtx_ = &jitCtx;
    statsBegin();
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
        "JIT",
        "JIT policy: {}",
        jitConfig_.policy == JitPolicy::Disabled
            ? "Disabled"
            : (jitConfig_.policy == JitPolicy::Always ? "Always" : "OnDemand")));
    if (jitConfig_.policy == JitPolicy::Always) {
        CAMEL_LOG_INFO_S(
            "JIT",
            "JIT Always: switched to lazy compile-by-touch (no startup full-graph compile)");
        compileAndCacheGraph(runtimeRoot, offsetMap_.at(runtimeRoot));
    } else if (jitConfig_.policy == JitPolicy::OnDemand) {
        CAMEL_LOG_INFO_S("JIT", "JIT OnDemand: start with interpreter, compile on hot threshold");
    }
    if (jitBackend_) {
        compileTaggedGraphs();
    }
    // An entry graph is entered once and has no call site to count, so the call-count arm of the
    // hot threshold can never reach it; the eager-loop arm can (`tier_policy.cpp`, which compiles a
    // graph whose cost is its rounds). Without this an entry graph is never compiled under the
    // default OnDemand policy, and a program that `std::opt` has inlined into its entry graph --
    // the call boundaries the hot threshold hangs on folded away -- runs entirely on the
    // interpreter (D-1204-143: b1's `std::jit` 120 ms, 554 ms with `std::opt` before it). The
    // predicate is the call targets' own, so the two cannot drift apart.
    if (jitBackend_ && !jitFnOf(runtimeRoot) &&
        tierPolicy_.shouldJit(kEntryGraphCalls, graphHasLoopRegions(runtimeRoot))) {
        compileAndCacheGraph(runtimeRoot, offsetMap_.at(runtimeRoot));
    }
    JitEntryFn entryJitFn = jitFnOf(runtimeRoot);
    if (jitBackend_ && entryJitFn) {
        CAMEL_LOG_INFO_S("JIT", "Executing entry graph '{}' via JIT", runtimeRoot->name());
        Frame *frame = framePool_.acquire(runtimeRoot->frameLayout());
        opperf::start();
        slot_t result = invokeOwnedJitFrame(entryJitFn, frame, &jitCtx);
        opperf::stop();
        opperf::report(std::cout);
        context_->captureProcessExitCode(runtimeRoot, result);
        return nullptr;
    }
    CAMEL_LOG_INFO_S(
        "JIT",
        "Entry graph '{}' not in JIT cache, falling back to interpreter",
        runtimeRoot->name());
#else
    statsBegin();
#endif

    opperf::start();
    size_t pc    = graphEntryPc(runtimeRoot);
    Frame *frame = framePool_.acquire(runtimeRoot->frameLayout());
    try {
        slot_t result = call(pc, frame);
        context_->captureProcessExitCode(runtimeRoot, result);
    } catch (...) {
        stackDepth_  = 0;
        nestedCalls_ = 0;
        throw;
    }
    opperf::stop();
    opperf::report(std::cout);
    camel::execute::printExecPlanCountsIfWanted();
    return nullptr;
}

slot_t FastVMSchedPass::invoke(
    const camel::core::context::context_ptr_t &ctx, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, std::span<const slot_t> arguments,
    std::span<const slot_t> withArguments, std::span<const slot_t> closure) {
    GUARD(program != nullptr, "FastVM invoke needs the program the graph belongs to.");
    GUARD(graph != nullptr, "FastVM invoke needs a graph.");
    // The run the values live in. `apply` opens this same scope around a whole program, and a call
    // made from inside that run -- an operator that asks the scheduler for a graph, the way `jit:exec`
    // does once per `#jit` call -- is already in it: opening a second run scans every graph of the
    // program and roots it again, which is most of what such a call costs when the callee is a small
    // graph. What has to hold is that the graph, the arguments and the answer are roots while the
    // collector may move them, and the run that is open is that.
    std::optional<camel::execute::RunScope> openedRun;
    if (!programs_.hasRunFor(program)) {
        openedRun.emplace(programs_, ctx ? *ctx : *context_, program);
    }

    // What is prepared is the graph *version's*: the entry pc is stored on the version, so a
    // version that has one was compiled by an earlier call and this call compiles nothing. A
    // version the collector freed is gone with its entry, and the version made in its place is
    // compiled on its own first call -- the state follows the graph, not this pass's table.
    const bool prepared = fastVmEntryPcOf(graph).has_value();
    if (prepared) {
        ++invokeReuse_;
        CAMEL_LOG_INFO_S("invoke", "graph '{}' reused its prepared version", graph->name());
    }
    // The bytecode of a graph the program did not run through `apply` is compiled here for the
    // first time. It goes into the pass's own vector, which must never move while a frame is
    // active, so its capacity is reserved before the first late compile -- the same reserve
    // `apply` makes for a program, and the same reason.
    if (&bytecodes_ == &ownBytecodes_ && bytecodes_.capacity() == 0) {
        bytecodes_.reserve(kLateBytecodeReserve);
    }
    const size_t entryPc = graphEntryPc(graph);

    Frame *frame     = framePool_.acquire(graph->frameLayout());
    const auto ports = graph->normPorts();
    GUARD(
        ports.size() == arguments.size(),
        std::format(
            "FastVM invoke of graph '{}' needs {} argument(s), got {}.",
            graph->name(),
            ports.size(),
            arguments.size()));
    for (size_t i = 0; i < ports.size(); ++i) {
        const auto *port = graph->node(ports[i]);
        GUARD(port != nullptr, "FastVM invoke parameter port is null.");
        frame->set(port->dataIndex, arguments[i]);
    }
    const auto withPorts = graph->withPorts();
    GUARD(
        withPorts.size() == withArguments.size(),
        std::format(
            "FastVM invoke of graph '{}' needs {} with-argument(s), got {}.",
            graph->name(),
            withPorts.size(),
            withArguments.size()));
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const auto *port = graph->node(withPorts[i]);
        GUARD(port != nullptr, "FastVM invoke with-parameter port is null.");
        frame->set(port->dataIndex, withArguments[i]);
    }
    // The body's captured values are read from the graph's closure nodes and written nowhere else,
    // so a caller that holds the graph and not the function value leaves them as the graph has
    // them -- the same rule the node VM's `callGraph` states.
    const auto closureNodes = graph->closureNodes();
    GUARD(
        closure.empty() || closureNodes.size() == closure.size(),
        std::format(
            "FastVM invoke of graph '{}' needs {} closure value(s), got {}.",
            graph->name(),
            closureNodes.size(),
            closure.size()));
    for (size_t i = 0; i < closureNodes.size() && i < closure.size(); ++i) {
        const auto *node = graph->node(closureNodes[i]);
        GUARD(node != nullptr, "FastVM invoke closure node is null.");
        frame->set(node->dataIndex, closure[i]);
    }

    // One call on top of the calls already open in the program that asked for it, counted the way
    // a call through a function value is: it runs on the native stack and the recursion limit is
    // on the sum.
    requireNestedCallRoom(frame);
    ++nestedCalls_;
    try {
#if ENABLE_FASTVM_JIT
        // A JIT context is the one the running program's `apply` installed; a call from outside a
        // run has none, and compiled code has nowhere to record a fault it takes, so it is the
        // interpreter that runs the graph then.
        slot_t result = currentJitCtx_ ? invokeCallOrJit(entryPc, graph, frame, currentJitCtx_)
                                       : call(entryPc, frame);
#else
        slot_t result = call(entryPc, frame);
#endif
        --nestedCalls_;
        return result;
    } catch (...) {
        --nestedCalls_;
        throw;
    }
}

void FastVMSchedPass::evalMarkedOperator(
    const MarkOpCode op, data_idx_t self, data_arr_t nargs, data_arr_t wargs, Frame &currFrame) {
    switch (op) {
    case MarkOpCode::MapArr:
        evalMarkedOperator_map_arr(self, nargs, wargs, currFrame);
        break;
    case MarkOpCode::FilterArr:
        evalMarkedOperator_filter_arr(self, nargs, wargs, currFrame);
        break;
    case MarkOpCode::ReduceArr:
        evalMarkedOperator_reduce_arr(self, nargs, wargs, currFrame);
        break;
    case MarkOpCode::ForeachArr:
        evalMarkedOperator_foreach_arr(self, nargs, wargs, currFrame);
        break;
    case MarkOpCode::Isolate:
        evalMarkedOperator_isolate(self, nargs, wargs, currFrame);
        break;
    default:
        throw std::runtime_error(
            "Unsupported marked operator in FastVM.: the dispatch reached a case no handler "
            "covers");
    }
}

void FastVMSchedPass::evalMarkedOperator_map_arr(
    data_idx_t self, data_arr_t nargs, data_arr_t wargs, Frame &currFrame) {
    Array *source = currFrame.get<Array *>(nargs[0]);
    source->requireHostElements("map");
    // One decision for the whole call (Array::elementRead): whether an element is read as a
    // view into the array's block, out of the slot layout, or out of its own width.
    const Array::ElementRead readClass = source->elementRead();
    const bool useViews                = readClass == Array::ElementRead::View;
    const type::DataLayout *viewLayout =
        useViews ? type::pureDataLayout(source->elemType()) : nullptr;
    if (useViews) {
        // The view points into the block; an inline array is promoted once before the loop.
        source->ensureBlock();
    }
    const size_t arrSize = currFrame.get<Array *>(nargs[0])->size();
    auto *resultType     = currFrame.typeAt<ArrayType>(self);

    Array *res = Array::create(mm::autoSpace(), resultType, arrSize);
    currFrame.set(self, res);

    // The source's read class and the result's write class are fixed here, once; the arrays are
    // re-read on every round because an element callback is a safepoint and may move them.
    dispatchElementAccess(readClass, res->elementWrite(), [&](auto readTag, auto writeTag) {
        constexpr Array::ElementRead kRead   = readTag.value;
        constexpr Array::ElementWrite kWrite = writeTag.value;
        for (size_t i = 0; i < arrSize; ++i) {
            Array *arr                     = currFrame.get<Array *>(nargs[0]);
            Function *func                 = currFrame.get<Function *>(wargs[0]);
            const HigherOrderCallSite site = higherOrderCallSite(func);
            slot_t element                 = arr->readElement<kRead>(i, viewLayout);
            requireNestedCallRoom(&currFrame);
            Frame *frame = framePool_.acquire(site.runtimeGraph->frameLayout());
            populateMarkedCallFrame(frame, func, std::span<const slot_t>(&element, 1));

            slot_t result = callElement(site, frame);
            currFrame.get<Array *>(self)->writeElement<kWrite>(i, result, resultType);
        }
    });
}

void FastVMSchedPass::evalMarkedOperator_filter_arr(
    data_idx_t self, data_arr_t nargs, data_arr_t wargs, Frame &currFrame) {
    Array *source                      = currFrame.get<Array *>(nargs[0]);
    source->requireHostElements("filter");
    const Array::ElementRead readClass = source->elementRead();
    const bool useViews                = readClass == Array::ElementRead::View;
    const type::DataLayout *viewLayout =
        useViews ? type::pureDataLayout(source->elemType()) : nullptr;
    if (useViews) {
        source->ensureBlock();
    }
    const size_t arrSize = currFrame.get<Array *>(nargs[0])->size();
    auto *resultType     = currFrame.typeAt<ArrayType>(self);

    // Starts empty: Array::create(n) makes n null elements, and the kept ones were appended
    // after them.
    Array *filtered = Array::create(mm::autoSpace(), resultType, 0);
    currFrame.set(self, filtered);

    dispatchElementRead(readClass, [&](auto readTag) {
        constexpr Array::ElementRead kRead = readTag.value;
        for (size_t i = 0; i < arrSize; ++i) {
            Array *arr                     = currFrame.get<Array *>(nargs[0]);
            Function *func                 = currFrame.get<Function *>(wargs[0]);
            const HigherOrderCallSite site = higherOrderCallSite(func);
            slot_t element                 = arr->readElement<kRead>(i, viewLayout);
            requireNestedCallRoom(&currFrame);
            Frame *frame = framePool_.acquire(site.runtimeGraph->frameLayout());
            populateMarkedCallFrame(frame, func, std::span<const slot_t>(&element, 1));

            slot_t result = callElement(site, frame);

            if (fromSlot<bool>(result)) {
                currFrame.get<Array *>(self)->append(
                    currFrame.get<Array *>(nargs[0])->readElement<kRead>(i, viewLayout),
                    resultType);
            }
        }
    });

    currFrame.get<Array *>(self)->shrinkToFit(resultType);
}

void FastVMSchedPass::evalMarkedOperator_reduce_arr(
    data_idx_t self, data_arr_t nargs, data_arr_t wargs, Frame &currFrame) {
    Array *source                      = currFrame.get<Array *>(nargs[0]);
    source->requireHostElements("reduce");
    const Array::ElementRead readClass = source->elementRead();
    const bool useViews                = readClass == Array::ElementRead::View;
    const type::DataLayout *viewLayout =
        useViews ? type::pureDataLayout(source->elemType()) : nullptr;
    if (useViews) {
        source->ensureBlock();
    }
    const size_t arrSize = currFrame.get<Array *>(nargs[0])->size();
    slot_t init          = currFrame.get<slot_t>(wargs[1]);

    // The accumulator type, resolved once: a value stored into the accumulator outlives the
    // element read that produced it, so the store materialises it.
    const type::Type *accumulatorType = nullptr;
    if (Function *fn = currFrame.get<Function *>(wargs[0]); fn != nullptr) {
        accumulatorType = fn->graph() != nullptr && fn->graph()->funcType() != nullptr
                              ? fn->graph()->funcType()->loweredExitType()
                              : nullptr;
    }

    // Preserve left-fold semantics: an empty array returns the initial value immediately.
    if (arrSize == 0) {
        currFrame.set(self, init);
        return;
    }

    currFrame.set(self, init);

    dispatchElementRead(readClass, [&](auto readTag) {
        constexpr Array::ElementRead kRead = readTag.value;
        for (size_t i = 0; i < arrSize; ++i) {
            Array *arr                     = currFrame.get<Array *>(nargs[0]);
            Function *func                 = currFrame.get<Function *>(wargs[0]);
            const HigherOrderCallSite site = higherOrderCallSite(func);
            const slot_t args[]            = {
                currFrame.get<slot_t>(self),
                arr->readElement<kRead>(i, viewLayout)};
            requireNestedCallRoom(&currFrame);
            Frame *frame = framePool_.acquire(site.runtimeGraph->frameLayout());
            populateMarkedCallFrame(frame, func, std::span<const slot_t>(args, 2));

            // The accumulator is the value the next round reads, so it is a value, not a view of
            // the element this round read. The store is the boundary: materialise here.
            const slot_t next = camel::core::rtdata::materializeCallResult(
                callElement(site, frame),
                accumulatorType);
            CAMEL_ASSERT_NOT_VIEW(next, accumulatorType, "the reduce accumulator");
            currFrame.set(self, next);
        }
    });
}

void FastVMSchedPass::evalMarkedOperator_foreach_arr(
    data_idx_t self, data_arr_t nargs, data_arr_t wargs, Frame &currFrame) {
    Array *source                      = currFrame.get<Array *>(nargs[0]);
    source->requireHostElements("foreach");
    const Array::ElementRead readClass = source->elementRead();
    const bool useViews                = readClass == Array::ElementRead::View;
    const type::DataLayout *viewLayout =
        useViews ? type::pureDataLayout(source->elemType()) : nullptr;
    if (useViews) {
        source->ensureBlock();
    }
    const size_t arrSize = currFrame.get<Array *>(nargs[0])->size();

    dispatchElementRead(readClass, [&](auto readTag) {
        constexpr Array::ElementRead kRead = readTag.value;
        for (size_t i = 0; i < arrSize; ++i) {
            Array *arr                     = currFrame.get<Array *>(nargs[0]);
            Function *func                 = currFrame.get<Function *>(wargs[0]);
            const HigherOrderCallSite site = higherOrderCallSite(func);
            slot_t element                 = arr->readElement<kRead>(i, viewLayout);
            requireNestedCallRoom(&currFrame);
            Frame *frame = framePool_.acquire(site.runtimeGraph->frameLayout());
            populateMarkedCallFrame(frame, func, std::span<const slot_t>(&element, 1));

            callElement(site, frame);
        }
    });

    // foreach has no aggregate return value.
    currFrame.set(self, NullSlot);
}

// The fault-isolation node (docs/technical/33_fault_isolation.md): a call of the function value
// given first, in which a fault of the program becomes the failed form of the node's `T!`.
//
// The callee runs in a nested activation of call() (or in compiled code entered through
// invokeOwnedJitFrame), so the boundary is one activation: its handlers release every frame it
// pushed and its own frame, and bring stackDepth_ back to its base, before the fault arrives
// here. Compiled code never has a C++ exception cross it: it returns to its wrapper with the
// fault recorded, and the wrapper's caller throws.
void FastVMSchedPass::evalMarkedOperator_isolate(
    data_idx_t self, data_arr_t nargs, data_arr_t wargs, Frame &currFrame) {
    (void)wargs;
    Function *func = currFrame.get<Function *>(nargs[0]);
    GUARD(func != nullptr && func->graph() != nullptr, "Fault-isolation callee is null.");
    const HigherOrderCallSite site = higherOrderCallSite(func);

    std::array<slot_t, 8> inlineArgs;
    std::vector<slot_t> heapArgs;
    const size_t argCount = nargs.size() - 1;
    slot_t *args          = inlineArgs.data();
    if (argCount > inlineArgs.size()) {
        heapArgs.resize(argCount);
        args = heapArgs.data();
    }
    for (size_t i = 0; i < argCount; ++i) {
        args[i] = currFrame.get<slot_t>(nargs[i + 1]);
    }

    // The room for the call is the caller's: a recursion limit reached here is a fault of the
    // enclosing graph, outside the boundary.
    requireNestedCallRoom(&currFrame);
    const size_t stackDepthBefore  = stackDepth_;
    const size_t nestedCallsBefore = nestedCalls_;
    // The frames of the call are the ones a fault inside it unwinds; the caller's are not.
    const camel::core::context::FramePool::IsolationFloor floor(framePool_);
    Frame *frame                   = framePool_.acquire(site.runtimeGraph->frameLayout());
    populateMarkedCallFrame(frame, func, std::span<const slot_t>(args, argCount));

    slot_t value = NullSlot;
    try {
        camel::core::error::FaultIsolationScope boundary;
        value = callElement(site, frame);
    } catch (const Diagnostic &fault) {
        if (!camel::core::error::isIsolatedFault(fault)) {
            throw;
        }
        GUARD(
            stackDepth_ == stackDepthBefore,
            "A fault left the call stack changed at its isolation boundary.");
        (void)stackDepthBefore;
        // callElement counts its nested activation without a guard.
        nestedCalls_ = nestedCallsBefore;
        currFrame.set(self, camel::execute::isolatedFaultToError(fault));
        return;
    }
    const auto *calleeType   = site.runtimeGraph->funcType();
    const Type *calleeResult = calleeType ? calleeType->loweredExitType() : nullptr;
    currFrame.set(
        self,
        camel::execute::wrapIsolatedResult(value, calleeResult, currFrame.typeAt<Type>(self)));
}

#if ENABLE_FASTVM_JIT

#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
slot_t FastVMSchedPass::invokeOwnedJitFrame(JitEntryFn fn, Frame *frame, void *jitCtx) {
    // Framed code has a driver of its own. What follows is for frameless code only: code that
    // calls nothing, keeps frames on the machine stack, and so must not have a safepoint of the
    // collector under it.
    if (fastVmJitFramedOf(frame->graph())) {
        return runFramedJit(fn, frame, jitCtx);
    }
    slot_t *slots = frame->slotBase();
    slots[0]      = reinterpret_cast<slot_t>(frame);
    auto *jc      = static_cast<JitContext *>(jitCtx);
    // Compiled code counts its own nested calls against what the interpreter's stack has left, so
    // that a recursion ends at the same call whichever of the two runs it. What is left is the
    // room the interpreters' own check allows -- the limit plus the entry call kEntryCalls exempts
    // (push(), requireNestedCallRoom()) -- less the calls already open, whichever spelling put
    // them there: push() for a direct call, nestedCalls_ for a call through a function value.
    // Both are subtracted, because the count must not depend on the spelling
    // (camel/execute/limits.h) after std::cxx::devirtualize rewrites one into the other.
    const size_t room = maxRecursionDepth_ + camel::execute::kEntryCalls;
    jc->depthBudget   = room - std::min(stackDepth_ + nestedCalls_, room);
    // The count does not bound the machine stack its native calls use: they also stop above
    // the reserve of the stack of the thread that runs them, as the interpreters' nested calls.
    jc->stackLimit = camel::execute::nativeStackFloor();
    slot_t result;
    // No safepoint may be reached until the compiled code returns (see mm::detail).
    camel::core::mm::detail::nativeCodeDepth.fetch_add(1, std::memory_order_relaxed);
    try {
        result = fn(slots, jitCtx);
    } catch (...) {
        // A frame goes back with a loop still open only when the run is unwinding past that loop's
        // exit; what the loop held comes home before the slots are reset
        // (camel/execute/loop_frame.h, `releaseWithOpenLoops`).
        camel::core::mm::detail::nativeCodeDepth.fetch_sub(1, std::memory_order_relaxed);
        camel::execute::releaseWithOpenLoops(framePool_, frame);
        throw;
    }
    camel::core::mm::detail::nativeCodeDepth.fetch_sub(1, std::memory_order_relaxed);
    // Compiled code cannot throw: it reports a fault by returning with it recorded.
    if (jc->faultKind != 0) [[unlikely]]
        raiseJitFault(jitCtx, frame);
    if (framePool_.isActive(frame))
        framePool_.release(frame);
    return result;
}

void FastVMSchedPass::raiseJitFault(void *jitCtx, Frame *frame) {
    auto *jc        = static_cast<JitContext *>(jitCtx);
    const auto kind = static_cast<x64::JitFaultKind>(jc->faultKind);
    const size_t pc = jc->faultPc;
    // Only meaningful for NativeStackExhausted: the refused call had taken its unit already.
    const size_t budgetLeft = jc->depthBudget;
    jc->faultKind           = 0;
    jc->faultPc             = 0;
    if (kind == x64::JitFaultKind::PendingException) {
        // What a helper of framed code caught: located already where it is a fault.
        std::exception_ptr pending = std::move(jc->pending);
        jc->pending                = nullptr;
        camel::execute::releaseWithOpenLoops(framePool_, frame);
        std::rethrow_exception(pending);
    }
    // The fault is in the graph the frame belongs to (compiled code calls only itself), at the
    // bytecode it recorded: the position the interpreter reports for the same fault.
    const ExecutionSite site =
        makePcExecutionSite(context_->sourceContext(), frame, pc, 0, "", ExecutionSiteKind::JitPc);
    const std::string graphName = frame->graphName();
    // A loop this frame is still inside gives back what it held: the frame is released at once and
    // the slots that name the value go with it (camel/execute/loop_frame.h,
    // `releaseWithOpenLoops`).
    camel::execute::releaseWithOpenLoops(framePool_, frame);
    const RuntimeFault fault =
        kind == x64::JitFaultKind::DivisionByZero ? RuntimeFault::make(RuntimeDiag::DivisionByZero)
        : kind == x64::JitFaultKind::MaxRecursionDepthExceeded
            ? RuntimeFault::make(
                  RuntimeDiag::MaxRecursionDepthExceeded,
                  graphName,
                  maxRecursionDepth_)
        : kind == x64::JitFaultKind::NativeStackExhausted
            ? RuntimeFault::make(
                  RuntimeDiag::MaxRecursionDepthExceeded,
                  graphName,
                  camel::execute::nativeStackExhaustedDetail(
                      maxRecursionDepth_ - std::min(budgetLeft + 1, maxRecursionDepth_) +
                      nestedCalls_))
            : RuntimeFault::make(
                  RuntimeDiag::RuntimeError,
                  std::format(
                      "compiled code reported an unknown fault ({})",
                      static_cast<uint32_t>(kind)));
    throw reportRuntimeFault(*context_, fault, site);
}

bool FastVMSchedPass::jitFramedOf(camel::runtime::GCGraph *graph) const {
    return fastVmJitFramedOf(graph);
}

slot_t FastVMSchedPass::runFramedJit(JitEntryFn fn, Frame *frame, void *jitCtx) {
    auto *jc                = static_cast<JitContext *>(jitCtx);
    const size_t depthBase  = stackDepth_;
    const size_t nestedBase = nestedCalls_;
    // The activation that runs, its code, and where in the code it continues (0: its entry).
    Frame *cur       = frame;
    JitEntryFn curFn = fn;
    uint64_t resume  = 0;
    // The bytecode the driver is at, for the position of a fault raised here.
    size_t pc = fastVmEntryPcOf(frame->graph()).value_or(0);

    // Starts `callee` (a frame filled with its arguments) as the next activation. If its graph
    // has framed code, that code becomes `cur` and nothing is returned: the loop enters it.
    // Otherwise the callee runs to its end here, in frameless code or in the interpreter, and
    // its result is returned.
    //
    // `entry` is the callee's compiled entry and `framedEntry` the shape of that code, both read by
    // the caller from the call's own bytecode, where the compile wrote them (fastvm.cpp,
    // `compileAndCacheGraph`; bytecode.h, `getFuncExtraFramed`). A call whose target was compiled
    // therefore costs no read of the graph's version state here. A callee reached through an
    // interpreted tail call has no call bytecode in hand and asks the state, as before: that is a
    // graph reached this way, not the steady state of a call.
    auto startCallee = [&](camel::runtime::GCGraph *target,
                           Frame *callee,
                           JitEntryFn entry,
                           bool framedEntry) -> std::optional<slot_t> {
        for (;;) {
            if (entry != nullptr && framedEntry) {
                cur    = callee;
                curFn  = entry;
                resume = 0;
                return std::nullopt;
            }
            cur = callee;
            if (entry != nullptr) {
                return invokeOwnedJitFrame(entry, callee, jitCtx);
            }
            // The interpreter nests on the native stack here; like its own nested calls it
            // is refused when the stack is nearly full.
            if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
                camel::execute::throwNativeStackExhausted(
                    callee->graphName(),
                    stackDepth_ + nestedCalls_);
            }
            if (camel::execute::executionObserver() != nullptr) [[unlikely]] {
                // An observer wants every interpreted activation on its loop (see call()).
                return call(graphEntryPc(target), callee);
            }
            CallResult interpreted = callBorrowed(graphEntryPc(target), callee);
            if (interpreted.tailFn == nullptr) {
                if (interpreted.rootFrame)
                    framePool_.release(interpreted.rootFrame);
                return interpreted.result;
            }
            // It ended in a tail call of compiled code: that code is the callee now.
            callee      = interpreted.rootFrame;
            target      = callee->graph();
            entry       = jitFnOf(target);
            framedEntry = entry != nullptr && fastVmJitFramedOf(target);
        }
    };

    // Where the caller continues when the activation it starts returns: its own entry, kept beside
    // the pc and the resume address of the call, so that a return needs no read of the version
    // state either.
    auto saveCallerEntry = [&](size_t depth, JitEntryFn entry) {
        if (callerEntryStack_.size() < pcStack_.size())
            callerEntryStack_.resize(pcStack_.size());
        callerEntryStack_[depth] = entry;
    };

    try {
        for (;;) {
            slot_t *slots  = cur->slotBase();
            slots[0]       = reinterpret_cast<slot_t>(cur);
            jc->exitKind   = static_cast<uint32_t>(x64::JitExitKind::Return);
            jc->resumeAddr = resume;
            slot_t result  = curFn(slots, jitCtx);
            if (jc->faultKind != 0) [[unlikely]] {
                pc = jc->faultPc;
                raiseJitFault(jitCtx, cur);
            }
            const auto exitKind  = static_cast<x64::JitExitKind>(jc->exitKind);
            bool activationEnded = false;
            if (exitKind == x64::JitExitKind::Return) {
                framePool_.release(cur);
                activationEnded = true;
            } else {
                pc           = jc->exitPc;
                resume       = jc->resumeAddr;
                Bytecode *bc = &bytecodes_[pc];
                switch (exitKind) {
                case x64::JitExitKind::Call: {
                    fastVmCallBoundarySafepoint();
                    bc           = materializeCallTarget(pc, bc);
                    auto *target = getFuncExtraRuntimeGraph(bc);
                    // What the compile wrote onto this call's own bytecode: the callee's entry and
                    // whether its code is framed (bytecode.h, `getFuncExtraFramed`).
                    const JitEntryFn entry = reinterpret_cast<JitEntryFn>(getFuncExtraFn(bc));
                    const bool framedEntry = entry != nullptr && getFuncExtraFramed(bc);
                    const size_t depth     = stackDepth_;
                    push(pc, cur);
                    if (resumeStack_.size() < pcStack_.size())
                        resumeStack_.resize(pcStack_.size());
                    resumeStack_[depth] = resume;
                    saveCallerEntry(depth, curFn);
                    Frame *caller = cur;
                    Frame *callee = framePool_.acquire(target->frameLayout());
                    cur           = callee;
                    populateDirectCallFrame(
                        caller,
                        callee,
                        bc->directCallSrcArgs(),
                        bc->directCallDstSlots(),
                        bc->directCallArgTypes());
                    if (auto value = startCallee(target, callee, entry, framedEntry)) {
                        result          = *value;
                        activationEnded = true;
                    }
                    break;
                }
                case x64::JitExitKind::Tail: {
                    fastVmCallBoundarySafepoint();
                    bc           = materializeCallTarget(pc, bc);
                    auto *target = getFuncExtraRuntimeGraph(bc);
                    // The callee's entry and its code's shape, from this call's bytecode; a tail
                    // call replaces the activation, so there is no caller entry to keep.
                    const JitEntryFn entry = reinterpret_cast<JitEntryFn>(getFuncExtraFn(bc));
                    const bool framedEntry = entry != nullptr && getFuncExtraFramed(bc);
                    captureCallArgValues(cur, bc->directCallSrcArgs(), tailArgValuesScratch_);
                    framePool_.release(cur);
                    Frame *callee = framePool_.acquire(target->frameLayout());
                    cur           = callee;
                    populateDirectCallFrameFromValues(
                        callee,
                        bc->directCallDstSlots(),
                        bc->directCallArgTypes(),
                        tailArgValuesScratch_);
                    if (auto value = startCallee(target, callee, entry, framedEntry)) {
                        result          = *value;
                        activationEnded = true;
                    }
                    break;
                }
                case x64::JitExitKind::Poll:
                    // A round of a loop that runs natively reached its back edge while the
                    // collector waits: the interpreter polls there, so the driver does, and the
                    // code goes on behind the exit.
                    fastVmCallBoundarySafepoint();
                    break;
                case x64::JitExitKind::Interp: {
                    const data_arr_t nargs = bc->nargs();
                    const data_arr_t wargs = bc->wargs();
                    if (bc->opcode == OpCode::SCHD) {
                        // A marked operator reached from compiled code: the count's rows at its
                        // position are the hook's (camel/execute/operator_call.h), the same way the
                        // interpreter runs them at gotovm.cpp's `label_SCHD`.
                        camel::execute::callOperator(
                            camel::execute::siteOfSlot(
                                *cur,
                                bc->result,
                                camel::execute::planOf(*cur)),
                            [&] {
                                evalMarkedOperator(
                                    bc->extra()->mark,
                                    bc->result,
                                    nargs,
                                    wargs,
                                    *cur);
                                return bc->result == 0 ? NullSlot : cur->get<slot_t>(bc->result);
                            });
                    } else {
                        GUARD(bc->opcode == OpCode::CALL, "Unexpected bytecode at a JIT exit.");
                        // A call through a function value, as the interpreters make it: nested
                        // on the native stack and counted.
                        fastVmCallBoundarySafepoint();
                        auto *function = cur->get<Function *>(wargs[0]);
                        GUARD(function != nullptr, "JIT CALL resolved a null Function callee.");
                        auto *target = programs_.graphOf(function);
                        GUARD(target != nullptr, "JIT CALL target has no runtime graph.");
                        const uint32_t callCount = noteIndirectCall(target);
                        requireNestedCallRoom(cur);
                        Frame *callee = framePool_.acquire(target->frameLayout());
                        populateIndirectCallFrame(cur, callee, function, nargs, wargs, bc->result);
                        ++nestedCalls_;
                        const slot_t value = invokeCallOrJit(
                            graphEntryPc(target),
                            target,
                            callee,
                            jitCtx,
                            callCount);
                        --nestedCalls_;
                        cur->set(bc->result, value);
                        // The rows the plan has at this call's position, the same ones
                        // gotovm.cpp's `label_CALL` runs (camel/execute/operator_call.h,
                        // `runNode`).
                        (void)camel::execute::runNode(
                            camel::execute::siteOfSlot(
                                *cur,
                                bc->result,
                                camel::execute::planOf(*cur)),
                            [&] { return value; });
                    }
                    break;
                }
                default:
                    throw std::runtime_error(
                        "Unknown exit kind of framed JIT code.: the dispatch reached a case no "
                        "handler covers");
                }
            }
            if (!activationEnded) {
                continue;
            }
            // `result` is the value of an activation whose frame is released. Either it was
            // the one this driver was entered for, or its caller is a framed activation that
            // left for the call: store the result and continue behind the call.
            if (stackDepth_ == depthBase) {
                return result;
            }
            auto [callPc, caller] = pop();
            pc                    = callPc;
            writeCallSlot(caller, bytecodes_[callPc].result, result);
            cur    = caller;
            curFn  = callerEntryStack_[stackDepth_];
            resume = resumeStack_[stackDepth_];
        }
    } catch (...) {
        // As the interpreters: release what this driver holds, bring the call stack back to
        // where it was entered, and pass the fault on; a fault that has no position yet gets
        // the one of the bytecode the driver was at.
        //
        // What it holds is the frame it stands in and the frames it left for calls, and those are
        // not always below it: a callee's frame is above the caller its call pushed, so a driver
        // whose callee has already released its own frame (`raiseJitFault`, `invokeOwnedJitFrame`)
        // stands in a frame that the frames it still holds are *above*. The pool is a stack, so the
        // order is the pool's -- the highest frame first -- and releasing `cur` first released a
        // frame that was not the top whenever the fault came back out of a call the driver had
        // already pushed (`stream.generator_body_fault_ends_stream` on `std::jit`,
        // where `main` was released under the still-active closure frame).
        Frame *siteFrame = cur;
        std::vector<Frame *> mine;
        mine.reserve(stackDepth_ - depthBase + 1);
        if (framePool_.isActive(cur))
            mine.push_back(cur);
        for (size_t at = depthBase; at < stackDepth_; ++at) {
            Frame *held = frameStack_[at];
            if (held != nullptr && held != cur && framePool_.isActive(held))
                mine.push_back(held);
        }
        std::sort(mine.begin(), mine.end(), [](const Frame *left, const Frame *right) {
            return reinterpret_cast<uintptr_t>(left) > reinterpret_cast<uintptr_t>(right);
        });
        for (Frame *held : mine)
            camel::execute::releaseWithOpenLoops(framePool_, held);
        stackDepth_  = depthBase;
        nestedCalls_ = nestedBase;
        try {
            throw;
        } catch (const RuntimeFault &fault) {
            throw reportRuntimeFault(
                *context_,
                fault,
                makePcExecutionSite(context_->sourceContext(), siteFrame, pc));
        }
    }
}

camel::runtime::GCGraph *FastVMSchedPass::jitFnToGraph(JitEntryFn fn) const {
    std::lock_guard lock(jitCache_->mutex);
    auto it = jitCache_->byFn.find(fn);
    return it != jitCache_->byFn.end() ? it->second : nullptr;
}

size_t FastVMSchedPass::jitEntryCount() const {
    std::lock_guard lock(jitCache_->mutex);
    return jitCache_->byFn.size();
}

void FastVMSchedPass::attachJitEntry(camel::runtime::GCGraph *graph, JitEntryFn fn) {
    if (!graph || !fn) {
        return;
    }
    {
        std::lock_guard lock(jitCache_->mutex);
        jitCache_->byFn[fn] = graph;
    }
    // The entry names the version: the lease of its bytecode range clears the entry when the
    // collector frees the version. The hook holds the cache weakly, as the version may outlive
    // the pass (and, with it, the cache it names).
    auto *lease = static_cast<CodeLease *>(camel::runtime::fastVmStateOf(*graph).codeLease.get());
    if (lease == nullptr) {
        return;
    }
    const std::weak_ptr<JitGraphCache> cache = jitCache_;
    lease->onRelease                         = [cache, fn] {
        if (const auto alive = cache.lock()) {
            alive->forget(fn);
        }
    };
}

JitEntryFn FastVMSchedPass::jitFnOf(camel::runtime::GCGraph *graph) const {
    return graph ? fastVmJitEntryOf(graph) : nullptr;
}

void FastVMSchedPass::setJitFnOf(camel::runtime::GCGraph *graph, JitEntryFn fn) {
    if (graph) {
        setFastVmJitEntryOf(graph, fn);
    }
}

bool FastVMSchedPass::jitCompileFailedOf(camel::runtime::GCGraph *graph) const {
    return graph ? fastVmJitCompileFailedOf(graph) : false;
}

void FastVMSchedPass::setJitCompileFailedOf(
    camel::runtime::GCGraph *graph, bool failed, bool resetReport) {
    if (!graph) {
        return;
    }
    setFastVmJitCompileFailedOf(graph, failed);
    if (resetReport) {
        setFastVmJitFailureReportedOf(graph, false);
    }
}

bool FastVMSchedPass::jitFailureReportedOf(camel::runtime::GCGraph *graph) const {
    return graph ? fastVmJitFailureReportedOf(graph) : false;
}

void FastVMSchedPass::setJitFailureReportedOf(camel::runtime::GCGraph *graph, bool reported) {
    if (graph) {
        setFastVmJitFailureReportedOf(graph, reported);
    }
}

bool FastVMSchedPass::hasJitCodeFor(const camel::runtime::GCGraph *graph) const {
    if (graph == nullptr) {
        return false;
    }
    // The entry a version carries is the one its own compilation attached; a version the back end
    // refused carries none, and saying so here keeps a caller from reading a stale entry as code.
    auto *version = const_cast<camel::runtime::GCGraph *>(graph);
    return jitFnOf(version) != nullptr && !jitCompileFailedOf(version);
}

bool FastVMSchedPass::ensureJitCodeFor(
    camel::runtime::GCGraph *graph, FastVMSchedPass::JitRefusal *why) {
    if (graph == nullptr) {
        return false;
    }
    // The code generator is the pass's (`jitBackend_`, made by `apply` whenever the build has one),
    // and a build without one answers no here: the caller states that as its refusal, which is the
    // promise a `#jit` function makes. The policy is deliberately not consulted: what `jit:exec`
    // asks is whether machine code for this graph exists, and `std::fvm` -- the arm a `#jit`
    // program is measured on -- has the same code generator as `std::jit`, it only compiles no
    // call sites of its own.
    if (jitBackend_ == nullptr) {
        return false;
    }
    if (hasJitCodeFor(graph)) {
        return true;
    }
    // The version's own entry pc, and the pass's one on-demand compile: the tier policy decides
    // when a version is compiled on its own, and a caller that must not run interpreted decides
    // instead. The refusal is read after the attempt, so the caller learns it before anything runs.
    compileAndCacheGraph(graph, graphEntryPc(graph));
    if (!hasJitCodeFor(graph) && why != nullptr) {
        std::lock_guard lock(jitCacheMutex_);
        const auto found = jitRefusals_.find(graph);
        if (found != jitRefusals_.end()) {
            *why = found->second;
        }
    }
    return hasJitCodeFor(graph);
}

bool FastVMSchedPass::tryDirectFramelessCall(Bytecode &bc, Frame *frame, void *jitCtx) {
    // The entry and the shape of the code, from the call's own bytecode, as the driver reads them.
    auto *fn = reinterpret_cast<JitEntryFn>(getFuncExtraFn(&bc));
    // A call whose callee writes no captured variables is the only one a frameless direct call
    // suits, and a call hands on its callee value alone now (a FUNC node carries no write mask):
    // nothing of what the callee writes travels beside that value.
    if (fn == nullptr || getFuncExtraFramed(&bc)) {
        return false;
    }
    camel::runtime::GCGraph *target = getFuncExtraRuntimeGraph(&bc);
    if (target == nullptr || !target->hasFrameLayout()) {
        return false;
    }
    constexpr size_t kMaxSlots = 64;
    const size_t slotCount     = target->runtimeDataType()->size();
    if (slotCount > kMaxSlots) {
        return false;
    }
    const data_arr_t sources = bc.directCallSrcArgs();
    const data_arr_t targets = bc.directCallDstSlots();
    if (sources.size() != targets.size()) {
        return false;
    }
    slot_t block[kMaxSlots];
    block[0] = NullSlot; // the frame pointer slot: frameless code never reads it
    for (size_t i = 0; i < sources.size(); ++i) {
        block[targets[i]] = frame->get<slot_t>(sources[i]);
    }
    auto *jc          = static_cast<JitContext *>(jitCtx);
    const size_t room = maxRecursionDepth_ + camel::execute::kEntryCalls;
    jc->depthBudget   = room - std::min(stackDepth_ + nestedCalls_, room);
    jc->stackLimit    = camel::execute::nativeStackFloor();
    // No safepoint may be reached until the compiled code returns (see mm::detail).
    camel::core::mm::detail::nativeCodeDepth.fetch_add(1, std::memory_order_relaxed);
    const slot_t result = fn(block, jitCtx);
    camel::core::mm::detail::nativeCodeDepth.fetch_sub(1, std::memory_order_relaxed);
    frame->set(bc.result, result);
    return true;
}

void FastVMSchedPass::compileTaggedGraphs() {
    // The graphs `jit:exec` names, in the order the program's graphs were linked, each once. The
    // function value of the call is the operator's `with` 0, a constant of the graph that holds it
    // (compile_pass.cpp writes it so).
    std::vector<camel::runtime::GCGraph *> tagged;
    std::unordered_set<camel::runtime::GCGraph *> seen;
    for (const auto &[holder, entryPc] : offsetMap_) {
        (void)entryPc;
        if (holder == nullptr || !holder->hasNodePayload()) {
            continue;
        }
        for (auto it = holder->nodes().begin(); it != holder->nodes().end(); ++it) {
            const camel::runtime::GCNode *node = *it;
            if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Oper) {
                continue;
            }
            const auto *body = holder->nodeBodyAs<camel::runtime::GCOperBody>(it.ref());
            if (body == nullptr || body->uri() != "jit:exec") {
                continue;
            }
            const auto with = holder->withInputsOf(it.ref());
            if (with.empty()) {
                continue;
            }
            const camel::runtime::GCNode *value = holder->node(with.front());
            if (value == nullptr || value->kind != camel::runtime::GCNodeKind::Data ||
                value->dataIndex >= 0 || holder->staticArea() == nullptr) {
                continue;
            }
            auto *function = camel::core::rtdata::fromSlot<::Function *>(
                holder->staticArea()->get<slot_t>(static_cast<size_t>(-value->dataIndex)));
            if (function != nullptr && function->graph() != nullptr &&
                seen.insert(function->graph()).second) {
                tagged.push_back(function->graph());
            }
        }
    }
    for (camel::runtime::GCGraph *graph : tagged) {
        // A graph the code generator declines is warned about by the compile itself, and its calls
        // run the original graph (`jit:exec`): nothing is refused here.
        (void)ensureJitCodeFor(graph, nullptr);
    }
}

std::optional<FastVMSchedPass::JitRefusal>
FastVMSchedPass::jitRefusalOf(camel::runtime::GCGraph *graph) const {
    if (graph == nullptr) {
        return std::nullopt;
    }
    std::lock_guard lock(jitCacheMutex_);
    const auto found = jitRefusals_.find(graph);
    if (found == jitRefusals_.end()) {
        return std::nullopt;
    }
    return found->second;
}

#endif

size_t FastVMSchedPass::graphLengthOf(camel::runtime::GCGraph *graph) const {
    return fastVmGraphLengthOf(graph).value_or(0);
}

#if ENABLE_FASTVM_JIT
CompilationUnit FastVMSchedPass::jitUnitFor(
    camel::runtime::GCGraph *graph, size_t entryPc, const CompilationDebugOptions *debug) const {
    return CompilationUnit{
        .runtimeGraph             = graph,
        .bytecodes                = std::span<const Bytecode>(bytecodes_.data(), bytecodes_.size()),
        .entryPc                  = entryPc,
        .graphLength              = fastVmGraphLengthOf(graph).value_or(0),
        .trampolineFunc           = reinterpret_cast<void *>(&trampolineFunc),
        .trampolineTail           = reinterpret_cast<void *>(&trampolineTail),
        .trampolineOper           = reinterpret_cast<void *>(&trampolineOper),
        .trampolineCast           = reinterpret_cast<void *>(&trampolineCast),
        .trampolineBytecode       = reinterpret_cast<void *>(&trampolineBytecode),
        .poolTopAddr              = const_cast<ctx::FramePool &>(framePool_).topAddr(),
        .directSelfFuncInvokeAddr = reinterpret_cast<void *>(&directSelfFuncInvoke),
        .safepointFlagAddr        = &camel::core::mm::detail::autoSpaceSafepointSlowPath,
        .debug                    = debug,
    };
}

void FastVMSchedPass::compileAndCacheGraph(camel::runtime::GCGraph *graph, size_t entryPc) {
    if (!graph) {
        return;
    }
    std::lock_guard lock(jitCacheMutex_);
    if (jitFnOf(graph) || jitCompileFailedOf(graph)) {
        return;
    }
    // The machine code of one graph, as two readings of the same interval: a phase of the run
    // (`--time-phases`: "jit", detail the graph, nested in the pass that made it) and the span the
    // profile report counts (`jit:compile`, profile builds only, behind CAMEL_PROFILE). Taken
    // after the cache check, so a graph that already has its code is not a compile.
    const std::string codegenName(graph->name());
    const camel::utils::phase::Scope codegenPhase("jit", codegenName);
    const camel::profile::PhaseScope codegenSpan("jit:compile");
    GUARD(
        graph->hasFrameLayout(),
        std::format("Graph '{}' has no finalized frame layout.", graph->name()));

    CompilationDebugOptions debugOptions{
        .enableDebugTrace = enableJitTraceMir_,
    };
    const CompilationUnit unit =
        jitUnitFor(graph, entryPc, enableJitTraceMir_ ? &debugOptions : nullptr);
    std::string failureReason;
    auto compiled = jitBackend_->compile(unit, &failureReason);
    if (!compiled) {
        setJitCompileFailedOf(graph, true);
        // The refusal is kept where a report can read it, keyed by the version this graph is: the
        // function is the graph's, and the operator is the one the back end would not compile --
        // which it names only when the blocker is an operator bytecode. A compiler that fails after
        // the blocker scan (register allocation) names none, and the reading says so by leaving it
        // empty instead of guessing the operator of a node.
        JitRefusal refusal{.function = graph->name()};
        const auto blockers = jitBackend_->blockers(unit);
        if (!blockers.empty()) {
            const auto &first = blockers.front();
            refusal.reason    = first.text;
            refusal.pc        = first.pc;
            if (first.kind == "OPER" && first.pc < bytecodes_.size()) {
                refusal.rejectedOperator =
                    context_->execMgr().getNameOfAnOperator(bytecodes_[first.pc].extra()->func);
            }
        } else {
            refusal.reason = failureReason.empty() ? "unknown failure" : failureReason;
        }
        if (!jitFailureReportedOf(graph)) {
            CAMEL_LOG_WARN_S(
                "JIT",
                "OnDemand compile skipped for graph '{}' (function '{}'){}: {}",
                graph->name(),
                refusal.function,
                refusal.rejectedOperator.empty()
                    ? std::string("; the back end named no operator")
                    : std::format("; the back end refuses operator '{}'", refusal.rejectedOperator),
                refusal.reason);
            setJitFailureReportedOf(graph, true);
        }
        jitRefusals_[graph] = std::move(refusal);
        return;
    }
    // Hex dump of generated machine code (only when Info for "JIT" would emit; avoids work when
    // off)
    if (Logger::ShouldEmit(LogLevel::Info, "JIT")) {
        if (!compiled->code.empty()) {
            const uint8_t *p              = compiled->code.data();
            const size_t size             = compiled->code.size();
            constexpr size_t bytesPerLine = 16;
            CAMEL_LOG_INFO_S(
                "JIT",
                "JIT executed code for graph '{}' ({} bytes, pc {} length {}):",
                graph->name(),
                size,
                entryPc,
                fastVmGraphLengthOf(graph).value_or(0));
            for (size_t i = 0; i < size; i += bytesPerLine) {
                std::string line;
                for (size_t j = 0; j < bytesPerLine && i + j < size; ++j) {
                    char buf[4];
                    snprintf(buf, sizeof(buf), "%02x ", p[i + j]);
                    line += buf;
                }
                CAMEL_LOG_INFO_S("JIT", "  [{:4}] {}", static_cast<unsigned>(i), line);
            }
        }
    }
    const bool framed = compiled->framed;
    auto fn           = jitBackend_->load(std::move(compiled));
    if (fn) {
        setFastVmJitFramedOf(graph, framed);
        setJitFnOf(graph, fn);
        attachJitEntry(graph, fn);
        statsNoteCompiled(entryPc);
        setJitCompileFailedOf(graph, false);
        setJitFailureReportedOf(graph, false);
        for (size_t pc = 0; pc < bytecodes_.size();) {
            Bytecode &bc = bytecodes_[pc];
            if (bc.opcode == OpCode::FUNC || bc.opcode == OpCode::TAIL) {
                if (getFuncExtraFn(&bc) == nullptr && getFuncExtraRuntimeGraph(&bc) == graph) {
                    // The entry and the shape of the code it enters, together: the driver of framed
                    // code reads both from the call's own bytecode (bytecode.h,
                    // `getFuncExtraFramed`) rather than asking the graph's version state at every
                    // call -- a plan read from the fact store plus a locked table, three times per
                    // call on a workload that calls once per iteration.
                    setFuncExtraFn(&bc, reinterpret_cast<void *>(fn));
                    setFuncExtraFramed(&bc, framed);
                }
            }
            pc += bc.opsize;
        }
        // What the rounds of the graph's loops became: native code where the shape allowed it,
        // the loop helpers where it did not (and why). The statistics carry the same detail.
        std::string loopSummary;
        {
            std::vector<std::pair<std::string, size_t>> byDetail;
            for (const auto &construct : jitBackend_->runtimeConstructs(unit)) {
                if (construct.kind != "LOOP")
                    continue;
                auto it = std::find_if(byDetail.begin(), byDetail.end(), [&](const auto &entry) {
                    return entry.first == construct.detail;
                });
                if (it == byDetail.end())
                    byDetail.emplace_back(construct.detail, 1);
                else
                    ++it->second;
            }
            for (const auto &[detail, count] : byDetail) {
                if (!loopSummary.empty())
                    loopSummary += ", ";
                loopSummary += detail == "native" ? "native rounds" : detail;
                if (count > 1)
                    loopSummary += std::format(" ({} loops)", count);
            }
        }
        CAMEL_LOG_INFO_S(
            "JIT",
            "OnDemand: compiled & cached graph '{}' as {} code{}",
            graph->name(),
            framed ? "framed" : "frameless",
            loopSummary.empty() ? std::string() : "; loop rounds: " + loopSummary);
    } else {
        setJitCompileFailedOf(graph, true);
        if (!jitFailureReportedOf(graph)) {
            CAMEL_LOG_WARN_S("JIT", "OnDemand compile load failed for graph '{}'.", graph->name());
            setJitFailureReportedOf(graph, true);
        }
    }
}

Bytecode *FastVMSchedPass::materializeCallTarget(size_t pc, Bytecode *bc) {
    if (!bc || getFuncExtraFn(bc) != nullptr) {
        return bc;
    }
    if (!jitEnabled()) {
        return bc;
    }
    auto *runtimeTarget = getFuncExtraRuntimeGraph(bc);
    GUARD(runtimeTarget != nullptr, "FastVM direct call target is not materialized.");
    if (jitCompileFailedOf(runtimeTarget)) {
        return bc;
    }
    size_t targetPc = getFuncExtraTargetPc(bc);
    uint32_t count  = incFuncExtraCount(bc);
    if (tierPolicy_.shouldJit(count, graphHasLoopRegions(runtimeTarget))) {
        compileAndCacheGraph(runtimeTarget, targetPc);
        return &bytecodes_[pc];
    }
    return bc;
}

#endif // ENABLE_FASTVM_JIT

// The four functions below are the interpreter's own: a build without the JIT needs them too.
slot_t FastVMSchedPass::call(size_t pc, Frame *rootFrame) {
    // With an execution observer (a debugger) installed, the activation is reported and runs
    // on the loop that has the observer's hooks (inspectvm.cpp). One load of a pointer per
    // nested activation otherwise; the loop of a normal run has no hook at all.
    if (camel::execute::executionObserver() != nullptr) [[unlikely]] {
        camel::execute::ActivationScope observedActivation;
        CallResult inspected = callBorrowedInspected(pc, rootFrame);
        if (inspected.rootFrame)
            framePool_.release(inspected.rootFrame);
        return inspected.result;
    }
    CallResult result = callBorrowed(pc, rootFrame);
#if ENABLE_FASTVM_JIT
    if (result.tailFn != nullptr) {
        // The interpreted activation ended in a tail call of compiled code (it has returned
        // from the native stack by now).
        return invokeOwnedJitFrame(
            reinterpret_cast<JitEntryFn>(result.tailFn),
            result.rootFrame,
            currentJitCtx_);
    }
#endif
    if (result.rootFrame)
        framePool_.release(result.rootFrame);
    return result.result;
}

HigherOrderCallSite FastVMSchedPass::higherOrderCallSite(Function *func) {
    GUARD(func != nullptr, "Higher-order call target function is null.");
    auto *runtimeGraph = programs_.graphOf(func);
    GUARD(
        runtimeGraph != nullptr,
        "FastVM higher-order runtime call requires a materialized runtime graph.");
    return {.runtimeGraph = runtimeGraph, .entryPc = graphEntryPc(runtimeGraph)};
}

size_t FastVMSchedPass::graphEntryPc(camel::runtime::GCGraph *graph) {
    GUARD(graph != nullptr, "Runtime graph is null.");
    auto pc = fastVmEntryPcOf(graph);
    if (!pc) [[unlikely]] {
        // RQ1-R7's "first execution of a new version": a version that has no entry point has never
        // run, so this call is its first execution, and the phase measures what that first
        // execution costs here -- giving the new version its bytecode (`compileLate`, which also
        // opens `fvm:bytecode`, and is a part of this phase and not a second reading of it). A
        // profile build reports it as the phase `first_execution`; a Release build carries no phase
        // here, so the reader finds the key only in the build that can measure it
        // (`camel/profile/build_mode.h`). Nothing about which version runs when changes.
        std::optional<camel::utils::phase::Scope> firstExecutionPhase;
        if constexpr (camel::profile::kProfile) {
            firstExecutionPhase.emplace("first_execution");
        }
        compileLate(graph);
        pc = fastVmEntryPcOf(graph);
    }
    return *pc;
}

uint32_t FastVMSchedPass::noteIndirectCall(camel::runtime::GCGraph *graph) const {
    return incFastVmIndirectCallCountOf(graph);
}

#if ENABLE_FASTVM_JIT

slot_t FastVMSchedPass::invokeCallOrJit(
    size_t pc, camel::runtime::GCGraph *runtimeGraph, Frame *frame, void *jitCtx,
    uint32_t callCount) {
    GUARD(runtimeGraph != nullptr, "FastVM JIT/invoke target runtime graph is null.");
    currentJitCtx_ = jitCtx;
    JitEntryFn fn  = jitFnOf(runtimeGraph);
    if (fn) {
        EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
            "JIT",
            "invokeCallOrJit: graph '{}' pc={} -> JIT",
            runtimeGraph->name(),
            pc));
        return invokeOwnedJitFrame(fn, frame, jitCtx);
    }
    const bool compileFailed = jitCompileFailedOf(runtimeGraph);
    if (!compileFailed && tierPolicy_.shouldJit(callCount, graphHasLoopRegions(runtimeGraph))) {
        compileAndCacheGraph(runtimeGraph, pc);
        fn = jitFnOf(runtimeGraph);
        if (fn) {
            EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                "JIT",
                "invokeCallOrJit: graph '{}' pc={} -> JIT (after compile)",
                runtimeGraph->name(),
                pc));
            return invokeOwnedJitFrame(fn, frame, jitCtx);
        }
    }
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
        "JIT",
        "invokeCallOrJit: graph '{}' pc={} -> interpreter",
        runtimeGraph->name(),
        pc));
    return call(pc, frame);
}
#endif

namespace {

using camel::execute::PassKernel;
using camel::execute::pathArgument;

FastVMConfig makeDefaultFastVmJitConfig() {
#if !ENABLE_FASTVM_JIT
    // The JIT has a code generator for x86-64 only; in a build without it std::jit is the
    // bytecode interpreter of std::fvm, with the same results. Said once per process, in the log
    // (-v) and not as a warning: the same command line must run on every platform, also under
    // -Werror.
    static std::once_flag said;
    std::call_once(said, [] {
        CAMEL_LOG_WARN_S(
            "JIT",
            "std::jit: this build has no native code generator (x86-64 only); the program runs "
            "on the bytecode interpreter, as under std::fvm.");
    });
#endif
    FastVMConfig config{};
    config.jitMode           = FastVMConfig::JitMode::OnDemand;
    config.jitHotThreshold   = 1;
    config.enableJitTraceMir = false;
    return config;
}

/// `std::fvm` is the bytecode VM, and `std::jit` is the same VM with the JIT switched on;
/// `std::jit` is the alias its declaration gives it.
const PassKernel fastVmKernel(
    "std:fvm", [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        FastVMConfig config{};
        config.statsPath    = pathArgument(args, "stats");
        config.reportConfig = args.getBool("config");
        // `counts=true` asks for the plan-reach reading on stderr; the command line asks for it,
        // so the environment does not (design principles 9.3).
        camel::execute::askExecPlanCounts(args.getBool("counts"));
        return std::make_unique<FastVMSchedPass>(ctx, config);
    });

const PassKernel fastVmJitKernel(
    "std:jit", [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        FastVMConfig config     = makeDefaultFastVmJitConfig();
        config.statsPath        = pathArgument(args, "stats");
        config.reportConfig     = args.getBool("config");
        const int64_t threshold = args.getInt("hot_threshold");
        config.jitHotThreshold  = threshold < 0 ? 0 : static_cast<size_t>(threshold);
        // The same reading `std::fvm` gives, asked for the same way: on the command line.
        camel::execute::askExecPlanCounts(args.getBool("counts"));
        return std::make_unique<FastVMSchedPass>(ctx, config);
    });

} // namespace