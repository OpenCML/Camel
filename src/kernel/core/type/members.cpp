// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/members.h"

#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"

#include <unordered_set>
#include <vector>

namespace camel::core::type {

void forEachTypeMember(const Type *type, const std::function<void(const Type *)> &visit) {
    if (type == nullptr) {
        return;
    }
    if (type->code() == TypeCode::Array) {
        if (const auto *array = static_cast<const ArrayType *>(type);
            array->elemType() != nullptr) {
            visit(array->elemType());
        }
        return;
    }
    if (type->code() == TypeCode::Tuple) {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (tuple->typeAt(i) != nullptr) {
                visit(tuple->typeAt(i));
            }
        }
        return;
    }
    if (type->code() == TypeCode::Struct) {
        const auto *structure = static_cast<const StructType *>(type);
        for (Type *field : structure->types()) {
            if (field != nullptr) {
                visit(field);
            }
        }
        for (Type *arg : structure->typeArgs()) {
            if (arg != nullptr) {
                visit(arg);
            }
        }
        return;
    }
    if (type->code() == TypeCode::Function) {
        const auto *function = static_cast<const FunctionType *>(type);
        for (size_t i = 0; i < function->withTypesCount(); ++i) {
            if (function->withTypeAt(i) != nullptr) {
                visit(function->withTypeAt(i));
            }
        }
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            if (function->normTypeAt(i) != nullptr) {
                visit(function->normTypeAt(i));
            }
        }
        if (function->hasExitType() && function->exitType() != nullptr) {
            visit(function->exitType());
        }
        return;
    }
    if (type->code() == TypeCode::Stream) {
        const auto *stream = static_cast<const StreamType *>(type);
        if (stream->elemType() != nullptr) {
            visit(stream->elemType());
        }
        if (stream->terminalType() != nullptr) {
            visit(stream->terminalType());
        }
        return;
    }
    if (type->code() == TypeCode::Ref) {
        const auto *ref = static_cast<const RefType *>(type);
        if (ref->contentType() != nullptr) {
            visit(ref->contentType());
        }
        return;
    }
    if (type->code() == EnumType::typeCode()) {
        const auto *enumeration = asEnumType(type);
        if (enumeration != nullptr) {
            if (enumeration->complete() && !enumeration->pending()) {
                for (const EnumVariant &variant : enumeration->variants()) {
                    for (Type *fieldType : variant.fieldTypes) {
                        if (fieldType != nullptr) {
                            visit(fieldType);
                        }
                    }
                }
            }
            for (Type *arg : enumeration->paramsSpan()) {
                if (arg != nullptr) {
                    visit(arg);
                }
            }
        }
        return;
    }
    if (hasFlag(static_cast<uint32_t>(type->code()), TypeFlag::OtherType)) {
        const auto *other = static_cast<const OtherType *>(type);
        for (Type *arg : other->paramsSpan()) {
            if (arg != nullptr) {
                visit(arg);
            }
        }
    }
}

namespace {

bool hasOpenClause(const Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == TypeCode::Function) {
        return static_cast<const FunctionType *>(type)->resources().mode ==
               sem::ResourceSignature::Mode::Generic;
    }
    if (type->code() == TypeCode::Stream) {
        return static_cast<const StreamType *>(type)->resources().mode ==
               sem::ResourceSignature::Mode::Generic;
    }
    return false;
}

bool isOpenResourceVisiting(const Type *type, std::unordered_set<const Type *> &visited) {
    if (type == nullptr || visited.contains(type)) {
        return false;
    }
    if (hasOpenClause(type)) {
        return true;
    }
    visited.insert(type);
    bool open = false;
    forEachTypeMember(type, [&](const Type *member) {
        if (!open && isOpenResourceVisiting(member, visited)) {
            open = true;
        }
    });
    return open;
}

sem::ResourceSignature
adoptClause(const sem::ResourceSignature &declared, const sem::ResourceSignature &actual) {
    if (actual.mode != sem::ResourceSignature::Mode::Concrete) {
        return declared;
    }
    if (declared.mode == sem::ResourceSignature::Mode::Generic) {
        return actual;
    }
    if (!declared.pure()) {
        return sem::both(declared, actual);
    }
    return declared;
}

struct Filling {
    std::vector<std::pair<const Type *, const Type *>> active;

    bool entered(const Type *pattern, const Type *actual) {
        for (const auto &[p, a] : active) {
            if (p == pattern && a == actual) {
                return false;
            }
        }
        return true;
    }
};

Type *fillType(
    Filling &state, Type *pattern, const Type *actual, bool withGlobal,
    const sem::ResourceSignature *global);

