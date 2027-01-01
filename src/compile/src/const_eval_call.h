// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Call selection for compile-time evaluation, read from the checker's records.
 *
 * The evaluator reaches a call of a named function through this entry. The selection, the type
 * bindings, the instance key and the checked body are the checker's; the call site hands the
 * evaluator the name the call writes and the record it selected, and the evaluator runs the same
 * `ConstantEvaluator` over the checked body. It holds no builder, builds no graph and chooses no
 * candidate itself.
 */

#pragma once

#include "camel/core/type/typevar.h"
#include "const_eval_scope.h"

#include <cstddef>
#include <string>
#include <vector>

namespace camel::compile::const_eval {

/// The deepest nest of calls one compile-time evaluation enters before it refuses the recursion.
inline constexpr std::size_t kMaxFoldedCallDepth = 64;

/// The record of a node: the view's record (the graph builder's tree records) or the scope's
/// records by the node's id.
const GCT::TypedTree::TypedNode *recordOf(const ConstEvalScope &scope, const GCT::node_ptr_t &node);

/// The body an evaluation runs for a selection: the record's own checked body when it is a
/// function with a body (the declaration's checked body, or the instance copy the round names),
/// else the body the stage supplies for a declaration the module cache declared from facts. This
/// is the one read of a checked body the evaluator makes; a selection that legitimately has no
/// body (a native function, an operator rule) still answers with none.
const GCT::Node *checkedBodyOf(
    const ConstEvalScope &scope, const GCT::TypedTree::ResolutionRecord &resolution,
    const GCT::TypedTree::ResolutionRecord::RoundAnswer *roundAnswer);

/// Evaluates a call of the declaration the checker selected for it. The call site gives the name
/// the call writes and the record that selection made (`target`); the evaluator selects nothing
/// itself and runs the checked body the record names. `round` is the round path the evaluation
/// stands in: the operator identity and the checked body are the ones that round's record names.
/// `arguments` are the call's ordinary arguments already evaluated, `withArguments` the values its
/// `with` operands give. A record that names no selection, or a selection with no checked body, is
/// refused through `EvalFailure`; the evaluator reports that refusal as the call's own.
camel::core::data::data_ptr_t evaluateCall(
    const GCT::node_ptr_t &call, const std::string &name, const GCT::TypedTree::TypedNode *target,
    const std::vector<camel::core::data::data_ptr_t> &arguments,
    const std::vector<camel::core::data::data_ptr_t> &withArguments, const ConstEvalScope &scope,
    const GCT::TypedTree::TypeOfRoundPath &round, const camel::core::type::type_bindings_t &vars,
    std::size_t depth, const ConstEvalRuntime &runtime, bool allowComposite);

} // namespace camel::compile::const_eval
