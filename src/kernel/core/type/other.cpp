// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/other.h"
#include "camel/core/mm.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/ref.h"
#include "camel/core/type/storage.h"
#include "camel/utils/assert.h"

#include <span>
#include <unordered_set>

using namespace camel::core::type;

namespace camel::core::type {

std::mutex OtherTypeRegistry::mtx;
std::unordered_map<std::string, TypeCode> OtherTypeRegistry::registry;
std::unordered_map<TypeCode, std::string> OtherTypeRegistry::reverseRegistry;
std::atomic<unsigned int> OtherTypeRegistry::counter{0};

TypeCode registerOtherType(const std::string &typeName, TypeFlag flags) {
    // Code that sees the Composite flag treats the type as a CompositeType
    // object. Other types derive from OtherType instead, so they must not
    // carry that flag.
    GUARD(
        !hasFlag(static_cast<uint32_t>(flags), TypeFlag::Composite),
        "Other types cannot be flagged Composite: " + typeName);
    return OtherTypeRegistry::registerType(typeName, flags);
}

std::string OtherType::typeName() const {
    GUARD(camel::core::type::isOtherType(code_), "Not an OtherType");
    return OtherTypeRegistry::getTypeName(code_);
}

Type *
OtherType::cloneWithArguments(std::span<const TypeArgument> arguments, std::string &error) const {
    std::vector<Type *> types;
    types.reserve(arguments.size());
    for (const TypeArgument &argument : arguments) {
        if (argument.type == nullptr) {
            error = "type '" + typeName() + "' does not take a constant ('const ...') argument";
            return nullptr;
        }
        types.push_back(argument.type);
    }
    return cloneWithParams(std::span<Type *const>(types.data(), types.size()));
}

const Type *
OtherType::applyArguments(std::span<const TypeArgument> arguments, std::string &error) const {
    // A module type decides what its arguments mean; the core only routes them here.
    return cloneWithArguments(arguments, error);
}

Type **OtherType::copyParams(std::span<Type *const> params) {
    if (params.empty())
        return nullptr;
    size_t n     = params.size();
    void *arrMem = allocTypeStorage(TypeStorageKind::Params, n * sizeof(Type *), alignof(Type *));
    Type **p     = static_cast<Type **>(arrMem);
    for (size_t i = 0; i < n; ++i)
        p[i] = params[i];
    return p;
}

} // namespace camel::core::type

namespace camel::core::type {

TypeCode OtherTypeRegistry::registerType(const std::string &typeName, TypeFlag flags) {
    std::lock_guard<std::mutex> lock(mtx);

    auto it = registry.find(typeName);
    if (it != registry.end()) {
        return it->second;
    }

    uint32_t id = counter.fetch_add(1);
    if (id >= 0x0FFFFFFF) {
        throw std::runtime_error("Too many Other types registered!");
    }

    TypeCode newCode         = static_cast<TypeCode>(makeTypeCode(TypeFlag::OtherType | flags, id));
    registry[typeName]       = newCode;
    reverseRegistry[newCode] = typeName;
    return newCode;
}

std::string OtherTypeRegistry::getTypeName(TypeCode code) {
    std::lock_guard<std::mutex> lock(mtx);
    auto it = reverseRegistry.find(code);
    if (it != reverseRegistry.end()) {
        return it->second;
    }
    throw std::runtime_error("TypeCode not registered!");
}

namespace {

/// The walk `containsGraphHandle` is: visited types are remembered so a type that reaches itself
/// ends there. A type already visited that did not answer true cannot answer true the second time.
bool findsGraphHandle(const Type *type, std::unordered_set<const Type *> &seen) {
    if (type == nullptr || !seen.insert(type).second) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (findsGraphHandle(tuple->typeAt(i), seen)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        for (size_t i = 0; i < record->size(); ++i) {
            if (findsGraphHandle(record->typeAt(i), seen)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Array:
        return findsGraphHandle(static_cast<const ArrayType *>(type)->elemType(), seen);
    case TypeCode::Stream: {
        const auto *stream = static_cast<const StreamType *>(type);
        return findsGraphHandle(stream->elemType(), seen) ||
               (stream->terminalType() != nullptr &&
                findsGraphHandle(stream->terminalType(), seen));
    }
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        for (Type *member : function->withTypesSpan()) {
            if (findsGraphHandle(member, seen)) {
                return true;
            }
        }
        for (Type *member : function->normTypesSpan()) {
            if (findsGraphHandle(member, seen)) {
                return true;
            }
        }
        return function->hasExitType() && findsGraphHandle(function->exitType(), seen);
    }
    default:
        break;
    }
    if (const auto *box = RefType::as(type); box != nullptr) {
        return findsGraphHandle(box->contentType(), seen);
    }
    if (const auto *enumType = asEnumType(type); enumType != nullptr) {
        for (size_t tag = 0; tag < enumType->variantCount(); ++tag) {
            for (Type *field : enumType->variant(tag).fieldTypes) {
                if (findsGraphHandle(field, seen)) {
                    return true;
                }
            }
        }
        return false;
    }
    if (isOtherType(type->code())) {
        const auto *other = static_cast<const OtherType *>(type);
        if (other->isGraphHandle()) {
            return true;
        }
        for (Type *argument : other->paramsSpan()) {
            if (findsGraphHandle(argument, seen)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

bool containsGraphHandle(const Type *type) {
    std::unordered_set<const Type *> seen;
    return findsGraphHandle(type, seen);
}

} // namespace camel::core::type
