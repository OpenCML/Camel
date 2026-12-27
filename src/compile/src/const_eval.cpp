// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The compiler's compile-time evaluator (see const_eval.h): the shared operator dispatch over
 * exact literal values, the helpers the walk and the builder's constant faces share, and the
 * exact folder of literal expressions.
 */

#include "const_eval.h"

#include "camel/core/operator_names.h"
#include "camel/utils/phase_timer.h"
#include "typecheck/generics.h"
#include "typecheck/instance_probe.h"

#include <unordered_set>

namespace camel::compile::const_eval {

using namespace camel::core::data;
using namespace camel::core::type;
using camel::core::kBuiltinPrefix;

/// `$builtin::not` and `not` name the same operator; a name a module qualified is that
/// module's own. The prefix is `kBuiltinPrefix`, stated once in `camel/core/operator_names.h`.
std::string plainName(const std::string &written) {
    if (written.starts_with(kBuiltinPrefix)) {
        return written.substr(kBuiltinPrefix.size());
    }
    return written;
}

namespace {

const GCT::TypedTree::ResolvedOperator *
operatorRecordOf(const GCT::node_ptr_t &node, const GCT::TypedTree::TypeOfRoundPath &round) {
    if (node == nullptr) {
        return nullptr;
    }
    const GCT::Tree *tree = GCT::Tree::of(node);
    if (tree == nullptr) {
        return nullptr;
    }
    const GCT::Tree::NodeId id = tree->idOf(node);
    if (id == GCT::Tree::kInvalidNodeId) {
        return nullptr;
    }
    // A node of an instance's checked copy: its record is read through the instance table's
    // accessor (the current instance entry names the copy); a read outside every instance entry
    // keeps reading the declaration tree.
    const GCT::TypedTree::TypedNode *record = nullptr;
    const bool inInstanceCopy = camel::compile::typecheck::insideInstanceCopy(tree, id);
    if (const auto *instance = camel::compile::typecheck::currentInstanceRecordOf(tree, id);
        instance != nullptr) {
        record = camel::compile::typecheck::instanceTyped(*instance, tree, id, round);
        camel::utils::phase::count(
            record != nullptr ? "typecheck.instance.read.operator"
                              : (camel::compile::typecheck::instanceRecordInOverlay(tree, id)
                                     ? "typecheck.instance.read.operator_missing_overlay"
                                     : "typecheck.instance.read.operator_missing"),
            1);
    } else {
        record = tree->typed().find(id);
        if (record == nullptr) {
            if (inInstanceCopy) {
                camel::utils::phase::count(
                    camel::compile::typecheck::instanceRecordInOverlay(tree, id)
                        ? "typecheck.instance.read.operator_missing_overlay"
                        : "typecheck.instance.read.operator_missing",
                    1);
            }
            return nullptr;
        }
        if (inInstanceCopy) {
            camel::utils::phase::count("typecheck.instance.read.operator", 1);
        }
    }
    if (record == nullptr) {
        return nullptr;
    }
    const GCT::TypedTree::ResolvedOperator &identity = record->selected.resolvedOperator;
    return identity.group != nullptr || !identity.uri.empty() ? &identity : nullptr;
}

} // namespace

const GCT::TypedTree::ResolvedOperator *
resolvedOperatorOf(const GCT::node_ptr_t &node, const GCT::TypedTree::TypeOfRoundPath &round) {
    if (node == nullptr) {
        return nullptr;
    }
    if (const auto *identity = operatorRecordOf(node, round); identity != nullptr) {
        return identity;
    }
    // A call of a type-applied operator records the identity on the TAPP it calls; the call owns
    // no identity of its own in that shape. The written name node carries no selection at all:
    // the checker resolves a use at the call or at the type application it applies, so looking
    // the name up reads a record that cannot exist.
    if (node->type() == GCT::NodeKind::LINK && node->size() > 0) {
        GCT::node_ptr_t callee = node->at(0);
        while (callee != nullptr && callee->type() == GCT::NodeKind::WITH) {
            callee = callee->at(0);
        }
        if (callee != nullptr && callee->type() == GCT::NodeKind::TAPP) {
            if (const auto *identity = operatorRecordOf(callee, round); identity != nullptr) {
                return identity;
            }
        }
    }
    return nullptr;
}

data_ptr_t makeBool(bool value) { return std::make_shared<PrimaryData<bool>>(value); }

bool asBool(const data_ptr_t &data, bool &value) {
    auto primary = std::dynamic_pointer_cast<PrimaryData<bool>>(data);
    if (primary == nullptr) {
        return false;
    }
    value = primary->data();
    return true;
}

/// The element type of an array whose elements are constants the evaluator can hold: a number, a
/// bool, a string, or an array of those. A tuple or a struct element is not part of this round.
bool isConstantArrayElementKind(Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == TypeCode::Array) {
        return isConstantKind(type);
    }
    switch (type->code()) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::Bool:
    case TypeCode::String:
        return true;
    default:
        return false;
    }
}

