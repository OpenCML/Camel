// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Whether a slot holds a value: the question the executor asks before it reads a slot or hands its
 * word to a node.
 *
 * The rows guarantee every slot a reader names is full when the reader runs (camel/runtime/
 * exec_plan.h, `SlotRow`). A slot that is not full when a reader reaches it is a gap of the
 * execution layer, not an error of the program: the zero slot of a counted value that has no null
 * form, or a slot no instruction ever wrote (`DeadSlot` / `kDebugUninitializedSlot`), would travel
 * as the object's address, a length or a handle, and the defect would surface far from its place.
 *
 * The question is `slotHoldsNoValue`: a position has no type, no `void` position, a `T?` holding
 * the null slot, and -- the one the executor refuses -- any other type whose slot holds the zero
 * word while the type is one the plan counts and has no null form. A primitive holding zero is a
 * value; a nullable value holding the zero slot is its null.
 *
 * The refusal is a `std::logic_error` whose message begins `slot-row-exec-`, the same family the
 * row executor reports a row it cannot carry out with (`refuseRow`, slot_exec.cpp): it names the
 * graph, the node, the slot and -- where the reader knows it -- the position.
 */

#pragma once

#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/slot.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/exec_plan.h"

namespace camel::core::context {
class Frame;
} // namespace camel::core::context

namespace camel::runtime {

/// Whether a slot of `type` holding `word` holds no value.
///
/// A slot holds no value when the word is one no instruction writes (`DeadSlot`,
/// `kDebugUninitializedSlot`), or when the type is a counted type with no null form and the word
/// is the zero slot. A position without a type and a `void` position are left to the reader that
/// named no type; they are not judged empty here, so a reader that has no type to offer reads the
/// word as it always did.
inline bool slotHoldsNoValue(const camel::core::type::Type *type, slot_t word) noexcept {
    if (word == DeadSlot || word == camel::core::mm::kDebugUninitializedSlot) {
        return true;
    }
    if (type == nullptr || type->code() == camel::core::type::TypeCode::Void) {
        return false;
    }
    return word == NullSlot && isCountedType(type) &&
           camel::core::type::asNullable(const_cast<camel::core::type::Type *>(type)) == nullptr;
}

/// Throws the executor's internal error for a read of a slot that holds no value: names the graph,
/// the node, the slot and -- when the reader knows where it stands -- the position. A reader with
/// no position of its own passes `ExecPlan::kNotInPlan`.
[[noreturn]] void
refuseEmptySlot(const GCGraph &graph, gc_node_ref_t node, gc_data_idx_t slot, uint32_t position);

/// Throws the same internal error when one of the node's ordinary or context inputs names a frame
/// slot that holds no value; names the graph, the node, the position and the slot. Runs before the
/// node's instruction (`runNode`, camel/execute/operator_call.h), so a reader never reaches the
/// empty value's word. A node kind that reads its inputs itself (`runAccess` and the other shaped
/// operators) asks the same question of the slot it reads.
void refuseEmptyInputs(
    const ExecPlan &plan, const camel::core::context::Frame *frame, uint32_t position);

} // namespace camel::runtime
