// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <vector>

#include "camel/core/context/frame.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

namespace camel::execute {

/// The slots of the values a construct reads from outside it: what its first round finds already
/// computed in the frame of the walk that meets the construct. A walk that runs the construct alone
/// runs in a frame of its own, so the recipe is where those values have to be, and this is the list
/// of places to take them from and put them back at: a repetition's first state, or an EACH's
/// iterable, which is one value for a sequence and two for an interval, and the upper bound of a
/// pulled tuple space whose counted components end its rounds. The plan's own record answers it;
/// nothing here reads the graph.
std::vector<camel::runtime::gc_data_idx_t>
constructInputSlots(const camel::runtime::ExecLoop &construct);
/// The slots a join's segments read from outside the join, in the order the plan recorded them.
std::vector<camel::runtime::gc_data_idx_t>
constructInputSlots(const camel::runtime::ExecJoin &construct);

/// The slots of a graph's parameters, in the order a recipe holds them: its normal ports, then its
/// with ports. A consumption of a recipe runs the producer's graph in a frame of its own, and the
/// constructs that graph is made of read those parameters where they stand, so the values are taken
/// from the frame the recipe is written in and put back in the frame the consumption runs in.
std::vector<camel::runtime::gc_data_idx_t>
recipeParameterSlots(const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph);

/// The values a recipe holds, in the order a consumption puts them back: the graph's parameters
/// first -- the constructs a producer's graph is made of read them where they stand, and a
/// consumption runs that graph in a frame of its own -- then the values the construct reads from
/// outside it (`constructInputSlots`). `parameterCount` is how many of the leading slots are the
/// graph's parameters; the rest are the construct's. Both ends of a recipe ask this one question,
/// so the writer and the opener cannot disagree about the order.
struct RecipeCaptures {
    std::vector<camel::runtime::gc_data_idx_t> slots;
    std::size_t parameterCount = 0;
};

RecipeCaptures recipeCaptureSlots(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecLoop &construct);
RecipeCaptures recipeCaptureSlots(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecJoin &construct);

/// The other end of a recipe: what the writer captured (`recipeCaptureSlots`) goes back into the
/// slots the graph and the construct read, in a frame the consumption owns. A recipe holding a
/// different number of values than those slots is refused here, once, so every back end that opens
/// a consumption says the same thing about the same recipe: a slot left without a value is a frame
/// that reads nothing where the program put something, and the reads that meet it are not the place
/// to say so. A recipe with no values at all is the same question answered with zero, not a case to
/// skip -- a construct that reads nothing outside it has no slot to leave empty.
void putRecipeCapturesBack(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecLoop &construct, const ::Tuple *captures,
    camel::core::context::Frame &frame);
void putRecipeCapturesBack(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecJoin &construct, const ::Tuple *captures,
    camel::core::context::Frame &frame);

/// The repetition that delivers its sequence as a stream and starts at the plan's position `at`, if
/// one does: what a walk hands on there is a recipe and not a run (`streams note 2.4`). One
/// reading, the plan's -- the plan made the construct deliver when it laid the graph out -- so
/// every walk asks the same question and keeps nothing of its own, and a walk that meets none goes
/// on to run the rounds where it stands.
const camel::runtime::ExecLoop *
deliveringLoopAt(const camel::runtime::ExecPlan &plan, std::size_t at);
/// The join a walk at the plan's position `at` hands on, if any: the outermost join whose first
/// segment starts at `at` and whose node stands before `limit`, which is where the walk's range
/// ends (`kNoPosition` for a walk of a whole graph or a producer's construct). A join nested in
/// another's segment begins where that segment begins, and the join a segment walk runs has its
/// node at or after the segment's end: the range tells the two apart, so a nested join is handed on
/// like any other. A walk that meets it writes its recipe into its slot and skips the whole join,
/// the way it does for a delivering loop.
const camel::runtime::ExecJoin *
deliveringJoinAt(const camel::runtime::ExecPlan &plan, std::size_t at, std::size_t limit);

/// Writes the recipe of a construct that delivers its product as a stream into the construct's own
/// slot in `frame` (`streams note 2.4`): the graph, its version, the construct, and the values the
/// construct read from outside it. Defining a stream executes nothing, so this only copies those
/// values; the rounds run when a consumer pulls, in a frame the activity of that consumption holds.
void writeRegionRecipe(
    camel::core::context::Frame &frame, const camel::runtime::ExecPlan &plan,
    const camel::runtime::ExecLoop &construct, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, bool parallelChains);
void writeJoinRecipe(
    camel::core::context::Frame &frame, const camel::runtime::ExecPlan &plan,
    const camel::runtime::ExecJoin &construct, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, bool parallelChains);

} // namespace camel::execute