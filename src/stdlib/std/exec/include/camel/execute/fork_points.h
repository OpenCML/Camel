// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The fork points of a plan: for each repetition of the graph, the chains its rounds' body cuts
 * into and whether the rounds may be arranged freely. A repetition's rounds are the one thing the
 * region model of a plan does not cover (`camel/runtime/exec_plan.h`, `planRegions`): the plan
 * states the shape of every region a single activation runs, and a round is a region the plan
 * orders again and again. What a scheduler needs to know about it is here, in the plan, and not
 * asked of the run: which items of the body are ordered against which, how many chains that makes,
 * and whether the rounds themselves may be handed out in any order.
 *
 * The repetitions the design distinguishes are one answer each (design principles 3.6, the
 * parallel-scheduling design):
 *
 * - an EACH: its rounds have no order at all, so they split wherever their body splits, unless the
 *   space is a stream -- a stream's elements do not exist until they are asked for, so a round
 *   cannot start before the one before it has read its element -- or the EACH's sequence is
 *   delivered as a stream: a delivering EACH is one of the stream constructs of the streams
 *   design and is not a repetition that splits;
 * - a LOOP that carries no state from a round to the next and whose rounds are freely arrangeable:
 *   likewise. "Freely arrangeable" is `core.arrangeable` at the LOOP node
 *   (`camel/facts/arrangeable.h`): the node stands for its form and every region it owns, so the
 *   answer includes the condition, the body, and the form's known-termination term;
 * - every other LOOP: the rounds are a sequence and do not split.
 *
 * `each … by` is another stream construct of the design; the plan has no representation for its
 * routing yet (streams-core S7), so it is not answered here.
 *
 * The body's chains are cut the way a region's are (`plan_regions.cpp`): a chain is a maximal run
 * of items nothing can run beside, so a body of one chain runs inline and a body of two or more
 * has fork points. `ExecPlan::forkPoints` holds the answer; the record itself is declared beside
 * the plan's other records (`camel/runtime/exec_plan.h`, `PlanForkPoint`).
 */

#pragma once

#include "camel/runtime/exec_plan.h"

#include <cstdio>

namespace camel::runtime {

/// Fills `plan.forkPoints` from the plan's repetitions. Read-only over a plan already built.
void planForkPoints(const GCGraph &graph, ExecPlan &plan);

/// The plan's print of its fork points: one line per repetition, and, for a graph with none, the
/// line saying so. A plan with no repetition prints nothing but that line, so a run that asked for
/// the print of a plan that has no fork point sees one line and not a page.
void printForkPoints(const ExecPlan &plan, std::FILE *out);

} // namespace camel::runtime