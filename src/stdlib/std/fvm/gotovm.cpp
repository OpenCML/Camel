// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "bytecode_semantics.h"

#include "camel/core/context/context.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/utils/int_div.h"
#include "fastvm.h"
#include "hosted.h"

#include "camel/core/build_mode.h"
#include "camel/core/effect_trace.h"
#include "camel/core/error/runtime.h"
#include "camel/core/exec/stream_activity.h"
#include "camel/core/global_config.h"
#include "camel/core/rtdata/fill.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/execute/call_result.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_propagation.h"
#include "camel/execute/function_call.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/stream_recipe.h"
#include "camel/runtime/call_handoff.h"
#include "runtime_support.h"
#include "version_state.h"
#include <array>
#include <iostream>

using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;
#if ENABLE_FASTVM_JIT
using namespace camel::jit;
#endif

#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__) && defined(_WIN32)
/* Clang Win64: wrapper in trampoline.cpp. Use a fixed-size per-thread stack so nested direct JIT
 * calls do not overwrite the caller's saved pc/bc, while keeping the hot path allocation-free. */
static constexpr size_t kJitSaveStackLimit = 8192;
static thread_local std::array<size_t, kJitSaveStackLimit> s_jit_pc_stack;
static thread_local std::array<const Bytecode *, kJitSaveStackLimit> s_jit_bc_stack;
static thread_local size_t s_jit_save_depth = 0;
#define JIT_SAVE_PC_BC()                                                                           \
    do {                                                                                           \
        GUARD(s_jit_save_depth < kJitSaveStackLimit, "Nested JIT save stack overflow.");           \
        s_jit_pc_stack[s_jit_save_depth] = pc;                                                     \
        s_jit_bc_stack[s_jit_save_depth] = bc;                                                     \
        ++s_jit_save_depth;                                                                        \
    } while (0)
#define JIT_RESTORE_PC_BC()                                                                        \
    do {                                                                                           \
        GUARD(s_jit_save_depth > 0, "Nested JIT save stack underflow.");                           \
        --s_jit_save_depth;                                                                        \
        pc = s_jit_pc_stack[s_jit_save_depth];                                                     \
        bc = s_jit_bc_stack[s_jit_save_depth];                                                     \
    } while (0)
#else
#define JIT_SAVE_PC_BC() ((void)0)
#define JIT_RESTORE_PC_BC() ((void)0)
#endif

/**
 * Computed Goto implementation of FastVM.
 *
 * This version of FastVM uses the "Computed Goto" technique for bytecode dispatch.
 *
 * Basic idea:
 * Instead of using a large switch-case statement to handle different opcodes,
 * this approach maintains a jump table that maps each opcode directly to the
 * corresponding instruction handler (label address). The VM fetches the next
 * opcode, looks up the handler's address in the jump table, and jumps to it
 * directly via an indirect goto instruction.
 *
 * Why it's faster:
 * - Avoids the repeated branch comparisons in a switch-based dispatcher.
 * - Reduces branch misprediction penalties, since the CPU can learn common
 *   jump patterns in bytecode sequences more easily.
 * - Eliminates unnecessary instruction dispatch overhead and improves I-cache
 *   locality in the main interpreter loop.
 *
 * In high-frequency dispatch scenarios (such as bytecode interpreters or
 * state machines), this approach can typically yield a **10%–20% performance
 * improvement** compared to a traditional switch-based implementation,
 * depending on workload and CPU architecture.
 */

#include "opperf.h"

#ifndef NDEBUG
#include "src/kernel/profile/advanced/advanced_tracer.h"
#include "src/kernel/profile/core/trace.h"
#endif
#include <stdexcept>
#include <unordered_set>

// This file is compiled a second time by inspectvm.cpp, which defines the two hooks below
// before it includes this file: that is the loop a program runs on while an execution observer
// (a debugger) is installed. Here they are what the loop of a normal run always had: no hook.
#ifndef CAMEL_FVM_INSPECTED_LOOP
#define SYNC_RUNTIME_ORIGIN()                                                                      \
    do {                                                                                           \
        const Frame *_frame = currFrame;                                                           \
        if (InternalGlobalConfig::IsInspectionMode() && context_ && _frame != nullptr &&           \
            _frame->runtimeGraph() != nullptr) {                                                   \
            if (auto _sourceContext = context_->sourceContext()) {                                 \
                _sourceContext->setCurrentRuntimeOrigin(                                           \
                    _sourceContext->debugMap().pcOrigin(_frame->runtimeGraph()->id(), pc));        \
            }                                                                                      \
        }                                                                                          \
    } while (0)
#define OBSERVE_RUNTIME_FAULT(fault) ((void)0)
#endif

// Only the range-loop interpreter checks the round's stop at a node boundary. Ordinary and
// unsplit loops dispatch directly, with no extra instruction on any transition.
#ifdef CAMEL_FVM_EACH_RANGE_LOOP
#define FVM_EACH_RANGE_STOP_CHECK()                                                                \
    do {                                                                                           \
        if (currFrame == rootActiveFrame && eachHook_.faultRound != nullptr) {                     \
            bool atNodeStart = false;                                                              \
            if (pc >= eachNodeEnd) {                                                               \
                size_t nodeEnd  = 0;                                                               \
                const auto node = faultNodeAtPc(currFrame, pc, nodeEnd, hostImage_);               \
                if (node != camel::runtime::kInvalidNodeRef) {                                     \
                    size_t prevEnd  = 0;                                                           \
                    const auto prev = pc == 0                                                      \
                                          ? camel::runtime::kInvalidNodeRef                        \
                                          : faultNodeAtPc(currFrame, pc - 1, prevEnd, hostImage_); \
                    atNodeStart     = prev != node;                                                \
                    eachNodeStart   = pc;                                                          \
                    eachNodeEnd     = nodeEnd;                                                     \
                } else {                                                                           \
                    eachNodeStart = pc + 1;                                                        \
                    eachNodeEnd   = pc + 1;                                                        \
                }                                                                                  \
            } else if (pc < eachNodeStart) {                                                       \
                /* A backward jump may land on the first instruction of an earlier node; when it   \
                 * lands inside a node it is not a boundary. The forward path above never          \
                 * inspects an instruction inside a node. */                                       \
                size_t nodeEnd  = 0;                                                               \
                const auto node = faultNodeAtPc(currFrame, pc, nodeEnd, hostImage_);               \
                if (node != camel::runtime::kInvalidNodeRef) {                                     \
                    size_t prevEnd  = 0;                                                           \
                    const auto prev = pc == 0                                                      \
                                          ? camel::runtime::kInvalidNodeRef                        \
                                          : faultNodeAtPc(currFrame, pc - 1, prevEnd, hostImage_); \
                    atNodeStart     = prev != node;                                                \
                    eachNodeStart   = pc;                                                          \
                    eachNodeEnd     = nodeEnd;                                                     \
                }                                                                                  \
            }                                                                                      \
            if (atNodeStart && !eachAtomicHeld &&                                                  \
                eachHook_.round > eachHook_.faultRound->load(std::memory_order_acquire)) {         \
                /* Leave as a round that ended: release what this range holds, wait for the        \
                 * chains it offered, and do not run the loop's End or join the round. A round     \
                 * that holds an atomic region finishes it and gives its locks back at the         \
                 * region's own end; the stop is taken at the next node after that. */             \
                fastVmUnwindChains();                                                              \
                return CallResult{NullSlot, currFrame, nullptr, false, true};                      \
            }                                                                                      \
        }                                                                                          \
    } while (0)
#else
#define FVM_EACH_RANGE_STOP_CHECK()                                                                \
    do {                                                                                           \
    } while (0)
#endif
/// The table the run dispatches through: the handler table, or the run's own counting table when
/// the run was asked for coverage statistics (`gotovm.cpp#FastVMSchedPass::callBorrowed`).
#define FVM_DISPATCH() goto *opTable[static_cast<size_t>(bc->opcode)]

#define NEXT()                                                                                     \
    do {                                                                                           \
        pc += bc->opsize;                                                                          \
        /* FVM has no per-bytecode GC safepoint; calls poll (fastVmCallBoundarySafepoint).         \
         * coarse schedulers service pending GC work; putting a mutex-backed poll here dominates   \
         * recursive-call benchmarks. */                                                           \
        SYNC_RUNTIME_ORIGIN();                                                                     \
        bc = &base[pc];                                                                            \
        FVM_EACH_RANGE_STOP_CHECK();                                                               \
        FVM_DISPATCH();                                                                            \
    } while (0)

#define JUMP()                                                                                     \
    do {                                                                                           \
        /* Keep branch/call transitions on the same no-per-bytecode-safepoint policy as NEXT(). */ \
        SYNC_RUNTIME_ORIGIN();                                                                     \
        bc = &base[pc];                                                                            \
        FVM_EACH_RANGE_STOP_CHECK();                                                               \
        FVM_DISPATCH();                                                                            \
    } while (0)

/// The one place a run enters the fault gate: a table of its own, built when the run first has a
/// fault. A handler that receives a fault another thread's work recorded into this frame -- a chain
/// at its join -- uses this once that work hands the fact back; the entry and a faulted return use
/// it for a fault recorded in this thread's own handlers. A run without a fault never asks.
#define FVM_ENTER_FAULT_GATE()                                                                     \
    do {                                                                                           \
        if (!faultTableReady) {                                                                    \
            for (size_t i = 0; i < 256; ++i) {                                                     \
                faultTable[i] = faultGateEntry;                                                    \
            }                                                                                      \
            faultTableReady = true;                                                                \
        }                                                                                          \
        opTable = faultTable;                                                                      \
    } while (0)

#define DEF_BIN_OP_LABEL(LABEL, TYPE, OP)                                                          \
    label_##LABEL : {                                                                              \
        TYPE lhs = fastFrameGet<TYPE>(currFrame, bc->fastop[0]);                                   \
        TYPE rhs = fastFrameGet<TYPE>(currFrame, bc->fastop[1]);                                   \
        TYPE res = lhs OP rhs;                                                                     \
        fastFrameSet(currFrame, bc->result, res);                                                  \
        NEXT();                                                                                    \
    }

// Comparisons produce a bool slot, whatever the operand type.
#define DEF_CMP_OP_LABEL(LABEL, TYPE, OP)                                                          \
    label_##LABEL : {                                                                              \
        TYPE lhs = fastFrameGet<TYPE>(currFrame, bc->fastop[0]);                                   \
        TYPE rhs = fastFrameGet<TYPE>(currFrame, bc->fastop[1]);                                   \
        Bool res = lhs OP rhs;                                                                     \
        fastFrameSet(currFrame, bc->result, res);                                                  \
        NEXT();                                                                                    \
    }

#define DEF_BIN_DIV_LABEL(LABEL, TYPE, ZERO_CHECK)                                                 \
    label_##LABEL : {                                                                              \
        TYPE lhs = fastFrameGet<TYPE>(currFrame, bc->fastop[0]);                                   \
        TYPE rhs = fastFrameGet<TYPE>(currFrame, bc->fastop[1]);                                   \
        if (rhs == ZERO_CHECK) {                                                                   \
            throwRuntimeFault(RuntimeDiag::DivisionByZero);                                        \
        }                                                                                          \
        TYPE res = camel::utils::quotient(lhs, rhs);                                               \
        fastFrameSet(currFrame, bc->result, res);                                                  \
        NEXT();                                                                                    \
    }

// The remainder of the language: x % -1 is 0 (camel/utils/int_div.h), the quotient's rule.
#define DEF_BIN_MOD_LABEL(LABEL, TYPE, ZERO_CHECK)                                                 \
    label_##LABEL : {                                                                              \
        TYPE lhs = fastFrameGet<TYPE>(currFrame, bc->fastop[0]);                                   \
        TYPE rhs = fastFrameGet<TYPE>(currFrame, bc->fastop[1]);                                   \
        if (rhs == ZERO_CHECK) {                                                                   \
            throwRuntimeFault(RuntimeDiag::DivisionByZero);                                        \
        }                                                                                          \
        TYPE res = camel::utils::remainder(lhs, rhs);                                              \
        fastFrameSet(currFrame, bc->result, res);                                                  \
        NEXT();                                                                                    \
    }

using namespace std;

namespace {

// Computed-goto handlers mostly operate on positive dynamic slots. Those slots are raw frame
// storage and do not require type lookup, static-area routing, or slot-0 handling. Keep the rare
// static/control cases on Frame::get/set so the interpreter preserves the generic semantics.
template <typename T> inline T fastFrameGet(Frame *frame, data_idx_t index) {

    return LIKELY(index > 0) ? fromSlot<T>(frame->slotBase()[static_cast<size_t>(index)])
                             : frame->get<T>(index);
}

inline slot_t fastFrameGetSlot(Frame *frame, data_idx_t index) {
    if (!LIKELY(index > 0)) {
        return frame->get<slot_t>(index);
    }
    const slot_t value = frame->slotBase()[static_cast<size_t>(index)];
    EXEC_WHEN_DEBUG({
        GUARD(
            value != mm::kDebugUninitializedSlot && value != DeadSlot,
            std::format(
                "[{}] Accessing uninitialized slot: idx = {}",
                mm::formatAddress(frame, true),
                index));
    });
    return value;
}

template <typename T> inline void fastFrameSet(Frame *frame, data_idx_t index, T value) {
    if (LIKELY(index > 0)) {
        frame->slotBase()[static_cast<size_t>(index)] = toSlot(value);
        return;
    }
    frame->set(index, value);
}

inline void fastFrameSetSlot(Frame *frame, data_idx_t index, slot_t value) {
    if (LIKELY(index > 0)) {
        const size_t at = static_cast<size_t>(index);
        if (UNLIKELY(frame->holdsCounts()) && frame->slotBase()[at] != value) {
            frame->releaseReplacedCountedValue(at, frame->slotBase()[at]);
        }
        frame->slotBase()[at] = value;
        return;
    }
    frame->set(index, value);
}

} // namespace

namespace {

/// Opening a region consumption is this back end's own answer, given where it opens one instead of
/// installed for the whole program: a run of this interpreter is what opens the producer, and the
/// activity it answers with holds the frame and the pc the producer's rounds go on in
/// (`FastVMSchedPass::openRegion`).
std::unique_ptr<camel::core::exec::StreamActivity> openRegionOnFastVm(const ::Stream &recipe) {
    FastVMSchedPass *pass = fastVmRunningPass();
    GUARD(pass != nullptr, "A region consumption is opened inside a run of the fast VM.");
    return pass->openRegion(recipe);
}

/// A higher-order operator of this pass's runs finds its way back to the run it belongs to, so
/// the loop says which pass is running.
struct CurrentPassScope {
    FastVMSchedPass *saved;
    explicit CurrentPassScope(FastVMSchedPass *pass) : saved(fastVmRunningPass()) {
        fastVmSetRunningPass(pass);
    }
    ~CurrentPassScope() { fastVmSetRunningPass(saved); }
};

/// A stream recipe can be opened by an operator (`std:op/ending`) before the loop that produces
/// it is reached: a delivering loop's construction hands out its recipe without entering it.
/// The pass's opener must therefore be installed for the whole run, as the node VM and the
/// parallel scheduler install theirs; the loop's own `loopBegin` sets the same one. The slot is
/// per thread, and a run that borrowed this one (the parallel scheduler's hosted interpreter)
/// still gets its opener back when this run returns. A compiled entry installs the same pair,
/// because its loop events pull the producer through the same activity.
struct RegionOpenerScope {
    camel::core::exec::RegionOpener saved;
    explicit RegionOpenerScope(camel::core::exec::RegionOpener next)
        : saved(camel::core::exec::regionOpener()) {
        camel::core::exec::setRegionOpener(next);
    }
    ~RegionOpenerScope() { camel::core::exec::setRegionOpener(saved); }
};

} // namespace

