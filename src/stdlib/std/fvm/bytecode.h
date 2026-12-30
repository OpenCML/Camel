// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <span>
#include <stdexcept>

#include "camel/core/operator.h"
#include "camel/core/type/base.h"
#include "camel/graph/node_kind.h"
#include "camel/utils/assert.h"

#include <vector>

namespace type = camel::core::type;

namespace camel::runtime {
class GCGraph;
struct ExecLoop;
} // namespace camel::runtime

// Densely packed bytecode instruction set.
// Used to speed up switch dispatch and reduce CPU branch misprediction.
enum class OpCode : uint8_t {
    // Fixed-arity instructions
    RETN,
    CAST, // Use fastop[0] as the slot index to cast; extra stores the target type.
    COPY, // Use fastop[0] as the source index to copy.
    ACCS, // fastop[0] is the target index; fastop[1] is the accessed subscript.
    JUMP, // The jump target pc: see getJumpTargetPc (fastop[0], and fastop[1] once linked).

    // Variable-arity instructions
    PICK,
    JOIN,
    CONSTRUCT,
    CALL,
    FUNC,
    TAIL, // Mark tail calls.
    OPER,
    SCHD, // Use fastop[0] as the scheduling strategy ID.

    // The three events of a loop that is a region of the graph (camel/runtime/exec_plan.h,
    // ExecLoop; camel/execute/loop_frame.h). The extra word is the ExecLoop. LBEG starts the loop;
    // LTST runs after the condition and jumps to the pc in fastop[0] (the LEND) when the loop
    // stops; a loop's filter test is an LTST marked kLoopFilter that runs only the filter and jumps
    // to the same LEND when the round is refused; LEND runs after the body and jumps to the pc in
    // fastop[0] (the first instruction of
    // the round) when another round follows. Like a JUMP, the target is graph-relative until the
    // linker makes it absolute (getJumpTargetPc).
    LBEG,
    LTST,
    LEND,

    // Common arithmetic shortcuts (fixed arity): binary arithmetic/comparison; both operands are
    // slot indices.
    // fastop[0] and fastop[1]: >0 means a Frame slot, <0 means a static-area slot; result is the
    // destination slot.
    // Arithmetic: result = fastop[0] op fastop[1]; comparison: result = (fastop[0] op fastop[1]) ?
    // 1 : 0
    IADD,
    LADD,
    FADD,
    DADD,

    ISUB,
    LSUB,
    FSUB,
    DSUB,

    IMUL,
    LMUL,
    FMUL,
    DMUL,

    IDIV,
    LDIV,
    FDIV,
    DDIV,

    // The remainder of an integer division, as the operator `%` states it (camel/utils/int_div.h:
    // x % -1 is 0, and a zero divisor is a fault).
    IMOD,
    LMOD,

    ILT,
    LLT,
    FLT,
    DLT,

    IGT,
    LGT,
    FGT,
    DGT,

    IEQ,
    LEQ,
    FEQ,
    DEQ,

    INE,
    LNE,
    FNE,
    DNE,

    ILE,
    LLE,
    FLE,
    DLE,

    IGE,
    LGE,
    FGE,
    DGE,

    LEN,

    // The chain instructions of the single execution path. A chain is a run of the plan's order
    // that an idle thread may take; the plan says where the chains are, and a fork point is a
    // question only a scheduler with idle threads has an answer for, so std::fvm and std::jit
    // never ask for these. In P = 1 no marker is ever pushed and all three only fall through, so
    // the image runs exactly the order the plan has, at the cost of three dispatch steps.
    // FORK offers the chain that starts at its target to an idle thread. JOINCHAIN is the mark the
    // chain's own thread meets again: the chain still here (nothing took it), it runs it in place;
    // the chain taken, it waits for it and continues after ENDCHAIN. ENDCHAIN ends a segment that
    // another thread runs. JOINCHAIN is not JOIN above: that one merges the arms of a branch.
    //
    // Their operands (the chain's entry, the continuation) belong to the emitter that writes them,
    // and only an image whose compile asked for the fork points holds one. A number is what an
    // image carries, so these three are appended after the last instruction: every instruction
    // that came before them keeps the number it had.
    FORK,
    JOINCHAIN,
    ENDCHAIN,

