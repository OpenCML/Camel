// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "loop_types.h"

#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/tree.h"
#include "camel/utils/type.h"

namespace camel::compile::typecheck::loop_types {

using camel::core::type::ArrayType;
using camel::core::type::EnumType;
using camel::core::type::EnumVariant;
using camel::core::type::StreamType;
using camel::core::type::StructType;
using camel::core::type::StructTypeFactory;
using camel::core::type::TupleType;
using camel::core::type::TypeCode;
using camel::core::type::VariantShape;

bool isRangeType(const Type *type) {
    // The shape the range operations understand: `Range`'s three fields, the two ends nullable
    // integers and the step an integer. A name never decides it, and neither does a user function
    // that happens to be called `range`.
    if (type == nullptr || type->code() != TypeCode::Struct) {
        return false;
    }
    const auto *record = static_cast<const StructType *>(type);
    if (record->size() != 3) {
        return false;
    }
    const std::optional<std::size_t> start = record->findField("start");
    const std::optional<std::size_t> stop  = record->findField("stop");
    const std::optional<std::size_t> step  = record->findField("step");
    if (!start || !stop || !step) {
        return false;
    }
    const auto nullableInteger = [&](std::size_t index) {
        const Type *field = record->typeAt(index);
        if (field == nullptr || field->code() != TypeCode::Tuple) {
            return false;
        }
        const auto *tagged = static_cast<const TupleType *>(field);
        return tagged->isNullable() && tagged->payloadType() != nullptr &&
               tagged->payloadType()->code() == TypeCode::Int64;
    };
    return nullableInteger(*start) && nullableInteger(*stop) && record->typeAt(*step) != nullptr &&
           record->typeAt(*step)->code() == TypeCode::Int64;
}

std::optional<Type *> sequenceElement(const Type *type) {
    if (type == nullptr) {
        return std::nullopt;
    }
    if (type->code() == TypeCode::Array) {
        return static_cast<const ArrayType *>(type)->firstDimensionElement();
    }
    if (type->code() == TypeCode::String) {
        return Type::String();
    }
    if (type->code() == TypeCode::Stream) {
        return static_cast<const StreamType *>(type)->elemType();
    }
    if (isRangeType(type)) {
        // A Range's rounds are its integer positions: that is a fact of the Range type, like an
        // array's element and a stream's element, not a rule about how a loop is written.
        return Type::Int64();
    }
    return std::nullopt;
}

std::vector<Type *> tupleComponents(const Type *type) {
    if (type == nullptr || type->code() != TypeCode::Tuple) {
        return {};
    }
    const auto *tuple = static_cast<const TupleType *>(type);
    std::vector<Type *> parts;
    parts.reserve(tuple->size());
    for (std::size_t i = 0; i < tuple->size(); ++i) {
        const Type *component = tuple->typeAt(i);
        if (component == nullptr) {
            return {};
        }
        // `iterableElements`' tuple space: one sequence element per component, read by the same
        // query a single sequence uses (an array's element, a string's code point, a stream's
        // element, a Range's integer position). A custom `__iter__` is left undecided here, so the
        // whole space is undecided rather than guessed.
        const std::optional<Type *> element = sequenceElement(component);
        if (!element.has_value()) {
            return {};
        }
        parts.push_back(*element);
    }
    return parts;
}

Type *singleOrTuple(const std::vector<Type *> &parts) {
    if (parts.empty()) {
        return nullptr;
    }
    for (Type *part : parts) {
        if (part == nullptr) {
            return nullptr;
        }
    }
    if (parts.size() == 1) {
        return parts.front();
    }
    return TupleType::create(parts);
}

Type *arrayOf(Type *element) {
    return element == nullptr ? nullptr : static_cast<Type *>(ArrayType::create(element));
}

Type *streamOf(Type *element, Type *terminal) {
    return element == nullptr
               ? nullptr
               : static_cast<Type *>(
                     StreamType::create(element, camel::core::sem::ResourceSignature{}, terminal));
}

Type *stateExpected(Type *position, size_t stateCount, size_t index) {
    if (position == nullptr || stateCount == 0 || index >= stateCount) {
        return nullptr;
    }
    Type *element = nullptr;
    if (position->code() == TypeCode::Array) {
        element = static_cast<ArrayType *>(position)->firstDimensionElement();
    } else if (position->code() == TypeCode::Stream) {
        element = static_cast<StreamType *>(position)->elemType();
    } else {
        return nullptr;
    }
    if (element == nullptr) {
        return nullptr;
    }
    if (stateCount == 1) {
        return element;
    }
    if (element->code() != TypeCode::Tuple) {
        return nullptr;
    }
    const auto *elementTuple = static_cast<const TupleType *>(element);
    return elementTuple->size() == stateCount ? elementTuple->typeAt(index) : nullptr;
}

Type *tupleComponentAt(Type *type, size_t index) {
    if (type == nullptr || type->code() != TypeCode::Tuple) {
        return nullptr;
    }
    const auto *tuple = static_cast<const TupleType *>(type);
    return index < tuple->size() ? tuple->typeAt(index) : nullptr;
}

namespace {

/// The enum a static `fields` walk walks by its variants, or nullptr for any other subject.
const EnumType *staticEnumSubject(Type *subject) {
    return subject != nullptr ? camel::core::type::asEnumType(subject) : nullptr;
}

/// The type a variant's payload has: the tuple of position types, the struct type its fields
/// write, or the empty tuple for a variant with no data.
Type *staticVariantPayloadType(const EnumVariant &variant) {
    switch (variant.shape) {
    case VariantShape::Unit:
        return TupleType::create();
    case VariantShape::Tuple:
        return TupleType::create(variant.fieldTypes);
    case VariantShape::Struct: {
        StructTypeFactory fields;
        for (size_t i = 0; i < variant.fieldTypes.size(); ++i) {
            fields.add(variant.fieldNames[i], variant.fieldTypes[i]);
        }
        return fields.build();
    }
    }
    return TupleType::create();
}

} // namespace

std::optional<size_t> staticMemberCount(Type *subject) {
    if (const EnumType *enumType = staticEnumSubject(subject)) {
        return enumType->variantCount();
    }
    return camel::core::type::tree::arity(subject);
}

std::string staticMemberName(Type *subject, size_t index) {
    if (const EnumType *enumType = staticEnumSubject(subject)) {
        return enumType->variant(index).name;
    }
    return camel::core::type::tree::childName(subject, index);
}

Type *staticMemberType(Type *subject, size_t index) {
    if (const EnumType *enumType = staticEnumSubject(subject)) {
        return staticVariantPayloadType(enumType->variant(index));
    }
    return camel::core::type::tree::childType(subject, index);
}

} // namespace camel::compile::typecheck::loop_types