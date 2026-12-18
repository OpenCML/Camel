// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Literals take their type from their context, and what literals compute to is computed here
 * (design principles 5.1):
 *
 *   - a literal keeps the exact value it was written as until the context says which type it
 *     has (the construction tree holds it, camel/compile/gct/tree.h; the node's exact value
 *     lives beside the graph node here);
 *   - an expression of literals only (`1 + 2`, `0.1 + 0.2 == 0.3`, `2 ^ 10`) is folded to a
 *     constant, exactly: no intermediate overflow (`9223372036854775807 + 1` is the value
 *     9223372036854775808, which then does not fit `int`), no rounding before the target type
 *     is known (`let x: f32 = 1.0 / 3` rounds once, to f32);
 *   - a literal operand of an operator takes the type of the other operand (`x * 2 + 1` with
 *     `x: f32`: both literals are f32), and a literal where a value of a numeric type is
 *     expected takes the expected type (`let y: float = 1`, `f(2)` with `f(x: f32)`,
 *     `return 2` under `f32`). A value the type cannot hold is a compile-time error, never a
 *     value cut to size;
 *   - an operand that is an array or a tensor gives its element type, so `t * 0.5` with a
 *     `int64[..]` asks for an integer `0.5` and is refused: the element type of the
 *     declaration, or of the instantiation the body is checked for (design principles 5.5), is
 *     the type every element of the result is computed in.
 *
 * What does NOT change: a value that already has a type never converts by itself. `n + 1.0`
 * with `n: int`, `let y: float = n`, and returning an `int` under `f32` stay errors. Only a
 * literal — a value the program wrote and whose type is not decided yet — takes a type from
 * its context.
 */

#include "builder.h"
#include "builder_helpers.h"

#include "const_eval.h"

#include "camel/utils/log.h"

#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

using namespace camel::compile::const_eval;

const literal::Value *Builder::literalValueOfGct(const GCT::node_ptr_t &gct) {
    if (gct == nullptr || gct->type() != GCT::NodeKind::DATA) {
        return nullptr;
    }
    return GCT::Tree::of(gct)->literalValueOf(gct);
}

std::optional<literal::Value> Builder::literalValueOfExpr(const GCT::node_ptr_t &expr) {
    if (expr == nullptr) {
        return std::nullopt;
    }
    // A literal written there, exactly as written; or an expression of literals only, whose
    // exact value is what it computes to. A name — even one a `let` bound to a constant — is
    // a value of its type, not a literal.
    if (const literal::Value *written = literalValueOfGct(expr); written != nullptr) {
        return *written;
    }
    if (expr->type() == GCT::NodeKind::LINK) {
        return foldedLiteralValue(expr);
    }
    return std::nullopt;
}

// The default type of a literal of this kind: `int` for an integer, `float` for a decimal or
// exponent form (design principles 5.1, 02_lexical).
Type *Builder::defaultTypeOf(const literal::Value &value) {
    switch (value.kind()) {
    case literal::Kind::Integer:
        return Type::Int();
    case literal::Kind::Float:
        return Type::Float();
    case literal::Kind::Imaginary:
    case literal::Kind::Complex:
        // Design principles 5.1: an imaginary literal with no context is a c128.
        return Type::Complex128();
    }
    return Type::Float();
}

node_handle_t Builder::literalInType(
    const literal::Value &value, Type *type, const GCT::node_ptr_t &origin, bool report) {
    if (type == nullptr || !literal::kindEnters(value, type)) {
        return nullptr;
    }
    const auto data = value.toData(type);
    if (!data.has_value()) {
        if (!report) {
            return nullptr;
        }
        // The literal as it is written — or the whole expression it was folded from, with the
        // value it came to (design principles 5.1).
        rejectLiteralValue(value, type, origin);
    }
    node_handle_t node = currGraph_->addStaticDataNode(*data);
    rememberConstant(node, *data);
    registerNodeOrigin(context_, node, origin, "gir.data.literal");
    return node;
}

node_handle_t
Builder::makeLiteralNode(const literal::Value &value, Type *type, const GCT::node_ptr_t &origin) {
    node_handle_t node = literalInType(value, type, origin, true);
    GUARD(node != nullptr, "A literal of a numeric type is a node.");
    return node;
}

std::optional<literal::Value> Builder::foldedLiteralValue(const GCT::node_ptr_t &gct) {
    // The exact value of an expression of literals only; the folder is the evaluator's, so
    // the walk and this entry read the same operators and the same values.
    return const_eval::foldLiteralExpression(gct, [this](const std::string &group) {
        return hasProgramOperatorOverloads(group);
    });
}

