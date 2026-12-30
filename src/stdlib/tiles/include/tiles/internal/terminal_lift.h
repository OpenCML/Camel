// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Hand the final state of a loop out where a program asks only for the loop's delivered sequence
// as one terminal question (its last value, or the given default when it made no round): the loop
// becomes the value its state holds, and the reader calls that stood between it and the caller are
// removed. The data the rounds computed stays where the loop computed it.

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/runtime/program_fwd.h"

namespace camel::tiles {

/// The program with every terminal reader of a loop over its delivered state sequence replaced by
/// the loop itself. A loop whose state type is not a tuple of values cannot be handed out this way
/// and is left alone; the program is returned unchanged when nothing was lifted.
const runtime::Program *
liftTerminalLoops(core::context::Context &context, const runtime::Program *program);

} // namespace camel::tiles
