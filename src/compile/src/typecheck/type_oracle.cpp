// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "type_oracle.h"

#include "camel/compile/gct/types.h"
#include "camel/core/type/base.h"
#include "camel/core/type/typecall.h"
#include "camel/utils/type.h"

#include <string>
#include <vector>

namespace camel::compile::typecheck {

using camel::core::type::Type;
using camel::core::type::TypeCallType;

Type *evaluateTypeLayer(Type *type) {
    if (type == nullptr || gct::hasTypeOfPlaceholder(type)) {
        return nullptr;
    }
    if (!camel::core::type::containsTypeCall(type)) {
        return type;
    }
    if (camel::core::type::containsTypeVar(type) ||
        camel::core::type::containsGuardedTypeMatch(type)) {
        return nullptr;
    }
    if (type->code() != TypeCallType::typeCode()) {
        // A composite holding a type call needs a field-by-field replacement; a later stage
        // extends this. Until then the whole type is undecided.
        return nullptr;
    }
    const auto *call = tt::as_ptr<TypeCallType>(type);
    std::vector<Type *> arguments;
    arguments.reserve(call->paramsSpan().size());
    for (Type *argument : call->paramsSpan()) {
        Type *resolved = evaluateTypeLayer(argument);
        if (resolved == nullptr) {
            return nullptr;
        }
        arguments.push_back(resolved);
    }
    std::string error;
    return TypeCallType::evaluate(call->name(), arguments, error);
}

} // namespace camel::compile::typecheck