/// Whether a value of this type can be a compile-time constant at all: a number, a bool, a string,
/// or an array of those. An array's rank is fixed and its extents are either constant or, for a
/// one-dimensional array, open; a rank-zero or open-rank array is not a shape a value states here.
/// A tuple, a struct, a function or a handle cannot (nothing would hold its identity).
bool isConstantKind(Type *type) {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::Bool:
    case TypeCode::String:
        return true;
    case TypeCode::Array: {
        const auto *array = asArrayType(type);
        if (array == nullptr || array->anyRank() ||
            !isConstantArrayElementKind(array->elemType())) {
            return false;
        }
        const auto extents = array->extents();
        if (extents.empty()) {
            return false;
        }
        if (extents.size() == 1 && extents[0].isUnknown()) {
            // `T[]` (the one open extent) is a concrete value when the value has elements: the
            // element count states its length. `T[2, ?]` and a named extent still leave a shape
            // the value does not state.
            return true;
        }
        for (const ExtentForm &extent : extents) {
            if (!extent.isConstant()) {
                return false;
            }
        }
        return true;
    }
    default:
        return false;
    }
}

/// A tag argument is a place (`Place`) or another closed value of the design: a struct or a
/// tuple of constant leaves, or a fixed-length array of scalars or strings (the closed set itself
/// keeps open-length arrays out). Only the tag-argument evaluation opts into this; a `when`
/// condition and a constant call still read a scalar unless the call's result kind says otherwise.
bool isCompositeConstantKind(Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == TypeCode::Array) {
        return GCT::isConstValue(type) && isConstantKind(type);
    }
    return (type->code() == TypeCode::Struct || type->code() == TypeCode::Tuple) &&
           GCT::isConstValue(type);
}

/// Whether `data` is a resolved array value whose every element is a constant leaf or a constant
/// array: the value side of `isConstantKind` for an array. A rank-zero value and an array with
/// holes are not values the evaluator hands a compiled step.
bool isConstantArrayValue(const data_ptr_t &data) {
    const auto array = std::dynamic_pointer_cast<ArrayData>(data);
    if (array == nullptr || !array->resolved() || array->isRankZero()) {
        return false;
    }
    if (data->type() == nullptr || data->type()->code() != TypeCode::Array ||
        !isConstantKind(data->type())) {
        return false;
    }
    const auto *arrayType = asArrayType(data->type());
    if (arrayType == nullptr || arrayType->anyRank() || arrayType->extents().empty()) {
        return false;
    }
    for (const ExtentForm &extent : arrayType->extents()) {
        if (!extent.isConstant()) {
            return false;
        }
    }
    for (const data_ptr_t &element : array->raw()) {
        if (element == nullptr || element->type() == nullptr) {
            return false;
        }
        if (element->type()->code() == TypeCode::Array) {
            if (!isConstantArrayValue(element)) {
                return false;
            }
        } else if (!isConstantKind(element->type())) {
            return false;
        }
    }
    return true;
}

std::optional<literal::Value> literalOf(const data_ptr_t &data) {
    if (data == nullptr || data->type() == nullptr) {
        return std::nullopt;
    }
    switch (data->type()->code()) {
    case TypeCode::Int8:
        return literal::Value::fromInt64(
            std::dynamic_pointer_cast<PrimaryData<int8_t>>(data)->data());
    case TypeCode::Int16:
        return literal::Value::fromInt64(
            std::dynamic_pointer_cast<PrimaryData<int16_t>>(data)->data());
    case TypeCode::Int32:
        return literal::Value::fromInt64(
            std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)->data());
    case TypeCode::Int64:
        return literal::Value::fromInt64(
            std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)->data());
    case TypeCode::UInt8:
        return literal::Value::fromInt64(
            std::dynamic_pointer_cast<PrimaryData<uint8_t>>(data)->data());
    case TypeCode::UInt16:
        return literal::Value::fromInt64(
            std::dynamic_pointer_cast<PrimaryData<uint16_t>>(data)->data());
    case TypeCode::UInt32:
        return literal::Value::fromInt64(
            std::dynamic_pointer_cast<PrimaryData<uint32_t>>(data)->data());
    case TypeCode::UInt64:
        return literal::Value::fromUint64(
            std::dynamic_pointer_cast<PrimaryData<uint64_t>>(data)->data());
    case TypeCode::Float32:
        return literal::Value::fromDouble(
            static_cast<double>(std::dynamic_pointer_cast<PrimaryData<float>>(data)->data()));
    case TypeCode::Float64:
        return literal::Value::fromDouble(
            std::dynamic_pointer_cast<PrimaryData<double>>(data)->data());
    default:
        return std::nullopt;
    }
}

