// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "../backend/backend.h"
#include "../mir/mir.h"
#include "camel/core/context/frame.h"
#include "camel/core/rtdata.h"

#include <cstddef>
#include <exception>

class FastVMSchedPass;

namespace camel::jit {

struct JitContext {
    FastVMSchedPass *vm;
    const void *base; // Bytecode*
    // Written by compiled code when it leaves through its fault exit (x64::JitFaultKind and the
    // bytecode pc of the fault), read and cleared by the C++ code that called it.
    uint32_t faultKind = 0;
    uint32_t faultPc   = 0;
    // Set by the C++ caller before it enters compiled code: how many calls the code may still
    // nest before the interpreter's recursion limit is reached. Kept in r15 while it runs.
    // A fault exit taken for a nearly full machine stack stores what was left of it here.
    uint64_t depthBudget = 0;
    // Set by the C++ caller with the budget: the lowest stack pointer at which compiled code may
    // still make a native call on the calling thread (execute::nativeStackFloor; 0 where the
    // bounds of the stack are unknown or the guard is switched off, which no stack pointer is
    // below). Compiled code compares rsp with it before every native call.
    uint64_t stackLimit = 0;
    // Framed code (see x64::JitExitKind). Written by the code when it leaves to its driver:
    // why, and the pc of the bytecode it left at.
    uint32_t exitKind = 0;
    uint32_t exitPc   = 0;
    // Set by the driver before it enters framed code: null to start at the entry of the graph,
    // or the address behind the exit the activation stopped at. The code writes that address
    // here when it leaves.
    uint64_t resumeAddr = 0;
    // The JIT's inline count rows add to this counter. A profile build points it at the running
    // thread's `jitInlineRc`; a Release build leaves it null and emits no access to it.
    uint64_t *inlineRcCounter = nullptr;
    // The address of the frame pool's top (`ctx::FramePool::topAddr`) of the thread that runs this
    // code: the pool the code's frames are taken from. The driver sets it for the run it enters,
    // and the entry wrapper reads it here, so code compiled once runs on whichever thread enters
    // it. Kept in rbx while the code runs.
    void *poolTop = nullptr;
    // The exception a helper caught (faultKind == PendingException), for the driver to throw.
    std::exception_ptr pending;
};
static_assert(offsetof(JitContext, inlineRcCounter) == x64::kJitCtxInlineRcCounterOffset);
static_assert(offsetof(JitContext, resumeAddr) == x64::kJitCtxResumeAddrOffset);
static_assert(offsetof(JitContext, exitPc) == x64::kJitCtxExitPcOffset);
static_assert(offsetof(JitContext, exitKind) == x64::kJitCtxExitKindOffset);
static_assert(offsetof(JitContext, stackLimit) == x64::kJitCtxStackLimitOffset);
static_assert(offsetof(JitContext, depthBudget) == x64::kJitCtxDepthBudgetOffset);
static_assert(offsetof(JitContext, faultKind) == x64::kJitCtxFaultKindOffset);
static_assert(offsetof(JitContext, faultPc) == x64::kJitCtxFaultPcOffset);
static_assert(offsetof(JitContext, poolTop) == x64::kJitCtxPoolTopOffset);

} // namespace camel::jit