    // The lock instructions of `do atomic` (docs/design/evaluation/concurrency.cn.md 4). A round
    // takes its locks at its
    // entry and gives them back at its exit; in P = 1 no lock is taken and both only fall through.
    // The region whose locks they name is fastop[0]; the interpreter reads the lock set from the
    // graph, the plan and the frame. They are appended after the chain instructions for the same
    // reason those are appended after LEN: no instruction an image already carries changes number.
    ATOMICLOCK,
    ATOMICUNLOCK,
};

static_assert(
    static_cast<uint8_t>(OpCode::FORK) == static_cast<uint8_t>(OpCode::LEN) + 1 &&
        static_cast<uint8_t>(OpCode::JOINCHAIN) == static_cast<uint8_t>(OpCode::LEN) + 2 &&
        static_cast<uint8_t>(OpCode::ENDCHAIN) == static_cast<uint8_t>(OpCode::LEN) + 3,
    "The chain instructions are appended after the last instruction, so that no instruction an "
    "image already carries is renumbered: the dispatch table and every image are indexed by that "
    "number.");

static_assert(
    static_cast<uint8_t>(OpCode::ATOMICLOCK) == static_cast<uint8_t>(OpCode::ENDCHAIN) + 1 &&
        static_cast<uint8_t>(OpCode::ATOMICUNLOCK) == static_cast<uint8_t>(OpCode::ENDCHAIN) + 2,
    "The lock instructions follow the chain instructions in the dispatch table.");

inline bool isAtomicLockOpcode(OpCode opcode) {
    return opcode == OpCode::ATOMICLOCK || opcode == OpCode::ATOMICUNLOCK;
}

/// The instructions that name a pc in their operands (getJumpTargetPc): the two jumps, a loop's
/// test, and the two chain instructions. FORK names the head of the chain it offers and JOINCHAIN
/// the place a thread goes on at when its chain was taken; both are graph-relative before linking
/// and absolute after, as a jump is, so whatever moves an instruction and moves the jumps with it
/// moves these too.
inline bool hasJumpTarget(OpCode opcode) {
    return opcode == OpCode::JUMP || opcode == OpCode::LTST || opcode == OpCode::LEND ||
           opcode == OpCode::FORK || opcode == OpCode::JOINCHAIN;
}

inline bool hasDynamicOperands(OpCode opcode) {
    // PICK .. SCHD: variable-arity instructions
    switch (opcode) {
    case OpCode::PICK:
        [[fallthrough]];
    case OpCode::JOIN:
        [[fallthrough]];
    case OpCode::CONSTRUCT:
        [[fallthrough]];
    case OpCode::CALL:
        [[fallthrough]];
    case OpCode::FUNC:
        [[fallthrough]];
    case OpCode::TAIL:
        [[fallthrough]];
    case OpCode::OPER:
        [[fallthrough]];
    case OpCode::SCHD:
        return true;
    default:
        return false;
    }
}

inline bool isDirectCallOpcode(OpCode opcode) {
    return opcode == OpCode::FUNC || opcode == OpCode::TAIL;
}

enum class MarkOpCode {
    Isolate, // the fault-isolation node (camel/execute/fault_isolation.h)
};

// 0 means null; positive values are dynamic data indices, negative values are the negated static
// data indices.
using data_idx_t = int32_t;

using data_arr_t = std::span<const data_idx_t>;

inline bool isSafeSizeTForIndexT(size_t value) {
    return value <= static_cast<size_t>(std::numeric_limits<data_idx_t>::max());
}