std::optional<std::string> stringOf(const data_ptr_t &data) {
    if (data == nullptr || data->type() == nullptr || data->type()->code() != TypeCode::String) {
        return std::nullopt;
    }
    return std::dynamic_pointer_cast<StringData>(data)->data();
}

std::optional<std::string> keyTextOfData(const data_ptr_t &data) {
    if (data == nullptr || data->type() == nullptr) {
        return std::nullopt;
    }
    if (const auto text = std::dynamic_pointer_cast<StringData>(data)) {
        return text->data();
    }
    switch (data->type()->code()) {
    case TypeCode::Int8:
        return std::to_string(static_cast<int>(std::dynamic_pointer_cast<Int8Data>(data)->data()));
    case TypeCode::Int16:
        return std::to_string(static_cast<int>(std::dynamic_pointer_cast<Int16Data>(data)->data()));
    case TypeCode::Int32:
        return std::to_string(std::dynamic_pointer_cast<IntData>(data)->data());
    case TypeCode::Int64:
        return std::to_string(std::dynamic_pointer_cast<LongData>(data)->data());
    case TypeCode::UInt8:
        return std::to_string(
            static_cast<unsigned>(std::dynamic_pointer_cast<UInt8Data>(data)->data()));
    case TypeCode::UInt16:
        return std::to_string(
            static_cast<unsigned>(std::dynamic_pointer_cast<UInt16Data>(data)->data()));
    case TypeCode::UInt32:
        return std::to_string(std::dynamic_pointer_cast<UInt32Data>(data)->data());
    case TypeCode::UInt64:
        return std::to_string(std::dynamic_pointer_cast<UInt64Data>(data)->data());
    default:
        return std::nullopt;
    }
}

uint16_t extraTypeShapes(const Type *type) {
    using TypeCode = camel::core::type::TypeCode;
    using Kind     = GCT::TypeCaseKind;
    if (type == nullptr) {
        return 0;
    }
    switch (type->code()) {
    case TypeCode::Array:
        return GCT::typeCaseBit(Kind::Array);
    case TypeCode::Function:
        return GCT::typeCaseBit(Kind::Func);
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
        if (tuple->isNullable()) {
            return GCT::typeCaseBit(Kind::Nullable);
        }
        return tuple->isFallible() ? GCT::typeCaseBit(Kind::Fallible) : 0;
    }
    default:
        break;
    }
    if (const auto *collection = camel::core::type::asCollectionType(type)) {
        return GCT::typeCaseBit(collection->isMap() ? Kind::Map : Kind::Set);
    }
    return 0;
}



/// The operators whose value over literals is computed here. `&&`, `||` and the branches are
/// not calls. `~` is the one bitwise operator of the language (`&` and `|` are the eager
/// logical operators, `^` is a power, and `bit_and`, `shl` and the rest are functions of the
/// `math` module): its value over an integer literal is `-x - 1` whatever the width is
/// (`~5` is `-6` in an `int` and in an `i32`), so it is exact and folds like `-`.
bool isFoldedOperator(const std::string &group) {
    static const std::unordered_set<std::string> kGroups = {
        "__add__",
        "__sub__",
        "__mul__",
        "__div__",
        "__mod__",
        "__pow__",
        "__neg__",
        "__inv__",
        "__eq__",
        "__neq__",
        "__lt__",
        "__le__",
        "__gt__",
        "__ge__"};
    return kGroups.contains(group);
}

bool isComparisonOperator(const std::string &group) {
    return group == "__eq__" || group == "__neq__" || group == "__lt__" || group == "__le__" ||
           group == "__gt__" || group == "__ge__";
}

