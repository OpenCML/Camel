// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "const_oracle.h"

#include "condition_oracle.h"

#include "camel/core/data/base.h"
#include "camel/core/type/base.h"
#include "camel/core/type/typevar.h"

namespace camel::compile::typecheck {

namespace {

/// A constant stands for a value of its own type; a value of another type is not a value of this
/// parameter, and the fit loop reports that by its own rules.
bool valueFits(const ConstValue &value, camel::core::type::Type *declared) {
    if (declared == nullptr || containsTypeVar(declared)) {
        return true;
    }
    return value.value == nullptr || value.value->type() == nullptr ||
           declared->assignableFrom(value.value->type());
}

} // namespace

std::optional<ConstValue>
WalkConstOracle::valueOf(const gct::Node *expression, camel::core::type::Type *declared) {
    if (expression == nullptr) {
        return std::nullopt;
    }
    ConstValue value;
    if (literalConstant(expression, value)) {
        return valueFits(value, declared) ? std::optional<ConstValue>(value) : std::nullopt;
    }
    // A name the body reads is the compile-time value the walk holds for it: a `constas`
    // parameter of the instance or rest body being checked. The walk answers only for the
    // parameter itself, never for a name the body bound over it.
    if (expression->type() != gct::NodeKind::DREF || known_ == nullptr) {
        return std::nullopt;
    }
    std::optional<ConstValue> forwarded = known_(expression);
    if (!forwarded.has_value() || !forwarded->known || forwarded->value == nullptr ||
        !valueFits(*forwarded, declared)) {
        return std::nullopt;
    }
    return forwarded;
}

} // namespace camel::compile::typecheck