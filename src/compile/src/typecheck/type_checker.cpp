// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type-checking stage's coverage so far: the expressions whose type the construction tree
 * itself states -- a literal's own type, a cast's target, a lambda's written function type -- and
 * the positions whose type it states: a cast or a declaration annotation (CAST.targetType), a
 * function body's declared exit type, and the positions control flow hands down -- a function
 * body's tail and its direct returns, the tail of a block or an arm, an `if` condition, a `case`
 * guard, the arms of a branch at the branch's position. The records are the complete types of
 * those nodes and the expectations those positions give; they are kept in Tree::typed() under the
 * tree's node numbers.
 *
 * The stage reports nothing yet, and every type decision this coverage reads is still made by the
 * graph builder on the same written types: the records are what `Builder::expectedExitTypeHere`,
 * `Builder::tailPositionType` and the expected-type channel give the same nodes, so a disagreement
 * would show as a snapshot difference rather than as a new diagnostic. Names, calls, operators,
 * generics, the `typeof` forms and the entry of a literal into its position are not covered yet.
 */

#include "camel/compile/typecheck/type_checker.h"

#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/gct/types.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/operator_names.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/phase_timer.h"

namespace camel::compile::typecheck {

namespace {

using camel::core::type::Type;
using camel::core::type::TypeCode;

/// A type the stage can read as it is written: no type variable (which an instance binds), no
/// unresolved `typeof`, and no type function left to apply. Everything else is checked by the
/// stage that knows the instance or the operand.
bool isConcrete(Type *type) {
    return type != nullptr && !camel::core::type::containsTypeVar(type) &&
           !camel::core::type::containsTypeCall(type) && !gct::hasTypeOfPlaceholder(type);
}

/// Whether a position of this type takes no value (the graph builder's `isVoidGraphExitType`).
bool takesNoValue(Type *type) { return type == nullptr || type->code() == TypeCode::Void; }

/// The `null` literal the graph builder compares a name with (`Builder::isNullLiteral`).
bool isNullLiteral(const gct::node_ptr_t &expr) {
    return expr != nullptr && expr->type() == gct::NodeKind::DATA && expr->data() != nullptr &&
           expr->data()->type() != nullptr && expr->data()->type()->code() == TypeCode::Void;
}

bool isLogicalPick(const gct::node_ptr_t &expr, gct::BranchKind kind) {
    return expr != nullptr && expr->type() == gct::NodeKind::PICK && expr->branchKind() == kind;
}

/// The right side of the `&&` / `||` branch `pick` (see `GCT::BranchKind` for its layout).
gct::node_ptr_t rightSideOf(const gct::node_ptr_t &pick) {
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
bool nullTestOf(const gct::node_ptr_t &expr) {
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
/// (`Builder::collectNullTests`): such an `if` takes the condition-pick path, where its condition
/// is not the `bool` position of an ordinary `if`.
bool conditionTestsNull(const gct::node_ptr_t &expr) {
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

} // namespace

struct TypeChecker::Impl {
    gct::Tree &tree;
    camel::core::error::diagnostics_ptr_t diagnostics;
    gct::TypedTree *typed = nullptr;
    size_t visited        = 0;
    size_t typedCount     = 0;
    size_t expectedCount  = 0;

    /// Where a node stands: the graph builder's expected-type channel (`expectedValueType_`), the
    /// block it is written in, and whether anything takes its value.
    struct Place {
        Type *expected      = nullptr; // the position the node stands at
        bool atFunctionBody = false;   // a `return` here gives the function's exit (currentBlock_)
        Type *declaredExit  = nullptr; // the function's declared exit type, when concrete
        bool dropped        = false;   // nothing takes the value (unusedStatement_ == the node)
    };

    Impl(gct::Tree &treeIn, camel::core::error::diagnostics_ptr_t diagnosticsIn)
        : tree(treeIn), diagnostics(std::move(diagnosticsIn)), typed(&treeIn.typed()) {}

    void recordType(const gct::node_ptr_t &node, Type *type) {
        if (node == nullptr || type == nullptr) {
            return;
        }
        const gct::Tree::NodeId id = tree.idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return;
        }
        gct::TypedTree::TypedNode &record = typed->entry(id);
        if (record.type == nullptr) {
            ++typedCount;
        }
        record.type = type;
    }

    void recordExpected(const gct::node_ptr_t &node, Type *expected) {
        if (node == nullptr || expected == nullptr) {
            return;
        }
        const gct::Tree::NodeId id = tree.idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return;
        }
        gct::TypedTree::TypedNode &record = typed->entry(id);
        if (record.expected == nullptr) {
            ++expectedCount;
        }
        record.expected = expected;
    }

    Type *recordedTypeOf(const gct::node_ptr_t &node) const {
        if (node == nullptr) {
            return nullptr;
        }
        const gct::Tree::NodeId id = tree.idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return nullptr;
        }
        const gct::TypedTree::TypedNode *record = typed->find(id);
        return record == nullptr ? nullptr : record->type;
    }

