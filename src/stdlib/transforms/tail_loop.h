// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Tail recursion as a loop. A function whose result is `if c then B else f(...)` -- it calls itself
 * as the last thing the recursive arm does -- runs the same rounds as
 *
 *     loop s = (the parameters the call changes) while !c(s) do (the call's changed arguments)
 *
 * followed by `B` on the state the loop ends in. The two compute the same function and the loop is
 * the form the rest of the derivative library cuts and transposes (`split` has one cut for a loop
 * and refuses a recursion), so `jvp` lifts the loop form of a tail-recursive function and the
 * function's lifted type, name and `with` list stay the function's own.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_hold.h"

#include <string>

namespace camel::transforms {

/// The loop form of one function, and the program that holds its graph. `graph` is null, and `why`
/// says what stopped the rewrite, when the function is not a tail recursion this form covers.
struct TailLoop {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *graph = nullptr;
    std::string why;
    /// What the rewrite found, for the reading: how many parameters the loop carries as states and
    /// how many it leaves as invariants.
    size_t states     = 0;
    size_t invariants = 0;
};

/// The loop that computes what `function` computes, when `function` is a tail recursion of the
/// form above: its exit is the Join of an `if`, one arm is the call to `function` itself with the
/// arm's value being that call, and the other arm does not call it. A parameter the call passes on
/// unchanged is an invariant of the loop; the others are its states. The function must be pure and
/// carry no captured values. `function` is read, never changed.
TailLoop tailLoopOf(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const camel::runtime::GCGraph &function);

/// `function` with the calls to plain helper functions of the program copied as the helpers' bodies
/// (a helper that does not call itself, runs no statement and holds no loop), when it has any: a
/// derivative of a branch or a loop round cuts the arithmetic that stands in it, and a call to a
/// helper is a graph of its own with a cut of its own that the arm or the round cannot hold. A call
/// through a function value written in the body (a static function constant) is the same call of
/// that helper. A branch copies the function through the cut's `Half`; a loop is copied whole and
/// each call is spliced into its own region, so the round carries the arithmetic and no call.
/// `graph` is null, with `why` empty, when no call was copied. `function` is read, never changed.
TailLoop inlinedHelpersOf(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const camel::runtime::GCGraph &function);

} // namespace camel::transforms