// inspectvm.cpp compiles this file a second time for the observed loop; the entry method belongs
// to the pass, not to that loop, so it is defined only by the ordinary compilation. eachrangevm.cpp
// compiles the range loop a third time; the entry method is shared by all three loops.
#if ENABLE_FASTVM_JIT && !defined(CAMEL_FVM_INSPECTED_LOOP) && !defined(CAMEL_FVM_EACH_RANGE_LOOP)
slot_t FastVMSchedPass::invokeJitEntry(jit::JitEntryFn fn, Frame *frame, void *jitCtx) {
    CurrentPassScope currentPassScope(this);
    RegionOpenerScope regionOpenerScope(&openRegionOnFastVm);
    // The entry activation of a run (or of a host's chain): a fault that ends it is answered here,
    // as the interpreter's `callBorrowed` answers for its entry activation.
    return invokeOwnedJitFrame(fn, frame, jitCtx, true);
}
#endif

namespace {

/// The compiler's tables for the graph whose code holds `pc`. A hosted image keeps its own
/// entries, which are not the process-shared version entries; a fault in hosted bytecode is
/// recorded and skipped through the table of the image the instruction came from.
const camel::runtime::FastVmCodeEntry *
faultEntryAtPc(FastVMHostImage *hostImage, const camel::runtime::GCGraph *graph, size_t pc) {
    if (hostImage != nullptr) {
        if (const auto *entry = hostImage->compileEntryAtPc(graph, pc)) {
            return entry;
        }
    }
    return camel::runtime::fastVmStateOf(*graph).entryAtPc(pc);
}

/// A node whose value a fault took does not run; the instructions of that node are skipped up to
/// the first instruction that is not its own. `pc` is moved there and true answered. A branch head
/// that has no selector is prepared and still runs, so its arms' control jumps are walked.
///
/// The dispatch asks this at every instruction; the question is the inline test of `faultSkipAtPc`
/// below, and the walk is reached here only on a frame that holds a fault.
[[gnu::noinline]] bool faultSkipAtPcFrom(size_t &pc, Frame *frame, FastVMHostImage *hostImage) {
    const auto *graph = frame->runtimeGraph();
    if (graph == nullptr) {
        return false;
    }
    const auto *entry = faultEntryAtPc(hostImage, graph, pc);
    if (entry == nullptr || pc < entry->countedEntryPc) {
        return false;
    }
    const size_t local = pc - entry->countedEntryPc;
    const auto row     = entry->faultNodeAtPc.find(local);
    if (row == entry->faultNodeAtPc.end()) {
        return false;
    }
    const camel::runtime::gc_node_ref_t node = row->second;
    if (node == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    const auto heldPlan = graph->execPlan();
    if (!heldPlan) {
        return false;
    }
    if (!camel::execute::faultGateSkipsNode(*frame, *graph, *heldPlan, node)) {
        return false;
    }
    size_t end = local + 1;
    for (;;) {
        const auto next = entry->faultNodeAtPc.find(end);
        if (next == entry->faultNodeAtPc.end() || next->second != node) {
            break;
        }
        ++end;
    }
    pc = entry->countedEntryPc + end;
    return true;
}

/// Whether the instruction at `pc` belongs to a node whose value a fault took; `pc` is moved past
/// it when it does. The fault state is null until the frame's first fault, so an instruction of a
/// run that never faults pays the load of the state and no call: the walk above is a function the
/// dispatch reaches only on a frame that holds a fault.
CAMEL_ALWAYS_INLINE bool faultSkipAtPc(size_t &pc, Frame *frame, FastVMHostImage *hostImage) {
    if (frame == nullptr || !camel::execute::frameHasFaults(*frame)) {
        return false;
    }
    return faultSkipAtPcFrom(pc, frame, hostImage);
}

/// The node whose instruction is at `pc`, and the pc just after that node's instructions. The
/// caller learns `kInvalidNodeRef` when the instruction is control and belongs to no node.
camel::runtime::gc_node_ref_t
faultNodeAtPc(Frame *frame, size_t pc, size_t &end, FastVMHostImage *hostImage) {
    end = pc;
    if (frame == nullptr) {
        return camel::runtime::kInvalidNodeRef;
    }
    const auto *graph = frame->runtimeGraph();
    if (graph == nullptr) {
        return camel::runtime::kInvalidNodeRef;
    }
    const auto *entry = faultEntryAtPc(hostImage, graph, pc);
    if (entry == nullptr || pc < entry->countedEntryPc) {
        return camel::runtime::kInvalidNodeRef;
    }
    const size_t local = pc - entry->countedEntryPc;
    const auto row     = entry->faultNodeAtPc.find(local);
    if (row == entry->faultNodeAtPc.end()) {
        return camel::runtime::kInvalidNodeRef;
    }
    const camel::runtime::gc_node_ref_t node = row->second;
    if (node == camel::runtime::kInvalidNodeRef) {
        return camel::runtime::kInvalidNodeRef;
    }
    size_t stop = local + 1;
    for (;;) {
        const auto next = entry->faultNodeAtPc.find(stop);
        if (next == entry->faultNodeAtPc.end() || next->second != node) {
            break;
        }
        ++stop;
    }
    end = entry->countedEntryPc + stop;
    return node;
}

} // namespace

FastVMSchedPass::CallResult FastVMSchedPass::callBorrowed(
    size_t pc, Frame *rootFrame, const camel::runtime::ExecLoop *producing,
    const HostedResume *resume, bool mayWait, bool rootActivation) {
    Frame *currFrame             = resume != nullptr ? resume->currFrame : rootFrame;
    Frame *rootActiveFrame       = resume != nullptr ? resume->rootActiveFrame : rootFrame;
    // Where the frames this entry opens begin. On a fault the frames it unwinds are those at and
    // above its start: its root frame when the pool holds one that is its own, the position it
    // entered at otherwise (a borrowed root is the lender's, a root a store keeps is the store's,
    // and what the entry opened is above that position). The frames below the start belong to
    // activations that go on running, and the catch that unwinds the entry never touches them.
    Frame *const entryMark = framePool_.mark();
    const auto unwindStart = [&]() -> Frame * {
        return framePool_.owns(rootActiveFrame) && !isBorrowedRoot(rootActiveFrame)
                   ? rootActiveFrame
                   : entryMark;
    };
    const Bytecode *base         = bytecodes_.data();
    const Bytecode *bc           = nullptr;
    const size_t stackDepthBase  = resume != nullptr ? resume->stackDepthBase : stackDepth_;
    const size_t nestedCallsBase = resume != nullptr ? resume->nestedCallsBase : nestedCalls_;
    CurrentPassScope currentPassScope(this);
    RegionOpenerScope regionOpenerScope(&openRegionOnFastVm);
#ifdef CAMEL_FVM_EACH_RANGE_LOOP
    // The range loop's own view of the round: the root-frame node whose bytecodes are being run,
    // and whether this range, at its root frame, holds an atomic region. Both are compiled out of
    // the ordinary and inspected loops.
    size_t eachNodeStart = pc;
    size_t eachNodeEnd   = pc;
    bool eachAtomicHeld  = false;
#endif
    // The host's chain hook is installed exactly when the host runs this image's chains through the
    // chain scheduler (std::prl); an image whose chains stay in plan order (std::fvm, std::jit) has
    // none. That is the executor's answer to the fork-shared question
    // (`camel::runtime::applyRefEntriesAtPosition`): the rows of a value the plan records as shared
    // by a fork group keep its reference in the slot to the frame's end only when the chains run on
    // other threads. Asked once per activation, then handed to the rows as their argument.
    const bool parallelChains = fastVmChainHook().fork != nullptr;
    // The plan a loop's own events read: the loop frame and the plan its Begin read, good for as
    // long as the environment table's generation has not moved (a version's record answers planOf
    // with the plan of the current generation, operator_call.h). A test or a round end of a loop
    // that began in this run reaches it without asking the version again; a walk that starts at
    // one of them (a producer's run, a round a host resumes) has no loop begun here and asks
    // planOf as before.
    Frame *loopPlanFrame                     = nullptr;
    const camel::runtime::ExecPlan *loopPlan = nullptr;
    std::uint64_t loopPlanEpoch              = 0;
    const auto loopPlanOf = [&](Frame *frame) -> const camel::runtime::ExecPlan & {
        if (frame == loopPlanFrame && loopPlan != nullptr &&
            loopPlanEpoch == camel::runtime::environmentTableEpoch()) {
            return *loopPlan;
        }
        return camel::execute::planOf(*frame);
    };
    // The plan of the frame the activation is looking at, kept while its layout and the
    // environment table's generation stand. A call, a join and the rows at its position all read
    // the same layout's plan; the entry asks the generation once and the lookups after it test the
    // same number instead of asking the version for every row list. A layout is a graph version's
    // frame contract, so a frame the pool hands back for another graph (or another version) names a
    // different layout and asks again.
    const camel::runtime::FrameLayout *planLayout = nullptr;
    const camel::runtime::ExecPlan *cachedPlan    = nullptr;
    std::uint64_t cachedPlanEpoch                 = 0;
    const auto planFor = [&](Frame *frame) -> const camel::runtime::ExecPlan & {
        const auto *layout = frame->frameLayout();
        if (layout == planLayout && cachedPlan != nullptr &&
            cachedPlanEpoch == camel::runtime::environmentTableEpoch()) {
            return *cachedPlan;
        }
        const auto &plan = camel::execute::planOf(*frame);
        planLayout       = layout;
        cachedPlan       = &plan;
        cachedPlanEpoch  = camel::runtime::environmentTableEpoch();
        return plan;
    };
    // Whether the caller's plan writes the callee's formals at the call position's rows: then the
    // caller puts no word in a formal ahead of them. A plan without rows (refused, or the old
    // driver) keeps the caller's pre-fill.
    const auto formalsByRowsAtCall = [&]() { return planFor(currFrame).slotRowRefusal.empty(); };
    // The boundary of the call the current instruction makes: the rows at the call's position,
    // skipped when the plan has none there. A callee's own formals are not a reason to skip it: a
    // formal is written by the caller's row at this position (a Word for a plain argument, which
    // the callee's plan knows nothing of), so `kNoCalleeFormals` -- the callee's counted formals
    // taking their own entry copies on a path that does not run the caller's rows -- says nothing
    // about this one.
    const auto prepareCallFrameAt = [&](Frame *calleeFrame) {
        if ((bc->flags & BytecodeHeader::kNoPositionRows) != 0) {
            return;
        }
        const auto sites = rowSitesAtPc(pc);
        if (sites.empty()) {
            return;
        }
        const RowSite &site = sites.front();
        camel::execute::prepareCallFrameAtPosition(
            planFor(currFrame),
            currFrame,
            site.position,
            site.scope,
            planFor(calleeFrame),
            calleeFrame);
    };
#if ENABLE_FASTVM_JIT
    const bool useJit = jitEnabled();
    if (useJit) {
        // A hosted interpreter has no `apply` to make its code generator; this is the first
        // activation of a run that asked for native code.
        prepareJitBackend();
    }
#endif
#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__) && defined(_WIN32)
    const size_t jitSaveBase = s_jit_save_depth;
#endif

    // A tail call to compiled code replaced this activation's frame before the target ran, and the
    // target's frame went back with the exception. The caller entry this activation was entered
    // from is still on the call stack; hand a propagated fault to that caller at its call node, as
    // a returning faulted frame would, instead of reading the tail call's own bytecode against a
    // gone frame. A boundary above the activation then sees a faulted root and converts it.
    const auto handTailJitFaultToCaller =
        [&](const RuntimeFault &fault, const camel::core::error::ExecutionSite *carriedSite) {
            Frame *callerFrame = nullptr;
            size_t callerPc    = 0;
            if (stackDepth_ > 0) {
                callerPc    = pcStack_[stackDepth_ - 1];
                callerFrame = frameStack_[stackDepth_ - 1];
            }
            size_t nodeEnd      = 0;
            const auto callNode = callerFrame != nullptr
                                      ? faultNodeAtPc(callerFrame, callerPc, nodeEnd, hostImage_)
                                      : camel::runtime::kInvalidNodeRef;
            if (callNode == camel::runtime::kInvalidNodeRef) {
                return false;
            }
            const auto site = carriedSite != nullptr ? *carriedSite
                                                     : camel::execute::makeNodeFaultSite(
                                                           context_.get(),
                                                           callerFrame->runtimeGraph(),
                                                           callNode,
                                                           stackDepth_ + nestedCalls_);
            (void)pop();
            currFrame = callerFrame;
            camel::execute::recordFrameFault(*currFrame, fault, site, callNode);
            pc = nodeEnd;
            bc = &bytecodes_[pc];
            return true;
        };

    try {
        // A fault does not unwind the interpreter: its instruction's handler throws, this catch
        // records the fault at the node the instruction belongs to and goes on at the instruction
        // after that node's own bytecodes. Everything the program still computes that does not read
        // the fault runs, in this frame and in the caller frames it later returns to.
        //
        // A run whose frame has a fault dispatches through a second table, every entry of which is
        // the gate below. The gate skips the nodes the fault took before it dispatches the
        // instruction it lands on, so a faulted run asks that question at every instruction it
        // executes. A run without a fault never asks it: the per-instruction check is on the gate
        // path only, and the normal handlers dispatch straight from `opTable`. The table is filled
        // once per interpreter entry, not per activation or per fault.
        void *faultTable[256];
        bool faultTableReady = false;
        void *const faultGateEntry = &&label_FAULT;
        for (;;) {
            // Every entry into the dispatch, including the one a caught fault resumes at, skips the
            // nodes whose value a fault took: skipping one node lands on the next, which can itself
            // be blocked by the same fault.
            while (faultSkipAtPc(pc, currFrame, hostImage_)) {
            }
            bc = &base[pc];
            // A round the range host has abandoned stops at the first root-frame node boundary
            // after the host's `faultRound` names a lower round. A call node is one node: its
            // callee frame runs to its caller's return, where the root is the root again. The
            // check is in the range loop's transitions only; ordinary and unsplit loops carry no
            // such instruction.
            FVM_EACH_RANGE_STOP_CHECK();
            try {
                // The handler table of the bytecode interpreter: constant after it is made, so
                // runs on different threads dispatch through the same table without one of them
                // changing it for the others.
                static void *const dispatchTable[256] = {
                    &&label_RETN,      // 0
                    &&label_CAST,      // 1
                    &&label_COPY,      // 2
                    &&label_ACCS,      // 3
                    &&label_JUMP,      // 4
                    &&label_PICK,      // 5
                    &&label_JOIN,      // 6
                    &&label_CONSTRUCT, // 7
                    &&label_CALL,      // 8
                    &&label_FUNC,      // 9
                    &&label_TAIL,      // 10
                    &&label_OPER,      // 11
                    &&label_SCHD,      // 12
                    &&label_LBEG,      // 13
                    &&label_LTST,      // 14
                    &&label_LEND,      // 15

                    // Inline operators
                    &&label_IADD,
                    &&label_LADD,
                    &&label_FADD,
                    &&label_DADD,
                    &&label_ISUB,
                    &&label_LSUB,
                    &&label_FSUB,
                    &&label_DSUB,
                    &&label_IMUL,
                    &&label_LMUL,
                    &&label_FMUL,
                    &&label_DMUL,
                    &&label_IDIV,
                    &&label_LDIV,
                    &&label_FDIV,
                    &&label_DDIV,
                    &&label_IMOD,
                    &&label_LMOD,
                    &&label_ILT,
                    &&label_LLT,
                    &&label_FLT,
                    &&label_DLT,
                    &&label_IGT,
                    &&label_LGT,
                    &&label_FGT,
                    &&label_DGT,
                    &&label_IEQ,
                    &&label_LEQ,
                    &&label_FEQ,
                    &&label_DEQ,
                    &&label_INE,
                    &&label_LNE,
                    &&label_FNE,
                    &&label_DNE,
                    &&label_ILE,
                    &&label_LLE,
                    &&label_FLE,
                    &&label_DLE,
                    &&label_IGE,
                    &&label_LGE,
                    &&label_FGE,
                    &&label_DGE,
                    &&label_LEN, // 58: its handler is written below the table

                    // The chain instructions (bytecode.h): appended after LEN, so every index above
                    // this line is the index it was.
                    &&label_FORK,      // 59
                    &&label_JOINCHAIN, // 60
                    &&label_ENDCHAIN,  // 61
                    // The lock instructions follow the chain instructions for the same reason:
                    // appended, never renumbered.
                    &&label_ATOMICLOCK,   // 62
                    &&label_ATOMICUNLOCK, // 63
                };

                // Coverage statistics (opCounts_, fastvm_stats.cpp): when they are on, this run
                // dispatches through a counting table of its own whose every entry is label_COUNT;
                // that label counts the bytecode and goes on at the handler in `dispatchTable`.
                // The counting table is this call's, so a run that counts and a run beside it on
                // another thread that does not never see each other's switch, and a run that does
                // not count pays one test here and nothing per bytecode.
                void *countedTable[256];
                void *const *runTable = dispatchTable;
                if (opCounts_ != nullptr) [[unlikely]] {
                    for (size_t i = 0; i < 256; ++i) {
                        countedTable[i] = &&label_COUNT;
                    }
                    runTable = countedTable;
                }
                void *const *opTable = runTable;
                if (camel::execute::frameHasFaults(*currFrame)) [[unlikely]] {
                    FVM_ENTER_FAULT_GATE();
                }

                // A call asks the gate before it is entered (camel/execute/operator_call.h,
                // `runNode`): an input that carries a failure the callee does not take at that
                // position is written into the call's slot and the rows the plan has at the call's
                // position run for it, and the callee is never entered -- the boundary, the frame
                // and the JIT entry of the three call instructions (label_CALL, label_FUNC,
                // label_TAIL) are all behind this question. Answers whether the gate answered the
                // call, and with which failure. The tail call's value is the activation's value, so
                // its caller hands it back through `leaveActivationWith` below rather than falling
                // through to the call's target.
                const auto callInputFailure = [&](slot_t &failure) -> bool {
                    const auto site = rowSiteAtPc(*currFrame, pc);
                    if (!camel::execute::faultOfInputs(site).has_value()) {
                        return false;
                    }
                    failure =
                        camel::execute::runNode(site, [] { return NullSlot; }, parallelChains);
                    return true;
                };
                // A function's value leaves its activation through here, for the two places that
                // end it: `label_RETN` (the callee's own return instruction) and a tail call the
                // gate answered (the callee was never entered, so the value is the failure). The
                // entry activation's value goes back to the caller of the interpreter; any other
                // frame writes it into the caller's result slot, runs the caller's call node and
                // its rows, and leaves `pc` at the instruction behind that call.
                const auto leaveActivationWith = [&](slot_t result, bool normalEnd = true) {
                    if (normalEnd) {
                        fastVmFrameReturns(currFrame);
                        currFrame->releaseHeldCounts(true);
                        framePool_.release(currFrame);
                    } else {
                        camel::execute::releaseWithOpenLoops(framePool_, currFrame, parallelChains);
                    }
                    auto [lastPC, lastFrame] = pop();
                    pc                       = lastPC;
                    bc                       = &bytecodes_[pc];
                    currFrame                = lastFrame;
                    Bytecode &lbc            = bytecodes_[pc];
                    const slot_t settled     = camel::execute::finishCallResult(
                        result,
                        (lbc.flags & BytecodeHeader::kDropsResult) != 0,
                        currFrame);
                    fastFrameSetSlot(currFrame, lbc.result, settled);
                    // The rows the plan has at the position of the call this returns into: `pc` is
                    // still the CALL/FUNC instruction the callee was entered from, and `lbc.result`
                    // is the slot the plan keys that node by (camel/execute/operator_call.h,
                    // `runNode`). A call whose plan has no rows at its position returns straight to
                    // the caller.
                    if ((lbc.flags & BytecodeHeader::kNoPositionRows) == 0) {
                        (void)camel::execute::runNode(
                            rowSiteAtPc(*currFrame, pc),
                            [&] { return settled; },
                            parallelChains);
                    }
                };

                // What a faulted frame does at RETN. The handler returns a small action code so the
                // computed-goto instructions run with no non-trivial local alive: 0 means the frame
                // has no fault and RETN goes on normally; 1 means an inlined callee handed its
                // fault to the caller and the caller's next node is at `pc`; 2 means an inlined
                // boundary wrote its error value and `pc` is the caller's next node; 3 means this
                // root boundary handed back an error value.
                slot_t faultReturnValue        = NullSlot;
                const auto handleFaultedReturn = [&]() -> int {
                    if (!camel::execute::frameHasFaults(*currFrame)) {
                        return 0;
                    }
                    const auto *faultGraph                      = currFrame->runtimeGraph();
                    const camel::runtime::Program *faultProgram = faultProgramFor(faultGraph);
                    if (faultGraph == nullptr || faultProgram == nullptr) {
                        return 0;
                    }
                    const auto *selected = camel::execute::selectCanonicalFrameFault(
                        *currFrame,
                        *faultProgram,
                        *faultGraph);
                    if (selected == nullptr) {
                        return 0;
                    }
                    const camel::core::error::ActivatedFault selectedFault = *selected;
                    const bool boundary = faultGraph->exitBehavior() ==
                                          camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
                    if (currFrame != rootActiveFrame) {
                        if (boundary) {
                            auto diagnostic =
                                camel::execute::describeFrameFault(*context_, selectedFault);
                            leaveActivationWith(
                                camel::execute::faultToExitError(diagnostic),
                                false);
                            return 2;
                        }
                        // The caller's call node is where this fault becomes the caller frame's
                        // missing value. Release the callee and hand it to that node's frame.
                        Frame *callerFrame = nullptr;
                        size_t callerPc    = 0;
                        if (stackDepth_ > 0) {
                            callerPc    = pcStack_[stackDepth_ - 1];
                            callerFrame = frameStack_[stackDepth_ - 1];
                        }
                        size_t ignoredEnd   = 0;
                        const auto callNode =
                            callerFrame != nullptr
                                ? faultNodeAtPc(callerFrame, callerPc, ignoredEnd, hostImage_)
                                : camel::runtime::kInvalidNodeRef;
                        if (callNode == camel::runtime::kInvalidNodeRef) {
                            throw camel::execute::PropagatedFault(
                                selectedFault.fault,
                                selectedFault.site);
                        }
                        camel::execute::releaseWithOpenLoops(framePool_, currFrame, parallelChains);
                        auto [lastPC, lastFrame] = pop();
                        pc                       = lastPC;
                        bc                       = &bytecodes_[pc];
                        currFrame                = lastFrame;
                        camel::execute::recordFrameFault(
                            *currFrame,
                            selectedFault.fault,
                            selectedFault.site,
                            callNode);
                        pc = ignoredEnd;
                        bc = &bytecodes_[pc];
                        return 1;
                    }
                    if (hostImage_ != nullptr && rootActivation) {
                        // Only the activation the host called (rootActivation: the frame this run
                        // or this host chain entered) has no caller inside this interpreter: its
                        // exit belongs to its host, so the fault leaves as a located diagnostic
                        // nothing has recorded (handoff.h, "Faults"), and the scheduler chooses
                        // among concurrent faults. A callee inside it handed its fault to its
                        // caller above, which keeps the caller's independent nodes running; an
                        // activation this pass ran for a callee -- the JIT driver's remainder or
                        // its interpreted callee -- hands its fault on the same way.
                        throw camel::execute::describeFrameFault(*context_, selectedFault);
                    }
                    if (boundary) {
                        auto diagnostic =
                            camel::execute::describeFrameFault(*context_, selectedFault);
                        if (rootActivation) {
                            faultReturnValue = camel::execute::faultToExitError(diagnostic);
                            return 3;
                        }
                        throw diagnostic;
                    }
                    if (rootActivation) {
                        throw camel::execute::reportFrameFault(*context_, selectedFault);
                    }
                    throw camel::execute::PropagatedFault(selectedFault.fault, selectedFault.site);
                };

                // Initial dispatch
                JUMP();

            label_COUNT:
                ++opCounts_[pc];
                goto *dispatchTable[static_cast<size_t>(bc->opcode)];

            label_FAULT: {
                // The gate a faulted run dispatches through. It skips the nodes the fault took and
                // goes on at the handler of the instruction that is left; it stays the run's table,
                // so a node that passes the fault on to a node the walk has not reached yet is
                // answered at the next instruction too.
                while (faultSkipAtPc(pc, currFrame, hostImage_)) {
                }
                bc = &base[pc];
                FVM_EACH_RANGE_STOP_CHECK();
                goto *runTable[static_cast<size_t>(bc->opcode)];
            }

            label_RETN: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                const int faultAction = handleFaultedReturn();
                if (faultAction == 1) {
                    // The callee's fault is recorded on this caller frame; switch the dispatch to
                    // the gate here, without a per-instruction check on the way to it.
                    FVM_ENTER_FAULT_GATE();
                    JUMP();
                }
                if (faultAction == 2) {
                    NEXT();
                }
                if (faultAction == 3) {
                    return CallResult{faultReturnValue, currFrame};
                }

                opperf::ScopeTimer _timer(bc->opcode);

                // The end rows at the graph's last position answer its value: a Move to Return
                // takes the word and the reference its slot held out together for the caller's
                // result slot, a Copy leaves the holder's own reference with the word carrying one
                // for the caller's slot, and every other slot is empty from here on.
                slot_t result = camel::runtime::applySlotRowsAtEnd(planFor(currFrame), currFrame);
                if (currFrame == rootActiveFrame) {
                    return CallResult{result, currFrame};
                }
                // The interpreter enters a direct call by moving the program counter into the
                // callee, so the caller's own continuation, once the callee's value exists, is the
                // place the call's node has run (camel/execute/operator_call.h, `runNode`);
                // `leaveActivationWith` writes the value into the caller's slot and runs that
                // node's rows there. A value a call made is born with its count here, before the
                // next instruction can read it.
                leaveActivationWith(result);

                NEXT();
            }

            label_CAST: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                // The operands a node reads are full when it runs (`refuseEmptyInputs`,
                // camel/execute/slot_presence.h): checked before the instruction reads them, where
                // this loop runs the instruction before the rows.
                const auto site = rowSiteAtPc(*currFrame, pc);
                camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);
                slot_t result = camel::fvm::castOf(*currFrame, *bc);
                if (bc->result != 0) {
                    currFrame->set(bc->result, result);
                }

                // The rows the plan has at this CAST position: a conversion's answer is a value of
                // its own, and the operand's last use is here when this is the node that reads it.
                (void)camel::execute::runNode(
                    site,
                    [&] { return bc->result == 0 ? NullSlot : currFrame->get<slot_t>(bc->result); },
                    parallelChains);

                NEXT();
            }

            label_COPY: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const auto site = rowSiteAtPc(*currFrame, pc);
                camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);
                currFrame->set(bc->result, camel::fvm::copyOf(*currFrame, *bc));