    /// A literal's own type: the type its data was made with. One whose data still names the
    /// expressions its elements compute has no type of its own yet.
    void walkData(const gct::node_ptr_t &node, Type *expected) {
        if (expected != nullptr) {
            recordExpected(node, expected);
        }
        const auto &data = node->data();
        if (data == nullptr || data->type() == nullptr) {
            return;
        }
        if (camel::core::type::isComposite(data->type()->code())) {
            const auto composed = std::dynamic_pointer_cast<camel::core::data::CompositeData>(data);
            if (composed != nullptr && !composed->resolved()) {
                return;
            }
        }
        if (const auto *spreads = gct::Tree::of(node)->spreadItemsOf(data);
            spreads != nullptr && !spreads->empty()) {
            return;
        }
        recordType(node, data->type());
    }

    /// `let x: T = e` and `e as T` are one node: the target type is the position's expectation
    /// for the value, and the node's own type.
    void walkCast(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const gct::node_ptr_t &operand = node->size() > 0 ? node->at(0) : nullptr;
        if (Type *target = node->targetType(); isConcrete(target)) {
            recordType(node, target);
            if (operand != nullptr) {
                recordExpected(operand, target);
                walk(operand, Place{target, place.atFunctionBody, place.declaredExit, false});
            }
            return;
        }
        if (operand != nullptr) {
            walk(operand, Place{nullptr, place.atFunctionBody, place.declaredExit, false});
        }
    }

    /// Function declarations and lambdas. A generic template's body is checked when it is
    /// instantiated; a rule's binding function is a value the rule's own selection makes.
    void walkFunction(const gct::node_ptr_t &node, Type *position) {
        if (node->nativeDeclaration() || node->size() < 2 || node->ruleBinding()) {
            return;
        }
        Type *declared = node->at(0) != nullptr ? node->at(0)->dataType() : nullptr;
        auto *funcType = camel::core::type::asFunctionType(declared);
        if (funcType == nullptr || !isConcrete(declared) || funcType->hasRest() ||
            funcType->hasConstas() || funcType->hasWithRest() ||
            gct::Tree::of(node)->headTypeParamsOf(node) != nullptr) {
            return;
        }
        if (node->name().empty()) {
            // A lambda's value is the function type it writes (design principles 3.9, 5.9): the
            // parameters it leaves unwritten and the result the position decides stay the graph
            // builder's until the body check and the call moves.
            recordType(node, declared);
        }
        Type *declaredExit          = funcType->hasExitType() && isConcrete(funcType->exitType())
                                          ? funcType->exitType()
                                          : nullptr;
        // A lambda written where the position takes no value (`with <f: (item: int) => void>`)
        // drops the value its body ends with (`Builder::visitFuncNode`, droppedByPosition_).
        bool dropsBodyValue = false;
        if (node->name().empty() && !funcType->hasExitType() && position != nullptr &&
            position->code() == TypeCode::Function) {
            const auto *expectedFunc = camel::core::type::asFunctionType(position);
            dropsBodyValue           = expectedFunc != nullptr && expectedFunc->hasExitType() &&
                                       takesNoValue(expectedFunc->exitType());
        }
        const gct::node_ptr_t &body = node->at(1);
        if (body != nullptr) {
            if (body->type() == gct::NodeKind::EXEC) {
                walkExec(body, Place{nullptr, true, declaredExit, dropsBodyValue}, declaredExit);
            } else {
                if (declaredExit != nullptr) {
                    recordExpected(body, declaredExit);
                }
                walk(body, Place{declaredExit, false, nullptr, false});
            }
        }
        // Whatever the function node carries after its type and body (its decorators, when it
        // has any) is walked for the leaves in it, in no declared position.
        for (size_t i = 2; i < node->size(); ++i) {
            walk(node->at(i), Place{});
        }
    }

