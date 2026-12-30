// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The checker's readings of the construction tree and of written types: the predicates its walks
 * share, the `constas` `match type` guard evaluator, and the function-type rebuilds. They hold no
 * checker state.
 */

#pragma once

#include "camel/compile/gct/node.h"
#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/gct/types.h"
#include "camel/core/data/primary.h"
#include "camel/core/operator_names.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevalue.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/fault_isolation.h"
#include "camel/utils/type.h"

#include <cctype>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace camel::compile::typecheck::checker_helpers {

using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

/// A type the stage can read as it is written: no type variable, no unresolved `typeof`, and no
/// type function left to apply; the stage that knows the instance or operand checks the rest.
inline bool isConcrete(Type *type) {
    return type != nullptr && !camel::core::type::containsTypeVar(type) &&
           !camel::core::type::containsTypeCall(type) && !gct::hasTypeOfPlaceholder(type);
}

/// Whether two ordered binding lists name the same type variables with the same types.
inline bool sameTypeBindings(
    const camel::core::type::type_bindings_t &left,
    const camel::core::type::type_bindings_t &right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (size_t i = 0; i < left.size(); ++i) {
        if (left[i].first != right[i].first ||
            !camel::core::type::typeEquals(left[i].second, right[i].second)) {
            return false;
        }
    }
    return true;
}

/// The type a `try` block's exit has (`Builder`'s `tryBlockExitType`): a stream body's fallible
/// result, an already-fallible tuple, or the body's value boxed as fallible.
inline Type *tryBlockExitType(Type *bodyResult) {
    if (bodyResult == nullptr) {
        return nullptr;
    }
    if (camel::core::type::asStreamType(bodyResult) != nullptr) {
        return camel::execute::faultIsolationResultType(bodyResult);
    }
    if (bodyResult->code() == TypeCode::Tuple &&
        tt::as_ptr<camel::core::type::TupleType>(bodyResult)->isFallible()) {
        return bodyResult;
    }
    return camel::core::type::TupleType::fallible(bodyResult);
}

/// Whether a block statement is a local function declaration: a FUNC node with a name. It is a
/// statement, not a value the block hands on.
inline bool isLocalFunctionDeclaration(const gct::Node *statement) {
    return statement != nullptr && statement->type() == gct::NodeKind::FUNC &&
           !statement->name().empty();
}

/// The statement a block hands its value on through: its last statement that is not a local
/// function declaration. Null when the block has none.
inline gct::node_ptr_t blockTailStatement(const gct::Node *block) {
    if (block == nullptr) {
        return nullptr;
    }
    for (size_t i = block->size(); i > 0; --i) {
        const gct::node_ptr_t statement = block->at(i - 1);
        if (isLocalFunctionDeclaration(statement)) {
            continue;
        }
        return statement;
    }
    return nullptr;
}

/// Whether a position of this type takes no value (the graph builder's `isVoidGraphExitType`).
inline bool takesNoValue(Type *type) { return type == nullptr || type->code() == TypeCode::Void; }

/// The `null` literal the graph builder compares a name with (`Builder::isNullLiteral`).
inline bool isNullLiteral(const gct::node_ptr_t &expr) {
    return expr != nullptr && expr->type() == gct::NodeKind::DATA && expr->data() != nullptr &&
           expr->data()->type() != nullptr && expr->data()->type()->code() == TypeCode::Void;
}

inline bool isLogicalPick(const gct::node_ptr_t &expr, gct::BranchKind kind) {
    return expr != nullptr && expr->type() == gct::NodeKind::PICK && expr->branchKind() == kind;
}

/// The subscript operator's own reference (`Builder`'s `isSubscriptOperatorNode`): the DREF the
/// compiler makes for the group, not a declared name.
inline bool isSubscriptOperatorNode(const gct::node_ptr_t &node) {
    return node != nullptr && node->type() == gct::NodeKind::DREF &&
           camel::core::isSubscriptOperatorGroup(node->name());
}

/// Whether `node` is an element of a place (`v[i]` in `v[i] = e`): a LINK of three words whose
/// first is the subscript's operator word (`Builder::isElementPlace`).
inline bool isElementPlace(const gct::node_ptr_t &node) {
    return node != nullptr && node->type() == gct::NodeKind::LINK && node->size() == 3 &&
           isSubscriptOperatorNode(node->at(0));
}

/// The right side of the `&&` / `||` branch `pick` (see `GCT::BranchKind` for its layout).
inline gct::node_ptr_t rightSideOf(const gct::node_ptr_t &pick) {
    if (pick == nullptr || pick->size() < 3) {
        return nullptr;
    }
    const bool isAnd               = pick->branchKind() == gct::BranchKind::LogicalAnd;
    const gct::node_ptr_t &armCase = pick->at(isAnd ? 1 : 2);
    if (armCase == nullptr || armCase->size() == 0) {
        return nullptr;
    }
    const gct::node_ptr_t &exec = armCase->at(0);
    if (exec == nullptr || exec->size() == 0) {
        return nullptr;
    }
    return exec->at(0);
}

