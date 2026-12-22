// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "bytecode.h"

#include <stdexcept>

std::string to_string(const OpCode &op) {
    switch (op) {
    case OpCode::RETN:
        return "RETN";
    case OpCode::CAST:
        return "CAST";
    case OpCode::COPY:
        return "COPY";
    case OpCode::CONSTRUCT:
        return "CONSTRUCT";
    case OpCode::ACCS:
        return "ACCS";
    case OpCode::PICK:
        return "PICK";
    case OpCode::JUMP:
        return "JUMP";
    case OpCode::JOIN:
        return "JOIN";
    case OpCode::CALL:
        return "CALL";
    case OpCode::FUNC:
        return "FUNC";
    case OpCode::TAIL:
        return "TAIL";
    case OpCode::OPER:
        return "OPER";
    case OpCode::SCHD:
        return "SCHD";
    case OpCode::LBEG:
        return "LBEG";
    case OpCode::LTST:
        return "LTST";
    case OpCode::LEND:
        return "LEND";

    case OpCode::IADD:
        return "IADD";
    case OpCode::LADD:
        return "LADD";
    case OpCode::FADD:
        return "FADD";
    case OpCode::DADD:
        return "DADD";

    case OpCode::LEN:
        return "LEN";

    case OpCode::ISUB:
        return "ISUB";
    case OpCode::LSUB:
        return "LSUB";
    case OpCode::FSUB:
        return "FSUB";
    case OpCode::DSUB:
        return "DSUB";

    case OpCode::IMUL:
        return "IMUL";
    case OpCode::LMUL:
        return "LMUL";
    case OpCode::FMUL:
        return "FMUL";
    case OpCode::DMUL:
        return "DMUL";

    case OpCode::IDIV:
        return "IDIV";
    case OpCode::LDIV:
        return "LDIV";
    case OpCode::FDIV:
        return "FDIV";
    case OpCode::DDIV:
        return "DDIV";

    case OpCode::IMOD:
        return "IMOD";
    case OpCode::LMOD:
        return "LMOD";

    case OpCode::ILT:
        return " ILT";
    case OpCode::LLT:
        return " LLT";
    case OpCode::FLT:
        return " FLT";
    case OpCode::DLT:
        return " DLT";

    case OpCode::IGT:
        return " IGT";
    case OpCode::LGT:
        return " LGT";
    case OpCode::FGT:
        return " FGT";
    case OpCode::DGT:
        return " DGT";

    case OpCode::IEQ:
        return " IEQ";
    case OpCode::LEQ:
        return " LEQ";
    case OpCode::FEQ:
        return " FEQ";
    case OpCode::DEQ:
        return " DEQ";

    case OpCode::INE:
        return " INE";
    case OpCode::LNE:
        return " LNE";
    case OpCode::FNE:
        return " FNE";
    case OpCode::DNE:
        return " DNE";

    case OpCode::ILE:
        return " ILE";
    case OpCode::LLE:
        return " LLE";
    case OpCode::FLE:
        return " FLE";
    case OpCode::DLE:
        return " DLE";

    case OpCode::IGE:
        return " IGE";
    case OpCode::LGE:
        return " LGE";
    case OpCode::FGE:
        return " FGE";
    case OpCode::DGE:
        return " DGE";

    case OpCode::FORK:
        return "FORK";
    case OpCode::JOINCHAIN:
        return "JOINCHAIN";
    case OpCode::ENDCHAIN:
        return "ENDCHAIN";
    case OpCode::ATOMICLOCK:
        return "ATOMICLOCK";
    case OpCode::ATOMICUNLOCK:
        return "ATOMICUNLOCK";

    default:
        throw std::runtime_error("Unknown OpCode encountered.: the dispatch reached a case no handler covers");
        return "UNKNOWN";
    }
}

std::string to_string(const MarkOpCode &op) {
    switch (op) {
    case MarkOpCode::Isolate:
        return "Isolate";
    default:
        throw std::runtime_error("Unknown MarkOpCode encountered.: the dispatch reached a case no handler covers");
        return "UNKNOWN";
    }
}

std::string BytecodeHeader::toString() const {
    // An indirect tail call keeps CALL as its opcode because its target is a value; the header's
    // tail flag is what makes it one, so the dump names it TAIL as it names a direct tail call.
    const bool indirectTail = opcode == OpCode::CALL && (flags & kTailCall) != 0;
    return std::format(
        "{} ({}) [{}] | [{}, {}]",
        indirectTail ? "TAIL" : to_string(opcode),
        opsize,
        formatIndex(result, 2),
        formatIndex(fastop[0], 2),
        formatIndex(fastop[1], 2));
}

