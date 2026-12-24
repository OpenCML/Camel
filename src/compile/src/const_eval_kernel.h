// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The runtime-kernel face of compile-time evaluation: an operator the evaluator met over
 * constants is run through the kernel its resolved identity names. The evaluator holds no
 * builder; it needs only the context whose executor holds that kernel.
 */

#pragma once

#include "camel/compile/gct/typed_tree.h"
#include "const_eval_scope.h"

#include "camel/core/data/base.h"

#include <vector>

namespace camel::compile::const_eval {

/// Runs the kernel of the resolved native operator over the constant operands. The evaluator
/// holds no runtime context of its own: `ConstEvalRuntime` names the context whose executor holds
/// the kernel, and a call that has no resolved identity does not use this path. A kernel that
/// cannot run over these constants is refused through `EvalFailure`.
camel::core::data::data_ptr_t invokeOperatorKernel(
    const GCT::TypedTree::ResolvedOperator &identity,
    const std::vector<camel::core::data::data_ptr_t> &arguments, const ConstEvalRuntime &runtime);

} // namespace camel::compile::const_eval