template <typename T> inline data_idx_t as_index(T value) {
    if constexpr (std::is_same_v<T, size_t>) {
        // Checked in every build: a truncated slot index or jump target runs on other data.
        if (!isSafeSizeTForIndexT(value)) {
            throw std::runtime_error(
                std::format(
                    "FastVM: index {} does not fit the 32-bit operand of a bytecode",
                    value));
        }
    } else {
        static_assert(false, "Unsupported type for data_idx_t conversion.");
    }
    return static_cast<data_idx_t>(value);
}

inline int computeWidth(data_idx_t value) {
    int width = 0;
    if (value == 0) {
        width = 1;
    } else {
        int temp = value < 0 ? -value : value;
        while (temp > 0) {
            temp /= 10;
            width++;
        }
    }
    return width;
}

inline std::string formatIndex(int value, int maxwidth) {
    int width = computeWidth(value);

    if (width < maxwidth)
        return std::format("{:>{}}", value, maxwidth);
    else
        return std::format("{}", value);
}

std::string to_string(const OpCode &op);
std::string to_string(const MarkOpCode &op);

struct BytecodeHeader;
union BytecodeExtra;

// Bytecode layout (Total size = opsize * 16 bytes)
//
// +-----------------------------+
// | BytecodeHeader (16 bytes)   |
// |-----------------------------|
// | opcode     : 1 byte         |
// | flags      : 1 byte         | opcode-specific; a mirror comparison does not read it
// | opsize     : 2 bytes        |
// | result     : 4 bytes        |
// | fastop[0]  : 4 bytes        |
// | fastop[1]  : 4 bytes        |
// +-----------------------------+
//
// +-----------------------------+
// | BytecodeOperands (optional) |
// |-----------------------------|
// | operands[] : 4 bytes each   |
// | total bytes padded to 16B   |
// +-----------------------------+
//
// +-----------------------------+
// | BytecodeExtra (optional)    |
// |-----------------------------|
// | 8-byte words, ending where  |
// | the instruction ends        |
// +-----------------------------+
//
// An instruction takes opsize units of 16 bytes (sizeof(Bytecode)); a pc counts units.

struct BytecodeHeader {                  // 16 bytes
    OpCode opcode        = OpCode::RETN; // 1 byte
    uint8_t flags        = 0;            // 1 byte: per-opcode flags, never part of the mirror image
    uint16_t opsize      = 0;            // 2 bytes, measured in 16-byte units.

    /// LBEG's cut flag: the loop's rounds may be split between threads. Only a compile that asked
    /// for fork points writes it; std::fvm and std::jit leave it zero.
    static constexpr uint8_t kLoopCuttable = 1u << 0;
    /// CALL's tail flag: the plan put this call through a function value in tail position. The
    /// interpreter and the JIT driver ask the target's exit behavior and the entry level at run
    /// time before reusing the activation, since a function value does not name its graph.
    static constexpr uint8_t kTailCall = 1u << 0;
    /// CALL/FUNC/TAIL's dropped-result flag: the call's result type is void and nothing reads it,
    /// so the value the callee hands back is dropped at the call's return
    /// (camel/execute/call_result.h). The plan decided it when the call was compiled; the
    /// interpreter and the JIT driver read this flag and do not ask the type or the readers again.
    static constexpr uint8_t kDropsResult = 1u << 1;
    /// LTST's filter flag: the test runs only the loop's `if` filter (`loopFilter`) and jumps when
    /// the filter refuses the round. It does not run the while condition or pull an element: the
    /// unmarked LTST at the head of the round already did.
    static constexpr uint8_t kLoopFilter = 1u << 1;
    /// OPER's wait flag: the operator declares `arrivesLater`, and this image was compiled for a
    /// single-threaded root call that may stop the activation at it. Only `emitWaits` writes it;
    /// the same operator without the flag runs its blocking kernel, and the bytecode image a
    /// mirror compares is unchanged (flags are never part of that image).
    static constexpr uint8_t kArrivesLater = 1u << 0;
    /// CALL/FUNC/TAIL/JOIN's no-position-rows flag: the plan has no rows at the instruction's
    /// position -- no reference action and no slot row -- so a call boundary runs none and a join
    /// runs no use rows. A call whose only rows are the ones that write its plain arguments still
    /// has rows and keeps the boundary. PICK uses the bit for kNoArmRelease.
    static constexpr uint8_t kNoPositionRows = 1u << 2;
    /// CALL/FUNC/TAIL/JOIN's no-input-failure flag: no input of the instruction's node can carry
    /// a failure, so the call does not ask whether an input failed before entering the callee and
    /// the join does not ask before taking the arm value.
    static constexpr uint8_t kNoInputFailure = 1u << 3;
    /// FUNC/TAIL's no-callee-formals flag: the callee has no counted formal whose reference the
    /// entry has to take. A caller that runs its rows writes the formals itself; a tail target
    /// frame, filled from the caller's values without those rows, takes the counted formals at
    /// its entry and skips that when this flag is set.
    static constexpr uint8_t kNoCalleeFormals = 1u << 4;
    /// PICK's no-arm-release flag: the plan has no arm-release rows anywhere, so the selection
    /// chooses the arm without releasing anything the unselected arms would have used.
    static constexpr uint8_t kNoArmRelease = 1u << 2;

