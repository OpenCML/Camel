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

#include <bit>
#include <cstdint>

#include "camel/core/rtdata/tagged.h"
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

/// The scalar kinds a compile-time word carries; None for every other type (an array, a struct,
/// a tagged form, a range).
enum class Scalar { None, Bool, Int32, Int64, UInt32, UInt64, Float32, Float64 };

Scalar scalarOf(const Type *type) {
    if (type == nullptr) {
        return Scalar::None;
    }
    switch (type->code()) {
    case TypeCode::Bool:
        return Scalar::Bool;
    case TypeCode::Int32:
        return Scalar::Int32;
    case TypeCode::Int64:
        return Scalar::Int64;
    case TypeCode::UInt32:
        return Scalar::UInt32;
    case TypeCode::UInt64:
        return Scalar::UInt64;
    case TypeCode::Float32:
        return Scalar::Float32;
    case TypeCode::Float64:
        return Scalar::Float64;
    default:
        return Scalar::None;
    }
}

/// The word `slot` read as a scalar of another type: the numeric value carried over and written
/// in the target type's word. A bool is its 0/1 integer, as a literal's slot is.
std::optional<slot_t> scalarSlotIn(slot_t slot, Scalar from, Scalar to) {
    if (from == Scalar::None || to == Scalar::None) {
        return std::nullopt;
    }
    if (from == to) {
        return slot;
    }
    double number   = 0.0;
    int64_t integer = 0;
    bool boolean    = false;
    switch (from) {
    case Scalar::Bool:
        boolean = slot != 0;
        integer = boolean ? 1 : 0;
        number  = boolean ? 1.0 : 0.0;
        break;
    case Scalar::Int32: {
        const auto value = static_cast<int32_t>(static_cast<uint32_t>(slot));
        integer          = value;
        number           = static_cast<double>(value);
        boolean          = value != 0;
        break;
    }
    case Scalar::Int64: {
        const auto value = static_cast<int64_t>(static_cast<uint64_t>(slot));
        integer          = value;
        number           = static_cast<double>(value);
        boolean          = value != 0;
        break;
    }
    case Scalar::UInt32: {
        const auto value = static_cast<uint32_t>(slot);
        integer          = static_cast<int64_t>(value);
        number           = static_cast<double>(value);
        boolean          = value != 0;
        break;
    }
    case Scalar::UInt64: {
        const auto value = static_cast<uint64_t>(slot);
        integer          = static_cast<int64_t>(value);
        number           = static_cast<double>(value);
        boolean          = value != 0;
        break;
    }
    case Scalar::Float32: {
        const float value = std::bit_cast<float>(static_cast<uint32_t>(slot));
        number            = static_cast<double>(value);
        integer           = static_cast<int64_t>(value);
        boolean           = value != 0.0f;
        break;
    }
    case Scalar::Float64: {
        const double value = std::bit_cast<double>(static_cast<uint64_t>(slot));
        number             = value;
        integer            = static_cast<int64_t>(value);
        boolean            = value != 0.0;
        break;
    }
    case Scalar::None:
        return std::nullopt;
    }
    switch (to) {
    case Scalar::Bool:
        return boolean ? 1u : 0u;
    case Scalar::Int32:
        return static_cast<uint32_t>(static_cast<int32_t>(integer));
    case Scalar::Int64:
        return static_cast<uint64_t>(integer);
    case Scalar::UInt32:
        return static_cast<uint32_t>(integer);
    case Scalar::UInt64:
        return static_cast<uint64_t>(integer);
    case Scalar::Float32:
        return static_cast<uint32_t>(std::bit_cast<uint32_t>(static_cast<float>(number)));
    case Scalar::Float64:
        return std::bit_cast<uint64_t>(number);
    case Scalar::None:
        return std::nullopt;
    }
    return std::nullopt;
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

StaticArg enteredStaticArg(const StaticArg &written, Type *writtenType, Type *enteredType) {
    if (writtenType == nullptr || enteredType == nullptr || enteredType->equals(writtenType)) {
        return written;
    }
    // A value of the payload enters `T?` / `T!`: the word the position reads is the form's own
    // (`makeSome` / `makeOk`) around the payload's word. A `null` written for the position is
    // already the form's absent word (`writtenType` is `void`), and a static that holds no word
    // stays without one: the builder's constant `null` is the absent slot, and the checker's
    // static for `null` is none.
    if (const TupleType *tag = asTagged(enteredType);
        tag != nullptr && asTagged(writtenType) == nullptr) {
        if (writtenType->code() == TypeCode::Void) {
            return written;
        }
        if (!written.value.has_value()) {
            return StaticArg{};
        }
        Type *payload = tag->payloadType();
        std::optional<slot_t> payloadSlot;
        if (payload != nullptr && writtenType->equals(payload)) {
            payloadSlot = *written.value;
        } else {
            payloadSlot = scalarSlotIn(*written.value, scalarOf(writtenType), scalarOf(payload));
        }
        if (!payloadSlot.has_value()) {
            return StaticArg{};
        }
        StaticArg entered;
        entered.value = tag->isNullable() ? camel::core::rtdata::makeSome(*payloadSlot, tag)
                                          : camel::core::rtdata::makeOk(*payloadSlot, tag);
        return entered;
    }
    // A value written at another numeric type keeps its value in the entered type's word.
    if (scalarOf(writtenType) != Scalar::None && scalarOf(enteredType) != Scalar::None) {
        StaticArg entered;
        if (written.value.has_value()) {
            const std::optional<slot_t> slot =
                scalarSlotIn(*written.value, scalarOf(writtenType), scalarOf(enteredType));
            if (!slot.has_value()) {
                return StaticArg{};
            }
            entered.value = *slot;
        }
        return entered;
    }
    // An array of the same element type is the same array read through another array type; one
    // whose element type entered another type has no word the entered type reads as its own.
    if (writtenType->code() == TypeCode::Array && enteredType->code() == TypeCode::Array) {
        const ArrayType *from = asArrayType(writtenType);
        const ArrayType *to   = asArrayType(enteredType);
        if (from != nullptr && to != nullptr && from->elemType() != nullptr &&
            to->elemType() != nullptr && from->elemType()->equals(to->elemType())) {
            return written;
        }
        return StaticArg{};
    }
    // A struct read under its name is the same layout; any other pair of types states no word of
    // the argument in the entered type.
    if (writtenType->code() == enteredType->code()) {
        return written;
    }
    return StaticArg{};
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