Type *fillFunction(
    Filling &state, FunctionType *pattern, const FunctionType *actual, bool withGlobal,
    const sem::ResourceSignature *global) {
    FunctionType *result = pattern;
    if (withGlobal) {
        if (pattern->resources().mode == sem::ResourceSignature::Mode::Generic) {
            result = pattern->withResources(*global);
        }
    } else if (actual != nullptr) {
        const sem::ResourceSignature adopted =
            adoptClause(pattern->resources(), actual->resources());
        if (!(adopted == pattern->resources())) {
            result = pattern->withResources(adopted);
        }
    }
    if (actual != nullptr && pattern->withTypesCount() == actual->withTypesCount() &&
        pattern->normTypesCount() == actual->normTypesCount()) {
        for (size_t i = 0; i < pattern->withTypesCount(); ++i) {
            Type *filled =
                fillType(state, pattern->withTypeAt(i), actual->withTypeAt(i), withGlobal, global);
            if (filled != pattern->withTypeAt(i)) {
                result = result->withWithTypeAt(i, filled);
            }
        }
        for (size_t i = 0; i < pattern->normTypesCount(); ++i) {
            Type *filled =
                fillType(state, pattern->normTypeAt(i), actual->normTypeAt(i), withGlobal, global);
            if (filled != pattern->normTypeAt(i)) {
                result = result->withNormTypeAt(i, filled);
            }
        }
        if (pattern->hasExitType() && actual->hasExitType()) {
            Type *filled =
                fillType(state, pattern->exitType(), actual->exitType(), withGlobal, global);
            if (filled != pattern->exitType()) {
                result = result->withExitType(filled);
            }
        }
    }
    return result;
}