    data_idx_t result    = 0;            // 4 bytes
    data_idx_t fastop[2] = {0, 0};       // 8 bytes

    std::string toString() const;

    size_t normCnt() const { return static_cast<size_t>(fastop[0]); }
    size_t withCnt() const { return static_cast<size_t>(fastop[1]); }
    size_t argsCnt() const { return normCnt() + withCnt(); }

    const data_arr_t nargs() const {
        return data_arr_t{reinterpret_cast<const data_idx_t *>(this + 1), normCnt()};
    }
    const data_arr_t wargs() const {
        return data_arr_t{reinterpret_cast<const data_idx_t *>(this + 1) + normCnt(), withCnt()};
    }

    const data_arr_t directCallSrcArgs() const {
        GUARD(isDirectCallOpcode(opcode), "Direct-call source args require FUNC/TAIL bytecode.");
        return nargs();
    }
    const data_arr_t directCallDstSlots() const {
        GUARD(
            isDirectCallOpcode(opcode),
            "Direct-call destination slots require FUNC/TAIL bytecode.");
        return wargs();
    }

    /// The declared type of each destination slot, one word per slot, right after the slot words:
    /// the callee's parameter types, which the compiler knows and a caller of the callee needs to
    /// write an argument the way the slot's declaration says (rtdata/base.h, narrowSlotByType).
    /// One word each because a TypeCode is 32 bits, the width of an operand word.
    const data_arr_t directCallArgTypes() const {
        GUARD(isDirectCallOpcode(opcode), "Direct-call argument types require FUNC/TAIL bytecode.");
        return data_arr_t{operands() + argsCnt(), withCnt()};
    }

    inline data_idx_t *operands() { return reinterpret_cast<data_idx_t *>(this + 1); }

    inline const data_idx_t *operands() const {
        return reinterpret_cast<const data_idx_t *>(this + 1);
    }

    size_t extraWordCount() const {
        switch (opcode) {
        case OpCode::CAST:
            [[fallthrough]];
        case OpCode::JOIN:
            [[fallthrough]];
        case OpCode::LBEG:
            [[fallthrough]];
        case OpCode::LTST:
            [[fallthrough]];
        case OpCode::LEND:
            [[fallthrough]];
        case OpCode::SCHD:
            return 1;
        case OpCode::OPER: // Native function pointer, its OperId, and the node's attribute set.
            return 3;
        case OpCode::CONSTRUCT:
            return 2;
        case OpCode::FUNC:
            [[fallthrough]];
        case OpCode::TAIL:
            // The runtime callee graph, [targetPc | callCount], the JIT entry pointer, and the
            // written-capture mask. The count must equal directCallExtraWordCount().
            return 4;
        default:
            return 0;
        }
    }