// Helpers framed code calls (MirOp::CallHelper). `slots` is the slot base of the activation's
// pool frame, slots[0] its Frame*. None of them throws: an exception is stored in
// JitContext::pending with faultKind = PendingException, and the code that called leaves through
// its fault exit. None of them calls a Camel function (those bytecodes are left to the driver).
// One of them reaches a safepoint: jitHelperLoopEnd, at the round boundary, where the loop's
// rounds are interruptible as they are under the interpreter.
// An operator that reaches a safepoint itself does so with the framed code that called
// jitHelperOper on the machine stack. That is allowed: the code holds nothing the collector
// would have to see or update (everything is in its pool frame, and it reads the frame again
// after the call). The collector's rule "no safepoint under compiled code" is a rule about
// frameless code, and the count that enforces it (mm::detail::nativeCodeDepth) is taken around
// the entry into frameless code only. The loop
// event at a round boundary (jitHelperLoopEnd) polls the same safepoint with the same argument.
// OPER: calls the operator, stores and returns its result.
extern "C" slot_t jitHelperOper(slot_t *slots, void *ctx, size_t pc);
// The same call with the position's count rows left to the compiled code. The result is stored
// either way: the code that calls this helper runs the rows after the store, and a row whose
// value is the produced one reads it from its slot. The plain helper above runs the rows itself;
// the two are the fallback and the inline path of the same position.
extern "C" slot_t jitHelperOperInline(slot_t *slots, void *ctx, size_t pc);
// The two element operators a round of a loop runs most -- the read of an array's position
// (`:op/idx_arr`) and the write that updates it in place (`:op/set_index`, in the form the plan gave
// the node) -- without the operator call: a position of a rank-one array of scalars or references
// that is in range is read or written on the frame, and anything else (another rank, a view, a
// position out of range, a write that must copy) is the operator's own, through jitHelperOper, which
// also reports a fault. Neither allocates on its fast path.
extern "C" slot_t jitHelperIndexRead(slot_t *slots, void *ctx, size_t pc);
extern "C" slot_t jitHelperIndexWrite(slot_t *slots, void *ctx, size_t pc);
// The same two element helpers with the position's count rows left to the compiled code; their
// result is already in the frame slot when they return.
extern "C" slot_t jitHelperIndexReadInline(slot_t *slots, void *ctx, size_t pc);
extern "C" slot_t jitHelperIndexWriteInline(slot_t *slots, void *ctx, size_t pc);
// Scalar operators whose whole work is one machine operation on one operand: the helper reads the
// operand from the frame, writes the result there and returns it, with no operator call and nothing
// that can fault, allocate or poll. `ltod` widens an int to a float; `sqrt_d` is the square root.
// The call of a FUNC whose callee has frameless machine code, made without leaving the code: 1 when
// the call was made and its result is in the frame, 0 when the driver has to make it.
extern "C" slot_t jitHelperDirectCall(slot_t *slots, void *ctx, size_t pc);
// The self tail call of framed code, run in the activation it replaces: the tail position's count
// rows, the new arguments and the callee's incoming rows, as the interpreters do when they replace
// the activation. The code then jumps to the entry with the same frame.
extern "C" slot_t jitHelperTailSelf(slot_t *slots, void *ctx, size_t pc);
extern "C" slot_t jitHelperIntToFloat(slot_t *slots, void *ctx, size_t pc);
extern "C" slot_t jitHelperSqrt(slot_t *slots, void *ctx, size_t pc);
// CAST, COPY, ACCS, CONSTRUCT, and a JOIN of more than two arms: runs the bytecode on the frame.
extern "C" slot_t jitHelperBytecode(slot_t *slots, void *ctx, size_t pc);
// PICK with case values (match): the index of the arm taken, also stored in the result slot.
extern "C" slot_t jitHelperBranchArm(slot_t *slots, void *ctx, size_t pc);
// The events of a loop of regions (camel/execute/loop_frame.h), on the frame of the activation
// exactly as the interpreters run them: LBEG starts a loop (its first state), LTST returns 1 when
// the round's condition stops the loop (or the iterable is exhausted) and otherwise binds the
// ports of the body; at an LTST marked with BytecodeHeader::kLoopFilter, jitHelperLoopFilter
// returns 1 when the filter refuses the round and the body does not run; LEND returns 1 when
// another round follows (taking the body's result as the state and polled at the round
// safepoint). A loop's rounds stay interruptible at the safepoint FastVM has: LEND polls it, as
// the interpreter does.
extern "C" slot_t jitHelperLoopBegin(slot_t *slots, void *ctx, size_t pc);
// LBEG of a loop that delivers its rounds as a stream: writes the recipe of the rounds into the
// loop's slot, as the interpreter's LBEG does, and the compiled code jumps past the loop's End.
// The rounds themselves run only when a consumer pulls them, in the consumer's activity.
extern "C" slot_t jitHelperDeliverLoop(slot_t *slots, void *ctx, size_t pc);
extern "C" slot_t jitHelperLoopTest(slot_t *slots, void *ctx, size_t pc);
extern "C" slot_t jitHelperLoopFilter(slot_t *slots, void *ctx, size_t pc);
extern "C" slot_t jitHelperLoopEnd(slot_t *slots, void *ctx, size_t pc);
// JOINCHAIN: waits for the chain its FORK offered on this activation's frame. 1 when the
// thread runs the chain itself (or no host installed a chain hook), so the code continues
// behind the instruction; 0 when another thread took the chain, so the code goes to the
// instruction's target. A fault raised while waiting is caught and left for the driver.
extern "C" slot_t jitHelperChainJoin(slot_t *slots, void *ctx, size_t pc);

#if (defined(__x86_64__) || defined(_M_X64)) && defined(__clang__) && defined(_WIN32)
/** Win64 asm trampoline: call fn(slots,ctx), store result, jmp to return_addr (avoids Release
 * shadow reuse). */
extern "C" void jit_call_trampoline(
    slot_t (*fn)(slot_t *slots, void *ctx), slot_t *slots, void *ctx, slot_t *result_out,
    void *return_addr);
#endif