    /// A `return`'s value stands in the position `Builder::expectedExitTypeHere` gives the exit:
    /// at the function's body its declared exit type, in a block or an arm the position the
    /// construct stands at. Every other exit carries no position here.
    void walkExit(const gct::node_ptr_t &node, const Place &place) {
        Type *exitExpected = nullptr;
        if (node->exitType() == ExitType::Return) {
            exitExpected = place.atFunctionBody ? place.declaredExit : place.expected;
        }
        if (exitExpected != nullptr) {
            recordExpected(node, exitExpected);
            if (node->size() > 0) {
                const gct::node_ptr_t &value = node->at(0);
                recordExpected(value, exitExpected);
                walk(value, Place{exitExpected, place.atFunctionBody, place.declaredExit, false});
            }
            return;
        }
        for (size_t i = 0; i < node->size(); ++i) {
            walk(node->at(i), Place{});
        }
    }

    /// The statements of a block (`Builder::visitExecNode`): a statement whose value nothing
    /// takes is in no position; the last statement of a function body or an arm stands at the
    /// tail position the body was given; a name that binds and a named function declaration are
    /// not the block's value. The block's own value type is the tail's when it hands one on.
    void walkExec(const gct::node_ptr_t &node, const Place &place, Type *tailExpected) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        if (node->operands()) {
            // An operand scope (the elements of a literal, the names of a declaration) is in the
            // position of the element or field it builds: it keeps that position rather than
            // taking the reset a statement's position takes.
            for (size_t i = 0; i < node->size(); ++i) {
                walk(node->at(i), Place{place.expected, false, nullptr, false});
            }
            return;
        }
        const bool valueDropped  = place.dropped;
        const auto declarationAt = [&](size_t index) {
            const gct::node_ptr_t &child = node->at(index);
            return child->type() == gct::NodeKind::FUNC && !child->name().empty();
        };
        const auto hasValueAfter = [&](size_t index) {
            for (size_t j = index + 1; j < node->size(); ++j) {
                if (!declarationAt(j)) {
                    return true;
                }
            }
            return false;
        };
        const bool tailDropsValue = tailExpected != nullptr && takesNoValue(tailExpected);
        for (size_t i = 0; i < node->size(); ++i) {
            const gct::node_ptr_t &child = node->at(i);
            const bool last              = i + 1 == node->size();
            const bool declaration       = declarationAt(i);
            const bool bindsAName =
                child->type() == gct::NodeKind::NREF || child->type() == gct::NodeKind::VARI;
            const bool tailPosition =
                tailExpected != nullptr && last && !declaration && !(bindsAName && tailDropsValue);
            const bool unused   = valueDropped || hasValueAfter(i);
            Type *childExpected = tailPosition ? tailExpected : nullptr;
            // A block written inside a body is a block of its own (design principles 7.3): a
            // `return` in it gives its value, not the function's.
            const bool childBody = child->type() != gct::NodeKind::EXEC && place.atFunctionBody;
            walk(child, Place{childExpected, childBody, place.declaredExit, unused});
            // A `return` of this block is the block's value; nothing after it is reached.
            if (child->type() == gct::NodeKind::EXIT && child->exitType() == ExitType::Return) {
                break;
            }
        }
        // The block's value type: `void` when nothing takes its value, otherwise the type its
        // last value statement records (a name, a call or a `return` has none yet).
        Type *blockType = nullptr;
        if (valueDropped || (tailExpected != nullptr && takesNoValue(tailExpected)) ||
            (place.expected != nullptr && takesNoValue(place.expected))) {
            blockType = Type::Void();
        } else {
            for (size_t i = node->size(); i > 0; --i) {
                const gct::node_ptr_t &statement = node->at(i - 1);
                if (statement->type() == gct::NodeKind::FUNC && !statement->name().empty()) {
                    continue; // a function declaration is a statement, not a value
                }
                blockType = recordedTypeOf(statement);
                break;
            }
        }
        if (blockType != nullptr) {
            recordType(node, blockType);
        }
    }