    bool hasExtraWord() const { return extraWordCount() != 0; }

    /// The loop an LBEG, LTST or LEND belongs to (their one extra word). The handlers know these
    /// three carry exactly that word, which extra() would work out from the opcode again; a round
    /// asks for it at each of its two events.
    inline const camel::runtime::ExecLoop *loopPayload() const;

    inline BytecodeExtra *extra() {
        const size_t extraWords = extraWordCount();
        GUARD(extraWords != 0, "Bytecode has no extra payload.");
        return reinterpret_cast<BytecodeExtra *>(
            reinterpret_cast<uint64_t *>(this + opsize) - extraWords);
    }

    inline const BytecodeExtra *extra() const {
        const size_t extraWords = extraWordCount();
        GUARD(extraWords != 0, "Bytecode has no extra payload.");
        return reinterpret_cast<const BytecodeExtra *>(
            reinterpret_cast<const uint64_t *>(this + opsize) - extraWords);
    }

    // CONSTRUCT uses two extra words. OPER uses three: its function pointer, its OperId, and the
    // attribute set of the node it runs (camel/core/operator.h, ArgsView::attrs). FUNC/TAIL use
    // four, in every build. extra() returns the first word.
    inline uint64_t *extra2() {
        const size_t extraWords = extraWordCount();
        GUARD(extraWords >= 2, "Bytecode has no second extra payload word.");
        return reinterpret_cast<uint64_t *>(this + opsize) - extraWords + 1;
    }
    inline const uint64_t *extra2() const {
        const size_t extraWords = extraWordCount();
        GUARD(extraWords >= 2, "Bytecode has no second extra payload word.");
        return reinterpret_cast<const uint64_t *>(this + opsize) - extraWords + 1;
    }

#if defined(ENABLE_FASTVM_JIT) && ENABLE_FASTVM_JIT
    inline uint64_t *extra3() {
        const size_t extraWords = extraWordCount();
        GUARD(extraWords >= 3, "Bytecode has no third extra payload word.");
        return reinterpret_cast<uint64_t *>(this + opsize) - extraWords + 2;
    }
    inline const uint64_t *extra3() const {
        const size_t extraWords = extraWordCount();
        GUARD(extraWords >= 3, "Bytecode has no third extra payload word.");
        return reinterpret_cast<const uint64_t *>(this + opsize) - extraWords + 2;
    }
#endif

    /// OPER's third extra word: the attribute set of the node it runs (camel/core/node_attrs.h).
    inline camel::core::attr::AttrSetId *operAttrs() {
        GUARD(opcode == OpCode::OPER, "Bytecode is not an OPER.");
        return reinterpret_cast<camel::core::attr::AttrSetId *>(extra2() + 1);
    }
    inline const camel::core::attr::AttrSetId *operAttrs() const {
        GUARD(opcode == OpCode::OPER, "Bytecode is not an OPER.");
        return reinterpret_cast<const camel::core::attr::AttrSetId *>(extra2() + 1);
    }

    // FUNC/TAIL use four extra words, whether or not this build has a JIT: the runtime callee
    // graph, [targetPc:32 | callCount:32], the JIT entry pointer (0 without a JIT) and the
    // written-capture mask. It must equal the FUNC/TAIL case of extraWordCount().
    static constexpr size_t directCallExtraWordCount() { return 4; }

