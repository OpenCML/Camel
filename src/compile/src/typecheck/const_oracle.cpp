// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "const_oracle.h"

#include "condition_oracle.h"

#include "camel/core/data/base.h"
#include "camel/core/type/base.h"
#include "camel/core/type/typevar.h"

namespace camel::compile::typecheck {

std::optional<ConstValue>
LiteralConstOracle::valueOf(const gct::Node *expression, camel::core::type::Type *declared) {
    ConstValue value;
    if (!literalConstant(expression, value)) {
        return std::nullopt;
    }
    // A literal stands for a value of the type it writes; a literal of another type is not a
    // value of this parameter, and the fit loop reports that by its own rules.
    if (declared != nullptr && !containsTypeVar(declared) && expression->data() != nullptr &&
        expression->data()->type() != nullptr &&
        !declared->assignableFrom(expression->data()->type())) {
        return std::nullopt;
    }
    return value;
}

} // namespace camel::compile::typecheck