                // The rows the plan has at this COPY position: the copy is a value of its own,
                // and its operand's last use is here when nothing later reads it.
                (void)camel::execute::runNode(
                    site,
                    [&] { return bc->result == 0 ? NullSlot : currFrame->get<slot_t>(bc->result); },
                    parallelChains);

                NEXT();
            }

            label_LEN: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const auto site = rowSiteAtPc(*currFrame, pc);
                camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);
                fastFrameSet(currFrame, bc->result, camel::fvm::lenOf(*currFrame, *bc, "FastVM"));

                // The rows the plan has at this LEN position: the operand's last use may be here.
                (void)camel::execute::runNode(
                    site,
                    [&] { return bc->result == 0 ? NullSlot : currFrame->get<slot_t>(bc->result); },
                    parallelChains);

                NEXT();
                NEXT();
            }

            // The chain instructions (bytecode.h says what they are and what their operands are).
            // With no chain hook installed (P = 1, std::fvm, std::jit) no marker is ever pushed:
            // FORK falls through into the chain this thread runs itself, JOINCHAIN finds the chain
            // still here and runs it in place, ENDCHAIN ends no segment. A host that installed a
            // chain hook (std::prl at P > 1) takes the offered chain at FORK, hands it to the pool
            // and runs its own at JOINCHAIN; a worker that took a chain starts at its JOINCHAIN,
            // which is the mark of that offering and is skipped, and stops at its ENDCHAIN.
            label_FORK: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const FastVmChainHook &hook = fastVmChainHook();
                if (hook.fork != nullptr) {
                    std::optional<uint32_t> offeredChain;
                    if (bc->result > 0) {
                        offeredChain = static_cast<uint32_t>(bc->result - 1);
                    }
                    hook.fork(
                        hook.host,
                        static_cast<size_t>(static_cast<uint32_t>(bc->fastop[0])),
                        currFrame,
                        chainOpenCalls(),
                        camel::core::error::faultIsolationDepth(),
                        offeredChain,
                        bc->flags);
                }
                NEXT();
            }

            label_JOINCHAIN: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const FastVmChainHook &hook = fastVmChainHook();
                const uint32_t joinedChain =
                    bc->result > 0 ? static_cast<uint32_t>(bc->result - 1) : UINT32_MAX;
                bool chainFaulted = false;
                if (hook.join != nullptr &&
                    !hook.join(hook.host, currFrame, joinedChain, &chainFaulted)) {
                    // The chain ran on another thread; its fault (if any) was recorded in this
                    // frame before it ended. The join hands that fact back, so the owner chooses
                    // the gate for the next node without a check per instruction.
                    if (chainFaulted) [[unlikely]] {
                        FVM_ENTER_FAULT_GATE();
                    }
                    pc = static_cast<size_t>(static_cast<uint32_t>(bc->fastop[0]));
                    JUMP();
                }
                NEXT();
            }

            label_ENDCHAIN: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const FastVmChainHook &hook = fastVmChainHook();
                const uint32_t endedChain =
                    bc->result > 0 ? static_cast<uint32_t>(bc->result - 1) : UINT32_MAX;
                if (hook.end != nullptr && hook.end(hook.host, currFrame, endedChain)) {
                    // A chain segment run on a borrowed frame ends here: the frame belongs to the
                    // activation that entered the region, so it is handed back to the caller
                    // rather than released. A taken chain ends at its own first ENDCHAIN; the
                    // activation's remaining chains belong to the thread that entered it.
                    if (chainEntryStop_ && currFrame == rootActiveFrame &&
                        isBorrowedRoot(currFrame)) {
                        return CallResult{NullSlot, nullptr};
                    }
                }
                NEXT();
            }

            // The lock instructions of `do atomic`: the region's round takes its locks at
            // ATOMICLOCK and gives them back at ATOMICUNLOCK. At P = 1 (no hook) no lock is taken,
            // so both only move on; a host that installed a chain hook reads the region from
            // fastop[0] and the graph, plan and frame.
            label_ATOMICLOCK: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const FastVmChainHook &hook = fastVmChainHook();
                if (hook.atomicLock != nullptr) {
                    hook.atomicLock(hook.host, static_cast<uint32_t>(bc->fastop[0]), currFrame);
                }
#ifdef CAMEL_FVM_EACH_RANGE_LOOP
                if (currFrame == rootActiveFrame) {
                    eachAtomicHeld = true;
                }