    // FUNC/TAIL are the tightest recursive-call path. Their payload layout is fixed by
    // appendBytecode(..., extraUnits), so use constant-offset accessors instead of extra(), whose
    // generic opcode switch is measurable when fib-like code calls through this on every frame.
    inline BytecodeExtra *directCallExtra() {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<BytecodeExtra *>(
            reinterpret_cast<uint64_t *>(this + opsize) - directCallExtraWordCount());
    }
    inline const BytecodeExtra *directCallExtra() const {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<const BytecodeExtra *>(
            reinterpret_cast<const uint64_t *>(this + opsize) - directCallExtraWordCount());
    }
    inline uint64_t *directCallExtra2() {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<uint64_t *>(this + opsize) - directCallExtraWordCount() + 1;
    }
    inline const uint64_t *directCallExtra2() const {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<const uint64_t *>(this + opsize) - directCallExtraWordCount() + 1;
    }
#if defined(ENABLE_FASTVM_JIT) && ENABLE_FASTVM_JIT
    inline uint64_t *directCallExtra3() {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<uint64_t *>(this + opsize) - directCallExtraWordCount() + 2;
    }
    inline const uint64_t *directCallExtra3() const {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<const uint64_t *>(this + opsize) - directCallExtraWordCount() + 2;
    }
#endif
    inline uint64_t *directCallExtraFlags() {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<uint64_t *>(this + opsize) - directCallExtraWordCount() + 3;
    }
    inline const uint64_t *directCallExtraFlags() const {
        GUARD(isDirectCallOpcode(opcode), "Bytecode is not a direct call.");
        return reinterpret_cast<const uint64_t *>(this + opsize) - directCallExtraWordCount() + 3;
    }
};

using Bytecode = BytecodeHeader;

union BytecodeExtra {                           // 8 bytes
    type::Type *pType;                          // for CAST
    camel::runtime::GCGraph *runtimeGraph;      // runtime FUNC/TAIL target
    const std::vector<camel::runtime::gc_slot_idx_t>
        *fillSlots; // CONSTRUCT slot table (internFillSlots)
    const void
        *bindTarget; // CONSTRUCT without ordinary operands: a BIND (camel::execute::BindTarget)
    const camel::runtime::ExecLoop *loop;       // LBEG, LTST, LEND
    operator_t func;                            // for OPER
    MarkOpCode mark;                            // for SCHD
    uint64_t raw;                               // generic

    std::string toString(OpCode opcode) const;
};

inline const camel::runtime::ExecLoop *BytecodeHeader::loopPayload() const {
    GUARD(
        opcode == OpCode::LBEG || opcode == OpCode::LTST || opcode == OpCode::LEND,
        "Bytecode is not a loop event.");
    return reinterpret_cast<const BytecodeExtra *>(
               reinterpret_cast<const uint64_t *>(this + opsize) - 1)
        ->loop;
}

// FUNC/TAIL:
// - extra()  : runtime callee graph pointer
// - extra2() : [targetPc:32 | directCallCount:32]
// - extra3() : JIT entry pointer (JIT builds only; 0 means interpreter entry)
// - extra4() : the shape of the callee's compiled code (JIT builds only)
inline camel::runtime::GCGraph *getFuncExtraRuntimeGraph(const BytecodeHeader *bc) {
    return bc->directCallExtra()->runtimeGraph;
}

#if defined(ENABLE_FASTVM_JIT) && ENABLE_FASTVM_JIT
// Whether the callee's compiled code is framed (`CompiledCode::framed`): the code returns to its
// driver with an exit kind at every call it makes, where frameless code calls inside itself and
// never leaves. The patch that installs the entry pointer (`extra3`) writes this bit in the same
// pass, so the driver of framed code reads a callee's entry and its shape with two loads of the
// bytecode it already holds. What it must not do is ask the graph's version state, which is a read
// of the plan from the fact store and a locked table, on every call: a workload that calls once
// per iteration paid that three times per call.
//
// Two threads can share one set of bytecodes (`std::prl` runs one image on many threads), and one
// of them compiles a graph while the other calls through its bytecode: both words are therefore
// read and written as atomics. The shape is published before the entry, each with release, and a
// reader loads the entry with acquire before it reads the shape, so a reader sees either the old
// bytecode (no entry: the interpreter runs the call) or the new one (entry and shape together:
// the compiled code runs it).
inline constexpr uint64_t kFuncExtraFramedBit = 1ull << 63;

