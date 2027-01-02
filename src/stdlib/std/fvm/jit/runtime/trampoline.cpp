// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Helpers framed code calls (trampoline.h). Each does for one bytecode what the interpreter's
 * dispatch does (gotovm.cpp) on the pool frame of the activation; the work an instruction shares
 * with the dispatch is written once, in fvm/bytecode_semantics.h.
 */

#if ENABLE_FASTVM_JIT

#include "trampoline.h"

#include "../../bytecode_semantics.h"

#include "camel/core/context/context.h"
#include "camel/core/context/frame.h"
#include "camel/core/rtdata.h"
#include "camel/runtime/formal_slot.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

using namespace camel::core::context;

#include "../../bytecode.h"
#include "../../fastvm.h"
#include "../../runtime_support.h"
#include "camel/core/context/frame.h"
#include "camel/core/effect_trace.h"
#include "camel/core/error/runtime.h"
#include "camel/core/global_config.h"
#include "camel/core/mm.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/fill.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/execute/executor.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/operator_call.h"
#include "camel/runtime/formal_slot.h"
#include "camel/utils/int_div.h"
#include "camel/utils/log.h"
#include "camel/utils/type.h"
#include "jit_debug_trace.h"

#include <iomanip>
#include <sstream>
#include <stdexcept>

using namespace camel::core::error;
using namespace camel::core::rtdata;
using namespace camel::core::type;
using namespace camel::jit;

extern "C" {

namespace {

constexpr size_t kInlineTailArgCount = 8;

class TailArgStorage {
  public:
    explicit TailArgStorage(size_t count)
        : data_(count <= kInlineTailArgCount ? inline_.data() : heap_.data()) {
        if (count > kInlineTailArgCount) {
            heap_.resize(count);
            data_ = heap_.data();
        }
    }

    slot_t *data() { return data_; }

  private:
    std::array<slot_t, kInlineTailArgCount> inline_{};
    std::vector<slot_t> heap_;
    slot_t *data_ = nullptr;
};

} // namespace

// Comment normalized during runtime-graph refactor.
// Comment normalized during runtime-graph refactor.
extern "C" void jitDebugTraceBody(const void *ctx) {
    if (!ctx)
        return;
    const auto *c = static_cast<const JitDebugContext *>(ctx);
    std::ostringstream os;
    os << "trace pc=" << static_cast<uint32_t>(c->pc) << "\n";
    os << std::hex;
    const auto one = [&os](const char *name, uint64_t val) {
        os << "  " << std::setfill(' ') << std::setw(4) << std::left << name << " "
           << std::setfill('0') << std::right << "0x" << std::setw(16) << val;
    };
    one("rax", c->rax);
    os << "    ";
    one("r8", c->r8);
    os << "\n";
    one("rcx", c->rcx);
    os << "    ";
    one("r9", c->r9);
    os << "\n";
    one("rdx", c->rdx);
    os << "    ";
    one("r10", c->r10);
    os << "\n";
    one("rbx", c->rbx);
    os << "    ";
    one("r11", c->r11);
    os << "\n";
    one("rbp", c->rbp);
    os << "    ";
    one("r12", c->r12);
    os << "\n";
    one("rsi", c->rsi);
    os << "    ";
    one("r13", c->r13);
    os << "\n";
    one("rdi", c->rdi);
    os << "    ";
    one("r14", c->r14);
    os << "\n";
    one("r15", c->r15);
    os << "\n";
    const auto *slots    = reinterpret_cast<const slot_t *>(c->rdi);
    const auto *framePtr = reinterpret_cast<const Frame *>(slots[0]);
    if (framePtr) {
        framePtr->printSlotsTo(os);
    }
#ifdef NDEBUG
    std::cerr << os.str() << std::flush;
#else
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S("JIT.Debug", "{}", os.str()));
#endif
}

// Comment normalized during runtime-graph refactor.
// rdx/r8-r11
void jitDebugTraceWrapper(const void *ctx) {
    if (!ctx)
        return;
    static thread_local JitDebugContext buf;
    std::memcpy(&buf, ctx, sizeof(JitDebugContext));
    jitDebugTrace(&buf);
}

