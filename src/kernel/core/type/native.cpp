// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/native.h"

#include <mutex>
#include <string>
#include <unordered_map>

namespace camel::core::type {

namespace {

std::mutex &tableMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<std::string, Type *> &table() {
    static std::unordered_map<std::string, Type *> types;
    return types;
}

// The pair a type was registered under, by the type's address: a reader of a stable description
// names the type by that pair, and this is where the writer gets it. The first pair a type was
// registered under stays its name even if the type is registered again under another pair.
std::unordered_map<const Type *, std::string> &byType() {
    static std::unordered_map<const Type *, std::string> types;
    return types;
}

std::string keyOf(std::string_view module, std::string_view name) {
    std::string key(module);
    key.push_back('\x1f');
    key.append(name);
    return key;
}

constexpr char kSeparator = '\x1f';

} // namespace

void registerNativeType(std::string_view module, std::string_view name, Type *type) {
    std::lock_guard<std::mutex> lock(tableMutex());
    const std::string key = keyOf(module, name);
    if (const auto found = table().find(key); found != table().end() && found->second != type) {
        // The pair names another type now: the one it named before is no longer this module's type
        // of that name, so it loses the name a reader would resolve the pair to.
        byType().erase(found->second);
    }
    table()[key] = type;
    byType().emplace(type, key);
}

Type *findNativeType(std::string_view module, std::string_view name) {
    std::lock_guard<std::mutex> lock(tableMutex());
    const auto found = table().find(keyOf(module, name));
    return found == table().end() ? nullptr : found->second;
}

bool findNativeTypeName(const Type *type, std::string &module, std::string &name) {
    module.clear();
    name.clear();
    std::lock_guard<std::mutex> lock(tableMutex());
    const auto found = byType().find(type);
    if (found == byType().end()) {
        return false;
    }
    const std::size_t separator = found->second.find(kSeparator);
    module.assign(found->second, 0, separator);
    name.assign(found->second, separator + 1, std::string::npos);
    return true;
}

} // namespace camel::core::type
