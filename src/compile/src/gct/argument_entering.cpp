// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The shared entering and literal-operand decisions (see camel/compile/gct/argument_entering.h).
 * The branch order is the graph builder's: an exact or implicitly entering type keeps its own
 * type, a literal takes the parameter's type it can be, a composite literal and a range enter
 * through the position, and an array in a stream position enters as that stream. The graph-side
 * readings and diagnostics stay with the builder; every decision here is a type question only.
 */

#include "camel/compile/gct/argument_entering.h"

#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typevar.h"

namespace camel::compile::gct {

using namespace camel::core::type;

namespace {

Type *rankZeroElementOf(Type *type) {
    if (type == nullptr || type->code() != TypeCode::Array) {
        return nullptr;
    }
    auto *array = static_cast<ArrayType *>(type);
    return array != nullptr ? array->rankZeroType() : nullptr;
}

} // namespace

Type *enteringArgumentType(
    Type *param, Type *actual, bool isVar, bool with, bool streamsEnter,
    const EnteringEvidence &evidence) {
    Type *entered = actual;
    if (isVar || param == nullptr || (entered != nullptr && param->assignableFrom(entered))) {
        return entered;
    }
    if (entersImplicitly(param, entered)) {
        return param;
    }
    // A literal takes the parameter's type when its value can be one of it (design principles
    // 7.1); whether the value fits is checked when the CAST is made. The value is read at this
    // point, as the builder reads it, and reused for the rank-zero entrance below.
    std::optional<literal::Value> literalValue;
    bool literalRead       = false;
    const auto readLiteral = [&]() -> const literal::Value * {
        if (!literalRead) {
            literalRead = true;
            if (evidence.literalValue) {
                literalValue = evidence.literalValue();
            }
        }
        return literalValue.has_value() ? &*literalValue : nullptr;
    };
    if (const literal::Value *literal = readLiteral();
        literal != nullptr && literal::kindEnters(*literal, param)) {
        return param;
    }
    // A literal in a position of `T[..]` is the element (design principles 7.4): the position
    // states an element type and no dimension, so the value takes the element type it can be.
    if (const literal::Value *literal = readLiteral(); literal != nullptr) {
        if (Type *element = rankZeroElementOf(param);
            element != nullptr && literal::kindEnters(*literal, element)) {
            return param;
        }
    }
    // An array or struct literal is a position with an expected type too (design principles 7.1).
    if (evidence.compositeEnters && evidence.compositeEnters(param, entered)) {
        entered = param;
    }
    // A range where the parameter wants the array of its integers enters through the conversion
    // the library declares for it (design principles 7.4).
    if (evidence.rangeEnters && evidence.rangeEnters(param, entered)) {
        entered = evidence.rangeArrayType ? evidence.rangeArrayType() : entered;
    }
    // An array in a stream position enters as the stream the array is read as (design principles
    // 5.4; docs/reference/streams.cn.md 2). Only a call's array argument enters this way, never a
    // `with` argument, and only in the stream pass.
    if (!with && streamsEnter && entered != nullptr && param->code() == TypeCode::Stream &&
        entered->code() == TypeCode::Array) {
        auto *streamParam = static_cast<StreamType *>(param);
        Type *element     = streamParam != nullptr ? streamParam->elemType() : nullptr;
        if (isUntypedArrayType(entered)) {
            // `[]` states no element type; only the position can fix it, and another argument or
            // the result may still leave a generic parameter undecided.
            return param;
        }
        auto *array = static_cast<ArrayType *>(entered);
        if (element == nullptr || array == nullptr) {
            return entered;
        }
        camel::core::sem::ResourceSignature pure;
        pure.mode = camel::core::sem::ResourceSignature::Mode::Concrete;
        if (containsTypeVar(element)) {
            return StreamType::create(array->elemType(), pure);
        }
        bool fits = element->assignableFrom(array->elemType());
        if (!fits && evidence.streamElementEnters && evidence.streamElementEnters(element)) {
            fits = true;
        }
        if (fits) {
            return StreamType::create(element, pure);
        }
    }
    return entered;
}

Type *declaredArgumentType(Type *param, Type *actual, const Node *argument) {
    if (argument != nullptr && Tree::of(argument)->isBlockValue(argument)) {
        return param;
    }
    return actual;
}

LiteralOperandAdaptation
adaptLiteralOperandTypes(const std::vector<LiteralOperand> &operands, bool anyOperatorCall) {
    LiteralOperandAdaptation result;
    result.types.reserve(operands.size());
    for (const LiteralOperand &operand : operands) {
        result.types.push_back(operand.type);
    }
    if (operands.size() < 2) {
        return result;
    }
    // The value of the other operand decides the literal's type. Two literals were folded before
    // this, so every literal here has at least one non-literal sibling; a literal with two
    // numeric siblings of different types is left to the operator, which has no overload for it
    // either way.
    for (size_t i = 0; i < operands.size(); ++i) {
        if (!operands[i].value.has_value() || i >= result.types.size() ||
            result.types[i] == nullptr) {
            continue;
        }
        Type *other        = nullptr;
        Type *otherOperand = nullptr;
        for (size_t j = 0; j < result.types.size() && other == nullptr; ++j) {
            if (j == i || result.types[j] == nullptr) {
                continue;
            }
            Type *candidate = valueTypeOf(result.types[j]);
            // The type of the other operand decides, and the operand's type says what it gives a
            // literal (design principles 7.1): a numeric scalar gives itself, a numeric array its
            // element type (a tensor's element type included).
            if (candidate != nullptr) {
                other        = candidate->literalOperandType();
                otherOperand = candidate;
            }
        }
        if (other == nullptr || other->equals(result.types[i])) {
            continue;
        }
        // The two differ exactly when an operand gave its *element* type rather than its own: a
        // numeric scalar gives itself, an array or a tensor gives the type its elements have.
        const bool elementType = otherOperand != nullptr && !other->equals(otherOperand);
        if (!literal::kindEnters(*operands[i].value, other)) {
            // A value of a kind the other operand's type has no form of. Beside an array or a
            // tensor, the operator computes in the element type throughout, so a value of
            // another kind would be narrowed into every element without a word: refused at the
            // expression (design principles 7.1 and 7.5), unless this is a named operator call
            // retried after a first resolution failed.
            if (elementType && !anyOperatorCall) {
                result.rejected     = i;
                result.rejectedType = other;
                return result;
            }
            continue;
        }
        // A value whose kind has a form in the other operand's type can still be outside what
        // that type holds (`3000000000` beside an `i32`): the builder's conversion refuses it at
        // the expression.
        if (!operands[i].value->toData(other).has_value()) {
            result.rejected     = i;
            result.rejectedType = other;
            return result;
        }
        result.types[i] = other;
    }
    return result;
}

} // namespace camel::compile::gct