#endif
                NEXT();
            }

            label_ATOMICUNLOCK: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const FastVmChainHook &hook = fastVmChainHook();
                if (hook.atomicUnlock != nullptr) {
                    hook.atomicUnlock(hook.host);
                }
#ifdef CAMEL_FVM_EACH_RANGE_LOOP
                if (currFrame == rootActiveFrame) {
                    eachAtomicHeld = false;
                }
#endif
                NEXT();
            }

            label_ACCS: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const auto site = rowSiteAtPc(*currFrame, pc);
                camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);
                currFrame->set(bc->result, camel::fvm::accsOf(*currFrame, *bc, "FastVM"));

                // The rows the plan has at this ACCS position, in the place the node ran
                // (camel/execute/operator_call.h, `runNode`): the read answers a value of its own
                // and the operator retained the member it read, so the plan's rows run here as they
                // do for every operator's answer. The CONSTRUCT instruction has the same hook
                // below.
                (void)camel::execute::runNode(
                    site,
                    [&] { return bc->result == 0 ? NullSlot : currFrame->get<slot_t>(bc->result); },
                    parallelChains);

                NEXT();
            }

            label_JUMP: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                // The rows an arm keeps at the merge: an arm's exit jump, or an empty arm's entry
                // jump, runs them before it reaches the merge's instruction.
                for (const RowSite &site : rowSitesAtPc(pc)) {
                    if (site.mode == kRowSiteScoped) {
                        camel::runtime::applySlotRowsScopedAtPosition(
                            planFor(currFrame),
                            currFrame,
                            site.position,
                            site.scope);
                    }
                }

                pc = getJumpTargetPc(bc);

                JUMP();
            }

            label_LBEG: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                // A construct that delivers its product as a stream is not run where it stands: its
                // value is the recipe of its rounds, not the rounds
                // (docs/internals/exec-relation.cn.md 9 and 2.4). The recipe goes into the
                // construct's own slot and the run leaves the whole construct for the instruction
                // after its End -- the rounds keep their instructions, and a consumption of the
                // stream enters them in a frame of its own
                // (`openRegion`). The one construct a producer's run does start is the one it
                // produces, and `producing` names that construct rather than "some producer is
                // running": another delivering construct met in the same run still hands on its
                // recipe -- running its rounds there instead would leave its slot holding rounds,
                // and a consumer refuses a value that is not a recipe.
                if (bc->loopPayload()->delivers && bc->loopPayload() != producing) {
                    const camel::runtime::ExecLoop &loop = *bc->loopPayload();
                    writeDeliveringLoopRecipe(*currFrame, loop);
                    const std::vector<LoopPc> *pcs = loopPcsOf(currFrame->runtimeGraph(), pc);
                    GUARD(
                        pcs != nullptr,
                        "The image this run executes has no places for its loops.");
                    const camel::runtime::ExecPlan &plan = planFor(currFrame);
                    const uint32_t loopPosition = static_cast<uint32_t>(&loop - plan.loops.data());
                    size_t afterEnd             = 0;
                    for (const LoopPc &candidate : *pcs) {
                        if (candidate.loopPosition == loopPosition) {
                            afterEnd = candidate.afterLendPc;
                            break;
                        }
                    }
                    GUARD(
                        afterEnd != 0,
                        "A construct that delivers a stream has a place after its End.");
                    pc = afterEnd;
                    JUMP();
                }

                // A loop whose own inputs (the iterable and the state) have no value has no round
                // to run: mark the whole construct and go on after its end. Its value is a fault,
                // its readers are gated, and nothing was opened that the End would have to close.
                {
                    const camel::runtime::ExecLoop &loop = *bc->loopPayload();
                    const auto &plan                             = planFor(currFrame);
                    const camel::runtime::gc_node_ref_t loopNode = plan.topo[loop.position];
                    if (camel::execute::nodeBlockedByFault(
                            *currFrame,
                            *currFrame->runtimeGraph(),
                            &plan,
                            loopNode)) {
                        for (uint32_t pos = loop.begin; pos <= loop.position; ++pos) {
                            camel::execute::markNodeFaulted(*currFrame, plan.topo[pos]);
                        }
                        const std::vector<LoopPc> *pcs = loopPcsOf(currFrame->runtimeGraph(), pc);
                        GUARD(
                            pcs != nullptr,
                            "The image this run executes has no places for its loops.");
                        const uint32_t loopPosition =
                            static_cast<uint32_t>(&loop - plan.loops.data());
                        size_t afterEnd = 0;
                        for (const LoopPc &candidate : *pcs) {
                            if (candidate.loopPosition == loopPosition) {
                                afterEnd = candidate.afterLendPc;
                                break;
                            }
                        }
                        GUARD(afterEnd != 0, "A loop that is skipped has a place after its End.");
                        pc = afterEnd;
                        JUMP();
                    }
                }

                // A region consumption is opened by the back end that opens it: this run opens one
                // with the interpreter that runs the producer (`openRegion`).
                camel::core::exec::setRegionOpener(&openRegionOnFastVm);
                loopPlanEpoch = camel::runtime::environmentTableEpoch();
                loopPlanFrame = currFrame;
                loopPlan      = &planFor(currFrame);
                camel::execute::loopBegin(*currFrame, *bc->loopPayload(), *loopPlan);
                // A repetition the plan can arrange freely is offered to the host's pool: the host
                // runs its rounds by ranges and leaves the value in the frame. The range frames
                // are copies, so the loop's own frame keeps its round at zero until the host says
                // the repetition is done; a host that does not take it leaves the run linear.
                if ((bc->flags & BytecodeHeader::kLoopCuttable) != 0 &&
                    eachHook_.begin != nullptr) {
                    const camel::runtime::ExecLoop &loop = *bc->loopPayload();
                    const camel::runtime::ExecPlan &plan = *loopPlan;
                    const uint32_t loopPosition = static_cast<uint32_t>(&loop - plan.loops.data());
                    const std::vector<LoopPc> *pcs = loopPcsOf(currFrame->runtimeGraph(), pc);
                    GUARD(
                        pcs != nullptr,
                        "The image this run executes has no places for its loops.");
                    const LoopPc *here = nullptr;
                    for (const LoopPc &candidate : *pcs) {
                        if (candidate.loopPosition == loopPosition) {
                            here = &candidate;
                            break;
                        }
                    }
                    GUARD(here != nullptr, "A cuttable loop has places in the image.");
                    const FastVmEachHook hook = eachHook_;
                    if (hook.begin(hook.host, *currFrame, loop, *here)) {
                        const camel::runtime::gc_node_ref_t loopNode = plan.topo[loop.position];
                        if (camel::execute::nodeBlockedByFault(
                                *currFrame,
                                *currFrame->runtimeGraph(),
                                &plan,
                                loopNode)) {
                            camel::execute::markNodeFaulted(*currFrame, loopNode);
                        }
                        pc = here->afterLendPc;
                        JUMP();
                    }
                }

                NEXT();
            }

            label_LTST: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const bool refused = (bc->flags & BytecodeHeader::kLoopFilter) != 0
                                         ? camel::execute::loopFilter(
                                               *currFrame,
                                               *bc->loopPayload(),
                                               loopPlanOf(currFrame))
                                         : camel::execute::loopTest(
                                               *currFrame,
                                               *bc->loopPayload(),
                                               loopPlanOf(currFrame));
                if (refused) {
                    pc = getJumpTargetPc(bc);
                    JUMP();
                }

                NEXT();
            }

            label_LEND: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                if (producing != nullptr && bc->loopPayload() == producing &&
                    currFrame == rootActiveFrame) {
                    // A producer's run is over at the event that ends its round: the round that ran
                    // hands its element out, and the run keeps the pc the next pull begins the
                    // round after it at (docs/internals/exec-relation.cn.md 9). Nothing after the
                    // construct is this run's to do.
                    if (camel::execute::loopEnd(
                            *currFrame,
                            *producing,
                            camel::execute::loopRoundSafepoint(
                                [&] { fastVmCallBoundarySafepoint(); }),
                            loopPlanOf(currFrame),
                            parallelChains,
                            true)) {
                        // A ranged run returns at every round, kept or not: the host owns the
                        // range's progress and must see the round boundary before the next round
                        // starts.
                        if (eachRangeLoop_ == producing) {
                            producerDelivered_ = false;
                            return CallResult{NullSlot, currFrame};
                        }
                        // A round its condition did not keep hands nothing out: the run goes on at
                        // the round after it, and the construct's slot still holds the element of
                        // the last round that was kept -- handing that out again would give a
                        // consumer two of it.
                        if (!camel::execute::detail::roundKept(*currFrame, *producing)) {
                            pc = getJumpTargetPc(bc);
                            JUMP();
                        }
                        producerDelivered_ = true;
                        producerElement_   = camel::execute::detail::deliveredRoundValue(
                            *currFrame,
                            *producing,
                            loopPlanOf(currFrame));
                        producerResumePc_ = getJumpTargetPc(bc);
                    } else {
                        producerDelivered_ = false;
                    }
                    return CallResult{producerElement_.get(), currFrame};
                }

                {
                    const camel::runtime::ExecPlan &plan = loopPlanOf(currFrame);
                    const bool nextRound                 = camel::execute::loopEnd(
                        *currFrame,
                        *bc->loopPayload(),
                        camel::execute::loopRoundSafepoint([&] { fastVmCallBoundarySafepoint(); }),
                        plan,
                        parallelChains,
                        true);
                    // The loop node has no instruction of its own; LEND is where its value is
                    // decided. A round that ended because a value it reads has no value leaves the
                    // node with a fault, so its readers see a block and no stale value: `loopEnd`
                    // marks the loop node in its fault branch (and the JIT's helper has no check
                    // of its own), so the mark is the one the readers look for.
                    if (nextRound) {
                        pc = getJumpTargetPc(bc);
                        JUMP();
                    }
                }

                NEXT();
            }

            label_PICK: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                // A condition branch whose plan releases no arm refs chooses between its two arms
                // from the selector alone: reading the boolean here skips the helper's guards,
                // arm scan, plan lookup and release walk for the ordinary `if`. A plan whose arms
                // are given by its row table releases nothing here: the rows release what each
                // path leaves.
                const bool rowsDrive = planFor(currFrame).slotRowRefusal.empty();
                const size_t jumpIdx =
                    (bc->withCnt() == 0 &&
                     (rowsDrive || (bc->flags & BytecodeHeader::kNoArmRelease) != 0))
                        ? (fastFrameGet<bool>(currFrame, bc->nargs()[0]) ? 0u : 1u)
                        : camel::passes::sched::fastvm::selectBranchArm(
                              *bc,
                              currFrame,
                              parallelChains);

                fastFrameSet(currFrame, bc->result, fromSlot<Int32>(jumpIdx));
                // The head's rows: the selector's use and the arm's share of the head. The selected
                // arm's own rows at the head run on the entry jump this dispatch takes.
                (void)camel::execute::runNode(
                    rowSiteAtPc(*currFrame, pc),
                    [&] { return NullSlot; },
                    parallelChains);
                pc += bc->opsize + jumpIdx;

                JUMP();
            }

            label_JOIN: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const data_arr_t nargs = bc->nargs();
                const data_arr_t wargs = bc->wargs();
                int32_t brIndex        = fastFrameGet<int32_t>(currFrame, nargs[0]);
                GUARD(
                    brIndex >= 0 && static_cast<size_t>(brIndex) < bc->withCnt(),
                    "JOIN opcode choosen index out of range in FastVM.");
                if (bc->result != 0) {
                    // A branch whose arm faulted has no arm value: its merge is marked with the
                    // branch and its dependants are gated by the fault. Running the merge would
                    // read the arm slot the fault never wrote; skip it like any other node whose
                    // value a fault took. The mark is the frame's own: a fault raised at a node
                    // in an arm takes the merge whatever the merge's input types are, so the
                    // question is asked on every faulted frame, not only where an input may hold
                    // a failure value (kNoInputFailure speaks of error values, not of faults).
                    if (camel::execute::frameHasFaults(*currFrame)) {
                        const auto merge = rowSiteAtPc(*currFrame, pc);
                        if (camel::execute::nodeIsFaulted(*currFrame, merge.node)) {
                            NEXT();
                        }
                    }
                    // JOIN always owns exactly one trailing extra word containing the result type.
                    // Avoid BytecodeHeader::extra() here because its generic opcode switch is on
                    // the recursive if/else join path.
                    auto *joinType =
                        (reinterpret_cast<const BytecodeExtra *>(bc + bc->opsize) - 1)->pType;
                    // The code says the same thing the object does, and reading it keeps the
                    // executor out of the type table: a void join is asked about once per JOIN, and
                    // asking for the void object means an interned lookup where a field read will
                    // do. The two forms agree for every type the table holds one object per code
                    // of; where they could disagree -- two objects of one code -- the code is the
                    // one that answers "is this void".
                    if (joinType != nullptr && joinType->code() == TypeCode::Void) {
                        fastFrameSetSlot(currFrame, bc->result, NullSlot);
                        if ((bc->flags & BytecodeHeader::kNoPositionRows) == 0) {
                            (void)camel::execute::runNode(
                                rowSiteAtPc(*currFrame, pc, brIndex),
                                [&] { return NullSlot; },
                                parallelChains);
                        }
                        NEXT();
                    }
                    slot_t result =
                        fastFrameGetSlot(currFrame, wargs[static_cast<size_t>(brIndex)]);
                    const camel::execute::OperatorCallSite mergeSite =
                        rowSiteAtPc(*currFrame, pc, brIndex);
                    // A branch value the plan installs at the merge with its own rows (a counted
                    // value) is handed to the merge's slot by that install: the join leaves the
                    // slot empty and the rows move the arm's reference in. A plain value has no
                    // install row, and the join writes its word here.
                    if (!camel::execute::positionInstallsProducedValue(
                            mergeSite.plan,
                            mergeSite.position)) {
                        fastFrameSetSlot(currFrame, bc->result, result);
                    }
                    // The rows the plan has at this JOIN's position (camel/execute/operator_call.h,
                    // `runNode`): the arm value this node hands on is a use of its own, and the
                    // plan laid that use's reference down at the node whose value it is handed to.
                    // The rows are the chosen arm's at the merge (the arm index the JOIN read), and
                    // the arm's install of its value runs there after the choice is copied in. A
                    // merge with no rows and no fallible input has neither a row to run nor a
                    // failure to ask about, and one with no rows but a fallible input only asks.
                    if ((bc->flags & BytecodeHeader::kNoPositionRows) == 0) {
                        (void)camel::execute::runNode(
                            mergeSite,
                            [&] { return result; },
                            parallelChains);
                    } else if ((bc->flags & BytecodeHeader::kNoInputFailure) == 0) {
                        (void)camel::execute::runNode(
                            mergeSite,
                            [&] { return result; },
                            parallelChains);
                    }
                }
                NEXT();
            }

            label_CONSTRUCT: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);

                const data_arr_t nargs = bc->nargs();
                const auto site        = rowSiteAtPc(*currFrame, pc);
                camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);

                if (nargs.empty()) {
                    // A bind: the function value of the graph the instruction names, closed over
                    // its context operands.
                    currFrame->set(bc->result, camel::fvm::constructOf(*currFrame, *bc));
                    (void)camel::execute::runNode(
                        site,
                        [&] {
                            return bc->result == 0 ? NullSlot : currFrame->get<slot_t>(bc->result);
                        },
                        parallelChains);
                    NEXT();
                }
                Type *srcType = bc->extra()->pType;
                GUARD(
                    isGCTraced(srcType->code()),
                    "CONSTRUCT target type is not GC-traced in FastVM.");

                currFrame->set(bc->result, camel::fvm::constructOf(*currFrame, *bc));
                // The rows the plan has at this CONSTRUCT position, in the place the node ran
                // (camel/execute/operator_call.h, `runNode`): a CONSTRUCT makes a value and reads
                // the values it packs, and its position is the one the plan laid its rows out at.
                (void)camel::execute::runNode(
                    site,
                    [&] { return bc->result == 0 ? NullSlot : currFrame->get<slot_t>(bc->result); },
                    parallelChains);

                NEXT();
            }

            label_CALL: {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "FastVM",
                    "Executing bytecode: {}",
                    opCodeToString(*bc, context_)));
                opperf::ScopeTimer _timer(bc->opcode);
                // The plan put this call in tail position. It replaces this activation unless the
                // entry activation asked for it, the target turns out to be a fault boundary
                // (below), or the gate answers the call for an input failure: those keep this
                // activation and count the call as the ordinary path does. A function value does
                // not name its graph, so the target and its exit behavior are read here, at run
                // time.
                const bool tailCall               = (bc->flags & BytecodeHeader::kTailCall) != 0;
                // A chain taken from another activation runs on that activation's frame. A tail
                // call may reuse a frame this thread owns, but not that borrowed frame: releasing
                // it here would put it in this worker's pool while the offering thread still runs
                // and releases it. Such a tail call stays an ordinary call and returns into the
                // borrowed frame, where the chain ends.
                const bool borrowedRoot = isBorrowedRoot(currFrame);
                const bool tailReplacesActivation =
                    tailCall && (stackDepth_ + nestedCalls_ > 0) && !borrowedRoot;
                // A call through a function value asks the gate first: its args can carry a failure
                // the callee's parameter at that position does not take, and then the callee is not
                // entered (the failure is in the call's slot and its rows ran).
                slot_t gateFailure = NullSlot;
                if ((bc->flags & BytecodeHeader::kNoInputFailure) == 0 &&
                    callInputFailure(gateFailure)) {
                    if (tailReplacesActivation) {
                        // The call's value is this activation's value; the callee was never
                        // entered. The failure is the call's word, and it leaves the slot it was
                        // written in with the reference that slot held: the frame's release has no
                        // reference of it to give back (camel/execute/call_result.h).
                        const slot_t result =
                            bc->result == 0 ? gateFailure : currFrame->takeSlot(bc->result);
                        if (currFrame == rootActiveFrame) {
                            return CallResult{result, currFrame};
                        }
                        leaveActivationWith(result);
                    }
                    NEXT();
                }
                fastVmCallBoundarySafepoint();

                const data_arr_t nargs = bc->nargs();
                const data_arr_t wargs = bc->wargs();
                auto function          = currFrame->get<Function *>(wargs[0]);
                GUARD(function != nullptr, "GotoVM CALL resolved a null Function callee.");
                Function *callee = function;
                const camel::runtime::Program *closure =
                    camel::runtime::closureProgramFor(*context_, callee);
                function = callee;
                // A value whose graph this run never materialized has no code to enter: the call
                // says so in one wording every back end shares, before a site is asked for a frame
                // it cannot size.
                auto *calleeGraph = closure->root();
                if (calleeGraph == nullptr) {
                    camel::core::error::throwUnmaterializedCallTarget();
                }
                // A call of a graph whose exit turns faults into errors opens a boundary: the body
                // runs nested and a fault it raises becomes the failed form of the result. The exit
                // behavior of the callee's graph decides this, not the type of the node the call
                // writes; the call's `with` arguments are read from `wargs`, as the frame the call
                // makes would take them.
                if (calleeGraph->exitBehavior() ==
                    camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
                    runFaultBoundaryCall(
                        bc->result,
                        function,
                        closure,
                        nargs,
                        wargs,
                        *currFrame,
                        (bc->flags & BytecodeHeader::kDropsResult) != 0,
                        firstRowSiteAtPc(pc));
                    if (tailReplacesActivation) {
                        // The boundary call kept its own activation and counted itself. Its value
                        // is this tail call's value, so this activation ends with it: the word
                        // leaves the call's slot with the reference the slot held, and the frame's
                        // release has no reference of it to give back
                        // (camel/execute/call_result.h).
                        const slot_t result =
                            bc->result == 0 ? NullSlot : currFrame->takeSlot(bc->result);
                        if (currFrame == rootActiveFrame) {
                            return CallResult{result, currFrame};
                        }
                        leaveActivationWith(result);
                    }
                    NEXT();
                }
