// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The operator `jit::compile` writes where a call of a `#jit` function stood. Its kernel lives
// with the module (`module.cpp`), and the rewrite pass (`compile_pass.cpp`) needs the same
// function pointer the operator node is made with: a draft bakes the kernel into the node it
// writes (`GraphDraft::addOperNode`), so both sides name one function here.

#pragma once

#include "camel/core/context/context.h"
#include "camel/core/operator.h"

namespace camel::jit {

/// The kernel of `jit:exec`. In this build it refuses: the rewrite half is here and the machine
/// code the JIT entry of a function emits is not, and a `#jit` function is never replayed on the
/// interpreter -- the refusal is the report of the promise, not a fallback.
slot_t jitExecKernel(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

} // namespace camel::jit