    /// A branch arm's body (`Builder::visitBodyNode(arm.exec)`): it stands at the branch's
    /// position, and its own tail is that position.
    void walkArmExec(const gct::node_ptr_t &exec, Type *position) {
        if (exec == nullptr) {
            return;
        }
        if (exec->type() == gct::NodeKind::EXEC) {
            ++visited;
            walkExec(exec, Place{position, false, nullptr, false}, position);
        } else {
            walk(exec, Place{position, false, nullptr, false});
        }
    }

    /// The value type of a branch: `void` when it hands none on (an `if` without `else`, a
    /// position that takes no value, a statement whose value the block drops), else the
    /// `joinTypes` fold of its arms' value types; unrecorded when any arm's type is.
    void recordJoinType(const gct::node_ptr_t &node, const Place &place) {
        if (node->size() < 2) {
            return;
        }
        const gct::node_ptr_t &first = node->at(1);
        const gct::node_ptr_t &last  = node->at(node->size() - 1);
        bool valueless               = false;
        if (first != nullptr && first->caseType() == gct::CaseType::True) {
            // An `if` without `else`, or whose `else` is empty, has no value (design
            // principles 3.7).
            valueless =
                !(last != nullptr && last->caseType() == gct::CaseType::Else && last->size() == 1 &&
                  last->at(0) != nullptr && last->at(0)->size() > 0);
        }
        if (valueless || place.dropped ||
            (place.expected != nullptr && takesNoValue(place.expected))) {
            recordType(node, Type::Void());
            return;
        }
        Type *joined = nullptr;
        for (size_t i = 1; i < node->size(); ++i) {
            const gct::node_ptr_t &armCase = node->at(i);
            if (armCase == nullptr || armCase->size() == 0) {
                return;
            }
            const gct::node_ptr_t &exec = armCase->at(armCase->size() - 1);
            Type *armType               = recordedTypeOf(exec);
            if (armType == nullptr) {
                return; // unrecorded: the graph builder's answer stands
            }
            if (joined == nullptr) {
                joined = armType;
            } else {
                joined = camel::core::type::joinTypes(joined, armType);
                if (joined == nullptr) {
                    return;
                }
            }
        }
        if (joined != nullptr) {
            recordType(node, joined);
        }
    }