std::string BytecodeExtra::toString(OpCode opcode) const {
    switch (opcode) {
    case OpCode::CAST:
        return std::format("{}", pType ? pType->toString() : "null");
    case OpCode::FUNC:
        [[fallthrough]];
    case OpCode::TAIL:
        return std::format("{}", reinterpret_cast<const void *>(raw));
    case OpCode::OPER:
        return std::format("{}", reinterpret_cast<void *>(func));
    case OpCode::SCHD:
        return std::format("{}", to_string(mark));
    case OpCode::CONSTRUCT:
        return std::format("{}", pType ? pType->toString() : "null");
    default:
        return "";
    }
}

Bytecode *appendBytecode(
    bytecode_vec_t &vec, OpCode opcode, data_idx_t result, const std::vector<data_idx_t> &fastops,
    const std::vector<data_idx_t> &normOperands, const std::vector<data_idx_t> &withOperands,
    bool hasExtra, const BytecodeExtra &extra, size_t extraWords,
    const std::vector<camel::core::type::TypeCode> &argTypes) {

    data_idx_t normCnt = as_index(normOperands.size());
    data_idx_t withCnt = as_index(withOperands.size());

    if (!argTypes.empty() && !fastops.empty()) {
        throw std::runtime_error(
            "FastVM: argument types belong to the operand block, which a fastop instruction has "
            "none of.");
    }
    if (!argTypes.empty() && argTypes.size() != withOperands.size()) {
        throw std::runtime_error(
            std::format(
                "FastVM: {} argument type(s) for {} destination slot(s): a destination's type is "
                "one per slot.",
                argTypes.size(),
                withOperands.size()));
    }

    size_t operandCount = static_cast<size_t>(normCnt) + static_cast<size_t>(withCnt);

    size_t operandUnits = 0;
    if (fastops.empty()) {
        // The slots come first, then the type of each of them (one word each: a TypeCode is 32
        // bits, the width of an operand word), and the block is padded to a whole unit.
        size_t operandBytes       = (operandCount + argTypes.size()) * sizeof(data_idx_t);
        size_t paddedOperandBytes = roundUp16(operandBytes);
        operandUnits              = paddedOperandBytes / sizeof(Bytecode);
    }

    // The extra words are 8 bytes each and end where the instruction ends.
    const size_t extraUnits =
        hasExtra ? (extraWords * sizeof(BytecodeExtra) + sizeof(Bytecode) - 1) / sizeof(Bytecode)
                 : 0;
    size_t totalUnits = 1 + operandUnits + extraUnits;
    // Four operand words (4 bytes each) fill one 16-byte instruction unit. The graph's format limit
    // is 65535 inputs per node (camel/runtime/graph_limits.h): at worst every input is a `with`
    // slot that also carries one type word, so 2 * 65535 words are 32768 operand units, plus the
    // instruction (1) and at most four extra words (2 units) is 32771. That is below the 65535
    // units `opsize` addresses, so this bound does not refuse a node the graph format admits.
    if (totalUnits > std::numeric_limits<uint16_t>::max()) {
        throw std::runtime_error(
            std::format("FastVM: an instruction of {} units does not fit a bytecode", totalUnits));
    }

    // Get the insertion start position in the current vector.
    size_t offset = vec.size();
    vec.resize(offset + totalUnits);

    // Step 1: write the header.
    BytecodeHeader *header = reinterpret_cast<BytecodeHeader *>(&vec[offset]);
    header->opcode         = opcode;
    header->flags          = 0;
    header->opsize         = static_cast<uint16_t>(totalUnits);
    header->result         = result;

    // Step 2: write operands (if there are no fastops).
    if (!fastops.empty()) {
        header->fastop[0] = fastops[0];
        if (fastops.size() > 1) {
            header->fastop[1] = fastops[1];
        }
    } else {
        header->fastop[0] = normCnt;
        header->fastop[1] = withCnt;
        data_idx_t *ops   = header->operands();

        for (data_idx_t idx : normOperands) {
            *ops++ = idx;
        }
        for (data_idx_t idx : withOperands) {
            *ops++ = idx;
        }
        // The declaration of each destination slot, in the same order (BytecodeHeader::
        // directCallArgTypes reads them from right here).
        for (const camel::core::type::TypeCode code : argTypes) {
            *ops++ = static_cast<data_idx_t>(code);
        }
    }

    // Step 3: write extra data (if present).
    if (hasExtra) {
        BytecodeExtra *ex0 = header->extra();
        *ex0               = extra;
        for (size_t i = 1; i < extraWords; i++) {
            *(reinterpret_cast<uint64_t *>(ex0) + i) = 0;
        }
    }

    return header;
}