// Comment normalized during runtime-graph refactor.
extern "C" void jitDebugTraceNoOp(const void *ctx) { jitDebugTraceWrapper(ctx); }

#if defined(__GNUC__) || defined(__clang__)
// Comment normalized during runtime-graph refactor.
// Comment normalized during runtime-graph refactor.
__attribute__((naked)) void jitDebugTrace(const void *ctx) {
    __asm__ volatile("mov %%rdx, 0x60(%%rcx)\n"
                     "mov %%r8, 0x38(%%rcx)\n"
                     "mov %%r9, 0x30(%%rcx)\n"
                     "mov %%r10, 0x28(%%rcx)\n"
                     "mov %%r11, 0x20(%%rcx)\n"
                     "mov %%rbx, 0x58(%%rcx)\n"
                     "mov %%rbp, 0x50(%%rcx)\n"
                     "mov %%rsi, 0x48(%%rcx)\n"
                     "mov %%rdi, 0x40(%%rcx)\n"
                     "mov %%r12, 0x18(%%rcx)\n"
                     "mov %%r13, 0x10(%%rcx)\n"
                     "mov %%r14, 0x08(%%rcx)\n"
                     "mov %%r15, 0x00(%%rcx)\n"
                     "jmp jitDebugTraceBody\n" ::
                         : "memory");
}
#else
// Comment normalized during runtime-graph refactor.
void jitDebugTrace(const void *ctx) { jitDebugTraceBody(ctx); }
#endif

// ---------------------------------------------------------------------------------------------
// Helpers of framed code (trampoline.h). Each does for one bytecode what the interpreter does
// (gotovm.cpp), on the pool frame of the activation.

extern "C++" {
namespace {

// An exception must not leave a helper: the frame above it is compiled code, which has no
// unwind information. It is kept for the driver, and the compiled code, which checks faultKind
// after every helper call, leaves through its fault exit. `pc` is the helper's bytecode: the
// fault is taken at the node of that bytecode, so the record carries the instruction that ran.
template <typename Body> inline slot_t runJitHelper(void *ctx, size_t pc, Body &&body) noexcept {
    try {
        return body();
    } catch (...) {
        auto *jc      = static_cast<JitContext *>(ctx);
        jc->pending   = std::current_exception();
        jc->faultKind = static_cast<uint32_t>(x64::JitFaultKind::PendingException);
        jc->faultPc   = static_cast<uint32_t>(pc);
        return NullSlot;
    }
}

inline void syncHelperOrigin(FastVMSchedPass *vm, const Frame *frame, size_t pc) {
    if (InternalGlobalConfig::IsInspectionMode()) [[unlikely]] {
        if (auto sourceContext = vm->context().sourceContext();
            sourceContext != nullptr && frame != nullptr && frame->runtimeGraph() != nullptr) {
            sourceContext->setCurrentRuntimeOrigin(
                sourceContext->debugMap().pcOrigin(frame->runtimeGraph()->id(), pc));
        }
    }
}

} // namespace
} // extern "C++"

static slot_t jitHelperOperImpl(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        auto *vm     = jc->vm;
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        syncHelperOrigin(vm, frame, pc);
        if (camel::core::effect_trace::enabled()) [[unlikely]] {
            if (auto sourceContext = vm->context().sourceContext();
                sourceContext != nullptr && frame->runtimeGraph() != nullptr) {
                camel::core::effect_trace::setSite(
                    sourceContext->debugMap().pcOrigin(frame->runtimeGraph()->id(), pc));
            }
        }
        // A fault of the operator is the fault of the bytecode it ran at: it leaves the helper for
        // the driver (runJitHelper), which records it at that bytecode's node and runs the
        // activation's remaining bytecodes on, as the interpreter does for such a fault.
        slot_t result;
        try {
            result = vm->invokeNativeOperator(bc, *frame, pc, false);
        } catch (const camel::core::mm::MemoryExhausted &e) {
            // The exception is stored by runJitHelper and rethrown by the JIT; it carries the
            // place the program asked for the memory.
            throw e.during(
                std::string(),
                vm->context().sourceContext() && frame->runtimeGraph() != nullptr
                    ? vm->context().sourceContext()->debugMap().pcOrigin(
                          frame->runtimeGraph()->id(),
                          pc)
                    : camel::source::kInvalidOriginId);
        }
        const auto &plan = camel::execute::planOf(*frame);
        const auto site  = vm->rowSiteAtPc(*frame, pc);
        if (!camel::execute::positionReleasesProducedValue(plan, site.position, frame)) {
            frame->set(bc.result, result);
        }
        return result;
    });
}

