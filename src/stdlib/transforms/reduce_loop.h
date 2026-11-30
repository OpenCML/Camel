// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A left fold as a loop. `xs->reduce<f, initial>` is the elements combined from left to right,
 *
 *     loop acc = initial for x in xs do f(acc, x)
 *
 * and when `f` is a function written where the fold is, the two compute the same value. The loop is
 * the form the rest of the derivative library lifts, cuts and transposes (elements of an array
 * carry their tangent through it, `split` has one cut for a loop), so `jvp` lifts the loop form of a
 * function that folds, and the function's lifted type, name and `with` list stay the function's own.
 * This is the one place a fold is read as a loop; there is no rule per fold.
 */

#pragma once

#include "camel/core/context/context.h"
#include "camel/runtime/graph.h"

#include <string>

namespace camel::transforms {

/// The loop form of one function, and the program that holds its graph. `graph` is null, and `why`
/// says what stopped the rewrite, when the function holds no fold this form covers.
struct ReduceLoop {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *graph = nullptr;
    std::string why;
};

/// `function` with its first `reduce` over an array (`:mark/reduce_arr`) replaced by the loop above,
/// when the function folds with a function value that captures nothing and the function holds no
/// statement and captures nothing itself. Every other node is the function's own, copied. `function`
/// is read, never changed; a function with several folds loses one per call, and the caller asks
/// again of the result.
ReduceLoop reduceLoopOf(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const camel::runtime::GCGraph &function);

} // namespace camel::transforms