Type *fillType(
    Filling &state, Type *pattern, const Type *actual, bool withGlobal,
    const sem::ResourceSignature *global) {
    if (pattern == nullptr) {
        return nullptr;
    }
    if (!withGlobal && actual == nullptr) {
        return pattern;
    }
    if (!state.entered(pattern, actual)) {
        return withGlobal ? pattern : const_cast<Type *>(actual);
    }
    state.active.emplace_back(pattern, actual);

    Type *result = pattern;
    if (pattern->code() == TypeCode::Function) {
        const auto *actualFunction = actual != nullptr && actual->code() == TypeCode::Function
                                         ? static_cast<const FunctionType *>(actual)
                                         : nullptr;
        result                     = fillFunction(
            state,
            static_cast<FunctionType *>(pattern),
            actualFunction,
            withGlobal,
            global);
    } else if (pattern->code() == TypeCode::Stream) {
        auto *stream                     = static_cast<StreamType *>(pattern);
        sem::ResourceSignature resources = stream->resources();
        if (withGlobal) {
            if (resources.mode == sem::ResourceSignature::Mode::Generic) {
                resources = *global;
            }
        } else if (actual != nullptr && actual->code() == TypeCode::Stream) {
            resources =
                adoptClause(resources, static_cast<const StreamType *>(actual)->resources());
        }
        Type *elem     = stream->elemType();
        Type *terminal = stream->terminalType();
        if (withGlobal || (actual != nullptr && actual->code() == TypeCode::Stream)) {
            const auto *actualStream = actual != nullptr && actual->code() == TypeCode::Stream
                                           ? static_cast<const StreamType *>(actual)
                                           : nullptr;
            if (actualStream != nullptr) {
                elem = fillType(
                    state,
                    stream->elemType(),
                    actualStream->elemType(),
                    withGlobal,
                    global);
                if (stream->terminalType() != nullptr && actualStream->terminalType() != nullptr) {
                    terminal = fillType(
                        state,
                        stream->terminalType(),
                        actualStream->terminalType(),
                        withGlobal,
                        global);
                }
            } else {
                elem     = fillType(state, stream->elemType(), nullptr, withGlobal, global);
                terminal = fillType(state, stream->terminalType(), nullptr, withGlobal, global);
            }
        }
        if (resources == stream->resources() && elem == stream->elemType() &&
            terminal == stream->terminalType()) {
            result = pattern;
        } else {
            result = StreamType::create(elem, resources, terminal);
        }
    } else if (pattern->code() == TypeCode::Struct) {
        auto *structure          = static_cast<StructType *>(pattern);
        const auto *actualStruct = actual != nullptr && actual->code() == TypeCode::Struct
                                       ? static_cast<const StructType *>(actual)
                                       : nullptr;
        if (structure->named() && actualStruct != nullptr && actualStruct->named() &&
            structure->decl() == actualStruct->decl() &&
            structure->typeArgCount() == actualStruct->typeArgCount()) {
            bool changedArgs = false;
            std::vector<Type *> args;
            args.reserve(structure->typeArgCount());
            for (size_t i = 0; i < structure->typeArgCount(); ++i) {
                Type *filled = fillType(
                    state,
                    structure->typeArgAt(i),
                    actualStruct->typeArgAt(i),
                    withGlobal,
                    global);
                args.push_back(filled);
                changedArgs = changedArgs || filled != structure->typeArgAt(i);
            }
            if (changedArgs) {
                result = StructType::get(structure->decl(), args);
            }
        }
        {
            auto *fieldOwner = result == pattern ? structure : static_cast<StructType *>(result);
            bool changed     = false;
            std::vector<Type *> fields;
            fields.reserve(structure->size());
            for (size_t i = 0; i < structure->size(); ++i) {
                Type *field       = structure->typeAt(i);
                Type *actualField = nullptr;
                if (actualStruct != nullptr) {
                    if (structure->named() && actualStruct->named()) {
                        if (const auto index = actualStruct->findField(structure->fieldName(i))) {
                            actualField = actualStruct->typeAt(*index);
                        }
                    } else if (
                        i < actualStruct->size() &&
                        actualStruct->fieldName(i) == structure->fieldName(i)) {
                        actualField = actualStruct->typeAt(i);
                    }
                }
                Type *filled = fillType(state, field, actualField, withGlobal, global);
                fields.push_back(filled);
                changed = changed || filled != field;
            }
            if (changed) {
                result = fieldOwner->withFieldTypes(fields);
            }
        }
    } else if (pattern->code() == TypeCode::Array) {
        auto *array             = static_cast<ArrayType *>(pattern);
        const auto *actualArray = actual != nullptr && actual->code() == TypeCode::Array
                                      ? static_cast<const ArrayType *>(actual)
                                      : nullptr;
        Type *elem              = fillType(
            state,
            array->elemType(),
            actualArray != nullptr ? actualArray->elemType() : nullptr,
            withGlobal,
            global);
        if (elem != array->elemType()) {
            result = array->withElementType(elem);
        }
    } else if (pattern->code() == TypeCode::Tuple) {
        auto *tuple             = static_cast<TupleType *>(pattern);
        const auto *actualTuple = actual != nullptr && actual->code() == TypeCode::Tuple
                                      ? static_cast<const TupleType *>(actual)
                                      : nullptr;
        if (tuple->isCell()) {
            result = pattern; // Mutable cell content: what the first write says is not the type.
        } else if (tuple->isTagged()) {
            // A nullable or fallible position can be read from the value it wraps: a plain
            // callback entering `T?` is the payload of that position, so its resources fill it.
            const Type *actualPayload = actualTuple != nullptr && actualTuple->isTagged()
                                            ? actualTuple->payloadType()
                                            : actual;
            Type *payload =
                fillType(state, tuple->payloadType(), actualPayload, withGlobal, global);
            if (payload != tuple->payloadType()) {
                result = tuple->isNullable() ? TupleType::nullable(payload)
                                             : TupleType::fallible(payload);
            }
        } else if (
            actualTuple != nullptr && !actualTuple->isCell() && !actualTuple->isTagged() &&
            tuple->size() == actualTuple->size()) {
            bool changed = false;
            std::vector<Type *> members;
            members.reserve(tuple->size());
            for (size_t i = 0; i < tuple->size(); ++i) {
                Type *filled =
                    fillType(state, tuple->typeAt(i), actualTuple->typeAt(i), withGlobal, global);
                members.push_back(filled);
                changed = changed || filled != tuple->typeAt(i);
            }
            if (changed) {
                result = TupleType::create(members);
            }
        }
    } else if (pattern->code() == TypeCode::Ref) {
        result = pattern; // A reference's content is rewritten through the box: not trusted.
    } else if (pattern->code() == EnumType::typeCode()) {
        auto *enumeration      = asEnumType(pattern);
        const auto *actualEnum = actual != nullptr && actual->code() == EnumType::typeCode()
                                     ? asEnumType(actual)
                                     : nullptr;
        if (enumeration != nullptr &&
            (withGlobal || (actualEnum != nullptr && enumeration->decl() == actualEnum->decl() &&
                            enumeration->paramCount() == actualEnum->paramCount()))) {
            const EnumType *sourceEnum =
                actualEnum != nullptr && enumeration->decl() == actualEnum->decl() &&
                        enumeration->paramCount() == actualEnum->paramCount()
                    ? actualEnum
                    : nullptr;
            bool changedArgs = false;
            std::vector<Type *> args;
            args.reserve(enumeration->paramCount());
            for (size_t i = 0; i < enumeration->paramCount(); ++i) {
                Type *filled = fillType(
                    state,
                    enumeration->paramsSpan()[i],
                    sourceEnum != nullptr ? sourceEnum->paramsSpan()[i] : nullptr,
                    withGlobal,
                    global);
                args.push_back(filled);
                changedArgs = changedArgs || filled != enumeration->paramsSpan()[i];
            }
            if (changedArgs) {
                result = EnumType::get(enumeration->decl(), args);
            }
            auto *fieldOwner = result == pattern ? enumeration : asEnumType(result);
            if (fieldOwner != nullptr && fieldOwner->complete() && !fieldOwner->pending()) {
                bool changed = false;
                std::vector<std::vector<Type *>> variants;
                variants.reserve(fieldOwner->variantCount());
                for (size_t tag = 0; tag < fieldOwner->variantCount(); ++tag) {
                    const EnumVariant &mine   = fieldOwner->variant(tag);
                    const bool hasTheirs      = sourceEnum != nullptr && sourceEnum->complete() &&
                                                !sourceEnum->pending() &&
                                                tag < sourceEnum->variantCount();
                    const EnumVariant *theirs = hasTheirs ? &sourceEnum->variant(tag) : nullptr;
                    std::vector<Type *> fields;
                    fields.reserve(mine.fieldTypes.size());
                    for (size_t i = 0; i < mine.fieldTypes.size(); ++i) {
                        Type *actualField = theirs != nullptr && i < theirs->fieldTypes.size()
                                                ? theirs->fieldTypes[i]
                                                : nullptr;
                        Type *filled =
                            fillType(state, mine.fieldTypes[i], actualField, withGlobal, global);
                        fields.push_back(filled);
                        changed = changed || filled != mine.fieldTypes[i];
                    }
                    variants.push_back(std::move(fields));
                }
                if (changed) {
                    result = fieldOwner->withVariantFieldTypes(variants);
                }
            }
        }
    } else if (pattern->code() == MapType::typeCode() || pattern->code() == SetType::typeCode()) {
        const auto *collection = static_cast<const CollectionType *>(pattern);
        const auto *actualCollection =
            actual != nullptr &&
                    (actual->code() == MapType::typeCode() || actual->code() == SetType::typeCode())
                ? static_cast<const CollectionType *>(actual)
                : nullptr;
        bool changed = false;
        std::vector<Type *> params;
        params.reserve(collection->paramCount());
        for (size_t i = 0; i < collection->paramCount(); ++i) {
            Type *actualParam = actualCollection != nullptr && i < actualCollection->paramCount()
                                    ? actualCollection->paramsSpan()[i]
                                    : nullptr;
            Type *filled =
                fillType(state, collection->paramsSpan()[i], actualParam, withGlobal, global);
            params.push_back(filled);
            changed = changed || filled != collection->paramsSpan()[i];
        }
        if (changed) {
            result = static_cast<OtherType *>(const_cast<CollectionType *>(collection))
                         ->cloneWithParams(params);
        }
    } else if (hasFlag(static_cast<uint32_t>(pattern->code()), TypeFlag::OtherType)) {
        auto *other = const_cast<OtherType *>(static_cast<const OtherType *>(pattern));
        const auto *actualOther =
            actual != nullptr && hasFlag(static_cast<uint32_t>(actual->code()), TypeFlag::OtherType)
                ? static_cast<const OtherType *>(actual)
                : nullptr;
        bool changed = false;
        std::vector<Type *> params;
        params.reserve(other->paramCount());
        for (size_t i = 0; i < other->paramCount(); ++i) {
            Type *actualParam = actualOther != nullptr && i < actualOther->paramCount()
                                    ? actualOther->paramsSpan()[i]
                                    : nullptr;
            Type *filled = fillType(state, other->paramsSpan()[i], actualParam, withGlobal, global);
            params.push_back(filled);
            changed = changed || filled != other->paramsSpan()[i];
        }
        if (changed) {
            result = other->cloneWithParams(params);
        }
    }
    state.active.pop_back();
    return result;
}

} // namespace

