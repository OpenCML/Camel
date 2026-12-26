// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one spelling of a generic instance's argument texts and key; see instantiation.h.
 */

#include "instantiation.h"

#include "camel/core/data/primary.h"
#include "camel/core/type/members.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace camel::compile::typecheck {

using namespace camel::core::data;
using camel::core::type::TypeCode;

namespace {

constexpr std::string_view kValueBindingPrefix    = "$value:";
constexpr std::string_view kValueKeyBindingPrefix = "$valuekey:";

constexpr std::size_t kMaxOpenInstancesPerTemplate = 8;
constexpr std::size_t kMaxInstanceWalkDepth        = 128;

thread_local InstanceRequestOrigin requestOrigin = InstanceRequestOrigin::Gir;

struct OpenInstances {
    std::unordered_set<std::string> keys;
    std::unordered_map<const camel::compile::Template *, std::size_t> byTemplate;
    std::size_t depth = 0;
};

thread_local OpenInstances openInstances;

} // namespace

std::string constasTextOf(const data_ptr_t &data) {
    if (data == nullptr || data->type() == nullptr) {
        return "?";
    }
    if (std::dynamic_pointer_cast<StringData>(data)) {
        return data->toString();
    }
    // A constant's text is its value and never a printed form that cuts it down: a float is its
    // bits in hex, so `1e-8` and `1e-9`, or two floats a decimal print rounds to the same three
    // digits, are two texts. The same text is the instance's argument text in its key.
    const auto hexBits = [](std::uint64_t bits, int digits) {
        char text[24];
        std::snprintf(
            text,
            sizeof(text),
            "0x%0*llx",
            digits,
            static_cast<unsigned long long>(bits));
        return std::string(text);
    };
    const TypeCode code = data->type()->code();
    switch (code) {
    case TypeCode::Bool:
        if (auto flag = std::dynamic_pointer_cast<PrimaryData<bool>>(data)) {
            return flag->data() ? "true" : "false";
        }
        break;
    case TypeCode::Int8:
        return std::to_string(
            static_cast<int>(std::dynamic_pointer_cast<PrimaryData<int8_t>>(data)->data()));
    case TypeCode::Int16:
        return std::to_string(
            static_cast<int>(std::dynamic_pointer_cast<PrimaryData<int16_t>>(data)->data()));
    case TypeCode::Int32:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)->data());
    case TypeCode::Int64:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)->data());
    case TypeCode::UInt8:
        return std::to_string(
            static_cast<unsigned>(std::dynamic_pointer_cast<PrimaryData<uint8_t>>(data)->data()));
    case TypeCode::UInt16:
        return std::to_string(
            static_cast<unsigned>(std::dynamic_pointer_cast<PrimaryData<uint16_t>>(data)->data()));
    case TypeCode::UInt32:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<uint32_t>>(data)->data());
    case TypeCode::UInt64:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<uint64_t>>(data)->data());
    case TypeCode::Float32:
        return hexBits(
            std::bit_cast<std::uint32_t>(
                std::dynamic_pointer_cast<PrimaryData<float>>(data)->data()),
            8);
    case TypeCode::Float64:
        return hexBits(
            std::bit_cast<std::uint64_t>(
                std::dynamic_pointer_cast<PrimaryData<double>>(data)->data()),
            16);
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        if (auto half = std::dynamic_pointer_cast<HalfData>(data)) {
            return hexBits(half->bits(), 4);
        }
        break;
    default:
        break;
    }
    return data->toString();
}

void instanceArgumentsOf(
    const FunctionType *funcType, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas,
    std::vector<std::string> &typeArgs, std::vector<std::string> &constArgs) {
    for (const auto &[name, bound] : bindings) {
        if (camel::core::type::findTypeBinding(outerBindings, name) != nullptr) {
            continue;
        }
        if (name.rfind(kValueBindingPrefix, 0) == 0 || name.rfind(kValueKeyBindingPrefix, 0) == 0) {
            continue;
        }
        if (name.rfind("$resources:", 0) == 0) {
            typeArgs.push_back(camel::core::type::resourceBindingText(bound));
        } else {
            typeArgs.push_back(bound->toString());
        }
    }
    if (constas == nullptr || funcType == nullptr) {
        return;
    }
    const size_t withParams = funcType->withTypesCount();
    for (size_t i = 0; i < withParams + funcType->normTypesCount(); ++i) {
        if (i < withParams ? !funcType->withIsConstasAt(i)
                           : !funcType->normIsConstasAt(i - withParams)) {
            continue;
        }
        const std::string name(funcType->argNameAt(i));
        const auto found = constas->find(name);
        if (found != constas->end()) {
            constArgs.push_back(constasTextOf(found->second));
        }
    }
}

InstanceKey instanceKeyOf(
    std::string_view moduleIdentity, std::string_view qualifiedName, const FunctionType *funcType,
    std::string_view overload, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas,
    std::string_view declarationIdentity, std::string_view enclosingInstance) {
    if (funcType == nullptr) {
        return {};
    }
    InstanceKey key;
    instanceArgumentsOf(funcType, outerBindings, bindings, constas, key.typeArgs, key.constArgs);
    key.text = encodeInstanceKey(
        moduleIdentity,
        qualifiedName,
        funcType->toString(),
        overload,
        key.typeArgs,
        key.constArgs,
        declarationIdentity,
        enclosingInstance);
    return key;
}

InstanceRequestOrigin currentInstanceRequestOrigin() { return requestOrigin; }

InstanceRequestScope::InstanceRequestScope(InstanceRequestOrigin origin)
    : previous_(requestOrigin) {
    requestOrigin = origin;
}

InstanceRequestScope::~InstanceRequestScope() { requestOrigin = previous_; }

bool canWalkInstance(const std::string &key, const camel::compile::Template *tmpl) {
    if (key.empty() || tmpl == nullptr || openInstances.depth >= kMaxInstanceWalkDepth) {
        return false;
    }
    if (openInstances.keys.contains(key)) {
        return false;
    }
    const auto found = openInstances.byTemplate.find(tmpl);
    return found == openInstances.byTemplate.end() || found->second < kMaxOpenInstancesPerTemplate;
}

InstanceWalkScope::InstanceWalkScope(const std::string &key, const camel::compile::Template *tmpl)
    : key_(key), tmpl_(tmpl) {
    openInstances.keys.insert(key_);
    ++openInstances.byTemplate[tmpl_];
    ++openInstances.depth;
}

InstanceWalkScope::~InstanceWalkScope() {
    --openInstances.depth;
    if (const auto found = openInstances.byTemplate.find(tmpl_);
        found != openInstances.byTemplate.end()) {
        if (--found->second == 0) {
            openInstances.byTemplate.erase(found);
        }
    }
    openInstances.keys.erase(key_);
}

} // namespace camel::compile::typecheck