// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The work of one bytecode, done on a frame, written once.
 *
 * Two loops run bytecodes: the interpreter's dispatch (gotovm.cpp) and the helper framed code calls
 * when an instruction is left out of machine code (jit/runtime/trampoline.cpp). The instructions
 * below are written once here, with one body for both loops, and both loops read them.
 *
 * A function here computes the value the instruction makes and nothing else. It does not write the
 * result slot, does not count the instruction and does not apply the plan's rows at its position:
 * those belong to the loop that runs the instruction, and each loop keeps its own. `where` names
 * the loop in the message a defect raises, so the report still says which dispatch reached it.
 */

#pragma once

#include "bytecode.h"

#include "camel/core/context/frame.h"
#include "camel/core/rtdata.h"
#include "camel/core/rtdata/fill.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/operator_call.h"

#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace camel::fvm {

// The vocabulary the bytecodes are written in. The two loops that run them (gotovm.cpp and
// jit/runtime/trampoline.cpp) both open these namespaces; a body moved here reads as it did where
// it stood.
using namespace camel::core;
using namespace camel::core::context;
using namespace camel::core::rtdata;
using namespace camel::core::type;

namespace detail {

/// The message a dispatch gives a case it has no handler for: the defect is the compiler's, so it
/// is reported where it is met, naming the loop that met it.
inline std::runtime_error noHandler(std::string_view where, const char *what) {
    return std::runtime_error(
        std::string(what) + " in " + std::string(where) +
        ".: the dispatch reached a case no handler covers");
}

/// A fast-path helper (CAST, ACCS) answers a value of its own the way an operator does: the frame
/// the instruction runs in decides whether that answer holds a traced count (`runNode` wraps the
/// operator call in this scope; the helpers are called before it, so the scope is opened here).
inline void retainForFrame(camel::core::context::Frame &frame, slot_t value) {
    camel::core::rtdata::ReturnedValueFrameScope counts(frame.holdsCounts());
    camel::core::rtdata::retainReturnedValue(value);
}

} // namespace detail

/// CAST: the value in the source slot, read as its source type and made into the target type.
/// A conversion that hands back the operand, or the element a rank-zero array holds, answers a
/// value an operand already owns and takes a reference of its own; a conversion that makes a
/// value answers the one reference it was made with.
inline slot_t castOf(camel::core::context::Frame &frame, const Bytecode &bc) {
    Type *targetType        = bc.extra()->pType;
    const data_idx_t srcIdx = bc.fastop[0];
    Type *srcType           = frame.typeAt<Type>(srcIdx);
    const slot_t operand    = frame.get<slot_t>(srcIdx);
    const slot_t answer     = targetType->castSlotFrom(operand, srcType);
    if (answer == operand) {
        detail::retainForFrame(frame, answer);
        return answer;
    }
    if (srcType->code() == camel::core::type::TypeCode::Array &&
        targetType->code() != camel::core::type::TypeCode::Array) {
        const auto *array = fromSlot<const Array *>(operand);
        if (array != nullptr && array->rank() == 0 && array->getSlot(0) == answer) {
            detail::retainForFrame(frame, answer);
        }
    }
    return answer;
}

/// COPY: a value a reader may write separately. A traced value is cloned; anything else is a slot
/// copy, because a copy of an untraced value cannot be told from the value.
inline slot_t copyOf(camel::core::context::Frame &frame, const Bytecode &bc) {
    const data_idx_t srcIdx = bc.fastop[0];
    if (camel::core::type::isGCTraced(frame.codeAt(srcIdx))) {
        Object *source = frame.get<Object *>(srcIdx);
        return reinterpret_cast<slot_t>(
            source->clone(camel::core::mm::autoSpace(), frame.typeAt<Type>(srcIdx), false));
    }
    return frame.get<slot_t>(srcIdx);
}

