// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `var` parameters of a function, for the graph builder.
 *
 * A `var` parameter is a name the callee may write, and a value is not a place a callee can write
 * into: the callee takes the argument's value in and gives the value its parameter ends with out,
 * beside the value it returns, and the call site rebinds the argument's name to it. What a graph of
 * such a function returns is `FunctionType::loweredExitType()` (the one definition of the pack: the
 * declared result unless it is `void`, then the `var` parameters in the order they are written);
 * the function's type as the source states it is unchanged.
 */
#pragma once

#include <vector>

#include "camel/core/type/composite/func.h"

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

} // namespace camel::compile