#if ENABLE_FASTVM_JIT
        if (useJit) {
            auto *runtimeTarget = calleeGraph;
            GUARD(
                runtimeTarget != nullptr,
                "FastVM indirect CALL requires a materialized runtime graph target.");
            // The closure names the tables its calls resolve in; the bytecode for this version is
            // that closure's, not the first one that happened to compile it.
            const size_t entryPc = graphEntryPc(runtimeTarget, closure);
            if (tailReplacesActivation) {
                // The target takes over this activation. Read the arguments and the closure before
                // the caller frame goes back, then either enter the target's code or let the
                // interpreter continue in the new frame.
                const IndirectSite &site =
                    indirectSiteFor(pc, function, closure, currFrame, nargs, wargs, bc->result);
                Frame *funcFrame = nullptr;
                {
                    const IndirectCallValues values =
                        captureIndirectCallValues(site, currFrame, function);
                    // The target frame's counted formals take their references before this frame
                    // goes back, so the count of a value the call passes never passes through zero
                    // on its way to the target (camel/execute/operator_call.h, holdIncomingFormal).
                    if (currFrame->holdsCounts()) {
                        const auto &tailTargetPlan =
                            camel::runtime::execPlanAtVersion(*runtimeTarget->frameLayout());
                        for (size_t i = 0; i < site.ports.size(); ++i) {
                            camel::execute::holdIncomingFormal(
                                tailTargetPlan,
                                site.ports[i].dst,
                                values.ports[i]);
                        }
                        for (size_t i = 0; i < site.closure.size(); ++i) {
                            camel::execute::holdIncomingFormal(
                                tailTargetPlan,
                                site.closure[i].first,
                                values.closure[i]);
                        }
                    }
                    if (bc->result != 0) {
                        currFrame->set(bc->result, NullSlot);
                    }
                    currFrame->releaseHeldCounts();
                    framePool_.release(currFrame);
                    funcFrame = acquireFrameForTail(runtimeTarget);
                    fillIndirectCallFrameFromValues(site, funcFrame, function, values);
                }
                JitEntryFn fn = jitFnOf(runtimeTarget);
#ifdef CAMEL_FVM_INSPECTED_LOOP
                // As the direct TAIL path does: under an execution observer the target stays on
                // this loop, whose hooks compiled code does not have.
                fn = nullptr;
#endif
                if (fn == nullptr) {
                    if (currFrame == rootActiveFrame) {
                        rootActiveFrame = funcFrame;
                    }
                    pc        = site.entryPc;
                    currFrame = funcFrame;
                    JUMP();
                }
                if (currFrame == rootActiveFrame) {
                    // The caller of the interpreter runs the target's code (CallResult::tailFn),
                    // once this function is off the native stack.
                    return CallResult{NullSlot, funcFrame, reinterpret_cast<void *>(fn)};
                }
                currFrame                = funcFrame;
                slot_t result;
                try {
                    result = invokeOwnedJitFrame(fn, funcFrame, currentJitCtx_);
                } catch (const camel::execute::PropagatedFault &passed) {
                    if (!handTailJitFaultToCaller(passed.fault, &passed.site)) {
                        throw;
                    }
                    continue;
                } catch (const RuntimeFault &fault) {
                    if (!camel::core::error::isIsolatableFault(fault.diag()) ||
                        !handTailJitFaultToCaller(fault, nullptr)) {
                        throw;
                    }
                    continue;
                }
                auto [lastPC, lastFrame] = pop();
                pc                       = lastPC;
                bc                       = &bytecodes_[pc];
                currFrame                = lastFrame;
                const slot_t settled     = camel::execute::finishCallResult(
                    result,
                    (bc->flags & BytecodeHeader::kDropsResult) != 0,
                    currFrame);
                fastFrameSetSlot(currFrame, bc->result, settled);
                if ((bc->flags & BytecodeHeader::kNoPositionRows) == 0) {
                    (void)camel::execute::runNode(
                        rowSiteAtPc(*currFrame, pc),
                        [&] { return settled; },
                        parallelChains);
                }
                NEXT();
            }

            const uint32_t callCount = noteIndirectCall(runtimeTarget);
            // The call nests on the native stack: it is counted, and checked before the frame
            // is taken.
            requireNestedCallRoom(currFrame);
            Frame *funcFrame = framePool_.acquire(runtimeTarget->frameLayout());
            populateIndirectCallFrame(currFrame, funcFrame, function, nargs, wargs, bc->result);
            prepareCallFrameAt(funcFrame);

            _timer.pause();
            ++nestedCalls_;
            slot_t result = NullSlot;
            try {
                result = jitEnabled() ? invokeCallOrJit(
                                            entryPc,
                                            runtimeTarget,
                                            funcFrame,
                                            currentJitCtx_,
                                            callCount)
                                      : call(entryPc, funcFrame);
            } catch (...) {
                // A fault the callee hands up to this activation's call node is recorded by the
                // dispatch's handler, which goes on in this activation: the call is no longer open
                // then, and its count comes back before the handler runs.
                --nestedCalls_;
                _timer.resume();
                throw;
            }
            --nestedCalls_;
            _timer.resume();

            const slot_t settled = camel::execute::finishCallResult(
                result,
                (bc->flags & BytecodeHeader::kDropsResult) != 0,
                currFrame);
            currFrame->set(bc->result, settled);
            // The rows the plan has at this call's position (camel/execute/operator_call.h,
            // `runNode`): the count a value a call made is born with is taken where the call ran,
            // and the uses the call made of a value it was given come back here.
            if ((bc->flags & BytecodeHeader::kNoPositionRows) == 0) {
                (void)camel::execute::runNode(
                    rowSiteAtPc(*currFrame, pc),
                    [&] { return settled; },
                    parallelChains);
            }

            NEXT();
        }
