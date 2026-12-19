// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type oracle: the types a written type asks the checker for -- a `typeof` operand's type and
 * a pure type-level application -- without building a graph.
 *
 * S2 reads only what the type layer can already compute on its own: the type functions
 * `TypeCallType::evaluate` accepts on concrete arguments, with no type variable, no `typeof` and
 * no guarded `match type`. Everything else stays Unknown for the later stages.
 */

#pragma once

#include "overload.h"

namespace camel::compile::typecheck {

class TypeOracle {
  public:
    virtual ~TypeOracle() = default;

    /// The type of an expression a written type asks about (`typeof e`), without building a graph.
    /// Null when this stage cannot state it. `candidate` and `known` are the declaration and the
    /// values a use has fixed, for the stages that resolve a generic or `constas` type.
    virtual camel::core::type::Type *typeOfExpression(
        const gct::Node *expression, const Candidate *candidate = nullptr,
        const ConstantBindings *known = nullptr) = 0;

    /// `type` with its `typeof` placeholders and pure type-level applications resolved as far as
    /// this stage can; null when a part cannot be stated.
    virtual camel::core::type::Type *resolveType(
        camel::core::type::Type *type, const gct::Node *writtenAt,
        const Candidate *candidate = nullptr, const ConstantBindings *known = nullptr) = 0;
};

/// A pure type-layer evaluation: a type call whose arguments are concrete and contain no guarded
/// `match type` is evaluated through the type layer's own `TypeCallType::evaluate`; a type with no
/// type call is returned as it is. Null when the type needs a value, an instance or a guard -- the
/// caller then leaves the type undecided. No graph builder is asked and nothing is recorded.
camel::core::type::Type *evaluateTypeLayer(camel::core::type::Type *type);

} // namespace camel::compile::typecheck