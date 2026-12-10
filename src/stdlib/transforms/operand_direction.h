// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/runtime/node_kind.h"

namespace camel::transforms {

/// Whether any value of `operands` carries a direction -- the question a walk asks before it
/// decides that a step has nothing to hand a law.
///
/// The walks ask it in three places and for reasons of their own, so the *answer* stays at the call
/// site and only the shape is here. A reverse walk asks it of a step's operands, where a direction
/// is a value with a cotangent space that is not a constant (`transpose/members/oper.cpp`), and of
/// the same operands in a loop arm, where the cotangent also has to land inside the arm
/// (`transpose/walk.cpp`). The forward lift asks it of the tangents it has already written
/// (`jvp.cpp`), where a direction is a tangent outside the zeros the lift made. What is shared is
/// the loop and its name: nothing here decides what a direction is -- `hasDirection` does, at the
/// site whose code reads the answer, so a walk that answers differently says so where it is read.
template <class Operands, class HasDirection>
[[nodiscard]] bool anyOperandWithADirection(const Operands &operands, HasDirection hasDirection) {
    for (const camel::runtime::gc_node_ref_t operand : operands) {
        if (hasDirection(operand)) {
            return true;
        }
    }
    return false;
}

} // namespace camel::transforms