#endif
        // The interpreter path, also the path when the JIT is compiled out.
        const IndirectSite &site =
            indirectSiteFor(pc, function, closure, currFrame, nargs, wargs, bc->result);
        if (tailReplacesActivation) {
            Frame *funcFrame = nullptr;
            {
                const IndirectCallValues values =
                    captureIndirectCallValues(site, currFrame, function);
                // The target frame's counted formals take their references before this frame goes
                // back, so the count of a value the call passes never passes through zero on its
                // way to the target (camel/execute/operator_call.h, holdIncomingFormal).
                if (currFrame->holdsCounts()) {
                    const auto &tailTargetPlan =
                        camel::runtime::execPlanAtVersion(*site.target->frameLayout());
                    for (size_t i = 0; i < site.ports.size(); ++i) {
                        camel::execute::holdIncomingFormal(
                            tailTargetPlan,
                            site.ports[i].dst,
                            values.ports[i]);
                    }
                    for (size_t i = 0; i < site.closure.size(); ++i) {
                        camel::execute::holdIncomingFormal(
                            tailTargetPlan,
                            site.closure[i].first,
                            values.closure[i]);
                    }
                }
                if (bc->result != 0) {
                    currFrame->set(bc->result, NullSlot);
                }
                currFrame->releaseHeldCounts();
                framePool_.release(currFrame);
                funcFrame = acquireFrameForTail(site.target);
                fillIndirectCallFrameFromValues(site, funcFrame, function, values);
            }
            if (currFrame == rootActiveFrame) {
                rootActiveFrame = funcFrame;
            }
            pc        = site.entryPc;
            currFrame = funcFrame;
            JUMP();
        }
        // A call through a function value enters the callee the way a direct call does: the
        // frame is filled from what this site learned of its callee, the caller waits on the
        // call stack, and the callee's return writes the value where the call's result is
        // (label_RETN, which also runs the plan's rows at this position).
        push(pc, currFrame);
        Frame *funcFrame = framePool_.acquire(site.target->frameLayout());
        fillIndirectFrame(site, currFrame, funcFrame, function);
        prepareCallFrameAt(funcFrame);
        pc        = site.entryPc;
        currFrame = funcFrame;
        JUMP();
            }

    label_FUNC: {
        EXEC_WHEN_DEBUG(
            CAMEL_LOG_DEBUG_S("FastVM", "Executing bytecode: {}", opCodeToString(*bc, context_)));
        opperf::ScopeTimer _timer(bc->opcode);
        // A direct call asks the gate first: an arg that carries a failure the callee's parameter
        // at that position does not take keeps the callee from being entered, boundary, frame and
        // JIT included (the call's slot holds the failure and its rows ran).
        slot_t gateFailure = NullSlot;
        if ((bc->flags & BytecodeHeader::kNoInputFailure) == 0 && callInputFailure(gateFailure)) {
            NEXT();
        }
        fastVmCallBoundarySafepoint();
        const data_arr_t srcArgs  = bc->directCallSrcArgs();
        const data_arr_t dstSlots = bc->directCallDstSlots();

#if ENABLE_FASTVM_JIT
        if (!useJit) {
            // std::fvm is a pure interpreter mode even in builds that include JIT support. Keep it
            // away from materializeCallTarget()/getFuncExtraFn() so the non-JIT benchmark does not
            // pay for tiering metadata on every recursive call.
            auto *runtimeTarget = getFuncExtraRuntimeGraph(bc);
            GUARD(
                runtimeTarget != nullptr,
                "FastVM direct FUNC target must have a materialized runtime graph.");
            // A call of a graph whose exit turns faults into errors opens a boundary: the callee
            // runs nested and a fault it raises becomes the failed form of the result. The exit
            // behaviour of the callee's graph decides this, not the type of the node the call
            // writes, and a direct call answers exactly as a call through a function value does
            // (label_CALL, above) -- both go through the one boundary in
            // `runFaultBoundaryNested`, which also states the plan's rows at this position.
            if (runtimeTarget->exitBehavior() ==
                camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
                runFaultBoundaryNested(
                    bc->result,
                    *currFrame,
                    runtimeTarget,
                    [&](Frame *calleeFrame) {
                        populateDirectCallFrame(
                            currFrame,
                            calleeFrame,
                            srcArgs,
                            dstSlots,
                            bc->directCallArgTypes());
                    },
                    nullptr,
                    (bc->flags & BytecodeHeader::kDropsResult) != 0,
                    firstRowSiteAtPc(pc));
                NEXT();
            }
            // The push comes before the frame is taken: `push` is where the recursion limit is
            // checked, and it throws. A frame taken first would be in the pool but not on the call
            // stack this activation belongs to, and the unwinding path releases by that stack,
            // beginning with `currFrame` -- which the pool does not have on top (frame.h,
            // `release`, `last == frame`).
            push(pc, currFrame);
            Frame *funcFrame = acquireFrameForCall(runtimeTarget);
            // Recursive scalar functions are commonly unary after inlining/normalization. Keep that
            // arity in the bytecode hot path and fall back to the generic copier only for wider
            // calls and for a callee that hands an array on from a var parameter or a capture. A
            // plan with rows writes its formals at the call position's rows: the caller's word is
            // not put in the formal ahead of them.
            if (LIKELY(srcArgs.size() == 1 && !camel::runtime::hasArrayHandoff(*runtimeTarget)) &&
                !formalsByRowsAtCall()) {
                fastFrameSetSlot(funcFrame, dstSlots[0], fastFrameGetSlot(currFrame, srcArgs[0]));
            } else {
                populateDirectCallFrame(
                    currFrame,
                    funcFrame,
                    srcArgs,
                    dstSlots,
                    bc->directCallArgTypes());
            }
            prepareCallFrameAt(funcFrame);
            pc        = getFuncExtraTargetPc(bc);
            currFrame = funcFrame;
            JUMP();
        }
        bc                            = materializeCallTarget(pc, const_cast<Bytecode *>(bc));
        const data_arr_t callSrcArgs  = bc->directCallSrcArgs();
        const data_arr_t callDstSlots = bc->directCallDstSlots();
        auto *runtimeTarget           = getFuncExtraRuntimeGraph(bc);
        GUARD(
            runtimeTarget != nullptr,
            "FastVM direct FUNC target must have a materialized runtime graph.");
        // A call of a graph whose exit turns faults into errors opens a boundary, in a build that
        // includes the JIT exactly as in one that does not: the callee runs nested and a fault it
        // raises becomes the failed form of the result. Both of the exits below would run the
        // callee without one -- the first as compiled code, the second as an activation this loop
        // jumps into -- so the boundary comes first (fastvm.cpp, `runFaultBoundaryNested`).
        if (runtimeTarget->exitBehavior() ==
            camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
            runFaultBoundaryNested(
                bc->result,
                *currFrame,
                runtimeTarget,
                [&](Frame *calleeFrame) {
                    populateDirectCallFrame(
                        currFrame,
                        calleeFrame,
                        callSrcArgs,
                        callDstSlots,
                        bc->directCallArgTypes());
                },
                nullptr,
                (bc->flags & BytecodeHeader::kDropsResult) != 0,
                firstRowSiteAtPc(pc));
            NEXT();
        }
        if (getFuncExtraFn(bc) != nullptr) {
            JIT_SAVE_PC_BC(); /* save pc/bc before any call can clobber them (Build opt) */
            JitEntryFn fn = reinterpret_cast<JitEntryFn>(getFuncExtraFn(bc));
            // The call counts against the recursion limit as an interpreted one does; the
            // compiled callee continues the count from here (invokeOwnedJitFrame).
            push(pc, currFrame);
            Frame *funcFrame = [&]() {
                Frame *frame = framePool_.acquire(runtimeTarget->frameLayout());
                if (LIKELY(
                        callSrcArgs.size() == 1 &&
                        !camel::runtime::hasArrayHandoff(*runtimeTarget)) &&
                    !formalsByRowsAtCall()) {
                    fastFrameSetSlot(
                        frame,
                        callDstSlots[0],
                        fastFrameGetSlot(currFrame, callSrcArgs[0]));
                } else {
                    populateDirectCallFrame(
                        currFrame,
                        frame,
                        callSrcArgs,
                        callDstSlots,
                        bc->directCallArgTypes());
                }
                return frame;
            }();
            prepareCallFrameAt(funcFrame);
            slot_t result;
            try {
                result = invokeOwnedJitFrame(fn, funcFrame, currentJitCtx_);
            } catch (...) {
                // The call pushed its own frame entry before the compiled activation began. A
                // throw from that activation, including a fault it hands back, leaves the entry
                // to be taken off here; otherwise the caller's return would read the call's own
                // site as its caller and the fault would be recorded on the wrong frame.
                (void)pop();
                JIT_RESTORE_PC_BC();
                throw;
            }
            (void)pop();
            JIT_RESTORE_PC_BC();
            const slot_t settled = camel::execute::finishCallResult(
                result,
                (bc->flags & BytecodeHeader::kDropsResult) != 0,
                currFrame);
            if (bc->result != 0) {
                fastFrameSetSlot(currFrame, bc->result, settled);
            }
            if ((bc->flags & BytecodeHeader::kNoPositionRows) == 0) {
                (void)camel::execute::runNode(
                    rowSiteAtPc(*currFrame, pc),
                    [&] { return settled; },
                    parallelChains);
            }
            NEXT();
        }
        push(pc, currFrame);
        Frame *funcFrame = [&]() {
            Frame *frame = framePool_.acquire(runtimeTarget->frameLayout());
            if (LIKELY(
                    callSrcArgs.size() == 1 && !camel::runtime::hasArrayHandoff(*runtimeTarget)) &&
                !formalsByRowsAtCall()) {
                fastFrameSetSlot(
                    frame,
                    callDstSlots[0],
                    fastFrameGetSlot(currFrame, callSrcArgs[0]));
            } else {
                populateDirectCallFrame(
                    currFrame,
                    frame,
                    callSrcArgs,
                    callDstSlots,
                    bc->directCallArgTypes());
            }
            return frame;
        }();
        prepareCallFrameAt(funcFrame);
        pc        = getFuncExtraTargetPc(bc);
        currFrame = funcFrame;
        JUMP();
#else
        auto *runtimeTarget = getFuncExtraRuntimeGraph(bc);
        GUARD(
            runtimeTarget != nullptr,
            "FastVM direct FUNC target must have a materialized runtime graph.");
        Frame *funcFrame = acquireFrameForCall(runtimeTarget);
        if (LIKELY(srcArgs.size() == 1 && !camel::runtime::hasArrayHandoff(*runtimeTarget)) &&
            !formalsByRowsAtCall()) {
            fastFrameSetSlot(funcFrame, dstSlots[0], fastFrameGetSlot(currFrame, srcArgs[0]));
        } else {
            populateDirectCallFrame(
                currFrame,
                funcFrame,
                srcArgs,
                dstSlots,
                bc->directCallArgTypes());
        }
        prepareCallFrameAt(funcFrame);
        push(pc, currFrame);
        pc        = getFuncExtraTargetPc(bc);
        currFrame = funcFrame;
        JUMP();
#endif
    }

    label_TAIL: {
        EXEC_WHEN_DEBUG(
            CAMEL_LOG_DEBUG_S("FastVM", "Executing bytecode: {}", opCodeToString(*bc, context_)));
        opperf::ScopeTimer _timer(bc->opcode);
        // A tail call asks the same gate: an arg that carries a failure the callee does not take at
        // that position keeps the callee -- and the frame replacement below -- from happening, and
        // the activation's value is the failure, handed to the caller the way label_RETN hands a
        // value back.
        slot_t gateFailure = NullSlot;
        if ((bc->flags & BytecodeHeader::kNoInputFailure) == 0 && callInputFailure(gateFailure)) {
            // The failure is the call's word: it leaves the slot it was written in with the
            // reference that slot held, so the frame's release has no reference of it to give back
            // (camel/execute/call_result.h).
            const slot_t result = bc->result == 0 ? gateFailure : currFrame->takeSlot(bc->result);
            if (currFrame == rootActiveFrame) {
                return CallResult{result, currFrame};
            }
            leaveActivationWith(result);
            NEXT();
        }
        fastVmCallBoundarySafepoint();
        const data_arr_t srcArgs  = bc->directCallSrcArgs();
        const data_arr_t dstSlots = bc->directCallDstSlots();

        // The entry graph's own activation is not a call of the program, and its call of `main` is
        // the one call kEntryCalls excuses (camel/execute/limits.h): push() and
        // requireNestedCallRoom() subtract both by name. A tail call reuses its caller's
        // activation, so folding the entry's call of its callee into the entry's activation would
        // leave one activation fewer on the stack and lift the limit by one -- which is what a
        // graph whose entry call is a direct call (`FUNC main`) rather than a call through a
        // function value did, after std::cxx::devirtualize. The count of open calls must not
        // depend on how a call is spelled (camel/execute/limits.h), so the entry's callee gets an
        // activation of its own, exactly as the value-call spelling gives it one. Every other tail
        // call reuses its caller's activation as before.
        if (stackDepth_ + nestedCalls_ == 0 || isBorrowedRoot(currFrame)) {
            // The entry's callee gets its own activation, and a borrowed root is another
            // activation's frame: neither may be folded into the caller. A tail call there is
            // entered as an ordinary call and returns into the borrowed frame.
            const Bytecode *entryBc = bc;
#if ENABLE_FASTVM_JIT
            if (useJit) {
                entryBc = materializeCallTarget(pc, const_cast<Bytecode *>(bc));
            }
#endif
            auto *entryTarget = getFuncExtraRuntimeGraph(entryBc);
            GUARD(
                entryTarget != nullptr,
                "FastVM direct TAIL target of the entry graph must have a materialized runtime "
                "graph.");
            push(pc, currFrame);
            Frame *funcFrame = framePool_.acquire(entryTarget->frameLayout());
            populateDirectCallFrame(
                currFrame,
                funcFrame,
                srcArgs,
                dstSlots,
                bc->directCallArgTypes());
            prepareCallFrameAt(funcFrame);
            pc        = getFuncExtraTargetPc(entryBc);
            currFrame = funcFrame;
            JUMP();
        }

#if ENABLE_FASTVM_JIT
        if (!useJit) {
            // Same split as FUNC: tail-call frame reuse is needed in std::fvm, but JIT materialized
            // call-target state is not. The target pc was already linked into the bytecode.
            auto *lastGraph         = currFrame->graph();
            auto *targetGraph       = getFuncExtraRuntimeGraph(bc);
            auto *runtimeTailTarget = targetGraph;
            GUARD(
                runtimeTailTarget != nullptr,
                "FastVM direct TAIL target must have a materialized runtime graph.");
            const bool fastSingle =
                LIKELY(srcArgs.size() == 1 && !camel::runtime::hasArrayHandoff(*runtimeTailTarget));
            slot_t tailArg0 = NullSlot;
            if (fastSingle) {
                tailArg0 = fastFrameGetSlot(currFrame, srcArgs[0]);
            } else {
                captureCallArgValues(currFrame, srcArgs, tailArgValuesScratch_);
            }
            if (currFrame->holdsCounts()) {
                // The target frame's counted formals take their references before this frame goes
                // back, so the count of a value the call passes never passes through zero on its
                // way to the target (camel/execute/operator_call.h, holdIncomingFormal).
                const auto &tailTargetPlan =
                    camel::runtime::execPlanAtVersion(*runtimeTailTarget->frameLayout());
                if (fastSingle) {
                    camel::execute::holdIncomingFormal(tailTargetPlan, dstSlots[0], tailArg0);
                } else {
                    camel::execute::holdIncomingFormals(
                        tailTargetPlan,
                        dstSlots,
                        tailArgValuesScratch_);
                }
            }
            if (bc->result != 0) {
                currFrame->set(bc->result, NullSlot);
            }
            currFrame->releaseHeldCounts();
            framePool_.release(currFrame);
            currFrame = acquireFrameForTail(runtimeTailTarget);
            if (fastSingle) {
                fastFrameSetSlot(currFrame, dstSlots[0], tailArg0);
            } else {
                populateDirectCallFrameFromValues(
                    currFrame,
                    dstSlots,
                    bc->directCallArgTypes(),
                    tailArgValuesScratch_);
            }
            if (targetGraph != lastGraph) {
                framePool_._resetTop();
            }
            pc = getFuncExtraTargetPc(bc);
            JUMP();
        }

        bc                      = materializeCallTarget(pc, const_cast<Bytecode *>(bc));
        auto *runtimeTailTarget = getFuncExtraRuntimeGraph(bc);
        [[maybe_unused]] auto *tailTargetGraph = runtimeTailTarget;
        GUARD(
            runtimeTailTarget != nullptr,
            std::format(
                "FastVM direct TAIL target '{}' must have a materialized runtime graph.",
                tailTargetGraph->name()));
        if (getFuncExtraFn(bc) != nullptr) {
            const bool fastSingle =
                LIKELY(srcArgs.size() == 1 && !camel::runtime::hasArrayHandoff(*runtimeTailTarget));
            slot_t tailArg0 = NullSlot;
            if (fastSingle) {
                tailArg0 = fastFrameGetSlot(currFrame, srcArgs[0]);
            } else {
                captureCallArgValues(currFrame, srcArgs, tailArgValuesScratch_);
            }
            if (currFrame->holdsCounts()) {
                // The target frame's counted formals take their references before this frame goes
                // back, so the count of a value the call passes never passes through zero on its
                // way to the target (camel/execute/operator_call.h, holdIncomingFormal).
                const auto &tailTargetPlan =
                    camel::runtime::execPlanAtVersion(*runtimeTailTarget->frameLayout());
                if (fastSingle) {
                    camel::execute::holdIncomingFormal(tailTargetPlan, dstSlots[0], tailArg0);
                } else {
                    camel::execute::holdIncomingFormals(
                        tailTargetPlan,
                        dstSlots,
                        tailArgValuesScratch_);
                }
            }
            if (bc->result != 0) {
                currFrame->set(bc->result, NullSlot);
            }
            currFrame->releaseHeldCounts();
            framePool_.release(currFrame);
            Frame *newFrame = [&]() {
                Frame *frame = framePool_._acquire(runtimeTailTarget->frameLayout());
                if (fastSingle) {
                    fastFrameSetSlot(frame, dstSlots[0], tailArg0);
                } else {
                    populateDirectCallFrameFromValues(
                        frame,
                        dstSlots,
                        bc->directCallArgTypes(),
                        tailArgValuesScratch_);
                }
                framePool_._resetTop();
                return frame;
            }();
#ifdef CAMEL_FVM_INSPECTED_LOOP
            // Under an execution observer the target stays on this loop, whose hooks compiled
            // code does not have. (A debugger runs std::jit as std::fvm, so this is not
            // reached from one; it keeps the loop correct for any other observer.)
            if (currFrame == rootActiveFrame) {
                rootActiveFrame = newFrame;
            }
            pc        = getFuncExtraTargetPc(bc);
            currFrame = newFrame;
            JUMP();
#else
            // The target is compiled: its code takes over. A tail call replaces the current
            // activation, so the result of the code is the result of that activation.
            JitEntryFn fn = reinterpret_cast<JitEntryFn>(getFuncExtraFn(bc));
            if (currFrame == rootActiveFrame) {
                // It was the activation call() was entered for: the caller of the interpreter
                // runs the code (CallResult::tailFn), once this function is off the native
                // stack. A loop of tail calls between compiled and interpreted graphs therefore
                // does not grow that stack.
                return CallResult{NullSlot, newFrame, reinterpret_cast<void *>(fn)};
            }
            currFrame                = newFrame;
            slot_t result;
            try {
                result = invokeOwnedJitFrame(fn, newFrame, currentJitCtx_);
            } catch (const camel::execute::PropagatedFault &passed) {
                if (!handTailJitFaultToCaller(passed.fault, &passed.site)) {
                    throw;
                }
                continue;
            } catch (const RuntimeFault &fault) {
                if (!camel::core::error::isIsolatableFault(fault.diag()) ||
                    !handTailJitFaultToCaller(fault, nullptr)) {
                    throw;
                }
                continue;
            }
            auto [lastPC, lastFrame] = pop();
            pc                       = lastPC;
            bc                       = &bytecodes_[pc];
            currFrame                = lastFrame;
            const slot_t settled     = camel::execute::finishCallResult(
                result,
                (bc->flags & BytecodeHeader::kDropsResult) != 0,
                currFrame);
            fastFrameSetSlot(currFrame, bc->result, settled);
            if ((bc->flags & BytecodeHeader::kNoPositionRows) == 0) {
                (void)camel::execute::runNode(
                    rowSiteAtPc(*currFrame, pc),
                    [&] { return settled; },
                    parallelChains);
            }
            NEXT();
#endif
        }
        size_t targetPc = getFuncExtraTargetPc(bc);
        const bool fastSingle =
            LIKELY(srcArgs.size() == 1 && !camel::runtime::hasArrayHandoff(*runtimeTailTarget));
        slot_t tailArg0 = NullSlot;
        if (fastSingle) {
            tailArg0 = fastFrameGetSlot(currFrame, srcArgs[0]);
        } else {
            captureCallArgValues(currFrame, srcArgs, tailArgValuesScratch_);
        }
        if (currFrame->holdsCounts()) {
            // The target frame's counted formals take their references before this frame goes
            // back, so the count of a value the call passes never passes through zero on its way
            // to the target (camel/execute/operator_call.h, holdIncomingFormal).
            const auto &tailTargetPlan =
                camel::runtime::execPlanAtVersion(*runtimeTailTarget->frameLayout());
            if (fastSingle) {
                camel::execute::holdIncomingFormal(tailTargetPlan, dstSlots[0], tailArg0);
            } else {
                camel::execute::holdIncomingFormals(
                    tailTargetPlan,
                    dstSlots,
                    tailArgValuesScratch_);
            }
        }
        if (bc->result != 0) {
            currFrame->set(bc->result, NullSlot);
        }
        currFrame->releaseHeldCounts();
        framePool_.release(currFrame);
        currFrame = [&]() {
            Frame *frame = framePool_._acquire(runtimeTailTarget->frameLayout());
            if (fastSingle) {
                fastFrameSetSlot(frame, dstSlots[0], tailArg0);
            } else {
                populateDirectCallFrameFromValues(
                    frame,
                    dstSlots,
                    bc->directCallArgTypes(),
                    tailArgValuesScratch_);
            }
            framePool_._resetTop();
            return frame;
        }();
        pc = targetPc;
        JUMP();
#else
        auto *lastGraph         = currFrame->graph();
        auto *targetGraph       = bc->extra()->runtimeGraph;
        auto *runtimeTailTarget = getFuncExtraRuntimeGraph(bc);
        GUARD(
            runtimeTailTarget != nullptr,
            "FastVM direct TAIL target must have a materialized runtime graph.");
        const bool fastSingle =
            LIKELY(srcArgs.size() == 1 && !camel::runtime::hasArrayHandoff(*runtimeTailTarget));
        slot_t tailArg0 = NullSlot;
        if (fastSingle) {
            tailArg0 = fastFrameGetSlot(currFrame, srcArgs[0]);
        } else {
            captureCallArgValues(currFrame, srcArgs, tailArgValuesScratch_);
        }
        if (currFrame->holdsCounts()) {
            // The target frame's counted formals take their references before this frame goes
            // back, so the count of a value the call passes never passes through zero on its way
            // to the target (camel/execute/operator_call.h, holdIncomingFormal).
            const auto &tailTargetPlan =
                camel::runtime::execPlanAtVersion(*runtimeTailTarget->frameLayout());
            if (fastSingle) {
                camel::execute::holdIncomingFormal(tailTargetPlan, dstSlots[0], tailArg0);
            } else {
                camel::execute::holdIncomingFormals(
                    tailTargetPlan,
                    dstSlots,
                    tailArgValuesScratch_);
            }
        }
        if (bc->result != 0) {
            currFrame->set(bc->result, NullSlot);
        }
        fastVmFrameReturns(currFrame);
        framePool_.release(currFrame);
        currFrame = acquireFrameForTail(runtimeTailTarget);
        if (fastSingle) {
            fastFrameSetSlot(currFrame, dstSlots[0], tailArg0);
        } else {
            populateDirectCallFrameFromValues(
                currFrame,
                dstSlots,
                bc->directCallArgTypes(),
                tailArgValuesScratch_);
        }
        if (targetGraph != lastGraph) {
            framePool_._resetTop();
        }
        pc = getFuncExtraTargetPc(bc);
        JUMP();
#endif
    }

    label_OPER: {
        EXEC_WHEN_DEBUG(
            CAMEL_LOG_DEBUG_S("FastVM", "Executing bytecode: {}", opCodeToString(*bc, context_)));
        opperf::ScopeTimer _timer(bc->opcode);

        {
            EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                "FastVM",
                "Executing operator {}.",
                context_->execMgr().getNameOfAnOperator(bc->extra()->func)));
            slot_t result;
            bool completed = false;
            if (camel::core::effect_trace::enabled()) [[unlikely]] {
                if (auto sc = context_->sourceContext(); sc != nullptr && currFrame != nullptr) {
                    camel::core::effect_trace::setSite(
                        sc->debugMap().pcOrigin(currFrame->runtimeGraph()->id(), pc));
                }
            }
            try {
                // Resume first: the wait this activation stopped at has taken its arrival, and
                // the node completes here without running its kernel or its hook a second time.
                if (activeWait_ != nullptr && activeWait_->resume.pc == pc) {
                    double arrival = 0.0;
                    {
                        std::lock_guard<std::mutex> lock(activeWait_->mutex);
                        GUARD(
                            activeWait_->state == WaitActivation::State::Arrived,
                            "A resumed wait has no arrival.");
                        arrival = activeWait_->arrival;
                    }
                    activeWait_.reset();
                    result = completeWaitingOperator(*bc, *currFrame, pc, arrival, parallelChains);
                    completed = true;
                } else if ((bc->flags & BytecodeHeader::kArrivesLater) != 0) {
                    // A nested activation (a function-value call or a higher-order element) has
                    // already added to nestedCalls_, so it is not the root hosted activation even
                    // though its own call stack base equals the count it started with.
                    if (!hostedCall_.active) {
                        if constexpr (camel::profile::kProfile) {
                            ++waitFallbackOther_;
                        }
                    } else if (nestedCalls_ != hostedCall_.waitBaseNested) {
                        if constexpr (camel::profile::kProfile) {
                            ++waitFallbackNested_;
                        }
                    } else if (producing != nullptr) {
                        if constexpr (camel::profile::kProfile) {
                            ++waitFallbackProducer_;
                        }
                    } else if (
                        !mayWait || !hostedCall_.waitAllowed || chainEntryStop_
#if ENABLE_FASTVM_JIT
                        || useJit
#endif
                    ) {
                        if constexpr (camel::profile::kProfile) {
                            ++waitFallbackOther_;
                        }
                    } else if (activeWait_ != nullptr) {
                        if constexpr (camel::profile::kProfile) {
                            ++waitFallbackOther_;
                        }
                    } else {
                        camel::core::sem::ArrivalRequest request;
                        if (!invokeArrivalHook(*bc, *currFrame, request)) {
                            if constexpr (camel::profile::kProfile) {
                                ++waitFallbackOther_;
                            }
                        } else {
                            auto activation                    = std::make_shared<WaitActivation>();
                            activation->deadline               = request.deadline;
                            activation->table                  = &context_->arrivalTable();
                            activation->resume.rootFrame       = rootActiveFrame;
                            activation->resume.rootActiveFrame = rootActiveFrame;
                            activation->resume.currFrame       = currFrame;
                            activation->resume.pc              = pc;
                            activation->resume.stackDepthBase  = stackDepthBase;
                            activation->resume.nestedCallsBase = nestedCallsBase;
                            // Publish the activation before registering: the table may answer
                            // the callback synchronously for a deadline already behind the clock.
                            activeWait_ = activation;
                            auto id     = activation->table->registerWait(
                                request.deadline,
                                [activation](double arrived) {
                                    std::lock_guard<std::mutex> lock(activation->mutex);
                                    activation->arrival = arrived;
                                    activation->state   = WaitActivation::State::Arrived;
                                    activation->cv.notify_all();
                                });
                            activation->id = id;
                            if (id == camel::execute::ArrivalTable::kNoWait) {
                                bool waiting = false;
                                {
                                    std::lock_guard<std::mutex> lock(activation->mutex);
                                    waiting = activation->state == WaitActivation::State::Waiting;
                                }
                                if (waiting) {
                                    activeWait_.reset();
                                    if constexpr (camel::profile::kProfile) {
                                        ++waitFallbackOther_;
                                    }
                                }
                            }
                            if (activeWait_ != nullptr) {
                                bool arrived  = false;
                                double moment = 0.0;
                                {
                                    std::lock_guard<std::mutex> lock(activation->mutex);
                                    arrived = activation->state == WaitActivation::State::Arrived;
                                    moment  = activation->arrival;
                                }
                                if (arrived) {
                                    activeWait_.reset();
                                    if constexpr (camel::profile::kProfile) {
                                        ++waitDueNow_;
                                    }
                                    result = completeWaitingOperator(
                                        *bc,
                                        *currFrame,
                                        pc,
                                        moment,
                                        parallelChains);
                                    completed = true;
                                } else {
                                    if constexpr (camel::profile::kProfile) {
                                        ++waitSuspends_;
                                    }
                                    return CallResult{NullSlot, rootActiveFrame, nullptr, true};
                                }
                            }
                        }
                    }
                }
                if (!completed) {
                    result = invokeNativeOperator(*bc, *currFrame, pc, parallelChains);
                }
            } catch (const camel::core::mm::MemoryExhausted &e) {
                // The allocator names the space and the size; the instruction names the place
                // the program asked for it.
                throw e.during(
                    std::string(),
                    context_->sourceContext() && currFrame != nullptr
                        ? context_->sourceContext()->debugMap().pcOrigin(
                              currFrame->runtimeGraph()->id(),
                              pc)
                        : camel::source::kInvalidOriginId);
            }
            const auto &plan = planFor(currFrame);
            const auto site  = rowSiteAtPc(*currFrame, pc);
            if (!camel::execute::positionReleasesProducedValue(plan, site.position, currFrame)) {
                currFrame->set(bc->result, result);
            }
        }

        NEXT();
    }

    label_SCHD: {
        EXEC_WHEN_DEBUG(
            CAMEL_LOG_DEBUG_S("FastVM", "Executing bytecode: {}", opCodeToString(*bc, context_)));
        opperf::ScopeTimer _timer(bc->opcode);

        const data_arr_t nargs = bc->nargs();
        const data_arr_t wargs = bc->wargs();
        auto mark              = bc->extra()->mark;
        try {
            // A marked operator is an operator node like any other: it runs through the one hook
            // (camel/execute/operator_call.h), so the count's rows at this instruction's position
            // are run here as they are at OPER's -- the missing place that made std::fvm keep a
            // counted box that std::nvm released.
            camel::execute::callOperator(
                rowSiteAtPc(*currFrame, pc),
                [&] {
                    evalMarkedOperator(mark, bc->result, nargs, wargs, *currFrame);
                    return bc->result == 0 ? NullSlot : currFrame->get<slot_t>(bc->result);
                },
                parallelChains);
        } catch (const camel::core::mm::MemoryExhausted &e) {
            throw e.during(
                std::string(),
                context_->sourceContext() && currFrame != nullptr
                    ? context_->sourceContext()->debugMap().pcOrigin(
                          currFrame->runtimeGraph()->id(),
                          pc)
                    : camel::source::kInvalidOriginId);
        }

        NEXT();
    }

        DEF_BIN_OP_LABEL(IADD, Int32, +);
        DEF_BIN_OP_LABEL(LADD, Int64, +);
        DEF_BIN_OP_LABEL(FADD, Float32, +);
        DEF_BIN_OP_LABEL(DADD, Float64, +);

        DEF_BIN_OP_LABEL(ISUB, Int32, -);
        DEF_BIN_OP_LABEL(LSUB, Int64, -);
        DEF_BIN_OP_LABEL(FSUB, Float32, -);
        DEF_BIN_OP_LABEL(DSUB, Float64, -);

        DEF_BIN_OP_LABEL(IMUL, Int32, *);
        DEF_BIN_OP_LABEL(LMUL, Int64, *);
        DEF_BIN_OP_LABEL(FMUL, Float32, *);
        DEF_BIN_OP_LABEL(DMUL, Float64, *);

        DEF_BIN_DIV_LABEL(IDIV, Int32, 0);
        DEF_BIN_DIV_LABEL(LDIV, Int64, 0);
        // A float division by zero is the IEEE division of the two operands, +-inf or NaN, and so
        // it has no fault path (design principles 8.1): it is the plain `/`.
        DEF_BIN_OP_LABEL(FDIV, Float32, /);
        DEF_BIN_OP_LABEL(DDIV, Float64, /);

        DEF_BIN_MOD_LABEL(IMOD, Int32, 0);
        DEF_BIN_MOD_LABEL(LMOD, Int64, 0);

        DEF_CMP_OP_LABEL(ILT, Int32, <);
        DEF_CMP_OP_LABEL(LLT, Int64, <);
        DEF_CMP_OP_LABEL(FLT, Float32, <);
        DEF_CMP_OP_LABEL(DLT, Float64, <);

        DEF_CMP_OP_LABEL(IGT, Int32, >);
        DEF_CMP_OP_LABEL(LGT, Int64, >);
        DEF_CMP_OP_LABEL(FGT, Float32, >);
        DEF_CMP_OP_LABEL(DGT, Float64, >);

        DEF_CMP_OP_LABEL(IEQ, Int32, ==);
        DEF_CMP_OP_LABEL(LEQ, Int64, ==);
        DEF_CMP_OP_LABEL(FEQ, Float32, ==);
        DEF_CMP_OP_LABEL(DEQ, Float64, ==);

        DEF_CMP_OP_LABEL(INE, Int32, !=);
        DEF_CMP_OP_LABEL(LNE, Int64, !=);
        DEF_CMP_OP_LABEL(FNE, Float32, !=);
        DEF_CMP_OP_LABEL(DNE, Float64, !=);

        DEF_CMP_OP_LABEL(ILE, Int32, <=);
        DEF_CMP_OP_LABEL(LLE, Int64, <=);
        DEF_CMP_OP_LABEL(FLE, Float32, <=);
        DEF_CMP_OP_LABEL(DLE, Float64, <=);

        DEF_CMP_OP_LABEL(IGE, Int32, >=);
        DEF_CMP_OP_LABEL(LGE, Int64, >=);
        DEF_CMP_OP_LABEL(FGE, Float32, >=);
        DEF_CMP_OP_LABEL(DGE, Float64, >=);
    } catch (const camel::execute::PropagatedFault &passed) {
        size_t nodeEnd       = 0;
        const auto faultNode = faultNodeAtPc(currFrame, pc, nodeEnd, hostImage_);
        if (faultNode == camel::runtime::kInvalidNodeRef || currFrame == nullptr) {
            throw;
        }
        camel::execute::recordFrameFault(*currFrame, passed.fault, passed.site, faultNode);
        pc = nodeEnd;
        bc = &base[pc];
        continue;
    } catch (const RuntimeFault &fault) {
        if (!camel::core::error::isIsolatableFault(fault.diag())) {
            throw;
        }
        size_t nodeEnd       = 0;
        const auto faultNode = faultNodeAtPc(currFrame, pc, nodeEnd, hostImage_);
        if (faultNode == camel::runtime::kInvalidNodeRef || currFrame == nullptr) {
            throw;
        }
        OBSERVE_RUNTIME_FAULT(fault);
        auto site = camel::execute::makeNodeFaultSite(
            context_.get(),
            currFrame->runtimeGraph(),
            faultNode,
            stackDepth_ + nestedCalls_);
        camel::execute::recordFrameFault(*currFrame, fault, site, faultNode);
        pc = nodeEnd;
        bc = &base[pc];
        continue;
    }
        }
    } catch (const camel::execute::PropagatedFault &) {
        // A fault a nested activation passed out of this interpreter: let every chain this
        // activation offered finish while its frames still exist, release what this run held,
        // and let the caller's call node take it.
        fastVmUnwindChains();
        Frame *const start = unwindStart();
        if (!framePool_.owns(rootActiveFrame)) {
            // A root a store keeps is not in the pool: the loops it has open and the values it
            // holds give back here, once; the store lets the frame go later and finds nothing left.
            camel::execute::giveBackStoredRoot(*rootActiveFrame, parallelChains);
        }
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, start, parallelChains);
#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__) && defined(_WIN32)
        s_jit_save_depth = jitSaveBase;