    /// A branch (`if`, `match`, `&&`, `||`): the arms stand at the branch's position, the `if`
    /// condition and the `case` guards are `bool`, and the branch's value is `void` when it hands
    /// none on, else the join of its arms' values (`Builder::visitPickNode`, `buildBranch`).
    void walkPick(const gct::node_ptr_t &node, const Place &place) {
        const auto kind = node->branchKind();
        if (kind == gct::BranchKind::NullThen || kind == gct::BranchKind::ErrorThen ||
            kind == gct::BranchKind::Unwrap) {
            // `a ?? b`, `a !! b` and `x!`: the right side stands in the left side's payload type,
            // which only the value's type answers -- the graph builder's to read until names are.
            for (size_t i = 0; i < node->size(); ++i) {
                walk(node->at(i), Place{});
            }
            return;
        }
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        if (kind == gct::BranchKind::LogicalAnd || kind == gct::BranchKind::LogicalOr) {
            // The operands of `&&` and `||` are `bool` whatever the expression's position wants
            // (`Builder::visitConditionPickNode`, operandScope).
            Type *const boolType = Type::Bool();
            walk(node->at(0), Place{boolType, place.atFunctionBody, place.declaredExit, false});
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &armCase = node->at(i);
                if (armCase != nullptr && armCase->size() > 0) {
                    walkArmExec(armCase->at(0), boolType);
                }
            }
            recordJoinType(node, place);
            return;
        }
        // `Cond`: an `if` (the first case is `true`) or a `match`.
        const bool ifBranch = node->size() > 1 && node->at(1) != nullptr &&
                              node->at(1)->caseType() == gct::CaseType::True;
        if (ifBranch) {
            if (conditionTestsNull(node->at(0))) {
                // An `if` whose condition compares names with `null` is a condition pick: its
                // condition is read as the branch's position, not as `bool` (or as the tag test
                // the builder makes); its arms stand at the branch's position.
                walk(
                    node->at(0),
                    Place{place.expected, place.atFunctionBody, place.declaredExit, false});
            } else {
                // The condition of an `if` is a `bool` (design principles 3.7): the position's
                // type does not reach into it.
                walk(
                    node->at(0),
                    Place{Type::Bool(), place.atFunctionBody, place.declaredExit, false});
            }
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &armCase = node->at(i);
                if (armCase != nullptr && armCase->size() > 0) {
                    walkArmExec(armCase->at(0), place.expected);
                }
            }
        } else {
            // A `match`: the value matched is of its own type; a guard is a `bool`.
            walk(node->at(0), Place{});
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &caseNode = node->at(i);
                if (caseNode == nullptr) {
                    continue;
                }
                if (const gct::node_ptr_t guard = tree.caseGuardOf(caseNode); guard != nullptr) {
                    recordExpected(guard, Type::Bool());
                    walk(
                        guard,
                        Place{Type::Bool(), place.atFunctionBody, place.declaredExit, false});
                }
                if (caseNode->size() > 0) {
                    walkArmExec(caseNode->at(caseNode->size() - 1), place.expected);
                }
            }
        }
        recordJoinType(node, place);
    }

    void walk(const gct::node_ptr_t &node, const Place &place) {
        if (node == nullptr) {
            return;
        }
        ++visited;
        switch (node->type()) {
        case gct::NodeKind::DATA:
            walkData(node, place.expected);
            return;
        case gct::NodeKind::CAST:
            walkCast(node, place);
            return;
        case gct::NodeKind::FUNC:
            if (place.expected != nullptr) {
                recordExpected(node, place.expected);
            }
            walkFunction(node, place.expected);
            return;
        case gct::NodeKind::EXIT:
            walkExit(node, place);
            return;
        case gct::NodeKind::EXEC:
            walkExec(node, place, nullptr);
            return;
        case gct::NodeKind::PICK:
            walkPick(node, place);
            return;
        // A type expression, a static form and a decorator application are checked by the
        // stage that reads them; their operands are not runtime expressions in a position here.
        case gct::NodeKind::TYPE:
        case gct::NodeKind::SFOR:
        case gct::NodeKind::SACC:
        case gct::NodeKind::SCOMP:
        case gct::NodeKind::SLOOP:
        case gct::NodeKind::SPRD:
        case gct::NodeKind::TMTCH:
        case gct::NodeKind::TCASE:
        case gct::NodeKind::EXPT:
        case gct::NodeKind::ANNO:
        case gct::NodeKind::DECL:
            return;
        default:
            if (place.expected != nullptr) {
                recordExpected(node, place.expected);
            }
            for (size_t i = 0; i < node->size(); ++i) {
                // A node written directly in the function body (a condition, an operand) is still
                // in the function's exit scope; a block written in an expression (a loop's or a
                // `with`'s body) is a block of its own, and this walker keeps its records unset.
                const bool childBody =
                    node->at(i)->type() != gct::NodeKind::EXEC && place.atFunctionBody;
                walk(node->at(i), Place{nullptr, childBody, place.declaredExit, false});
            }
            return;
        }
    }

    void run() {
        const gct::node_ptr_t root = tree.root();
        if (root == nullptr) {
            return;
        }
        walk(root, Place{});
        camel::utils::phase::count("typecheck.nodes", visited);
        camel::utils::phase::count("typecheck.typed", typedCount);
        camel::utils::phase::count("typecheck.expected", expectedCount);
    }
};

TypeChecker::TypeChecker(gct::Tree &tree, camel::core::error::diagnostics_ptr_t diagnostics)
    : impl_(std::make_unique<Impl>(tree, std::move(diagnostics))) {}

TypeChecker::~TypeChecker() = default;

void TypeChecker::check() { impl_->run(); }

} // namespace camel::compile::typecheck