slot_t jitHelperOper(slot_t *slots, void *ctx, size_t pc) {
    return jitHelperOperImpl(slots, ctx, pc);
}

static slot_t jitHelperIndexReadImpl(slot_t *slots, void *ctx, size_t pc) {
    auto *jc           = static_cast<JitContext *>(ctx);
    const Bytecode &bc = static_cast<const Bytecode *>(jc->base)[pc];
    Frame *frame       = reinterpret_cast<Frame *>(slots[0]);
    const data_arr_t n = bc.nargs();
    if (n.size() == 2) {
        const auto *array = frame->get<Array *>(n[0]);
        const Int64 raw   = frame->get<Int64>(n[1]);
        if (array != nullptr && array->rank() == 1 && raw >= 0 && raw < array->dim(0) &&
            !array->isAggregateElement()) {
            const slot_t value = array->getSlot(static_cast<uint64_t>(raw));
            const auto site    = jc->vm->rowSiteAtPc(*frame, pc);
            // The element an array holds is read for this answer: a counted element is retained for
            // the value the read makes its own, as the operator does, and the give-back belongs
            // where the answer is last read.
            camel::fvm::detail::retainForFrame(*frame, value);
            frame->set(bc.result, value);
            (void)camel::execute::runNode(site, [&] { return value; }, false);
            return value;
        }
    }
    return jitHelperOperImpl(slots, ctx, pc);
}

slot_t jitHelperIndexRead(slot_t *slots, void *ctx, size_t pc) {
    return jitHelperIndexReadImpl(slots, ctx, pc);
}

static slot_t jitHelperIndexWriteImpl(slot_t *slots, void *ctx, size_t pc) {
    auto *jc           = static_cast<JitContext *>(ctx);
    const Bytecode &bc = static_cast<const Bytecode *>(jc->base)[pc];
    Frame *frame       = reinterpret_cast<Frame *>(slots[0]);
    const data_arr_t n = bc.nargs();
    // Only the in-place form writes without allocating, and the node says which form it runs by the
    // operator the plan gave it (BytecodeExtra::func): the copying form is the operator's.
    static const operator_t inPlace = [&]() -> operator_t {
        const auto found = jc->vm->context().execMgr().find(std::string(camel::core::uri::SetIndexInPlace));
        return found ? *found : nullptr;
    }();
    if (n.size() == 3 && inPlace != nullptr && bc.extra()->func == inPlace) {
        auto *array = frame->get<Array *>(n[0]);
        const Int64 raw = frame->get<Int64>(n[1]);
        if (array != nullptr && array->rank() <= 1 && raw >= 0 &&
            static_cast<size_t>(raw) < array->size() && !array->isAggregateElement() &&
            array->writableInPlace()) {
            const auto *arrayType = frame->typeAt<ArrayType>(n[0]);
            array->setSlot(static_cast<size_t>(raw), frame->get<slot_t>(n[2]), arrayType);
            const slot_t result = rtdata::toSlot(array);
            const auto site     = jc->vm->rowSiteAtPc(*frame, pc);
            frame->set(bc.result, result);
            // The in-place form answers the array it was given; its rows run at the write's
            // position like the operator's, so the result's and the operand's counts agree.
            (void)camel::execute::runNode(site, [&] { return result; }, false);
            return result;
        }
    }
    return jitHelperOperImpl(slots, ctx, pc);
}