/// `expr` as the comparison of a name with `null`, in either order (`Builder::nullTestOf`).
inline bool nullTestOf(const gct::node_ptr_t &expr) {
    if (expr == nullptr || expr->type() != gct::NodeKind::LINK || expr->size() != 3 ||
        expr->at(0) == nullptr || expr->at(0)->type() != gct::NodeKind::DREF) {
        return false;
    }
    const std::string &op = expr->at(0)->name();
    if (!camel::core::isEqualityOperatorGroup(op) && !camel::core::isInequalityOperatorGroup(op)) {
        return false;
    }
    const bool nullFirst                = isNullLiteral(expr->at(1));
    const gct::node_ptr_t &subject      = expr->at(nullFirst ? 2 : 1);
    const gct::node_ptr_t &comparedWith = expr->at(nullFirst ? 1 : 2);
    return isNullLiteral(comparedWith) && subject != nullptr &&
           subject->type() == gct::NodeKind::DREF;
}

/// Whether a condition compares a name with `null` anywhere under `&&`, `||` and `!`
/// (`Builder::collectNullTests`): such an `if` takes the condition-pick path.
inline bool conditionTestsNull(const gct::node_ptr_t &expr) {
    if (expr == nullptr) {
        return false;
    }
    if (nullTestOf(expr)) {
        return true;
    }
    if (expr->type() == gct::NodeKind::LINK && expr->size() == 2 && expr->at(0) != nullptr &&
        expr->at(0)->type() == gct::NodeKind::DREF &&
        camel::core::isNegationOperatorGroup(expr->at(0)->name())) {
        return conditionTestsNull(expr->at(1));
    }
    if (isLogicalPick(expr, gct::BranchKind::LogicalAnd) ||
        isLogicalPick(expr, gct::BranchKind::LogicalOr)) {
        return conditionTestsNull(expr->at(0)) || conditionTestsNull(rightSideOf(expr));
    }
    return false;
}

/// Whether a written name is a compiler-made operator's name (`Builder::isOperatorName`): the wider
/// `__name__` shape the builder keeps for the operators it reads by id.
inline bool isOperatorName(const std::string &name) {
    return name.size() > 4 && name.starts_with("__") && name.ends_with("__");
}

/// The namespace path a written name states (`A::B::x` -> `A`, `B`): the parts before its own.
inline std::vector<std::string> pathOfName(const std::string &name) {
    std::vector<std::string> path;
    size_t start = 0;
    for (size_t at = name.find("::"); at != std::string::npos; at = name.find("::", start)) {
        path.push_back(name.substr(start, at - start));
        start = at + 2;
    }
    if (start == 0 || start > name.size()) {
        path.clear();
    }
    return path;
}

/// Whether a function node writes type parameters at its head: the shape a generic function
/// *value* has (a rest or `constas` function is a template too, but a headed template is the one
/// a container of generic functions can hold).
inline bool functionHasHeadTypeParams(const gct::Node *func, const gct::Tree *tree) {
    return func != nullptr && func->type() == gct::NodeKind::FUNC && tree != nullptr &&
           tree->headTypeParamsOf(func) != nullptr;
}

/// Whether a function node is a template by its written shape: type parameters at its head, a
/// rest / `constas` / `with`-pack parameter, or a type variable its declared signature keeps.
/// The fourth shape, a resource-generic function (`isResourceGenericTemplate`), is not a written
/// shape: such a body is checked at its declaration, while the name table and the graph builder
/// read it as a template of the name.
inline bool functionIsTemplateShape(const gct::Node *func, const gct::Tree *tree, Type *declared) {
    if (func == nullptr) {
        return false;
    }
    if (functionHasHeadTypeParams(func, tree)) {
        return true;
    }
    if (auto *signature = camel::core::type::asFunctionType(declared);
        signature != nullptr &&
        (signature->hasRest() || signature->hasConstas() || signature->hasWithRest())) {
        return true;
    }
    return declared != nullptr && camel::core::type::containsTypeVar(declared);
}

/// Whether a function's written signature is stated here: a concrete function type with no rest,
/// `constas`, `with`-pack parameter and no headed type parameters. A signature that is not stated
/// here is walked at its instances (a template) or read by the graph builder from the declaration
/// itself.
inline bool functionSignatureStatedHere(
    const FunctionType *funcType, Type *declared, const gct::Tree *tree, const gct::Node *func) {
    return funcType != nullptr && isConcrete(declared) && tree != nullptr &&
           tree->headTypeParamsOf(func) == nullptr && !funcType->hasRest() &&
           !funcType->hasConstas() && !funcType->hasWithRest();
}

