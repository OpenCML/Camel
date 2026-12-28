// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type oracle: the types a written type asks the checker for -- a `typeof` operand's type and
 * a pure type-level application -- without building a graph.
 *
 * The checker's adapter asks the type layer's pure evaluation (a top-level `TypeCallType::evaluate`
 * on concrete arguments) and a `typeof` whose operand's type the walk records. A composite holding
 * a type call, `expandTypePacks`, a guarded `match type` and a type read in a local scope are the
 * full type-layer adapter's work, so this stage leaves them Unknown.
 *
 * The interface was declared first with no caller; the minimal adapter now asks it from the call,
 * predicate and explicit-type paths, and the full type-layer adapter belongs to the later change.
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

/// Whether a type's outside is known even when a part inside it is not: `Match<rules>[]` is an
/// array whatever its element becomes, and a scalar says what it is. A type variable, an
/// unevaluated type application, a guarded `match type`, a type constructor and a static error
/// leave the outside open. A match-type case that names a shape reads only the outside; a case
/// that names a type reads the whole type and waits for the open part.
bool typeOutsideStated(const camel::core::type::Type *type);

} // namespace camel::compile::typecheck