#endif
        nestedCalls_ = nestedCallsBase;
        stackDepth_  = stackDepthBase;
        framePool_.releaseFrom(start);
        throw;
    } catch (const RuntimeFault &fault) {
        fastVmUnwindChains();
        Frame *const start = unwindStart();
        if (!framePool_.owns(rootActiveFrame)) {
            camel::execute::giveBackStoredRoot(*rootActiveFrame, parallelChains);
        }
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, start, parallelChains);
        OBSERVE_RUNTIME_FAULT(fault);
        activeWait_.reset();
#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__) && defined(_WIN32)
        s_jit_save_depth = jitSaveBase;
#endif
        Frame *siteFrame = currFrame ? currFrame : rootActiveFrame;
        // Frames go back in the order they were taken: the one that was executing, then the
        // frames this activation still has pushed above its root, and the root last. A lowered
        // loop's `next` frame is one of those pushed frames — no return has released it, and
        // the frame of the faulting call sits above it — so releasing the root first rewound
        // past it: silently in a Release build, as the pool's assertion in a Debug one
        // (4.1). `releaseFrom` takes every frame from the top down to the start; a borrowed root
        // is not the start (the start is the position above it), so it stays with its lender.
        nestedCalls_ = nestedCallsBase;
        stackDepth_  = stackDepthBase;
        framePool_.releaseFrom(start);
        // A limit of the run (or a defect that is not the program's own) is recorded and reported
        // once at this activation, and the activation leaves by its return: the handler of an open
        // call is not kept alive under the next one while the native stack unwinds. The call's
        // return (`FastVMSchedPass::call`) raises the marker again or, at the entry, throws the
        // report once.
        limitFault_.emplace(fault);
        limitStop_ = true;
        reportLimitFault(siteFrame, pc);
        return CallResult{NullSlot, nullptr};
    } catch (const camel::execute::LimitStop &) {
        fastVmUnwindChains();
        activeWait_.reset();
        Frame *const start = unwindStart();
        if (!framePool_.owns(rootActiveFrame)) {
            camel::execute::giveBackStoredRoot(*rootActiveFrame, parallelChains);
        }
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, start, parallelChains);
#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__) && defined(_WIN32)
        s_jit_save_depth = jitSaveBase;
