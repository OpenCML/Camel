// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "loop_types.h"

#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/utils/type.h"

namespace camel::compile::typecheck::loop_types {

using camel::core::type::ArrayType;
using camel::core::type::StreamType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::TypeCode;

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

std::optional<Type *> sequenceElement(const Type *type, bool rangeRounds) {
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
    if (rangeRounds && isRangeType(type)) {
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
        // `iterableElements`' tuple space: an array along its first dimension, a string as its
        // one-character strings, a stream by its element. A range or a custom `__iter__` is left
        // undecided here (the lead's ruling), so the whole space is undecided rather than guessed.
        std::optional<Type *> element;
        if (component->code() == TypeCode::Array) {
            element = static_cast<const ArrayType *>(component)->firstDimensionElement();
        } else if (component->code() == TypeCode::String) {
            element = Type::String();
        } else if (component->code() == TypeCode::Stream) {
            element = static_cast<const StreamType *>(component)->elemType();
        } else {
            return {};
        }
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

Type *stateExpected(Type *position, size_t stateCount, size_t index, bool emptyArrayState) {
    if (position == nullptr || stateCount == 0 || index >= stateCount) {
        return nullptr;
    }
    if (stateCount == 1) {
        if (emptyArrayState && position->code() == TypeCode::Array) {
            return static_cast<ArrayType *>(position)->firstDimensionElement();
        }
        return position;
    }
    if (position->code() != TypeCode::Tuple) {
        return nullptr;
    }
    const auto *positionTuple = static_cast<const TupleType *>(position);
    return index < positionTuple->size() ? positionTuple->typeAt(index) : nullptr;
}

Type *tupleComponentAt(Type *type, size_t index) {
    if (type == nullptr || type->code() != TypeCode::Tuple) {
        return nullptr;
    }
    const auto *tuple = static_cast<const TupleType *>(type);
    return index < tuple->size() ? tuple->typeAt(index) : nullptr;
}

} // namespace camel::compile::typecheck::loop_types