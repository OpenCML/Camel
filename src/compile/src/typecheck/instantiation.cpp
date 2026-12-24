// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one spelling of a generic instance's argument texts and key; see instantiation.h.
 */

#include "instantiation.h"

#include "camel/core/data/primary.h"
#include "camel/core/type/members.h"

#include <cstddef>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace camel::compile::typecheck {

using namespace camel::core::data;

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
    if (std::dynamic_pointer_cast<StringData>(data)) {
        return data->toString();
    }
    if (auto flag = std::dynamic_pointer_cast<PrimaryData<bool>>(data)) {
        return flag->data() ? "true" : "false";
    }
    if (auto integer = std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)) {
        return std::to_string(integer->data());
    }
    if (auto integer = std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)) {
        return std::to_string(integer->data());
    }
    return data != nullptr ? data->toString() : std::string("?");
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