// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one spelling of a generic instance's argument texts and key; see instantiation.h.
 */

#include "instantiation.h"

#include "camel/core/data/primary.h"

#include <memory>
#include <utility>

namespace camel::compile::typecheck {

using namespace camel::core::data;

namespace {

constexpr std::string_view kValueBindingPrefix    = "$value:";
constexpr std::string_view kValueKeyBindingPrefix = "$valuekey:";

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
        typeArgs.push_back(bound->toString());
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
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas) {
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
        key.constArgs);
    return key;
}

} // namespace camel::compile::typecheck