/// LEN: the length of an array, in the operator's own encoding (an Int64 through `toSlot`). A
/// negative operand is a static-area slot, where an array does not stand in the frame.
inline slot_t lenOf(camel::core::context::Frame &frame, const Bytecode &bc, const char *where) {
    const data_idx_t srcIdx = bc.fastop[0];
    Array *arr              = nullptr;
    if (srcIdx < 0) {
        const auto *graph = frame.graph();
        if (graph == nullptr || graph->staticArea() == nullptr) {
            throw detail::noHandler(where, "LEN opcode on a static operand without a static area");
        }
        arr = reinterpret_cast<Array *>(graph->staticArea()->data()[static_cast<size_t>(-srcIdx)]);
    } else {
        arr = frame.get<Array *>(srcIdx);
    }
    return rtdata::toSlot(static_cast<Int64>(arr->size()));
}

/// ACCS: the member of a tuple or a struct at the instruction's position.
inline slot_t accsOf(camel::core::context::Frame &frame, const Bytecode &bc, const char *where) {
    const TypeCode srcCode = frame.codeAt(bc.fastop[0]);
    const auto index       = static_cast<size_t>(bc.fastop[1]);
    // A slot whose type says aggregate and whose value is nothing is a frame that was never handed
    // the value: the read names the slot and the member it looked for, so the report says which
    // place the run found empty instead of stopping in the dispatcher on a null aggregate.
    const auto emptyAggregate = [&](const char *aggregate) {
        return "ACCS reads member " + std::to_string(index) + " of the " + aggregate + " in slot " +
               std::to_string(bc.fastop[0]) +
               ", and the slot holds no value: the frame this run was given has nothing written "
               "there, so the read has no aggregate to take the member from. This is a gap of the "
               "execution layer, not an error of the program";
    };
    if (srcCode == TypeCode::Tuple) {
        Tuple *tuple = frame.get<Tuple *>(bc.fastop[0]);
        if (tuple == nullptr) {
            throw detail::noHandler(where, emptyAggregate("tuple").c_str());
        }
        GUARD(index < tuple->size(), "Tuple access index out of range.");
        const slot_t member = tuple->get<slot_t>(index);
        detail::retainForFrame(frame, member);
        return member;
    }
    if (srcCode == TypeCode::Struct) {
        Struct *structure = frame.get<Struct *>(bc.fastop[0]);
        if (structure == nullptr) {
            throw detail::noHandler(where, emptyAggregate("struct").c_str());
        }
        GUARD(index < structure->size(), "Struct access index out of range.");
        const slot_t member = structure->get<slot_t>(index);
        detail::retainForFrame(frame, member);
        return member;
    }
    throw detail::noHandler(where, "ACCS opcode unsupported source type");
}

/// CONSTRUCT: a bound function value when the instruction names no operands (a bind: the function
/// of a graph closed over the values the plan carries), or a copy of the source object with the
/// values the plan's fill slots name written into it.
inline slot_t constructOf(camel::core::context::Frame &frame, const Bytecode &bc) {
    const data_arr_t nargs = bc.nargs();
    if (nargs.empty()) {
        const auto *bindTarget =
            *reinterpret_cast<const camel::execute::BindTarget *const *>(bc.extra2());
        // The caller writes `bc.result` after this returns (gotovm, the JIT helper), so the
        // captures are read from the frame before the result slot holds the new function.
        return camel::core::rtdata::toSlot(
            camel::execute::makeBoundFunction(*bindTarget, frame, bc.wargs()));
    }
    Type *type = bc.extra()->pType;
    auto *fillSlots =
        *reinterpret_cast<const std::vector<camel::runtime::gc_slot_idx_t> *const *>(bc.extra2());
    const data_arr_t args = bc.wargs();
    GUARD(
        fillSlots->size() == args.size(),
        "Runtime construction slot mapping must match the number of with-input values.");
    Object *source = frame.get<Object *>(nargs[0]);
    GUARD(source != nullptr, "CONSTRUCT source object is null.");
    Object *target = source->clone(camel::core::mm::autoSpace(), type, false);
    GUARD(target != nullptr, "CONSTRUCT target data is null.");
    // The plan's slot table stays where it was read from; the values come from the frame as they
    // are written, so the construction gathers no array of its own.
    camel::core::rtdata::writeRuntimeFillSlots(
        target,
        type,
        args.size(),
        [fillSlots](size_t k) { return (*fillSlots)[k]; },
        [&frame, args](size_t k) { return frame.get<slot_t>(args[k]); });
    return reinterpret_cast<slot_t>(target);
}

} // namespace camel::fvm