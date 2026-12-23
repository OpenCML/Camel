// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/// Reading a declaration's `when` condition as a question about its type parameters.
///
/// A condition is an expression tree, not a spelling: `is_function::<T>()` is a call, `&&` and
/// `||` are branches, and `!` is the `__not__` call. The readers here answer from that tree what
/// a condition requires of a type parameter, without looking at the source text.
#pragma once

#include <set>
#include <string>

#include "camel/compile/gct/node.h"
#include "camel/core/type/typevar.h"

namespace camel::compile::gct {

namespace detail {

inline const node_ptr_t &withoutConditionWrappers(const node_ptr_t &node) {
    if (node == nullptr) {
        return node;
    }
    if (node->type() == NodeKind::EXEC && node->size() == 1) {
        return withoutConditionWrappers(node->at(0));
    }
    if (node->type() == NodeKind::NREF && node->size() == 1) {
        return withoutConditionWrappers(node->at(0));
    }
    if (node->type() == NodeKind::CAST) {
        return withoutConditionWrappers(node->at(0));
    }
    return node;
}

/// The type parameter name of a call `is_function::<T>()`, when the node is one.
inline bool functionPredicateTypeParam(const node_ptr_t &node, std::string &name) {
    const node_ptr_t &bare = withoutConditionWrappers(node);
    if (bare == nullptr || bare->type() != NodeKind::LINK) {
        return false;
    }
    const node_ptr_t &callee = bare->at(0);
    if (callee == nullptr || callee->type() != NodeKind::TAPP || callee->size() != 2 ||
        callee->at(0) == nullptr || callee->at(0)->type() != NodeKind::DREF ||
        callee->at(0)->name() != "is_function") {
        return false;
    }
    // The call must be the query itself: no value arguments.
    if (bare->size() != 1) {
        return false;
    }
    const node_ptr_t &argument = callee->at(1);
    if (argument == nullptr || argument->type() != NodeKind::TYPE) {
        return false;
    }
    const camel::core::type::Type *type = argument->dataType();
    if (type == nullptr || type->code() != camel::core::type::TypeCode::TypeVar) {
        return false;
    }
    name = static_cast<const camel::core::type::TypeVarType *>(type)->name();
    return !name.empty();
}

inline const node_ptr_t &trueArmValue(const node_ptr_t &pick) {
    // A logical branch carries its right side as the `True` arm of an `&&` (`False` of an `||`),
    // whose single child is an EXEC with the expression. The decided arm is a literal.
    const node_ptr_t &arm = pick->at(1);
    if (arm == nullptr || arm->type() != NodeKind::CASE || arm->caseType() != CaseType::True ||
        arm->size() != 1 || arm->at(0) == nullptr || arm->at(0)->type() != NodeKind::EXEC ||
        arm->at(0)->size() != 1) {
        return arm;
    }
    return arm->at(0)->at(0);
}

inline void collectRequiredFunctionTypeParams(const node_ptr_t &node, std::set<std::string> &out) {
    const node_ptr_t &bare = withoutConditionWrappers(node);
    if (bare == nullptr) {
        return;
    }
    std::string parameter;
    if (functionPredicateTypeParam(bare, parameter)) {
        out.insert(parameter);
        return;
    }
    if (bare->type() == NodeKind::PICK && bare->branchKind() == BranchKind::LogicalAnd &&
        bare->size() >= 2) {
        collectRequiredFunctionTypeParams(bare->at(0), out);
        collectRequiredFunctionTypeParams(trueArmValue(bare), out);
    }
    // `!`, `||` and every other condition require no particular type parameter to be a function:
    // a positive atom is collected only from a conjunction at the top level.
}

} // namespace detail

/// The type parameters the condition requires to be functions: the positive `is_function`
/// conjuncts of the condition. A negation or a disjunction contributes none.
inline std::set<std::string> requiredFunctionTypeParams(const node_ptr_t &condition) {
    std::set<std::string> out;
    detail::collectRequiredFunctionTypeParams(condition, out);
    return out;
}

/// Whether the whole condition is one `is_function::<T>()` call, with no boolean operation and no
/// other predicate around it. This is the pass declaration's shape, distinct from what a condition
/// requires of a type parameter when it holds.
inline bool
isSingleFunctionCondition(const node_ptr_t &condition, std::string *parameter = nullptr) {
    const node_ptr_t &bare = detail::withoutConditionWrappers(condition);
    std::string name;
    if (!detail::functionPredicateTypeParam(bare, name)) {
        return false;
    }
    if (parameter != nullptr) {
        *parameter = name;
    }
    return true;
}

} // namespace camel::compile::gct
