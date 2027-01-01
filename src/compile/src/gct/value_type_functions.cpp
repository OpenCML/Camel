// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/gct/value_type_functions.h"

#include "camel/core/context/context.h"
#include "camel/core/type/typecall.h"
#include "camel/parse/ast/rule_match.h"

#include <cstdint>
#include <memory>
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
/// two contexts of one process never share a record. The table is named by the context's serial
/// (`Context::instanceSerial`), which the value's key carries, so the type layer -- which evaluates
/// a deferred `Match` with no context at hand -- still reaches the table of the context the value
/// was built in.
struct MatchTypeTable {
    std::uint64_t serial = 0;
    std::mutex mutex;
    std::unordered_map<std::string, camel::core::type::Type *> types;
    ~MatchTypeTable();
};

/// The live tables by serial. The entry is the table's while it lives: the table is owned by the
/// context and this registry is only the way to it (`RuleFamily`-style readers have no context),
/// so the entry is dropped when the context lets the table go. A serial with no entry -- a context
/// ended, or a value that named none -- answers no table. The registry is never destroyed: a table
/// may be given back while the process is closing.
std::mutex &matchTablesMutex() {
    static std::mutex *mutex = new std::mutex;
    return *mutex;
}

std::unordered_map<std::uint64_t, std::weak_ptr<MatchTypeTable>> &matchTables() {
    static auto *tables = new std::unordered_map<std::uint64_t, std::weak_ptr<MatchTypeTable>>;
    return *tables;
}

MatchTypeTable::~MatchTypeTable() {
    std::lock_guard<std::mutex> lock(matchTablesMutex());
    const auto at = matchTables().find(serial);
    if (at != matchTables().end() && at->second.expired()) {
        matchTables().erase(at);
    }
}

/// The table `serial` names, held for the caller; null when no live owner has one. Serial 0 is the
/// one table of values built outside any context (a builder made without one), kept for the
/// process.
std::shared_ptr<MatchTypeTable> matchTableFor(std::uint64_t serial) {
    std::lock_guard<std::mutex> lock(matchTablesMutex());
    const auto at = matchTables().find(serial);
    if (at != matchTables().end()) {
        if (std::shared_ptr<MatchTypeTable> table = at->second.lock(); table != nullptr) {
            return table;
        }
        matchTables().erase(at);
    }
    if (serial != 0) {
        return nullptr;
    }
    static std::shared_ptr<MatchTypeTable> outside;
    if (outside == nullptr) {
        outside          = std::make_shared<MatchTypeTable>();
        matchTables()[0] = outside;
    }
    return outside;
}

/// The serial a key was built for: `c<serial>:<keyOf>`, 0 when the key names none.
std::uint64_t serialOfKey(const std::string &key) {
    if (key.size() < 2 || key[0] != 'c') {
        return 0;
    }
    std::uint64_t serial = 0;
    size_t at            = 1;
    while (at < key.size() && key[at] >= '0' && key[at] <= '9') {
        serial = serial * 10 + static_cast<std::uint64_t>(key[at] - '0');
        ++at;
    }
    return at < key.size() && key[at] == ':' ? serial : 0;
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
               std::string &error) -> camel::core::type::Type * {
                if (values.size() != 1 || !values[0].isStatic() ||
                    values[0].staticKind != kStaticKind) {
                    error = "it takes one rule set";
                    return nullptr;
                }
                camel::core::type::Type *type = findMatchType(values[0]);
                if (type == nullptr) {
                    error = "no Match type has been built for " + values[0].toString();
                    return nullptr;
                }
                return type;
            });
    });
}

std::string ruleSetNameOf(const camel::parse::ast::RuleMatchShape &shape) {
    const std::string &rule = shape.qualified.empty() ? shape.name : shape.qualified;
    return shape.module.empty() ? rule : shape.module + "::" + rule;
}

std::uint64_t matchTableTokenOf(camel::core::context::Context &ctx) {
    const std::uint64_t serial  = ctx.instanceSerial();
    std::shared_ptr<void> &slot = ctx.libraryState(kMatchTableSlot);
    // The lock is the registry's and is taken after `libraryState` returned, never inside it: a
    // context destroying its state gives the table back under that state's own lock, and a table's
    // destructor takes this one.
    std::lock_guard<std::mutex> lock(matchTablesMutex());
    if (!slot) {
        auto table            = std::make_shared<MatchTypeTable>();
        table->serial         = serial;
        matchTables()[serial] = table;
        slot                  = std::move(table);
    }
    return serial;
}

camel::core::type::TypeValue ruleSetValue(
    std::span<const std::string> names, bool single, const std::string &text,
    std::uint64_t context) {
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
        "c" + std::to_string(context) + ":" + keyOf(names, single),
        printed);
}

camel::core::type::Type *findMatchType(const camel::core::type::TypeValue &value) {
    if (!value.isStatic() || value.staticKind != kStaticKind) {
        return nullptr;
    }
    const std::shared_ptr<MatchTypeTable> table = matchTableFor(serialOfKey(value.staticKey));
    if (table == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(table->mutex);
    const auto found = table->types.find(value.staticKey);
    return found == table->types.end() ? nullptr : found->second;
}

void rememberMatchType(const camel::core::type::TypeValue &value, camel::core::type::Type *type) {
    if (!value.isStatic() || value.staticKind != kStaticKind || type == nullptr) {
        return;
    }
    const std::shared_ptr<MatchTypeTable> table = matchTableFor(serialOfKey(value.staticKey));
    if (table == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(table->mutex);
    table->types.emplace(value.staticKey, type);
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
    // The key is `c<serial>:<keyOf>`: the serial names the context's table and is not a name.
    if (key.size() > 1 && key[0] == 'c') {
        size_t prefix = 1;
        while (prefix < key.size() && key[prefix] >= '0' && key[prefix] <= '9') {
            ++prefix;
        }
        if (prefix > 1 && prefix < key.size() && key[prefix] == ':') {
            at = prefix + 1;
        }
    }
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