slot_t jitHelperIndexWrite(slot_t *slots, void *ctx, size_t pc) {
    return jitHelperIndexWriteImpl(slots, ctx, pc);
}

slot_t jitHelperDirectCall(slot_t *slots, void *ctx, size_t pc) {
    auto *jc     = static_cast<JitContext *>(ctx);
    Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
    Frame *frame = reinterpret_cast<Frame *>(slots[0]);
    return jc->vm->tryDirectFramelessCall(bc, frame, ctx) ? slot_t{1} : slot_t{0};
}

slot_t jitHelperTailSelf(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        auto *vm     = jc->vm;
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        syncHelperOrigin(vm, frame, pc);
        std::vector<slot_t> values;
        vm->captureCallArgValues(frame, bc.directCallSrcArgs(), values);
        // The target frame is this one filled again: its counted formals take their references
        // before the release gives this frame's slots back, so the count of a value the call
        // passes never passes through zero (camel/execute/operator_call.h, holdIncomingFormals).
        if (frame->holdsCounts()) {
            camel::execute::holdIncomingFormals(
                camel::execute::planOf(*frame),
                bc.directCallDstSlots(),
                values);
        }
        if (bc.result != 0) {
            frame->set(bc.result, NullSlot);
        }
        frame->releaseHeldCounts();
        vm->populateDirectCallFrameFromValues(
            frame,
            bc.directCallDstSlots(),
            bc.directCallArgTypes(),
            values);
        return NullSlot;
    });
}

slot_t jitHelperIntToFloat(slot_t *slots, void *ctx, size_t pc) {
    const Bytecode &bc = static_cast<const Bytecode *>(static_cast<JitContext *>(ctx)->base)[pc];
    Frame *frame       = reinterpret_cast<Frame *>(slots[0]);
    const slot_t value =
        rtdata::toSlot(static_cast<Float64>(frame->get<Int64>(bc.nargs()[0])));
    frame->set(bc.result, value);
    return value;
}

slot_t jitHelperSqrt(slot_t *slots, void *ctx, size_t pc) {
    const Bytecode &bc = static_cast<const Bytecode *>(static_cast<JitContext *>(ctx)->base)[pc];
    Frame *frame       = reinterpret_cast<Frame *>(slots[0]);
    const slot_t value = rtdata::toSlot(std::sqrt(frame->get<Float64>(bc.nargs()[0])));
    frame->set(bc.result, value);
    return value;
}

