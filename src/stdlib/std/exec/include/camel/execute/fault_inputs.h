// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The question every node is asked before it runs: does one of its inputs carry a failure?
 *
 * A failure is a value, and it stands in the slot of the value it is the failure of: a `T!` is
 * `Tuple(2){value, null}` for a value and `Tuple(2){zero, Error*}` for a failure
 * (camel/core/rtdata/tagged.h). So the question is asked of the slot the input's producer wrote,
 * under the producer's own declared type -- a type with no failed form cannot hold a failure, and
 * is not read.
 *
 * The answer is used in one place, `runNode` (camel/execute/operator_call.h), which every node
 * kind of every back end reaches its position through: a node one of whose inputs carries a
 * failure does not run, the failure is written into the node's own slot and its rows run for it.
 * That is what makes a failed call stop the work that depended on it without the failure
 * travelling as an exception through the stack.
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

/// The failure an input of `node` carries, with the plan's slot for the node's own value, or
/// nothing when no input carries one. The first failed input in the order the node reads them
/// (Norm, then With) is the one answered. `node` must be a node of `plan.graph`.
///
/// A node whose operator says it was written to see a failed input and decide for it
/// (`OperatorTable::declareHandlesFaults`) is not answered: reading which arm a value is belongs
/// to it. The declaration is read only once a failure was found, so the path where nothing failed
/// holds no lookup and no lock.
std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>> faultAmongInputs(
    const camel::runtime::ExecPlan &plan, camel::core::context::Frame &frame,
    camel::runtime::gc_node_ref_t node);

} // namespace camel::execute