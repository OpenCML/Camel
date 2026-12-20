// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Whether a value of a type comes to hold a stream. A stream does (design principles 5.4), and so
 * does the step function of a stream -- a function taking nothing whose answer carries one,
 * because that is how a stream's value is spelled, so a slot of that shape starts the producer
 * again every time it is called. A tuple or a struct that holds a stream is not a value of this
 * kind: a member of one answer read twice reads two members, and neither of them starts the
 * stream.
 *
 * The graph builder and the type checker share this reading, so the capture rule the checker
 * reports and the capture port the builder still makes at the old site agree on what a stream is.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"

namespace camel::compile {

inline bool streamReadOnce(const camel::core::type::Type *type, int depth = 0) {
    using camel::core::type::FunctionType;
    using camel::core::type::TypeCode;
    if (type == nullptr || depth > 8) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Stream:
        return true;
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        return function->withTypesCount() == 0 && function->normTypesCount() == 0 &&
               streamReadOnce(function->exitType(), depth + 1);
    }
    default:
        return false;
    }
}

} // namespace camel::compile