slot_t jitHelperBytecode(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        auto *vm     = jc->vm;
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        syncHelperOrigin(vm, frame, pc);
        // The operands a node reads are full when it runs (`refuseEmptyInputs`,
        // camel/execute/slot_presence.h): the helpers that read their operands before the rows
        // run ask the question first, as the interpreter's specialization of them does.
        const auto requireInputs = [&]() {
            const auto site = vm->rowSiteAtPc(*frame, pc);
            camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);
        };
        slot_t result = NullSlot;
        switch (bc.opcode) {
        case OpCode::CAST: {
            requireInputs();
            result = camel::fvm::castOf(*frame, bc);
            break;
        }
        case OpCode::COPY: {
            requireInputs();
            result = camel::fvm::copyOf(*frame, bc);
            break;
        }
        case OpCode::LEN: {
            requireInputs();
            result = camel::fvm::lenOf(*frame, bc, "JIT helper");
            break;
        }
        case OpCode::ACCS: {
            requireInputs();
            result = camel::fvm::accsOf(*frame, bc, "JIT helper");
            break;
        }
        case OpCode::CONSTRUCT: {
            requireInputs();
            result = camel::fvm::constructOf(*frame, bc);
            break;
        }
        case OpCode::JOIN: {
            // Reached for a JOIN of more than two arms, and for one whose position has rows; a
            // void JOIN yields null.
            if (bc.extra()->pType != Type::Void()) {
                const auto arm = static_cast<size_t>(frame->get<int32_t>(bc.nargs()[0]));
                GUARD(arm < bc.withCnt(), "JOIN arm index out of range in JIT helper.");
                result = frame->get<slot_t>(bc.wargs()[arm]);
            }
            break;
        }
        case OpCode::IMOD:
        case OpCode::LMOD: {
            // The remainder of the language: x % -1 is 0, and a zero divisor is a fault
            // (camel/utils/int_div.h, the same as the interpreters' IMOD / LMOD).
            if (bc.opcode == OpCode::IMOD) {
                const Int32 rhs = frame->get<Int32>(bc.fastop[1]);
                if (rhs == 0) {
                    throwRuntimeFault(RuntimeDiag::DivisionByZero);
                }
                result = toSlot(camel::utils::remainder(frame->get<Int32>(bc.fastop[0]), rhs));
            } else {
                const Int64 rhs = frame->get<Int64>(bc.fastop[1]);
                if (rhs == 0) {
                    throwRuntimeFault(RuntimeDiag::DivisionByZero);
                }
                result = toSlot(camel::utils::remainder(frame->get<Int64>(bc.fastop[0]), rhs));
            }
            break;
        }
        default:
            throw std::runtime_error(
                "Unsupported opcode in jitHelperBytecode.: the dispatch reached a case no "
                "handler covers");
        }
        // A JOIN's rows are the chosen arm's at the merge, and the arm is the one the JOIN has
        // just read from the choice slot.
        const int32_t joinArm = bc.opcode == OpCode::JOIN ? frame->get<int32_t>(bc.nargs()[0]) : -1;
        const camel::execute::OperatorCallSite rowSite = jc->vm->rowSiteAtPc(*frame, pc, joinArm);
        // A branch value the plan installs at the merge with its own rows (a counted value) is
        // handed to the merge's slot by that install: the helper leaves the slot empty and the
        // rows move the arm's reference in. A plain value has no install row, and the helper
        // writes its word here.
        if (bc.result != 0 &&
            !(bc.opcode == OpCode::JOIN &&
              camel::execute::positionInstallsProducedValue(rowSite.plan, rowSite.position))) {
            frame->set(bc.result, result);
        }
        // The rows the plan has at this instruction's position, in the place the node ran
        // (camel/execute/operator_call.h, `runNode`). The interpreter applies them at CONSTRUCT
        // and ACCS (`gotovm.cpp`); the JIT runs the same instructions through this helper, so it
        // asks the same question here -- every operator's answer is owned and the plan's rows live
        // at the position that made it.
        (void)camel::execute::runNode(rowSite, [&] { return result; }, false);
        return result;
    });
}

slot_t jitHelperBranchArm(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc         = static_cast<JitContext *>(ctx);
        Bytecode &bc     = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame     = reinterpret_cast<Frame *>(slots[0]);
        const size_t arm = camel::passes::sched::fastvm::selectBranchArm(bc, frame, false);
        frame->set(bc.result, fromSlot<Int32>(arm));
        // The head's rows: the selector's use and the arm's share of the head, as the interpreter
        // runs them at PICK. The selected arm's own rows at the head run on the entry jump the
        // compiled code takes next.
        (void)camel::execute::runNode(
            jc->vm->rowSiteAtPc(*frame, pc),
            [&] { return NullSlot; },
            false);
        return static_cast<slot_t>(arm);
    });
}

// The rows a node instruction carries that the compiled code did not run with the instruction:
// the rows of its position on the frame, in the place the node ran (an operator the helper called
// has already stored its result in the instruction's slot).
slot_t jitHelperNodeRows(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        slot_t value = NullSlot;
        if (bc.result != 0) {
            value = frame->get<slot_t>(bc.result);
        }
        (void)
            camel::execute::runNode(jc->vm->rowSiteAtPc(*frame, pc), [&] { return value; }, false);
        return NullSlot;
    });
}

