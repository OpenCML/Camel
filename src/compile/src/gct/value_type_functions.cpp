// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/gct/value_type_functions.h"

#include "camel/compile/rule_match_table.h"
#include "camel/core/context/context.h"
#include "camel/core/type/typecall.h"

#include <mutex>
#include <unordered_map>

namespace camel::compile::gct {

namespace {

constexpr std::string_view kStaticKind = "RuleSet";
/// The slot a context keeps its `Match` records in (`Context::libraryState`).
constexpr const char *kMatchTableSlot = "gct.match_types";

const ValueTypeFunctionSpec kValueTypeFunctions[] = {
    {"Match", ValueTypeFunctionArg::RuleSet},
};

/// The `Match` records one context built, by the canonical key of the rule-set value. A record
/// holds the `Node` and `Graph` types of the context that built it, so the table is that context's:
/// it is kept in the context's library state, made on first use and let go with the context, and
/// two contexts of one process never share a record. The key names the rule set alone, the same
/// in every context, so the type's text and the bytes it is written as are shared: a module cache
/// written by one context is read by another.
struct MatchTypeTable {
    std::mutex mutex;
    std::unordered_map<std::string, camel::core::type::Type *> types;
};

/// The table `context` keeps its `Match` records in, made on first ask.
MatchTypeTable &matchTableOf(camel::core::context::Context &context) {
    return context.libraryTable<MatchTypeTable>(kMatchTableSlot);
}

std::string keyOf(std::span<const std::string> names, bool) {
    // The type a rule set stands for is decided by the rules, not by whether the use wrote one
    // rule or an array of one: `Match<rule>` and `Match<[rule]>` are the same record.
    if (names.size() == 1) {
        return "one:" + std::to_string(names.front().size()) + ":" + names.front();
    }
    std::string key = "many:" + std::to_string(names.size()) + ":";
    for (const std::string &name : names) {
        key += std::to_string(name.size()) + ":" + name;
    }
    return key;
}

} // namespace

const ValueTypeFunctionSpec *findValueTypeFunction(std::string_view name) {
    for (const ValueTypeFunctionSpec &spec : kValueTypeFunctions) {
        if (spec.name == name) {
            return &spec;
        }
    }
    return nullptr;
}

void ensureValueTypeFunctionsRegistered() {
    static std::once_flag once;
    std::call_once(once, [] {
        camel::core::type::TypeCallType::registerValueTypeFunction(
            "Match",
            [](std::span<camel::core::type::Type *const>,
               std::span<const camel::core::type::TypeValue>
                   values,
               camel::core::context::Context *context,
               std::string &error) -> camel::core::type::Type * {
                if (values.size() != 1 || !values[0].isStatic() ||
                    values[0].staticKind != kStaticKind) {
                    error = "it takes one rule set";
                    return nullptr;
                }
                camel::core::type::Type *type = findMatchType(values[0], context);
                if (type == nullptr) {
                    error = "no Match type has been built for " + values[0].toString();
                    return nullptr;
                }
                return type;
            });
    });
}

std::string ruleSetNameOf(const camel::compile::RuleMatchShape &shape) {
    const std::string &rule = shape.qualified.empty() ? shape.name : shape.qualified;
    return shape.module.empty() ? rule : shape.module + "::" + rule;
}

camel::core::type::TypeValue
ruleSetValue(std::span<const std::string> names, bool single, const std::string &text) {
    std::string printed = text;
    if (printed.empty()) {
        if (single && names.size() == 1) {
            printed = names.front();
        } else {
            printed = "[";
            for (size_t i = 0; i < names.size(); ++i) {
                printed += (i == 0 ? "" : ", ") + names[i];
            }
            printed += "]";
        }
    }
    return camel::core::type::TypeValue::ofStatic(
        std::string(kStaticKind),
        keyOf(names, single),
        printed);
}

camel::core::type::Type *
findMatchType(const camel::core::type::TypeValue &value, camel::core::context::Context *context) {
    if (!value.isStatic() || value.staticKind != kStaticKind || context == nullptr) {
        return nullptr;
    }
    MatchTypeTable &table = matchTableOf(*context);
    std::lock_guard<std::mutex> lock(table.mutex);
    const auto found = table.types.find(value.staticKey);
    return found == table.types.end() ? nullptr : found->second;
}

void rememberMatchType(
    const camel::core::type::TypeValue &value, camel::core::type::Type *type,
    camel::core::context::Context *context) {
    if (!value.isStatic() || value.staticKind != kStaticKind || type == nullptr ||
        context == nullptr) {
        return;
    }
    MatchTypeTable &table = matchTableOf(*context);
    std::lock_guard<std::mutex> lock(table.mutex);
    table.types.emplace(value.staticKey, type);
}

bool ruleSetNamesOf(
    const camel::core::type::TypeValue &value, std::vector<std::string> &names, bool &single) {
    names.clear();
    single = false;
    if (!value.isStatic() || value.staticKind != kStaticKind) {
        return false;
    }
    const std::string &key = value.staticKey;
    auto readCount         = [&](size_t &at) -> size_t {
        size_t count = 0;
        while (at < key.size() && key[at] >= '0' && key[at] <= '9') {
            count = count * 10 + static_cast<size_t>(key[at] - '0');
            ++at;
        }
        return count;
    };
    size_t at = 0;
    if (key.compare(at, 4, "one:") == 0) {
        at                  = at + 4;
        single              = true;
        const size_t length = readCount(at);
        if (at >= key.size() || key[at] != ':') {
            return false;
        }
        ++at;
        if (key.size() - at != length) {
            return false;
        }
        names.push_back(key.substr(at));
        return true;
    }
    if (key.compare(at, 5, "many:") != 0) {
        return false;
    }
    at             = at + 5;
    const size_t n = readCount(at);
    if (at >= key.size() || key[at] != ':') {
        return false;
    }
    ++at;
    for (size_t i = 0; i < n; ++i) {
        const size_t length = readCount(at);
        if (at >= key.size() || key[at] != ':') {
            return false;
        }
        ++at;
        if (key.size() - at < length) {
            return false;
        }
        names.push_back(key.substr(at, length));
        at += length;
    }
    return at == key.size();
}

} // namespace camel::compile::gct