/// The exact value of `group` over `values` (the operands, left to right); nothing when the
/// operator has no value here (integer division or a remainder by zero, a power that runs
/// away, a remainder with a float operand).
std::optional<literal::Value>
applyExactOperator(const std::string &group, const std::vector<literal::Value> &values) {
    if (values.size() == 1) {
        if (group == "__neg__") {
            return literal::Value::negate(values[0]);
        }
        if (group == "__inv__" && values[0].kind() == literal::Kind::Integer) {
            // `~x` is `-x - 1` in two's complement, at every width: exact, and independent of
            // the type the literal will take.
            std::optional<literal::Value> negated = literal::Value::negate(values[0]);
            if (!negated.has_value()) {
                return std::nullopt;
            }
            return literal::Value::sub(*negated, literal::Value::fromInt64(1));
        }
        return std::nullopt;
    }
    if (values.size() != 2) {
        return std::nullopt;
    }
    if (group == "__add__") {
        return literal::Value::add(values[0], values[1]);
    }
    if (group == "__sub__") {
        return literal::Value::sub(values[0], values[1]);
    }
    if (group == "__mul__") {
        return literal::Value::mul(values[0], values[1]);
    }
    if (group == "__div__") {
        return literal::Value::div(values[0], values[1]);
    }
    if (group == "__mod__") {
        return literal::Value::mod(values[0], values[1]);
    }
    if (group == "__pow__") {
        return literal::Value::pow(values[0], values[1]);
    }
    return std::nullopt;
}

/// The value a comparison of two exact values gives; nothing for any other group.
std::optional<bool>
compareExact(const std::string &group, const literal::Value &left, const literal::Value &right) {
    // A complex number has no order: `<`, `<=`, `>` and `>=` over an imaginary value are
    // not folded (and the operator table has no overload for them either).
    if (left.hasImaginaryPart() || right.hasImaginaryPart()) {
        if (group != "__eq__" && group != "__neq__") {
            return std::nullopt;
        }
    }
    const int order = left.compare(right);
    if (group == "__eq__") {
        return order == 0;
    }
    if (group == "__neq__") {
        return order != 0;
    }
    if (group == "__lt__") {
        return order < 0;
    }
    if (group == "__le__") {
        return order <= 0;
    }
    if (group == "__gt__") {
        return order > 0;
    }
    if (group == "__ge__") {
        return order >= 0;
    }
    return std::nullopt;
}

namespace {

/// The exact value written at this GCT node, when it is a data node that carries one.
const literal::Value *literalValueIn(const GCT::node_ptr_t &gct) {
    if (gct == nullptr || gct->type() != GCT::NodeKind::DATA) {
        return nullptr;
    }
    return GCT::Tree::of(gct)->literalValueOf(gct);
}

} // namespace

bool literalOperandsRelate(const std::string &group, size_t operandCount, bool anyOperatorCall) {
    return operandCount >= 2 && (anyOperatorCall || isFoldedOperator(group));
}

std::optional<FoldedLiteral> foldLiteralCall(
    const GCT::node_ptr_t &gct,
    const std::function<bool(const std::string &)> &hasProgramOverloads) {
    if (gct == nullptr || gct->type() != GCT::NodeKind::LINK || gct->size() < 2) {
        return std::nullopt;
    }
    const GCT::node_ptr_t &callee = gct->at(0);
    if (callee->type() != GCT::NodeKind::DREF) {
        return std::nullopt;
    }
    const std::string &group = callee->name();
    if (!isFoldedOperator(group) || hasProgramOverloads(group)) {
        return std::nullopt;
    }
    std::vector<literal::Value> values;
    values.reserve(gct->size() - 1);
    for (size_t i = 1; i < gct->size(); ++i) {
        std::optional<literal::Value> operand =
            foldLiteralExpression(gct->at(i), hasProgramOverloads);
        if (!operand.has_value()) {
            return std::nullopt;
        }
        values.push_back(std::move(*operand));
    }
    // A comparison is a boolean, not a number; the expression folder only returns numbers.
    if (isComparisonOperator(group)) {
        if (values.size() != 2) {
            return std::nullopt;
        }
        const std::optional<bool> folded = compareExact(group, values[0], values[1]);
        if (!folded.has_value()) {
            return std::nullopt;
        }
        return FoldedLiteral{*folded};
    }
    std::optional<literal::Value> value = applyExactOperator(group, values);
    if (!value.has_value()) {
        return std::nullopt;
    }
    return FoldedLiteral{std::move(*value)};
}

std::optional<literal::Value> foldLiteralExpression(
    const GCT::node_ptr_t &gct,
    const std::function<bool(const std::string &)> &hasProgramOverloads) {
    if (gct == nullptr) {
        return std::nullopt;
    }
    // A literal written in the program, exactly as written.
    if (const literal::Value *written = literalValueIn(gct); written != nullptr) {
        return *written;
    }
    const std::optional<FoldedLiteral> folded = foldLiteralCall(gct, hasProgramOverloads);
    if (!folded.has_value()) {
        return std::nullopt;
    }
    if (const literal::Value *value = std::get_if<literal::Value>(&*folded)) {
        return *value;
    }
    return std::nullopt;
}
} // namespace camel::compile::const_eval