// The rows a jump carries: the arm's rows at the branch head, run where the jump enters the arm.
slot_t jitHelperJumpRows(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc         = static_cast<JitContext *>(ctx);
        Frame *frame     = reinterpret_cast<Frame *>(slots[0]);
        const auto &plan = camel::execute::planOf(*frame);
        for (const RowSite &site : jc->vm->rowSitesAtPc(pc)) {
            if (site.mode == kRowSiteScoped) {
                camel::runtime::applySlotRowsScopedAtPosition(
                    plan,
                    frame,
                    site.position,
                    site.scope);
            }
        }
        return NullSlot;
    });
}

// The events of a loop of regions. The rules of a round are the interpreter's own
// (camel/execute/loop_frame.h), so the compiled code runs exactly what gotovm.cpp
// runs at the same bytecode: the state, the ports and the round counter live in the frame.
slot_t jitHelperLoopBegin(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        GUARD(bc.extra()->loop != nullptr, "A loop bytecode has no ExecLoop.");
        // The pass's region opener is installed for the activation that entered the compiled code
        // (`invokeJitEntry`, `callBorrowed`), so a stream consumption here opens the producer in
        // this back end's own activity, as the interpreter's loop events do.
        camel::execute::loopBegin(*frame, *bc.extra()->loop, camel::execute::planOf(*frame));
        return NullSlot;
    });
}

slot_t jitHelperDeliverLoop(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        GUARD(bc.extra()->loop != nullptr, "A loop bytecode has no ExecLoop.");
        GUARD(
            bc.extra()->loop->delivers,
            "The runtime helper that writes a loop's recipe was asked for a loop that collects its "
            "rounds.");
        jc->vm->writeDeliveringLoopRecipe(*frame, *bc.extra()->loop);
        return NullSlot;
    });
}

slot_t jitHelperLoopTest(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        GUARD(bc.extra()->loop != nullptr, "A loop bytecode has no ExecLoop.");
        return camel::execute::loopTest(*frame, *bc.extra()->loop, camel::execute::planOf(*frame))
                   ? slot_t{1}
                   : slot_t{0};
    });
}

slot_t jitHelperLoopFilter(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        GUARD(bc.extra()->loop != nullptr, "A loop bytecode has no ExecLoop.");
        return camel::execute::loopFilter(*frame, *bc.extra()->loop, camel::execute::planOf(*frame))
                   ? slot_t{1}
                   : slot_t{0};
    });
}

slot_t jitHelperLoopEnd(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc     = static_cast<JitContext *>(ctx);
        Bytecode &bc = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame = reinterpret_cast<Frame *>(slots[0]);
        GUARD(bc.extra()->loop != nullptr, "A loop bytecode has no ExecLoop.");
        // The round safepoint of FastVM (gotovm.cpp): a collection may run here,
        // and a loop that collects reports a memory limit at the loop (loop_frame.h).
        const bool more = camel::execute::loopEnd(
            *frame,
            *bc.extra()->loop,
            camel::execute::loopRoundSafepoint([&] { fastVmCallBoundarySafepoint(); }),
            camel::execute::planOf(*frame),
            false,
            true);
        return more ? slot_t{1} : slot_t{0};
    });
}

slot_t jitHelperChainJoin(slot_t *slots, void *ctx, size_t pc) {
    return runJitHelper(ctx, pc, [&]() -> slot_t {
        auto *jc                    = static_cast<JitContext *>(ctx);
        Bytecode &bc                = static_cast<Bytecode *>(const_cast<void *>(jc->base))[pc];
        Frame *frame                = reinterpret_cast<Frame *>(slots[0]);
        const FastVmChainHook &hook = fastVmChainHook();
        const uint32_t joinedChain =
            bc.result > 0 ? static_cast<uint32_t>(bc.result - 1) : UINT32_MAX;
        // No hook: the chains run in the plan's order and this join has nothing to wait for.
        // A false answer means another thread took the chain; the join's target is where the
        // activation continues. The JIT keeps its own fault dispatch, so it asks for no
        // handback of a fault the taken chain recorded.
        if (hook.join != nullptr && !hook.join(hook.host, frame, joinedChain, nullptr)) {
            return slot_t{0};
        }
        return slot_t{1};
    });
}

} // extern "C"

#endif // ENABLE_FASTVM_JIT
