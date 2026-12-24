// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Call selection for compile-time evaluation, read from the checker's records.
 *
 * The evaluator reaches a call of a named function through this entry. The selection, the type
 * bindings, the instance key and the checked body are the checker's; this helper reads them from
 * the node's `ResolutionRecord` and runs the same `ConstantEvaluator` over the checked body. It
 * holds no builder, builds no graph and chooses no candidate itself.
 */

#pragma once

#include "camel/core/type/typevar.h"
#include "const_eval_scope.h"

#include <cstddef>
#include <vector>

namespace camel::compile::const_eval {

/// The deepest nest of calls one compile-time evaluation enters before it refuses the recursion.
inline constexpr std::size_t kMaxFoldedCallDepth = 64;

/// Evaluates `call` as a call of the declaration the checker selected for it. `arguments` are the
/// call's ordinary arguments already evaluated, `withArguments` the values its `with` operands
/// give. A call the record does not answer, or whose body the checker did not check, is refused
/// through `EvalFailure`; the evaluator reports that refusal as the call's own.
camel::core::data::data_ptr_t evaluateCall(
    const GCT::node_ptr_t &call, const GCT::node_ptr_t &callee,
    const std::vector<camel::core::data::data_ptr_t> &arguments,
    const std::vector<camel::core::data::data_ptr_t> &withArguments, const ConstEvalScope &scope,
    const camel::core::type::type_bindings_t &vars, std::size_t depth,
    const ConstEvalRuntime &runtime, bool allowComposite);

} // namespace camel::compile::const_eval
