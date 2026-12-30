// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Custom derivative rules for user functions (design principles 9.2, 9.8).
 *
 *   #vjp(rule)
 *   func f(x1, ..., xn): y { ... }
 *
 * `#vjp(rule)` is a declaration tag (`export tag vjp::<F>(rule: F) on func when
 * is_function::<F>()`): its value is the graph reference of `rule`. The GIR builder keeps that
 * graph in the reference table of f's graph (kGraphRefRule), so the frozen graph names its rule
 * directly: no rewritten copy of f, no closure capture, no side table keyed by graph identity.
 * A rule the environment tables name is a by-name entry -- the frozen graph holds the key, and
 * `Program::ruleGraphs` resolves it in the table the graph reads its names in -- so a rule of
 * another unit follows the version that unit's body load installed.
 * When f is differentiated, calls of f use the rule instead of differentiating f's body. The
 * rule returns the gradient of f's differentiable parameter, or a tuple of the gradients of its
 * differentiable parameters (in order) when it has several.
 *
 * A rule is a function of the program, not a closure: the tag carries a graph reference, so a
 * rule that captures values of the surrounding scope cannot be attached this way.
 */

#pragma once

#include "camel/core/rtdata/func.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

namespace camel::core::context {
class Context;
}

namespace camel::autodiff {

/// The rule of the function value `function`, nullptr when its declaration has no `#vjp(rule)`.
/// The rule is read from the value's closure: the rule graph is one its graph names as a
/// declaration tag (`Program::ruleGraphs`: a rule argument the environment tables name is a
/// by-name entry and resolves through the table the graph reads its names in), and the table the
/// rule resolves its names in is the value's. The closure program is built in `context`, the one
/// the value is differentiated in.
::Function *ruleOf(const ::Function *function, camel::core::context::Context &context);

/// Whether the function graph `graph` has a rule (`#vjp(rule)` on its declaration), read in the
/// program the graph runs in: a rule the tables name is a by-name entry of the reference table,
/// so the program that answers the key is what says the graph has one.
bool hasRule(const camel::runtime::Program *program, const camel::runtime::GCGraph *graph);

} // namespace camel::autodiff