inline bool getFuncExtraFramed(const BytecodeHeader *bc) {
    return (std::atomic_ref<uint64_t>(const_cast<uint64_t &>(*bc->directCallExtraFlags()))
                .load(std::memory_order_acquire) &
            kFuncExtraFramedBit) != 0;
}
inline void setFuncExtraFramed(BytecodeHeader *bc, bool framed) {
    uint64_t &word     = *bc->directCallExtraFlags();
    const uint64_t set = framed ? (word | kFuncExtraFramedBit) : (word & ~kFuncExtraFramedBit);
    std::atomic_ref<uint64_t>(word).store(set, std::memory_order_release);
}
#endif

// JUMP: the target pc. Inside one graph, before linking, it is graph-relative and fits fastop[0]
// (fastop[1] is 0). The linker makes it absolute, and a linked program can exceed 32 bits of
// operand: the absolute target is spread over both operands, low 32 bits in fastop[0], high 32
// bits in fastop[1]. Every reader of a linked JUMP goes through getJumpTargetPc.
inline size_t getJumpTargetPc(const BytecodeHeader *bc) {
    return static_cast<size_t>(static_cast<uint32_t>(bc->fastop[0])) |
           (static_cast<size_t>(static_cast<uint32_t>(bc->fastop[1])) << 32);
}
inline void setJumpTargetPc(BytecodeHeader *bc, size_t targetPc) {
    bc->fastop[0] = static_cast<data_idx_t>(static_cast<uint32_t>(targetPc & 0xFFFFFFFFull));
    bc->fastop[1] = static_cast<data_idx_t>(static_cast<uint32_t>(targetPc >> 32));
}

constexpr uint64_t kFuncExtraCountMask     = (1ull << 32) - 1;
constexpr uint64_t kFuncExtraTargetPcShift = 32;
constexpr uint64_t kFuncExtraTargetPcMask  = 0xFFFFFFFFull;

// The target and the count share one word. The count is taken with a relaxed atomic add (a bump
// and its saturated form), because two threads of one program (`std::prl`, with the JIT's direct
// calls) can count the same call site at once, and a lost or torn count would take the tier rule
// the wrong way.
inline size_t getFuncExtraTargetPc(const BytecodeHeader *bc) {
    const uint64_t word = std::atomic_ref<uint64_t>(const_cast<uint64_t &>(*bc->directCallExtra2()))
                              .load(std::memory_order_relaxed);
    return static_cast<size_t>((word >> kFuncExtraTargetPcShift) & kFuncExtraTargetPcMask);
}
inline void setFuncExtraTargetPc(BytecodeHeader *bc, size_t targetPc) {
    if (targetPc > kFuncExtraTargetPcMask) {
        // Checked in every build: a truncated target would run other code.
        throw std::runtime_error(
            std::format(
                "FastVM: call target pc {} exceeds the {} bytecode words a program may have",
                targetPc,
                kFuncExtraTargetPcMask));
    }
    auto word            = std::atomic_ref<uint64_t>(*bc->directCallExtra2());
    const uint64_t count = word.load(std::memory_order_relaxed) & kFuncExtraCountMask;
    word.store(
        (static_cast<uint64_t>(targetPc) << kFuncExtraTargetPcShift) | count,
        std::memory_order_relaxed);
}
inline uint32_t incFuncExtraCount(BytecodeHeader *bc) {
    constexpr uint64_t kMaxCount = std::numeric_limits<uint32_t>::max();
    auto word                    = std::atomic_ref<uint64_t>(*bc->directCallExtra2());
    uint64_t raw                 = word.load(std::memory_order_relaxed);
    for (;;) {
        const uint64_t count = raw & kFuncExtraCountMask;
        // The count is the low half: incrementing it never carries into the target while it is
        // below the maximum, and a saturated count is left where it is.
        const uint64_t next = count < kMaxCount ? raw + 1 : raw;
        if (word.compare_exchange_weak(raw, next, std::memory_order_relaxed)) {
            return static_cast<uint32_t>(next & kFuncExtraCountMask);
        }
    }
}

