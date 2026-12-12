// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <vector>

#include "camel/core/context/frame.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

namespace camel::execute {

/// The slots of the values a construct reads from outside it: what its first round finds already
/// computed in the frame of the walk that meets the construct. A walk that runs the construct alone
/// runs in a frame of its own, so the recipe is where those values have to be, and this is the list
/// of places to take them from and put them back at: a repetition's first state, or an EACH's
/// iterable, which is one value for a sequence and two for an interval. The plan's own record
/// answers it; nothing here reads the graph.
std::vector<camel::runtime::gc_data_idx_t>
constructInputSlots(const camel::runtime::ExecLoop &construct);

/// Writes the recipe of a construct that delivers its product as a stream into the construct's own
/// slot in `frame` (`streams note 2.4`): the graph, its version, the construct, and the values the
/// construct read from outside it. Defining a stream executes nothing, so this only copies those
/// values; the rounds run when a consumer pulls, in a frame the activity of that consumption holds.
void writeRegionRecipe(
    camel::core::context::Frame &frame, const camel::runtime::ExecPlan &plan,
    const camel::runtime::ExecLoop &construct, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph);

} // namespace camel::execute