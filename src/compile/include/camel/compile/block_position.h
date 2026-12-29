// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/type.h"

namespace camel::compile {

/// What the position outside a block states for the block's value, where the block's head wrote no
/// type (design `graph-editing` 1, 2): the blocks that stand at a place whose type is known -- a
/// typed `let` (src/compile/src/gct/builder_data.cpp#Builder::visitDataInto), a `return`
/// (src/compile/src/gct/builder_expr.cpp#Builder::visitValueExpecting), and an argument, whose
/// parameter declaration states the place -- all read it through this one function.
struct BlockPositionValue {
    camel::core::type::Type *value = nullptr;
    /// The type the position asks for where an edit block cannot stand: the payload the position
    /// determines, reported against the block (`EditBlockTypeNotAFunction`).
    camel::core::type::Type *refusedAgainst = nullptr;
};

/// An edit block's position states the function its commit answers for, and the block's value is
/// that position itself (`G!`); a view block's value is the position itself, whatever the body
/// delivers. The expectation itself, not its payload: an edit block's body ends with the commit,
/// whose value is `F!`, and the fault boundary adds no second `!` -- so declaring the block's
/// result `G!` is what makes the block's value `G!`. An edit block's position must state a
/// function: a payload that is one (or still holds a type variable) gives the block that type,
/// another payload gives it nothing and names what the position expects. A `void` position leaves
/// a reference edit open: the commit writes nothing back and its `void!` is read from the commit
/// when the body is built.
inline BlockPositionValue blockValueAtPosition(bool edit, camel::core::type::Type *position) {
    using namespace camel::core::type;
    if (position == nullptr) {
        return {};
    }
    Type *payload = determinedByPosition(position);
    if (payload != nullptr &&
        (!edit || tt::is_instance_of<FunctionType>(payload) || containsTypeVar(payload))) {
        return {position, nullptr};
    }
    if (edit && payload != nullptr && payload->code() != TypeCode::Void) {
        return {nullptr, payload};
    }
    return {};
}

} // namespace camel::compile