#endif
        nestedCalls_ = nestedCallsBase;
        stackDepth_  = stackDepthBase;
        framePool_.releaseFrom(start);
        // A guard raised in this activation's loop is reported here, at the instruction it was
        // executing; a nested activation's stop was reported where it happened.
        reportLimitFault(currFrame ? currFrame : rootActiveFrame, pc);
        return CallResult{NullSlot, nullptr};
    } catch (Diagnostic &) {
        fastVmUnwindChains();
        activeWait_.reset();
        Frame *const start = unwindStart();
        if (!framePool_.owns(rootActiveFrame)) {
            camel::execute::giveBackStoredRoot(*rootActiveFrame, parallelChains);
        }
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, start, parallelChains);
#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__) && defined(_WIN32)
        s_jit_save_depth = jitSaveBase;
#endif
        nestedCalls_ = nestedCallsBase;
        stackDepth_  = stackDepthBase;
        framePool_.releaseFrom(start);
        throw;
    }
}

FastVMSchedPass::CallResult FastVMSchedPass::callBorrowed(size_t pc, Frame *rootFrame) {
    return callBorrowed(pc, rootFrame, nullptr, nullptr, false, false);
}

FastVMSchedPass::CallResult
FastVMSchedPass::callBorrowed(size_t pc, Frame *rootFrame, bool rootActivation) {
    return callBorrowed(pc, rootFrame, nullptr, nullptr, false, rootActivation);
}

FastVMSchedPass::CallResult FastVMSchedPass::callBorrowed(
    size_t pc, Frame *rootFrame, const camel::runtime::ExecLoop *producing) {
    return callBorrowed(pc, rootFrame, producing, nullptr, false, false);
}

FastVMSchedPass::CallResult FastVMSchedPass::callBorrowed(
    size_t pc, Frame *rootFrame, const camel::runtime::ExecLoop *producing, bool rootActivation) {
    return callBorrowed(pc, rootFrame, producing, nullptr, false, rootActivation);
}

FastVMSchedPass::CallResult FastVMSchedPass::callBorrowed(
    size_t pc, Frame *rootFrame, const camel::runtime::ExecLoop *producing,
    const HostedResume *resume, bool mayWait) {
    return callBorrowed(pc, rootFrame, producing, resume, mayWait, false);
}

// The observer's and the range's builds of this file (inspectvm.cpp, eachrangevm.cpp) compile the
// same loop under another name; a producer's activity and a region's consumption are one object
// whether either is installed or not, so they are defined once, here.
#if !defined(CAMEL_FVM_INSPECTED_LOOP) && !defined(CAMEL_FVM_EACH_RANGE_LOOP)
void FastVMSchedPass::runStreamWork(StreamWork work, void *context) {
    CurrentPassScope currentPassScope(this);
    RegionOpenerScope regionOpenerScope(&openRegionOnFastVm);
    work(context);
}

FastVMSchedPass::ProducerPull
FastVMSchedPass::pullProducer(Frame &frame, size_t pc, const camel::runtime::ExecLoop &producing) {
    producerDelivered_ = false;
    producerElement_   = {};
    producerResumePc_  = 0;
    callBorrowed(pc, &frame, &producing);
    if (limitStop_) [[unlikely]] {
        // The producing activation stopped at a limit and reported it: the stop leaves as its
        // caller's return, through the stream that pulled it, to the activation whose loop it is.
        throw camel::execute::LimitStop{};
    }
    if constexpr (camel::profile::kProfile) {
        ++streamProducerPulls_;
    }
    ProducerPull pull;
    pull.delivered = producerDelivered_;
    pull.element   = std::move(producerElement_);
    pull.resumePc  = producerResumePc_;
    return pull;
}

std::unique_ptr<camel::core::exec::StreamActivity>
FastVMSchedPass::openRegion(const ::Stream &recipe) {
    GUARD(recipe.isRegion(), "A region's consumption is opened from a region recipe.");
    const camel::runtime::Program *program = recipe.program();
    GUARD(program != nullptr, "A region recipe names the program its graph is read in.");
    auto *graph = const_cast<camel::runtime::GCGraph *>(program->graph(recipe.graphId()));
    GUARD(graph != nullptr, "A region recipe names a graph its program no longer holds.");
    const auto heldPlan                  = graph->execPlan();
    const camel::runtime::ExecPlan &plan = *heldPlan;
    GUARD(
        recipe.construct() < plan.loops.size(),
        "A region recipe names a construct its plan holds.");
    const camel::runtime::ExecLoop &construct = plan.loops[recipe.construct()];
    GUARD(
        construct.delivers,
        "A region recipe names a repetition that does not deliver its sequence as a stream.");
    // Where the construct's rounds start in this run's image: the recipe names the construct by its
    // place in the plan, and the image was compiled from that same plan, so the two cannot disagree
    // about which repetition they mean.
    const std::vector<LoopPc> *pcs = loopPcsOf(graph, program);
    GUARD(pcs != nullptr, "The image this run executes has no places for that graph's loops.");
    size_t roundStart = 0;
    for (const LoopPc &candidate : *pcs) {
        if (candidate.loopPosition == recipe.construct()) {
            roundStart = candidate.roundStartPc;
            break;
        }
    }
    GUARD(roundStart != 0, "A construct that delivers a stream has a place its rounds start at.");

    // The consumption's frames are its own: a producer that suspends between two pulls outlives the
    // frames opened after it, and the pool hands frames back last in, first out (frame.h,
    // `ActiveFrameStore`). The store is the collector's way to them, and the activity holds it.
    auto frames = std::make_unique<ActiveFrameStore>(true, &context_->frameActivities());
    frames->registerGcTracer();
    Frame *pooled = framePool_.acquire(graph->frameLayout());
    // What the run starts with, put back where the graph's constructs read it: the graph's
    // parameters first, then what the construct read from outside it, in the one place every back
    // end asks (`putRecipeCapturesBack`), which also refuses a recipe holding a different number of
    // values than these slots.
    camel::execute::putRecipeCapturesBack(plan, *graph, construct, recipe.captures(), *pooled);
    Frame *held = frames->adopt(pooled);
    framePool_.release(pooled);

    /// One consumption of a region recipe: the frame its rounds run in (held by `frames_`), the pc
    /// they are at, and the answer the last pull stopped with. A pull is one run of the
    /// interpreter from that pc, which stops again where the producer hands an element out or
    /// reaches its end.
    class InterpreterRegionActivity final : public camel::core::exec::StreamActivity {
      public:
        InterpreterRegionActivity(
            FastVMSchedPass *owner, camel::core::context::Context *context, Frame *frame, size_t pc,
            const camel::runtime::ExecLoop *loop, std::unique_ptr<ActiveFrameStore> frames)
            : owner_(owner), context_(context), frame_(frame), pc_(pc), loop_(loop),
              frames_(std::move(frames)) {}

        /// The producer's rounds run on the interpreter of the thread that pulls them: the
        /// consumer's own thread for a pull it drives, or the idle worker that took the segment's
        /// prefetch mark. `owner_` is only the fallback for a call made outside any pass scope.
        FastVMSchedPass *currentOwner() const {
            FastVMSchedPass *current = fastVmRunningPass();
            return current != nullptr ? current : owner_;
        }

        camel::core::exec::StreamAnswer resume() override {
            if (faulted_) {
                return camel::core::exec::StreamAnswer::End;
            }
            try {
                if (!started_) {
                    // The first pull starts the construct: `loopBegin` lays the repetition's state
                    // and the space its rounds iterate down in this frame, once, and later pulls
                    // go on from the round the last one stopped after.
                    camel::execute::loopBegin(*frame_, *loop_, camel::execute::planOf(*frame_));
                    started_ = true;
                }
                if (loop_->runWindow > 1) {
                    return resumeWindowed();
                }
                // A round that handed out a run yields that run's elements before the producer
                // pulls another round; the run lives in the round value the frame keeps until the
                // next round overwrites it.
                if (pending_.kind != camel::execute::detail::DeliveringRun::Kind::None) {
                    if (yieldPendingRun()) {
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    pending_ = {};
                }
                for (;;) {
                    pull_ = currentOwner()->pullProducer(*frame_, pc_, *loop_);
                    if (!pull_.delivered) {
                        // S6: a producer's fault ends its stream at the position it reached.
                        // Inside a boundary the stream answers Fault and the boundary turns it into
                        // the error element; outside one the located fault leaves to the report
                        // path rather than being read as a normal end.
                        if (frame_ != nullptr && camel::execute::frameHasFaults(*frame_)) {
                            const auto *faultGraph   = frame_->runtimeGraph();
                            const auto *faultProgram = currentOwner()->faultProgramFor(faultGraph);
                            if (faultGraph != nullptr && faultProgram != nullptr) {
                                if (const auto *selected =
                                        camel::execute::selectCanonicalFrameFault(
                                            *frame_,
                                            *faultProgram,
                                            *faultGraph);
                                    selected != nullptr) {
                                    if (faultIsolationDepth() != 0) {
                                        fault_ = camel::execute::describeFrameFault(
                                            *context_,
                                            *selected);
                                        faulted_ = true;
                                        return camel::core::exec::StreamAnswer::Fault;
                                    }
                                    throw camel::execute::reportFrameFault(*context_, *selected);
                                }
                            }
                        }
                        frames_->markNormalEnd();
                        return camel::core::exec::StreamAnswer::End;
                    }
                    pc_ = pull_.resumePc;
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
            } catch (const RuntimeFault &fault) {
                if (faultIsolationDepth() != 0 && isIsolatableFault(fault.diag())) {
                    auto site = makeGraphExecutionSite(
                        context_->sourceContext(),
                        frame_ != nullptr ? frame_->runtimeGraph() : nullptr,
                        0);
                    fault_   = reportRuntimeFault(*context_, fault, site);
                    faulted_ = true;
                    return camel::core::exec::StreamAnswer::Fault;
                }
                throw;
            } catch (const Diagnostic &fault) {
                if (faultIsolationDepth() != 0 && isIsolatedFault(fault)) {
                    fault_   = fault;
                    faulted_ = true;
                    return camel::core::exec::StreamAnswer::Fault;
                }
                throw;
            } catch (const camel::execute::PropagatedFault &passed) {
                // The producer's activation was not the root and ended with a fault it handed to
                // its caller. That caller is this pull: at a fault boundary the stream answers the
                // fault (S6) so the boundary turns it into the error element; outside one it is
                // reported here with the site the producer selected, instead of escaping the pass
                // as an unowned `PropagatedFault`.
                if (faultIsolationDepth() != 0 && isIsolatableFault(passed.fault.diag())) {
                    fault_   = reportRuntimeFault(*context_, passed.fault, passed.site);
                    faulted_ = true;
                    return camel::core::exec::StreamAnswer::Fault;
                }
                throw reportRuntimeFault(*context_, passed.fault, passed.site);
            }
        }
        bool done() const override { return faulted_ || (started_ && !pull_.delivered); }
        bool fault(Diagnostic &diagnosed) const override {
            if (!faulted_) {
                return false;
            }
            diagnosed = fault_;
            return true;
        }
        bool delivered(slot_t &element) const override {
            if (!started_ || !pull_.delivered) {
                return false;
            }
            element = pull_.element.take();
            return true;
        }
        bool endedWith(slot_t &value) const override {
            if (faulted_ || !done() || frame_ == nullptr || loop_ == nullptr) {
                return false;
            }
            return camel::execute::endedWithRepetition(
                *frame_,
                *loop_,
                camel::execute::planOf(*frame_),
                value);
        }

      private:
        /// One pull of an Arrived EACH over a counted space: each round's stream run is opened as
        /// the round ends, up to the window, and the live runs are read round-robin. A run that
        /// ends leaves the window and the next round's run takes its place.
        camel::core::exec::StreamAnswer resumeWindowed() {
            for (;;) {
                pull_.delivered = false;
                while (!exhausted_ && window_.active < camel::runtime::kEachRunWindow) {
                    const uint32_t slot = window_.freeSlot();
                    if (slot == UINT32_MAX) {
                        break;
                    }
                    pull_ = currentOwner()->pullProducer(*frame_, pc_, *loop_);
                    if (!pull_.delivered) {
                        exhausted_ = true;
                        break;
                    }
                    pc_                       = pull_.resumePc;
                    const uint32_t activation = loop_->runCursorSlot + slot;
                    const camel::execute::detail::DeliveringRun run =
                        camel::execute::detail::beginDeliveringRunAt(*frame_, *loop_, activation);
                    if (run.kind == camel::execute::detail::DeliveringRun::Kind::Stream) {
                        window_.open(slot, run);
                    }
                }
                pull_.delivered = false;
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
                        pull_.delivered = true;
                        pull_.element   = element;
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    window_.drop(slot);
                }
                if (exhausted_) {
                    frames_->markNormalEnd();
                    pull_.delivered = false;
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
            pull_.delivered = true;
            pull_.element   = element;
            noteDelivered();
            return true;
        }

        FastVMSchedPass *owner_;
        camel::core::context::Context *context_;
        Frame *frame_;
        size_t pc_;
        const camel::runtime::ExecLoop *loop_;
        /// The frames this consumption holds: kept alive and traced for as long as the activity is,
        /// so a producer that stopped between two pulls keeps what it computed.
        std::unique_ptr<ActiveFrameStore> frames_;
        bool started_ = false;
        /// The last pull is the activity's: `delivered` takes the element out of it, and a round's
        /// value a run takes the place of gives its reference back where the pull is replaced.
        mutable ProducerPull pull_{};
        camel::execute::detail::DeliveringRun pending_{};
        camel::execute::detail::EachRunWindow window_;
        bool exhausted_ = false;
        bool faulted_   = false;
        Diagnostic fault_;
    };

    if constexpr (camel::profile::kProfile) {
        ++streamRegionOpens_;
    }
    return std::make_unique<InterpreterRegionActivity>(
        this,
        context_.get(),
        held,
        roundStart,
        &construct,
        std::move(frames));
}
#endif
