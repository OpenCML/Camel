// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Whether a written constant stands at the position the tree gives it: the pure reading of a
 * literal datum against a type (see camel/compile/gct/literal_entering.h). Taken out of
 * builder_literal.cpp, whose rule conversion and this one must stay one: the graph builder
 * converts a literal by it, the type-checking stage records the entering by it.
 */

#include "camel/compile/gct/literal_entering.h"

#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/other.h"
#include "camel/utils/type.h"

#include <span>

namespace camel::compile::gct {

using namespace camel::core::data;
using namespace camel::core::type;

namespace {

/// The length an array position states as a constant, or nullopt when it leaves the length open
/// (`T[]`, `T[n]`, `T[..]`). The first extent is the one a literal's elements are the elements of.
std::optional<int64_t> statedLength(const ArrayType *type) {
    const std::span<const ExtentForm> extents = type->extents();
    if (extents.empty() || !extents.front().isConstant()) {
        return std::nullopt;
    }
    return extents.front().constant();
}

/// Whether the `data` array holds the number of elements a constant extent of the position
/// states. A literal's elements are known where it is written, so this is decided here and not
/// at runtime: `[1.0, 2.0, 3.0]` does not stand in an `f32[4]` position (design principles 5.4).
bool holdsStatedLength(const ArrayType *type, const ArrayData *array) {
    const std::optional<int64_t> length = statedLength(type);
    return !length.has_value() || static_cast<int64_t>(array->raw().size()) == *length;
}

/// The shape a nested array literal writes, one length per level, and its elements in the order
/// the flattened value holds them (`[[a, b], [c, d]]` is [2, 2] over a b c d). False when a level
/// is not one shape — a row beside an element, or rows of different lengths — which is no rank-N
/// array (design principles 5.1, 5.4).
bool flattenLiteral(
    const Tree *tree, const data_ptr_t &data, std::vector<int64_t> &lengths,
    std::vector<LiteralLeaf> &leaves) {
    const auto array = std::dynamic_pointer_cast<ArrayData>(data);
    if (array == nullptr) {
        return false;
    }
    const auto &raw = array->raw();
    lengths.push_back(static_cast<int64_t>(raw.size()));
    if (raw.empty()) {
        return true;
    }
    const auto *written = tree != nullptr ? tree->literalElementsOf(data) : nullptr;
    const bool rows     = std::dynamic_pointer_cast<ArrayData>(raw.front()) != nullptr;
    std::vector<int64_t> rowShape;
    for (size_t index = 0; index < raw.size(); ++index) {
        const bool isRow = std::dynamic_pointer_cast<ArrayData>(raw[index]) != nullptr;
        if (isRow != rows) {
            return false;
        }
        if (!rows) {
            leaves.emplace_back(raw[index], literalElementAt(written, index));
            continue;
        }
        std::vector<int64_t> sub;
        std::vector<LiteralLeaf> subLeaves;
        if (!flattenLiteral(tree, raw[index], sub, subLeaves)) {
            return false;
        }
        if (index == 0) {
            rowShape = sub;
        } else if (sub != rowShape) {
            return false;
        }
        // Every row's elements are elements of the one array, in row-major order: the walk keeps
        // them all, not the ones of the first row (`[[a, b], [c, d]]` is a b c d).
        leaves.insert(leaves.end(), subLeaves.begin(), subLeaves.end());
    }
    lengths.insert(lengths.end(), rowShape.begin(), rowShape.end());
    return true;
}

/// Whether the element `data` of a composite literal can be given `type` (the definition is
/// below compositeEntersIn, which asks it for its elements).
bool elementEntersIn(
    const data_ptr_t &data, Type *type, const node_ptr_t &origin, const literal::Value *written);

} // namespace

std::optional<literal::Value> exactValueOfData(const data_ptr_t &data) {
    if (const auto integer = std::dynamic_pointer_cast<LongData>(data); integer != nullptr) {
        return literal::Value::fromInt64(integer->data());
    }
    if (const auto integer = std::dynamic_pointer_cast<IntData>(data); integer != nullptr) {
        return literal::Value::fromInt64(integer->data());
    }
    if (const auto integer = std::dynamic_pointer_cast<Int8Data>(data); integer != nullptr) {
        return literal::Value::fromInt64(integer->data());
    }
    if (const auto integer = std::dynamic_pointer_cast<Int16Data>(data); integer != nullptr) {
        return literal::Value::fromInt64(integer->data());
    }
    if (const auto integer = std::dynamic_pointer_cast<UInt8Data>(data); integer != nullptr) {
        return literal::Value::fromInt64(integer->data());
    }
    if (const auto integer = std::dynamic_pointer_cast<UInt16Data>(data); integer != nullptr) {
        return literal::Value::fromInt64(integer->data());
    }
    if (const auto integer = std::dynamic_pointer_cast<UInt32Data>(data); integer != nullptr) {
        return literal::Value::fromInt64(integer->data());
    }
    if (const auto integer = std::dynamic_pointer_cast<UInt64Data>(data); integer != nullptr) {
        return literal::Value::fromUint64(integer->data());
    }
    if (const auto real = std::dynamic_pointer_cast<DoubleData>(data); real != nullptr) {
        return literal::Value::fromDouble(real->data());
    }
    if (const auto real = std::dynamic_pointer_cast<FloatData>(data); real != nullptr) {
        return literal::Value::fromDouble(static_cast<double>(real->data()));
    }
    if (const auto half = std::dynamic_pointer_cast<HalfData>(data); half != nullptr) {
        // A bf16 or f16 element: its value is the f32 it widens to, exactly, so an element of a
        // bf16 or f16 composite converts from the value it holds rather than from a text.
        return literal::Value::fromDouble(static_cast<double>(half->toFloat()));
    }
    return std::nullopt;
}

bool isNumericType(Type *type) {
    return type != nullptr && type->isPrimitive() &&
           camel::core::type::isNumericScalar(type->code());
}

const Tree::LiteralElement *
literalElementAt(const std::vector<Tree::LiteralElement> *written, size_t index) {
    return written != nullptr && index < written->size() ? &(*written)[index] : nullptr;
}

const literal::Value *writtenValueOf(const Tree::LiteralElement *element) {
    return element != nullptr && element->value.has_value() ? &*element->value : nullptr;
}

bool arrayLiteralFitsShape(
    const Tree *tree, const ArrayType *type, const data_ptr_t &data, std::vector<int64_t> *lengths,
    std::vector<LiteralLeaf> *leaves) {
    const auto array = std::dynamic_pointer_cast<ArrayData>(data);
    if (array == nullptr) {
        return false;
    }
    const std::span<const ExtentForm> extents = type->extents();
    if (extents.size() < 2) {
        return holdsStatedLength(type, array.get());
    }
    std::vector<int64_t> written;
    std::vector<LiteralLeaf> flattened;
    if (!flattenLiteral(tree, data, written, flattened)) {
        return false;
    }
    if (written.size() != extents.size()) {
        return false;
    }
    for (size_t level = 0; level < written.size(); ++level) {
        if (extents[level].isConstant() && extents[level].constant() != written[level]) {
            return false;
        }
    }
    if (lengths != nullptr) {
        *lengths = std::move(written);
    }
    if (leaves != nullptr) {
        *leaves = std::move(flattened);
    }
    return true;
}

bool compositeEntersIn(const data_ptr_t &data, Type *type, const node_ptr_t &origin) {
    if (data == nullptr || data->type() == nullptr || type == nullptr ||
        asTagged(type) != nullptr) {
        return false;
    }
    if (type->assignableFrom(data->type())) {
        return true;
    }
    if (type->code() == TypeCode::Array && data->type()->code() == TypeCode::Array) {
        const auto *arrayType = tt::as_ptr<ArrayType>(type);
        Type *elemType        = arrayType->elemType();
        const auto array      = std::dynamic_pointer_cast<ArrayData>(data);
        if (elemType == nullptr || array == nullptr) {
            return false;
        }
        const Tree *tree = origin != nullptr ? Tree::of(origin) : nullptr;
        std::vector<int64_t> lengths;
        std::vector<LiteralLeaf> leaves;
        if (!arrayLiteralFitsShape(tree, arrayType, data, &lengths, &leaves)) {
            return false;
        }
        if (array->raw().empty()) {
            // `[]`: it has no elements, so only a position that states no length, or the length
            // zero, took it — which the check above decided.
            return true;
        }
        if (arrayType->extents().size() >= 2) {
            // The elements of the shape the literal writes, in the order the flattened value
            // holds them (design principles 5.1, 5.4).
            for (const LiteralLeaf &leaf : leaves) {
                if (!elementEntersIn(leaf.first, elemType, origin, writtenValueOf(leaf.second))) {
                    return false;
                }
            }
            return true;
        }
        const auto *written = tree != nullptr ? tree->literalElementsOf(data) : nullptr;
        for (size_t index = 0; index < array->raw().size(); ++index) {
            if (!elementEntersIn(
                    array->raw()[index],
                    elemType,
                    origin,
                    writtenValueOf(literalElementAt(written, index)))) {
                return false;
            }
        }
        return true;
    }
    if (type->code() == TypeCode::Struct && data->type()->code() == TypeCode::Struct) {
        auto *structType  = tt::as_ptr<StructType>(type);
        const auto object = std::dynamic_pointer_cast<StructData>(data);
        if (structType == nullptr || object == nullptr ||
            object->raw().size() != structType->size()) {
            return false;
        }
        const auto *written =
            origin != nullptr ? Tree::of(origin)->literalElementsOf(data) : nullptr;
        size_t index = 0;
        for (const auto &[name, value] : object->raw()) {
            const std::optional<size_t> fieldIndex = structType->findField(name);
            if (!fieldIndex.has_value()) {
                return false;
            }
            const Tree::LiteralElement *element = literalElementAt(written, index);
            ++index;
            if (!elementEntersIn(
                    value,
                    structType->typeAt(*fieldIndex),
                    origin,
                    writtenValueOf(element))) {
                return false;
            }
        }
        return true;
    }
    if (type->code() == TypeCode::Tuple && data->type()->code() == TypeCode::Tuple) {
        auto *tupleType   = tt::as_ptr<TupleType>(type);
        const auto object = std::dynamic_pointer_cast<TupleData>(data);
        if (tupleType == nullptr || object == nullptr ||
            object->raw().size() != tupleType->size()) {
            return false;
        }
        const auto *written =
            origin != nullptr ? Tree::of(origin)->literalElementsOf(data) : nullptr;
        for (size_t index = 0; index < object->raw().size(); ++index) {
            if (!elementEntersIn(
                    object->raw()[index],
                    tupleType->typeAt(index),
                    origin,
                    writtenValueOf(literalElementAt(written, index)))) {
                return false;
            }
        }
        return true;
    }
    return false;
}

namespace {

bool elementEntersIn(
    const data_ptr_t &data, Type *type, const node_ptr_t &origin, const literal::Value *written) {
    if (data == nullptr || type == nullptr || asTagged(type) != nullptr) {
        return false;
    }
    if (type->assignableFrom(data->type())) {
        return true;
    }
    if (isComposite(data->type()->code())) {
        return compositeEntersIn(data, type, origin);
    }
    if (data->type()->code() == TypeCode::String) {
        // A text never becomes the type of its position (design principles 5.1), but it is the
        // element's own type mismatch: the conversion reports it at the element
        // (literalElementInType), instead of the whole literal being a value of another type.
        return true;
    }
    const std::optional<literal::Value> fallback =
        written == nullptr ? exactValueOfData(data) : std::nullopt;
    const literal::Value *value = written != nullptr ? written : fallback ? &*fallback : nullptr;
    return value != nullptr && isNumericType(type) && isNumericType(data->type()) &&
           literal::kindEnters(*value, type);
}

} // namespace

bool computedCompositeLiteral(const node_ptr_t &node) {
    if (node == nullptr || node->type() != NodeKind::EXEC || !node->operands()) {
        return false;
    }
    // The operand block of a literal ends in the literal's DATA; a block that ends in another
    // value (a computed scalar, a call) is not a literal and keeps its own type.
    node_ptr_t value = node;
    while (value != nullptr && value->type() == NodeKind::EXEC && value->operands()) {
        if (value->empty()) {
            return false;
        }
        value = value->back();
    }
    if (value == nullptr || value->type() != NodeKind::DATA || value->data() == nullptr ||
        value->data()->type() == nullptr || !isComposite(value->data()->type()->code())) {
        return false;
    }
    const auto composite = tt::as_shared<CompositeData>(value->data());
    if (composite == nullptr || composite->resolved()) {
        return false; // a constant literal is the DATA node itself, not an operand block
    }
    return Tree::of(value)->literalElementsOf(value->data()) != nullptr;
}

bool literalEntersPosition(const node_ptr_t &node, Type *expected) {
    if (node == nullptr || node->type() != NodeKind::DATA || expected == nullptr) {
        return false;
    }
    const data_ptr_t &data = node->data();
    if (data == nullptr || data->type() == nullptr) {
        return false;
    }
    // The position already takes the literal's own type: the literal keeps it and is not
    // converted into anything (Builder::literalDataInType returns before making a value).
    if (expected->assignableFrom(data->type())) {
        return false;
    }
    // `null` is the constant of the nullable type its position states, and of no other.
    if (data->isNull() && data->type()->code() == TypeCode::Void) {
        TupleType *tagged = asTagged(expected);
        return tagged != nullptr && tagged->isNullable();
    }
    if (isComposite(data->type()->code())) {
        if (!tt::as_shared<CompositeData>(data)->resolved()) {
            return false; // an element is computed: the value is not one literal datum
        }
        if (const auto *spreads = Tree::of(node)->spreadItemsOf(data);
            spreads != nullptr && !spreads->empty()) {
            return false; // the value is the concatenation of the spread operands
        }
        return compositeEntersIn(data, expected, node);
    }
    if (!expected->isPrimitive()) {
        return false;
    }
    const literal::Value *exact = Tree::of(node)->literalValueOf(node);
    return exact != nullptr && literal::kindEnters(*exact, expected);
}

} // namespace camel::compile::gct