#if defined(ENABLE_FASTVM_JIT) && ENABLE_FASTVM_JIT
// The entry word is published by the compile that made the code and read by the call sites of the
// bytecode image, on any thread that runs it: the shape is written first (`setFuncExtraFramed`)
// and the entry second, each with release, and the entry is loaded with acquire.
inline void *getFuncExtraFn(BytecodeHeader *bc) {
    return reinterpret_cast<void *>(
        std::atomic_ref<uint64_t>(*bc->directCallExtra3()).load(std::memory_order_acquire));
}
inline void *getFuncExtraFn(const BytecodeHeader *bc) {
    return reinterpret_cast<void *>(
        std::atomic_ref<uint64_t>(const_cast<uint64_t &>(*bc->directCallExtra3()))
            .load(std::memory_order_acquire));
}
inline void setFuncExtraFn(BytecodeHeader *bc, void *fn) {
    std::atomic_ref<uint64_t>(*bc->directCallExtra3())
        .store(reinterpret_cast<uint64_t>(fn), std::memory_order_release);
}
#endif

/// One place an instruction runs the plan's rows: the position whose segment it asks for, the
/// scope it asks with, and which half of that segment it runs. A branch head's instruction runs
/// the rows every path through the head runs; each arm's rows at the head run on that arm's entry
/// trampoline. A merge's instruction runs the rows the chosen arm's path keeps at the merge: the
/// rows every path runs and the chosen arm's own (the JOIN reads the arm from the choice slot and
/// asks that arm's scope). A jump runs only the rows of the arm it enters. The instruction carries
/// the answer, so no back end keeps a scope stack of its own. A node instruction always carries its
/// site, with `hasRows` saying whether there is anything to run, so its position is the one place a
/// back end reads it from.
struct RowSite {
    uint32_t position = 0;
    uint32_t scope    = 0;
    uint8_t mode = 0; // 0: the whole segment; 1: its scope-zero rows; 2: its rows of other scopes;
                      // 3: the merge's rows on the chosen arm's scope
    bool hasRows = false;
};
constexpr uint8_t kRowSiteWhole  = 0;
constexpr uint8_t kRowSiteCommon = 1;
constexpr uint8_t kRowSiteScoped = 2;
constexpr uint8_t kRowSiteJoin   = 3;

/// Where one pc's row sites begin in the image's flat `rowSites` array.
struct PcRowSites {
    uint32_t begin = 0;
    uint32_t count = 0;
};

static_assert(sizeof(Bytecode) == 16, "Bytecode must be exactly 16 bytes");
static_assert(sizeof(BytecodeHeader) == 16, "BytecodeHeader must be exactly 16 bytes");
static_assert(sizeof(BytecodeExtra) == 8, "BytecodeExtra must be exactly 8 bytes");

using bytecode_vec_t = std::vector<Bytecode>;

inline size_t roundUp16(size_t n) { return (n + 15) & ~static_cast<size_t>(15); }

Bytecode *appendBytecode(
    bytecode_vec_t &vec, OpCode opcode, data_idx_t result,
    const std::vector<data_idx_t> &fastops = {}, const std::vector<data_idx_t> &normOperands = {},
    const std::vector<data_idx_t> &withOperands = {}, bool hasExtra = false,
    const BytecodeExtra &extra = {}, size_t extraWords = 1,
    const std::vector<camel::core::type::TypeCode> &argTypes = {});