bool isOpenResource(const Type *type) {
    std::unordered_set<const Type *> visited;
    return isOpenResourceVisiting(type, visited);
}

bool hasOpenResourceParameter(const FunctionType *function) {
    if (function == nullptr) {
        return false;
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (isOpenResource(function->withTypeAt(i))) {
            return true;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (isOpenResource(function->normTypeAt(i))) {
            return true;
        }
    }
    return false;
}

namespace {

bool hasOpenFunctionVisiting(const Type *type, std::unordered_set<const Type *> &visited) {
    if (type == nullptr || visited.contains(type)) {
        return false;
    }
    if (type->code() == TypeCode::Function) {
        const sem::ResourceSignature &signature =
            static_cast<const FunctionType *>(type)->resources();
        // A callback whose clause uses its own parameter or a captured value, names classes
        // without a resource, or reaches outside the program without naming what it reaches does
        // not have a resource set the caller can name. An open signature is the same. A callback
        // whose only resources are named ambient ones (a named ambient resource carries `external`
        // in its signature) has a set that can be named.
        if (signature.mode != sem::ResourceSignature::Mode::Concrete || !signature.params.empty() ||
            !signature.captures.empty() || !signature.anyOf.empty() ||
            (signature.external && signature.ambient.empty())) {
            return true;
        }
    }
    visited.insert(type);
    bool open = false;
    forEachTypeMember(type, [&](const Type *member) {
        if (!open && hasOpenFunctionVisiting(member, visited)) {
            open = true;
        }
    });
    return open;
}

} // namespace

bool hasOpenFunctionParameter(const FunctionType *function) {
    if (function == nullptr) {
        return false;
    }
    std::unordered_set<const Type *> visited;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (hasOpenFunctionVisiting(function->withTypeAt(i), visited)) {
            return true;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (hasOpenFunctionVisiting(function->normTypeAt(i), visited)) {
            return true;
        }
    }
    return false;
}

Type *fillOpenResources(Type *pattern, const Type *actual) {
    if (pattern == nullptr || actual == nullptr) {
        return pattern;
    }
    Filling state;
    return fillType(state, pattern, actual, false, nullptr);
}

FunctionType *fillOpenResourceParameters(FunctionType *pattern, const FunctionType *expected) {
    if (pattern == nullptr || expected == nullptr) {
        return pattern;
    }
    FunctionType *result = pattern;
    if (pattern->withTypesCount() == expected->withTypesCount()) {
        for (size_t i = 0; i < pattern->withTypesCount(); ++i) {
            Type *filled = fillOpenResources(pattern->withTypeAt(i), expected->withTypeAt(i));
            if (filled != pattern->withTypeAt(i)) {
                result = result->withWithTypeAt(i, filled);
            }
        }
    }
    if (pattern->normTypesCount() == expected->normTypesCount()) {
        for (size_t i = 0; i < pattern->normTypesCount(); ++i) {
            Type *filled = fillOpenResources(pattern->normTypeAt(i), expected->normTypeAt(i));
            if (filled != pattern->normTypeAt(i)) {
                result = result->withNormTypeAt(i, filled);
            }
        }
    }
    if (pattern->hasExitType() && expected->hasExitType()) {
        Type *filled = fillOpenResources(pattern->exitType(), expected->exitType());
        if (filled != pattern->exitType()) {
            result = result->withExitType(filled);
        }
    }
    return result;
}

Type *fillOpenResourcesWith(Type *pattern, const sem::ResourceSignature &global) {
    if (pattern == nullptr) {
        return nullptr;
    }
    Filling state;
    return fillType(state, pattern, nullptr, true, &global);
}

namespace {

std::string resourceBindingTextOf(const Type *type, size_t depth) {
    if (type == nullptr) {
        return "?";
    }
    std::string text = type->toString();
    if (depth > 8) {
        return text;
    }
    if (type->code() == TypeCode::Struct) {
        const auto *structure = static_cast<const StructType *>(type);
        if (structure->named()) {
            text += "{";
            for (size_t i = 0; i < structure->size(); ++i) {
                if (i > 0) {
                    text += ", ";
                }
                text += structure->fieldName(i);
                text += ": ";
                text += resourceBindingTextOf(structure->typeAt(i), depth + 1);
            }
            text += "}";
        }
        return text;
    }
    if (type->code() == EnumType::typeCode()) {
        const auto *enumeration = asEnumType(type);
        if (enumeration != nullptr && enumeration->complete() && !enumeration->pending()) {
            text += "{";
            for (const EnumVariant &variant : enumeration->variants()) {
                text += variant.name;
                text += "(";
                for (size_t i = 0; i < variant.fieldTypes.size(); ++i) {
                    if (i > 0) {
                        text += ", ";
                    }
                    text += resourceBindingTextOf(variant.fieldTypes[i], depth + 1);
                }
                text += ");";
            }
            text += "}";
        }
        return text;
    }
    return text;
}

} // namespace

std::string resourceBindingText(const Type *type) { return resourceBindingTextOf(type, 0); }

} // namespace camel::core::type
