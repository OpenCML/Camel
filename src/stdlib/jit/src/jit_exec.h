// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The operator `jit::compile` writes where a call of a `#jit` function stood. Its kernel lives
// with the module (`module.cpp`), and the rewrite pass (`compile_pass.cpp`) needs the same
// function pointer the operator node is made with: a draft bakes the kernel into the node it
// writes (`GraphDraft::addOperNode`), so both sides name one function here.

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/operator.h"

namespace camel::jit {

/// The kernel of `jit:exec`: the callee as machine code where there is some, and as the original
/// graph, called as any function value is, where there is none.
slot_t jitExecKernel(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

} // namespace camel::jit