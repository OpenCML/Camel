// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type-checking stage's first coverage: the leaves whose type the construction tree already
 * states -- scalar literals -- and the positions whose type it states -- a cast or a declaration
 * annotation (CAST.targetType) and a function body's declared exit type. The records are the
 * complete types of those nodes and the expectations those positions give; they are kept in
 * Tree::typed() under the tree's node numbers.
 *
 * The stage reports nothing yet: every type decision this coverage reads is still made by the
 * graph builder on the same inputs, so a disagreement would show as a snapshot difference rather
 * than as a new diagnostic. Later coverage moves those decisions here.
 */

#include "camel/compile/typecheck/type_checker.h"

#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/gct/types.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/phase_timer.h"

namespace camel::compile::typecheck {

namespace {

using camel::core::type::Type;

/// A type the stage can read as it is written: no type variable (which an instance binds), no
/// unresolved `typeof`, and no type function left to apply. Everything else is checked by the
/// stage that knows the instance or the operand.
bool isConcrete(Type *type) {
    return type != nullptr && !camel::core::type::containsTypeVar(type) &&
           !camel::core::type::containsTypeCall(type) && !gct::hasTypeOfPlaceholder(type);
}

} // namespace

struct TypeChecker::Impl {
    gct::Tree &tree;
    camel::core::error::diagnostics_ptr_t diagnostics;
    gct::TypedTree *typed = nullptr;
    size_t visited        = 0;
    size_t typedCount     = 0;
    size_t expectedCount  = 0;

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

    /// A literal's own type: the type its data was made with. One whose data still names the
    /// expressions its elements compute has no type of its own yet.
    void walkData(const gct::node_ptr_t &node) {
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
    void walkCast(const gct::node_ptr_t &node, Type *expected) {
        if (expected != nullptr) {
            recordExpected(node, expected);
        }
        const gct::node_ptr_t &operand = node->size() > 0 ? node->at(0) : nullptr;
        if (Type *target = node->targetType(); isConcrete(target)) {
            recordType(node, target);
            if (operand != nullptr) {
                recordExpected(operand, target);
                walk(operand, target);
            }
            return;
        }
        if (operand != nullptr) {
            walk(operand, nullptr);
        }
    }

    /// Function declarations and lambdas. A generic template's body is checked when it is
    /// instantiated; a rule's binding function is a value the rule's own selection makes.
    void walkFunction(const gct::node_ptr_t &node) {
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
        Type *declaredExit          = funcType->hasExitType() && isConcrete(funcType->exitType())
                                          ? funcType->exitType()
                                          : nullptr;
        const gct::node_ptr_t &body = node->at(1);
        if (body != nullptr) {
            if (body->type() == gct::NodeKind::EXEC) {
                walkFunctionBody(body, declaredExit);
            } else {
                if (declaredExit != nullptr) {
                    recordExpected(body, declaredExit);
                }
                walk(body, declaredExit);
            }
        }
        // Whatever the function node carries after its type and body (its decorators, when it
        // has any) is walked for the leaves in it, in no declared position.
        for (size_t i = 2; i < node->size(); ++i) {
            walk(node->at(i), nullptr);
        }
    }

    /// The direct statements of a function body. A direct `return` and the body's last
    /// statement stand in the declared exit type's position, the one
    /// `Builder::expectedExitTypeHere` and `Builder::tailPositionType` read. A statement that
    /// binds a name is not in that position, and a `return` of a block inside the body is the
    /// block's value, not the function's.
    void walkFunctionBody(const gct::node_ptr_t &body, Type *declaredExit) {
        for (size_t i = 0; i < body->size(); ++i) {
            const gct::node_ptr_t &child = body->at(i);
            const bool last              = i + 1 == body->size();
            if (declaredExit != nullptr && child->type() == gct::NodeKind::EXIT &&
                child->exitType() == ExitType::Return) {
                recordExpected(child, declaredExit);
                if (child->size() > 0) {
                    const gct::node_ptr_t &value = child->at(0);
                    recordExpected(value, declaredExit);
                    walk(value, declaredExit);
                }
                continue;
            }
            if (last && declaredExit != nullptr && tailCarriesValue(child)) {
                recordExpected(child, declaredExit);
                walk(child, declaredExit);
                continue;
            }
            walk(child, nullptr);
        }
    }

    /// Whether the last statement of a function body is the value the body hands on: not a
    /// declaration of a name or a function, not a type-level construct, and not a `return` of
    /// another kind.
    static bool tailCarriesValue(const gct::node_ptr_t &node) {
        switch (node->type()) {
        case gct::NodeKind::NREF:
        case gct::NodeKind::VARI:
        case gct::NodeKind::DECL:
        case gct::NodeKind::FUNC:
            return node->type() == gct::NodeKind::FUNC && node->name().empty();
        case gct::NodeKind::EXIT:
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
            return false;
        default:
            return true;
        }
    }

    void walk(const gct::node_ptr_t &node, Type *expected) {
        if (node == nullptr) {
            return;
        }
        ++visited;
        switch (node->type()) {
        case gct::NodeKind::DATA:
            walkData(node);
            if (expected != nullptr) {
                recordExpected(node, expected);
            }
            return;
        case gct::NodeKind::CAST:
            walkCast(node, expected);
            return;
        case gct::NodeKind::FUNC:
            if (expected != nullptr) {
                recordExpected(node, expected);
            }
            walkFunction(node);
            return;
        case gct::NodeKind::EXIT:
            if (expected != nullptr && node->exitType() == ExitType::Return) {
                recordExpected(node, expected);
                if (node->size() > 0) {
                    const gct::node_ptr_t &value = node->at(0);
                    recordExpected(value, expected);
                    walk(value, expected);
                }
                return;
            }
            for (size_t i = 0; i < node->size(); ++i) {
                walk(node->at(i), nullptr);
            }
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
            for (size_t i = 0; i < node->size(); ++i) {
                walk(node->at(i), nullptr);
            }
            return;
        }
    }

    void run() {
        const gct::node_ptr_t root = tree.root();
        if (root == nullptr) {
            return;
        }
        walk(root, nullptr);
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