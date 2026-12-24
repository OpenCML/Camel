// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>

namespace camel::core::type {
class Type;
}

namespace camel::core::tag {

enum class ParamTypeKind : uint8_t {
    /// A type a tag may carry as a compile-time value.
    Value,
    /// A function type, written out or selected by the declaration's condition.
    Function,
    /// A type parameter the condition does not select as a function. It is a legitimate result,
    /// not a failure: the reader of the tag refuses it where the tag is written.
    TypeParameter,
    /// The ordinary type resolver did not resolve the parameter's written type. A core tag whose
    /// prelude was not read is also unresolved.
    Unresolved,
};

/// The result of resolving one parameter type of a tag declaration. The declaration's module
/// resolves it once, with the ordinary type resolver, and stores it beside that declaration;
/// every reader of the tag reads this record instead of reading the written type again.
struct ParamType {
    ParamTypeKind kind            = ParamTypeKind::Unresolved;
    camel::core::type::Type *type = nullptr;
};

} // namespace camel::core::tag
