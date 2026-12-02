// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What a function with `var` parameters hands back.
 *
 * A `var` parameter is a name the callee may write, and a value is not a place a callee can write
 * into: the callee takes the argument's value in and gives the value its parameter ends with out,
 * beside the value it returns, and the call site rebinds the argument's name to it. The function's
 * result type is therefore the pack of what it hands back:
 *
 *   * the declared result first, unless it is `void`;
 *   * then the final value of each `var` parameter, the `with` parameters first and the ordinary
 *     ones after them, in the order they are written.
 *
 * A pack is a tuple, always -- one value is a tuple of one -- so the pack and its parts are told
 * apart by the tuple's arity alone: it holds the declared result when it has one member more than
 * the function has `var` parameters.
 */
#pragma once

#include <vector>

#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"

namespace camel::compile {

/// The types of the `var` parameters of `type`, `with` parameters first.
inline std::vector<camel::core::type::Type *>
varParamTypesOf(const camel::core::type::FunctionType *type) {
    std::vector<camel::core::type::Type *> types;
    if (type == nullptr) {
        return types;
    }
    for (size_t i = 0; i < type->withTypesCount(); ++i) {
        if (type->withIsVarAt(i)) {
            types.push_back(type->withTypeAt(i));
        }
    }
    for (size_t i = 0; i < type->normTypesCount(); ++i) {
        if (type->normIsVarAt(i)) {
            types.push_back(type->normTypeAt(i));
        }
    }
    return types;
}

/// The result type a function hands back: `declared` first when it is not `void`, then the type of
/// each `var` parameter. `declared` alone when there is none.
inline camel::core::type::Type *packedResultOf(
    camel::core::type::Type *declared, const std::vector<camel::core::type::Type *> &varTypes) {
    if (varTypes.empty()) {
        return declared;
    }
    std::vector<camel::core::type::Type *> parts;
    if (declared != nullptr && declared->code() != camel::core::type::TypeCode::Void) {
        parts.push_back(declared);
    }
    parts.insert(parts.end(), varTypes.begin(), varTypes.end());
    return camel::core::type::TupleType::create(parts);
}

/// Whether `type`'s result type is the pack of a function with `var` parameters.
inline bool hasPackedResult(const camel::core::type::FunctionType *type) {
    if (type == nullptr || !type->hasExitType()) {
        return false;
    }
    const size_t vars = varParamTypesOf(type).size();
    if (vars == 0) {
        return false;
    }
    const camel::core::type::Type *exit = type->exitType();
    return exit != nullptr && exit->code() == camel::core::type::TypeCode::Tuple &&
           !static_cast<const camel::core::type::TupleType *>(exit)->isCell() &&
           !static_cast<const camel::core::type::TupleType *>(exit)->isTagged() &&
           static_cast<const camel::core::type::TupleType *>(exit)->size() >= vars;
}

/// The result the function declares, apart from what its `var` parameters hand back: `void` when
/// the pack holds nothing else.
inline camel::core::type::Type *declaredResultOf(const camel::core::type::FunctionType *type) {
    if (type == nullptr || !type->hasExitType()) {
        return nullptr;
    }
    if (!hasPackedResult(type)) {
        return type->exitType();
    }
    const auto *pack = static_cast<const camel::core::type::TupleType *>(type->exitType());
    return pack->size() > varParamTypesOf(type).size() ? pack->typeAt(0)
                                                      : camel::core::type::Type::Void();
}

/// Whether the pack of `type` holds the declared result as its first member.
inline bool packHoldsResult(const camel::core::type::FunctionType *type) {
    return hasPackedResult(type) &&
           static_cast<const camel::core::type::TupleType *>(type->exitType())->size() >
               varParamTypesOf(type).size();
}

} // namespace camel::compile
