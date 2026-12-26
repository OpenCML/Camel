// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A generic function value passed to a generic receiver: the type its position has for the
 * receiver's arguments, and the hidden binding that keeps two such values apart in the common
 * instance table.
 */

#pragma once

#include "camel/core/type/typevar.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::compile {

/// The name of the binding a generic receiver carries for one of its generic-function parameters.
/// The value is the concrete function type the parameter's generic function type takes at the
/// receiver's own type arguments; it is part of the instance key, so a receiver specialized for
/// one passed function type is not the instance of another. Both the type checker and the graph
/// builder write it, and both read the same parameter names and receiver type arguments.
inline std::string passedTemplateBindingName(std::string_view parameterName) {
    return std::string("$template:") + std::string(parameterName);
}

inline bool isPassedTemplateBinding(std::string_view name) {
    return name.starts_with("$template:");
}

/// The concrete function type of a generic function value at a receiver instance: the generic
/// function type's parameters take the receiver's type arguments, matched by name where the
/// receiver binds that name and by position otherwise. Null when a parameter cannot be given a
/// type; then the position stays a generic function type and the call says so.
inline camel::core::type::Type *applyGenericFunctionValueType(
    const camel::core::type::TypeFunctionType *typeFunction,
    const camel::core::type::type_bindings_t &bindings,
    const std::vector<std::string> &receiverParameters) {
    if (typeFunction == nullptr || !typeFunction->functionValue()) {
        return nullptr;
    }
    camel::core::type::type_vec_t arguments;
    arguments.reserve(typeFunction->params().size());
    for (size_t i = 0; i < typeFunction->params().size(); ++i) {
        if (typeFunction->isValueParam(i)) {
            return nullptr;
        }
        camel::core::type::Type *bound =
            camel::core::type::findTypeBinding(bindings, typeFunction->params()[i]);
        if (bound == nullptr && i < receiverParameters.size()) {
            bound = camel::core::type::findTypeBinding(bindings, receiverParameters[i]);
        }
        if (bound == nullptr) {
            return nullptr;
        }
        arguments.push_back(bound);
    }
    camel::core::type::Type *applied = typeFunction->apply(arguments);
    if (applied == nullptr || camel::core::type::containsTypeVar(applied)) {
        return nullptr;
    }
    return applied;
}

/// The receiver's signature with each generic-function parameter it receives replaced by the
/// concrete function type that parameter has in this instance. The type checker and the graph
/// builder both start from the declared signature and both call this, so the checked copy and the
/// graph carry one signature for one instance.
inline camel::core::type::FunctionType *withGenericFunctionParameterTypes(
    camel::core::type::FunctionType *signature,
    const std::vector<std::pair<std::string, camel::core::type::Type *>> *overrides) {
    if (signature == nullptr || overrides == nullptr || overrides->empty()) {
        return signature;
    }
    for (const auto &[name, type] : *overrides) {
        const size_t withCount = signature->withTypesCount();
        bool replaced          = false;
        for (size_t i = 0; i < withCount; ++i) {
            if (signature->argNameAt(i) == name) {
                signature = signature->withWithTypeAt(i, type);
                replaced  = true;
                break;
            }
        }
        if (!replaced) {
            for (size_t i = 0; i < signature->normTypesCount(); ++i) {
                if (signature->argNameAt(withCount + i) == name) {
                    signature = signature->withNormTypeAt(i, type);
                    break;
                }
            }
        }
    }
    return signature;
}

} // namespace camel::compile
