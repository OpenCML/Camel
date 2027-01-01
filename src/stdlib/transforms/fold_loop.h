// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A left fold as a loop. `xs->fold<f, initial>` is the elements combined from left to right,
 *
 *     loop acc = initial for x in xs do f(acc, x)
 *
 * and when `f` is a function written where the fold is, the two compute the same value. The ONNX
 * export reads a fold as this loop, because ONNX has a `Loop` and no fold; this is the export's
 * reading of a fold. The derivative library lifts a loop whose round calls a helper -- written
 * directly or through a function value -- by inlining the helper (`tail_loop`), so it reads the
 * user's loop form and a library fold through the same rule and does not call this rewrite. This is
 * the one place a fold is read as a loop for the export; there is no rule per fold.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_hold.h"

#include <string>

namespace camel::transforms {

/// The loop form of one function, and the program that holds its graph. `graph` is null, and `why`
/// says what stopped the rewrite, when the function holds no fold this form covers.
struct FoldLoop {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *graph = nullptr;
    std::string why;
};

/// `function` with its first call of the library's `fold` over an array replaced by the loop above,
/// when the function folds with a function value that captures nothing and the function holds no
/// statement and captures nothing itself. The new version of the function is edited in place, so
/// every other node is the function's own, in its region and with its waits. `function` is read,
/// never changed; a function with several folds loses one per call, and the caller asks again of
/// the result.
FoldLoop foldLoopOf(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const camel::runtime::GCGraph &function);

} // namespace camel::transforms