/// Answers a `match type` guard that is a `constas` bool parameter of the instance being checked:
/// a result type written with such a guard (`ShapeOf<T, const pair>`) waits for the value the
/// call binds, and this gives the checker the builder's answer while it settles the result type.
class ConstasGuardScope {
  public:
    explicit ConstasGuardScope(const std::map<std::string, camel::core::type::TypeValue> &values)
        : previous_(camel::core::type::typeCaseGuardEvaluator()) {
        camel::core::type::typeCaseGuardEvaluator() =
            [&values, previous = previous_](
                const std::shared_ptr<const camel::core::type::TypeCaseGuard> &guard,
                camel::core::type::Type *subject,
                const camel::core::type::type_bindings_t &bindings) -> std::optional<bool> {
            if (guard != nullptr) {
                std::string_view text(guard->text);
                while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
                    text.remove_prefix(1);
                }
                while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
                    text.remove_suffix(1);
                }
                const auto found = values.find(std::string(text));
                if (found != values.end() &&
                    found->second.kind == camel::core::type::TypeValue::Kind::Bool) {
                    return found->second.truth;
                }
            }
            return previous ? previous(guard, subject, bindings) : std::nullopt;
        };
    }
    ~ConstasGuardScope() { camel::core::type::typeCaseGuardEvaluator() = std::move(previous_); }
    ConstasGuardScope(const ConstasGuardScope &)            = delete;
    ConstasGuardScope &operator=(const ConstasGuardScope &) = delete;

  private:
    camel::core::type::TypeCaseGuardEvaluator previous_;
};

/// The record of one binding a local scope holds: its kind, declaration and writability.
inline gct::TypedTree::Binding
bindingRecord(gct::TypedTree::Binding::Kind kind, const void *declaration, bool writable) {
    gct::TypedTree::Binding record;
    record.kind        = kind;
    record.declaration = declaration;
    record.writable    = writable;
    return record;
}

/// A function type with `source`'s parameters, rebuilt with the given exit and resource clause:
/// the shape a lambda's pending exit and a rule side's resource clause both rebuild. A rest,
/// `constas` or `with`-pack signature is not rebuilt; a null `exit` keeps `source`'s exit only
/// when `copySourceExit` says so.
inline FunctionType *functionTypeRebuilt(
    const FunctionType *source, Type *exit, bool copySourceExit,
    const camel::core::sem::ResourceSignature *resources) {
    if (source == nullptr || source->hasRest() || source->hasConstas() || source->hasWithRest()) {
        return nullptr;
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.setHasCompileInfo(source->hasArgNames());
    factory.setResources(resources != nullptr ? *resources : source->resources());
    if (exit != nullptr) {
        factory.setExitType(exit);
    } else if (copySourceExit && source->hasExitType()) {
        factory.setExitType(source->exitType());
    }
    const size_t withCount = source->withTypesCount();
    for (size_t i = 0; i < withCount; ++i) {
        const std::string name =
            i < source->argNamesCount() ? std::string(source->argNameAt(i)) : std::string();
        factory.addWithArg(
            name,
            source->withTypeAt(i),
            source->withIsVarAt(i),
            source->withNeedsCompileTimeAt(i));
    }
    for (size_t i = 0; i < source->normTypesCount(); ++i) {
        const size_t index = withCount + i;
        const std::string name =
            index < source->argNamesCount() ? std::string(source->argNameAt(index)) : std::string();
        factory.addNormArg(name, source->normTypeAt(i), source->normIsVarAt(i));
    }
    return factory.build();
}

/// A function type with `source`'s parameters and no exit, for a lambda whose position's exit is
/// a type variable its body settles: the body is walked against the known parameters, then fitted
/// again with the exit the body read.
inline FunctionType *functionTypeWithoutExit(const FunctionType *source) {
    FunctionType *built = functionTypeRebuilt(source, nullptr, false, nullptr);
    return built != nullptr && isConcrete(built) ? built : nullptr;
}

/// A function type with `source`'s parameters and the given exit.
inline FunctionType *functionTypeWithExit(const FunctionType *source, Type *exit) {
    if (exit == nullptr) {
        return nullptr;
    }
    return functionTypeRebuilt(source, exit, false, nullptr);
}

/// A function type with the given resource clause and everything else of `source`: the clause a
/// rule side's own body states (design principles 3.3).
inline FunctionType *functionTypeWithResources(
    const FunctionType *source, const camel::core::sem::ResourceSignature &resources) {
    return functionTypeRebuilt(source, nullptr, true, &resources);
}

/// A name's last segment: the generated side functions and their maker's references are written
/// unqualified, while a side under a namespace carries it in its name.
inline std::string lastSegmentOf(const std::string &name) {
    const size_t at = name.rfind("::");
    return at == std::string::npos ? name : name.substr(at + 2);
}

/// The name of parameter `index` of `type`, or `arg0`, ... when the signature records none.
inline std::string lambdaArgName(const FunctionType *type, size_t index) {
    return type->hasArgNames() && index < type->argNamesCount()
               ? std::string(type->argNameAt(index))
               : std::format("arg{}", index);
}

} // namespace camel::compile::typecheck::checker_helpers