node_handle_t Builder::foldLiteralCall(const GCT::node_ptr_t &gct, Type *expected) {
    if (gct == nullptr || gct->type() != GCT::NodeKind::LINK || gct->size() < 2) {
        return nullptr;
    }
    const GCT::node_ptr_t &callee = gct->at(0);
    if (callee->type() != GCT::NodeKind::DREF) {
        return nullptr;
    }
    const std::string &group = callee->name();
    if (!isFoldedOperator(group) || hasProgramOperatorOverloads(group)) {
        return nullptr;
    }
    std::vector<literal::Value> values;
    for (size_t i = 1; i < gct->size(); ++i) {
        std::optional<literal::Value> operand = foldedLiteralValue(gct->at(i));
        if (!operand.has_value()) {
            return nullptr;
        }
        values.push_back(std::move(*operand));
    }
    if (isComparisonOperator(group)) {
        if (values.size() != 2) {
            return nullptr;
        }
        const std::optional<bool> folded = compareExact(group, values[0], values[1]);
        if (!folded.has_value()) {
            return nullptr;
        }
        const GCT::node_ptr_t literal =
            tree_->makeData(tt::as_shared<Data>(std::make_shared<BoolData>(*folded)));
        literal->setOrigin(gct->origin());
        return visitDataNode(literal);
    }
    const std::optional<literal::Value> value = applyExactOperator(group, values);
    if (!value.has_value()) {
        return nullptr;
    }
    // The expected type decides, and only then the default type of the kind (design
    // principles 5.1). A value the expected type cannot hold is an error at the expression.
    Type *type = expected != nullptr && literal::kindEnters(*value, expected)
                     ? expected
                     : defaultTypeOf(*value);
    return makeLiteralNode(*value, type, gct);
}

void Builder::adaptLiteralOperands(
    const std::string &group, std::vector<Argument> &inputs, type_vec_t &types,
    const GCT::node_ptr_t &call, bool anyOperatorCall) {
    if (inputs.size() < 2 || (!anyOperatorCall && !isFoldedOperator(group))) {
        return;
    }
    // The value of the other operand decides the literal's type ("二元运算中另一个操作数的
    // 类型"). Two literals were folded before this, so every literal here has at least one
    // non-literal sibling; a literal with two numeric siblings of different types is left to
    // the operator, which has no overload for it either way.
    for (size_t i = 0; i < inputs.size(); ++i) {
        const std::optional<literal::Value> value = literalValueOfExpr(inputs[i].expr);
        if (!value.has_value() || i >= types.size() || types[i] == nullptr) {
            continue;
        }
        Type *other        = nullptr;
        Type *otherOperand = nullptr;
        for (size_t j = 0; j < types.size() && other == nullptr; ++j) {
            if (j == i || types[j] == nullptr) {
                continue;
            }
            Type *candidate = valueTypeOf(types[j]);
            // The type of the other operand decides, and the operand's type says what it gives a
            // literal (design principles 5.1): a numeric scalar gives itself, a numeric array its
            // element type (a tensor's element type included — leaving element types out left
            // `bf16_v + 0.0` with no overload at all, while `f32_v + 0.0` is an f32 sum). One
            // answer for both, so the rule is stated once.
            if (candidate != nullptr) {
                other        = candidate->literalOperandType();
                otherOperand = candidate;
            }
        }
        if (other == nullptr || other->equals(types[i])) {
            continue;
        }
        // The two differ exactly when an operand gave its *element* type rather than its own: a
        // numeric scalar gives itself, an array or a tensor gives the type its elements have. The
        // distinction is what the refusal below turns on.
        const bool elementType = otherOperand != nullptr && !other->equals(otherOperand);
        if (!literal::kindEnters(*value, other)) {
            // A value of a kind the other operand's type has no form of.
            //
            // Beside a numeric scalar the literal keeps its own type and the operator is the
            // report: `n + 1.0` with `n: int` has no `(int, float)` overload, and that is the
            // answer the program gets. Beside an array or a tensor, the operand gave its element
            // type, and the operator computes in it throughout, so a value of another kind would
            // be narrowed into every element without a word: `t * 0.5` with a `int64[..]`
            // computes the f32 product the declaration's return type then contradicts. Design
            // principles 5.1 and 5.5: the element type is the one the declaration writes or the
            // one the instantiation fixes, and a literal it cannot hold is refused at the
            // expression - but only where the operator relates its operands elementwise, which is
            // the program's own arithmetic operator call (`anyOperatorCall` is false, and the
            // guard above admits no other group there). A named operator call is adapted in a
            // retry after a first resolution failed, and a retry that fails leaves the original
            // report standing: `rand:sample(xs, 2.0)` with an `int[]` is the count's type, not an
            // element of the array.
            if (elementType && !anyOperatorCall) {
                rejectLiteralValue(*value, other, inputs[i].expr);
            }
            continue;
        }
        // A value that does not fit the other operand's type is a compile-time error.
        inputs[i].node = literalInType(*value, other, inputs[i].expr, true);
        types[i]       = other;
    }
}

} // namespace camel::compile::gir
