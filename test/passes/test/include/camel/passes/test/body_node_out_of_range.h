// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only: a pass that hands the loop tables an execution order in which a node of a repetition's
 * body stands after the LOOP node that ends its round, and asks rebuildLoopTablesForTests what the
 * tables of that order are.
 *
 * `test::body_node_out_of_range` moves the last node of one repetition's body to the position after
 * that repetition's LOOP node:
 *
 *   test::body_node_out_of_range: graph 'f8': a node of the loop's body is put after the LOOP node
 *   that ends the round
 *
 * A round runs `[begin, position)`: the condition's range, then the body, and the node at `position`
 * ends the round. A body node at or after `position` would run after the round it belongs to, so the
 * check that reads the body's nodes out of the graph (`checkLoopBodyRanges`) must refuse the order
 * and name the node and the range it was measured against. The line above says which graph and
 * which violation, and no coordinate: the node id and the position the move lands on belong to the
 * layout of the moment, and a case that pins them goes red when the layout moves while the refusal
 * still fires.
 *
 * The move is the way into that order, because nothing a program writes puts a body node there: the
 * plan's body is the range the round runs, so only an order handed over after the plan was made can
 * hold a body node outside it. The tables of that order are rebuilt by the same entry the interleave
 * case uses (`test::interleave_loop_range`, loop_range.h), and the refusal is the plan's own.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kBodyNodeOutOfRangeTestPass = "test:body_node_out_of_range";

/// The last node of a repetition's body, put after the LOOP node that ends the round.
class BodyNodeOutOfRangeTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};