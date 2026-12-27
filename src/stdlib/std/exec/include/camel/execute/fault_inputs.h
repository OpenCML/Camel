// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The question every node is asked before it runs: does one of its inputs carry a failure that
 * keeps the node from running?
 *
 * A failure is a value, and it stands in the slot of the value it is the failure of: a `T!` is
 * `Tuple(2){value, null}` for a value and `Tuple(2){zero, Error*}` for a failure
 * (camel/core/rtdata/tagged.h). So the question is asked of the slot the input's producer wrote,
 * under the producer's own declared type -- a type with no failed form cannot hold a failure, and
 * is not read.
 *
 * A failed input does not keep a node from running when the position it arrives at declares `T!`:
 * the consumer there reads the failure itself and decides for it -- the callee of a call whose
 * parameter at that position is `T!`, an operator whose chosen signature says so, the node that
 * reads the value at its own type (a `T!` value goes only into a `T!` position). That is the rule
 * `inputPositionTakesFailure` answers, and the only one: a call's position is asked of the callee's
 * ports (the plan's row for a direct call, the function value's graph for a call through a value),
 * so every back end and the JIT's blocker scan ask the same question of the same parameters.
 *
 * The answer is used in one place, `runNode` (camel/execute/operator_call.h), which every node
 * kind of every back end reaches its position through: a node one of whose inputs carries a
 * failure it does not see at that position does not run, the failure is written into the node's
 * own slot and its rows run for it. That is what makes a failed call stop the work that depended
 * on it without the failure travelling as an exception through the stack.
 *
 * It is a function of its own, and not a template in the header it is used from, so that the back
 * ends that include that header pay for a call and not for the operator table and the frozen
 * graph's record layout (`operator_call.h` is included by every back end's hot translation unit;
 * the declarations it reads live in exec_plan.cpp with the rest of the plan's readers).
 */

#pragma once

#include "camel/core/rtdata/base.h"
#include "camel/runtime/exec_plan.h"

#include <optional>
#include <utility>

namespace camel::core::context {
class Frame;
} // namespace camel::core::context

namespace camel::execute {

/// Whether the input at `index` of the node's `with` list (`with` true) or of its norm list
/// (`with` false) is a failure the consumer itself sees: the consumer's parameter at that position
/// declares a fallible (`T!`) type.
///
/// The consumer is the callee for a call: a direct call's callee is the one the plan read off when
/// it built the call (`ExecPlan::directCallParamFallible`), and a call through a function value
/// names its callee in the function value its first `with` input holds, whose graph's ports are
/// asked (`frame` is the frame the node runs in; null when the reader has none). It is the
/// operator's chosen signature for an operator node, and the node's own type for every other kind
/// of node -- a `T!` value reaches a node only at a `T!` position. A position whose consumer
/// cannot be named (a call through a function value with no frame, a callee with no such port)
/// is not shown to see the failure.
bool inputPositionTakesFailure(
    const camel::runtime::ExecPlan &plan, const camel::core::context::Frame *frame,
    camel::runtime::gc_node_ref_t node, bool with, size_t index);

/// Whether the input's producer wrote a value that can be a failure: only an input whose producer's
/// declared type has a failed form holds one. Both the gate (`faultAmongInputs`) and the JIT's
/// blocker scan (`collectBlockers`) ask this, so which inputs can carry a failure is not two
/// statements of it.
bool inputMayHoldFailure(const camel::runtime::ExecPlan &plan, camel::runtime::gc_node_ref_t input);

/// The failure an input of `node` carries that the node does not see at its position, with the
/// plan's slot for the node's own value, or nothing when every failed input arrives at a position
/// the consumer reads as `T!` (or no input carries one). The first such input in the order the
/// node reads them (Norm, then With) is the one answered. `node` must be a node of `plan.graph`.
///
/// An operator whose declaration says it was written to see a failed input and decide for it
/// (`OperatorTable::declareHandlesFaults`) is not answered: reading which arm a value is belongs
/// to it. The declaration is read only once a failure was found, so the path where nothing failed
/// holds no lookup and no lock. A frame with no recorded fault is answered at once, before any
/// input of the node is looked at.
std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>> faultAmongInputs(
    const camel::runtime::ExecPlan &plan, camel::core::context::Frame &frame,
    camel::runtime::gc_node_ref_t node);

} // namespace camel::execute