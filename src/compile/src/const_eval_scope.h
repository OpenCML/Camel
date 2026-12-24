// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The read-only view an evaluation gets of the stage that asks it for a value.
 *
 * The evaluator walks the construction tree and the checker's records; it does not hold a
 * builder, a graph, a diagnostic sink or a callback. The stage the evaluation belongs to makes
 * this view of the state it already owns.
 */

#pragma once

namespace camel::core::context {
class Context;
}

namespace camel::compile::const_eval {

/// What an evaluation may need outside the construction tree and its records: the runtime
/// context whose executor holds the kernel of an operator, when the evaluation is one that reads
/// a resolved operator over constants. The evaluator itself holds no runtime state.
struct ConstEvalRuntime {
    camel::core::context::Context *context = nullptr;
};

} // namespace camel::compile::const_eval
