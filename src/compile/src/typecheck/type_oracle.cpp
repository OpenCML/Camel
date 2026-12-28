// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "type_oracle.h"

#include "camel/compile/gct/types.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/other.h"
#include "camel/core/type/typecall.h"
#include "camel/utils/type.h"

#include <string>
#include <vector>

namespace camel::compile::typecheck {

using camel::core::type::FunctionType;
using camel::core::type::StreamType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCallType;
using camel::core::type::TypeCode;

Type *evaluateTypeLayer(Type *type) {
    if (type == nullptr || gct::hasTypeOfPlaceholder(type)) {
        return nullptr;
    }
    if (camel::core::type::containsTypeVar(type) ||
        camel::core::type::containsGuardedTypeMatch(type)) {
        return nullptr;
    }
    if (!camel::core::type::containsTypeCall(type)) {
        return type;
    }
    // A composite holding a type call is rebuilt around the evaluated parts: an array's
    // element, a stream's element and terminal, a function's parameters and exit, a tuple's
    // members, an applied type's parameters. A shape this stage cannot rebuild stays Unknown
    // rather than handing back a type that still holds the call.
    switch (type->code()) {
    case TypeCode::Array: {
        auto *array = static_cast<camel::core::type::ArrayType *>(type);
        Type *elem  = evaluateTypeLayer(array->elemType());
        return elem != nullptr ? array->withElementType(elem) : nullptr;
    }
    case TypeCode::Stream: {
        auto *stream = static_cast<camel::core::type::StreamType *>(type);
        Type *elem   = evaluateTypeLayer(stream->elemType());
        Type *terminal =
            stream->terminalType() != nullptr ? evaluateTypeLayer(stream->terminalType()) : nullptr;
        if (elem == nullptr || (stream->terminalType() != nullptr && terminal == nullptr)) {
            return nullptr;
        }
        return StreamType::create(elem, stream->resources(), terminal);
    }
    case TypeCode::Function: {
        auto *function       = static_cast<camel::core::type::FunctionType *>(type);
        FunctionType *result = function;
        for (size_t i = 0; i < function->withTypesCount(); ++i) {
            Type *held = function->withTypeAt(i);
            Type *next = evaluateTypeLayer(held);
            if (next == nullptr) {
                return nullptr;
            }
            if (next != held) {
                result = result->withWithTypeAt(i, next);
            }
        }
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            Type *held = function->normTypeAt(i);
            Type *next = evaluateTypeLayer(held);
            if (next == nullptr) {
                return nullptr;
            }
            if (next != held) {
                result = result->withNormTypeAt(i, next);
            }
        }
        if (function->hasExitType()) {
            Type *held = function->exitType();
            Type *next = evaluateTypeLayer(held);
            if (next == nullptr) {
                return nullptr;
            }
            if (next != held) {
                result = result->withExitType(next);
            }
        }
        return result;
    }
    case TypeCode::Tuple: {
        auto *tuple  = static_cast<camel::core::type::TupleType *>(type);
        bool changed = false;
        std::vector<Type *> types;
        types.reserve(tuple->size());
        for (Type *elem : tuple->types()) {
            Type *next = evaluateTypeLayer(elem);
            if (next == nullptr) {
                return nullptr;
            }
            types.push_back(next);
            changed |= next != elem;
        }
        if (!changed) {
            return type;
        }
        if (tuple->isNullable()) {
            return TupleType::nullable(types.front());
        }
        if (tuple->isFallible()) {
            return TupleType::fallible(types.front());
        }
        return tuple->isCell() ? TupleType::cell(types.front()) : TupleType::create(types);
    }
    default:
        break;
    }
    if (type->code() == TypeCallType::typeCode()) {
        auto *call = static_cast<TypeCallType *>(type);
        std::vector<Type *> arguments;
        arguments.reserve(call->paramsSpan().size());
        for (Type *argument : call->paramsSpan()) {
            Type *resolved = evaluateTypeLayer(argument);
            if (resolved == nullptr) {
                return nullptr;
            }
            arguments.push_back(resolved);
        }
        std::string error;
        return TypeCallType::evaluate(call->name(), arguments, error);
    }
    if (type->isOtherType()) {
        auto *applied = static_cast<camel::core::type::OtherType *>(type);
        if (applied->typeArguments() && applied->paramCount() > 0) {
            std::vector<Type *> params;
            params.reserve(applied->paramsSpan().size());
            for (Type *param : applied->paramsSpan()) {
                Type *resolved = evaluateTypeLayer(param);
                if (resolved == nullptr) {
                    return nullptr;
                }
                params.push_back(resolved);
            }
            return applied->cloneWithParams(params);
        }
    }
    return nullptr;
}

bool typeOutsideStated(const Type *type) {
    if (type == nullptr) {
        return false;
    }
    const TypeCode code = type->code();
    if (code == TypeCode::TypeVar || code == TypeCode::TypeFunc || code == TypeCode::EnumHole) {
        return false;
    }
    if (code == TypeCallType::typeCode() || code == camel::core::type::MatchTypeType::typeCode() ||
        code == camel::core::type::StaticErrorType::typeCode()) {
        return false;
    }
    return true;
}

} // namespace camel::compile::typecheck