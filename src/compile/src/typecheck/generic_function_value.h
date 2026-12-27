// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A generic function value passed to a generic receiver: the template identity its position
 * carries for the receiver's version, and the concrete type that position takes in the receiver
 * instance.
 */

#pragma once

#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typevar.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::compile {

/// The name of the binding a generic receiver carries for one of its generic-function parameters.
/// The value is the identity of the template the caller passed (its qualified name, the `with`
/// parameters its value has bound, and the module it is declared in). It is part of the instance
/// key, so a receiver specialized for one template is not the instance of another, and one
/// template is one instance however its applications type it.
inline std::string passedTemplateBindingName(std::string_view parameterName) {
    return std::string("$template:") + std::string(parameterName);
}

inline bool isPassedTemplateBinding(std::string_view name) {
    return name.starts_with("$template:");
}

/// The receiver parameter a passed-template binding stands for (`$template:f` -> `f`).
inline std::string passedTemplateParameterName(std::string_view bindingName) {
    return std::string(bindingName.substr(std::string_view("$template:").size()));
}

/// The identity text of a generic function value: the template's qualified name, the `with`
/// parameters its value binds (`with <a, b>`), and the module identity that tells two modules of
/// one name apart. The text takes no function type: what the receiver's applications do with the
/// template is what fixes their instances, and the value's own applied types are none of them.
inline std::string passedTemplateIdentityText(
    const std::string &moduleIdentity, const std::string &qualifiedName,
    const std::vector<std::string> &boundWithNames) {
    std::string text = qualifiedName;
    if (!boundWithNames.empty()) {
        text += " with <";
        for (size_t i = 0; i < boundWithNames.size(); ++i) {
            text += (i == 0 ? "" : ", ") + boundWithNames[i];
        }
        text += ">";
    }
    text += " in " + moduleIdentity;
    return text;
}

/// The identity text of a declaration a compile-time callable `with` argument names: a generic
/// template's qualified name, or an overload group's group name, in the identity of the module
/// that names it (`@entry/left.cml::twice`), the shape `typeIdentityText` gives a named type. One
/// producer: the checker and the graph builder both key a callable's expansion by this text, so
/// two same-signature declarations (`twice`, `thrice`) key two instances and one declaration
/// keys one.
inline std::string
callableIdentityText(const std::string &moduleIdentity, const std::string &name) {
    if (moduleIdentity.empty()) {
        return name;
    }
    return moduleIdentity + "::" + name;
}

/// The type that carries a template identity as a binding value. A type variable is a type with
/// no structure and no runtime value, so the identity is compared, printed and keyed as the text
/// it is, and takes part in no assignability or instantiation of a signature.
inline camel::core::type::Type *passedTemplateIdentityType(const std::string &identityText) {
    return camel::core::type::TypeVarType::create(identityText, false);
}

/// The concrete type a receiver's generic-function parameter has in its instance: the tuple of
/// the types of the template's bound `with` arguments, in declaration order. The values travel
/// through the receiver call in this tuple, and the body applies the template with them; a
/// template with no bound `with` argument carries the empty tuple.
inline camel::core::type::Type *
passedTemplateParameterType(const std::vector<camel::core::type::Type *> &boundWithTypes) {
    return camel::core::type::TupleType::create(boundWithTypes);
}

/// The receiver's signature with each generic-function parameter it receives replaced by the
/// concrete type that parameter has in this instance (the tuple of the bound `with` argument
/// types). The type checker and the graph builder both start from the declared signature and
/// both call this, so the checked copy and the graph carry one signature for one instance.
inline camel::core::type::FunctionType *withConcreteGenericValueParameters(
    camel::core::type::FunctionType *signature,
    const std::vector<std::pair<std::string, camel::core::type::Type *>> &overrides) {
    if (signature == nullptr || overrides.empty()) {
        return signature;
    }
    for (const auto &[name, type] : overrides) {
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
