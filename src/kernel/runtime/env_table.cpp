// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/env_table.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_set>
#include <utility>

namespace camel::runtime {

namespace {

void appendField(std::string &out, std::string_view field) {
    out += std::to_string(field.size());
    out += ':';
    out.append(field);
}

void appendList(std::string &out, const std::vector<std::string> &fields) {
    appendField(out, std::to_string(fields.size()));
    for (const std::string &field : fields) {
        appendField(out, field);
    }
}

const char *kindName(EnvEntryKind kind) {
    switch (kind) {
    case EnvEntryKind::Plain:
        return "plain";
    case EnvEntryKind::Instance:
        return "instance";
    }
    return "invalid";
}

} // namespace

std::string envEntryKey(const EnvEntryKey &key) {
    std::string out;
    appendField(out, key.module);
    appendField(out, key.qualifiedName);
    appendField(out, key.signature);
    appendField(out, key.overload);
    appendList(out, key.typeArguments);
    appendList(out, key.constArguments);
    if (!key.declarationIdentity.empty()) {
        appendField(out, key.declarationIdentity);
        appendField(out, key.enclosingInstance);
    }
    appendField(out, kindName(key.kind));
    return out;
}

EnvTable::EnvTable(
    std::string moduleKey, std::vector<EnvEntry> entries, std::vector<std::string> encodedKeys)
    : moduleKey_(std::move(moduleKey)), entries_(std::move(entries)),
      encodedKeys_(std::move(encodedKeys)) {}

const EnvEntry *EnvTable::findOwn(std::string_view encodedKey) const {
    const auto found = std::lower_bound(
        encodedKeys_.begin(),
        encodedKeys_.end(),
        encodedKey,
        [](const std::string &left, std::string_view right) {
            return std::string_view(left) < right;
        });
    if (found == encodedKeys_.end() || std::string_view(*found) != encodedKey) {
        return nullptr;
    }
    return &entries_[static_cast<std::size_t>(found - encodedKeys_.begin())];
}

const EnvEntry *EnvTable::lookup(std::string_view encodedKey) const {
    if (const EnvEntry *own = findOwn(encodedKey)) {
        return own;
    }
    for (const auto &[targetModule, table] : imports_) {
        (void)targetModule;
        if (table == nullptr) {
            continue;
        }
        if (const EnvEntry *target = table->findOwn(encodedKey)) {
            return target;
        }
    }
    return nullptr;
}

EnvTableSet::EnvTableSet(std::vector<std::shared_ptr<const EnvTable>> tables)
    : tables_(std::move(tables)) {
    std::sort(
        tables_.begin(),
        tables_.end(),
        [](const std::shared_ptr<const EnvTable> &left,
           const std::shared_ptr<const EnvTable> &right) {
            return left->moduleKey() < right->moduleKey();
        });
}

const EnvEntry *EnvTableSet::findEntry(std::string_view encodedKey) const {
    for (const auto &table : tables_) {
        if (const EnvEntry *entry = table->findOwn(encodedKey)) {
            return entry;
        }
    }
    return nullptr;
}

const EnvTable *EnvTableSet::tableForEntry(std::string_view encodedKey) const {
    for (const auto &table : tables_) {
        if (table->findOwn(encodedKey) != nullptr) {
            return table.get();
        }
    }
    return nullptr;
}

const EnvTable *EnvTableSet::table(std::string_view moduleKey) const {
    std::size_t low  = 0;
    std::size_t high = tables_.size();
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2;
        if (std::string_view(tables_[middle]->moduleKey()) < moduleKey) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low < tables_.size() && std::string_view(tables_[low]->moduleKey()) == moduleKey) {
        return tables_[low].get();
    }
    return nullptr;
}

struct EnvTableSetBuilder::Impl {
    struct Module {
        std::vector<EnvEntry> entries;
        std::set<std::string> imports;
        std::unordered_set<std::string> encodedKeys;
    };

    std::map<std::string, Module> modules;
    std::vector<std::pair<std::string, std::string>> pendingImports;
    std::string error;
    bool built = false;

    bool failed() const { return !error.empty(); }
    void fail(std::string message) {
        if (error.empty()) {
            error = std::move(message);
        }
    }
    static std::string describe(const EnvEntryKey &key) {
        return "'" + key.module + "::" + key.qualifiedName + " " + key.signature + "'";
    }
};

EnvTableSetBuilder::EnvTableSetBuilder() : impl_(std::make_unique<Impl>()) {}
EnvTableSetBuilder::~EnvTableSetBuilder() = default;

const std::string &EnvTableSetBuilder::error() const { return impl_->error; }

void EnvTableSetBuilder::addModule(std::string moduleKey) {
    if (impl_->built || impl_->failed()) {
        return;
    }
    if (moduleKey.empty()) {
        impl_->fail("an environment table module key is empty");
        return;
    }
    if (impl_->modules.contains(moduleKey)) {
        impl_->fail("environment table module '" + moduleKey + "' is declared twice");
        return;
    }
    impl_->modules.emplace(std::move(moduleKey), Impl::Module{});
}

void EnvTableSetBuilder::addEntry(EnvEntryKey key, GCGraph *graph) {
    if (impl_->built || impl_->failed()) {
        return;
    }
    if (key.module.empty()) {
        impl_->fail("an environment entry has an empty module");
        return;
    }
    if (key.qualifiedName.empty()) {
        impl_->fail(
            "an environment entry in module '" + key.module + "' has an empty qualified name");
        return;
    }
    if (key.signature.empty()) {
        impl_->fail("environment entry " + Impl::describe(key) + " has an empty signature");
        return;
    }
    if (key.kind != EnvEntryKind::Plain && key.kind != EnvEntryKind::Instance) {
        impl_->fail("environment entry " + Impl::describe(key) + " has an unknown kind");
        return;
    }
    if (graph == nullptr) {
        impl_->fail("environment entry " + Impl::describe(key) + " names no graph");
        return;
    }
    const auto module = impl_->modules.find(key.module);
    if (module == impl_->modules.end()) {
        impl_->fail(
            "environment entry " + Impl::describe(key) +
            " belongs to a module that has not been declared");
        return;
    }
    const std::string encoded = envEntryKey(key);
    if (!module->second.encodedKeys.insert(encoded).second) {
        impl_->fail("environment entry " + Impl::describe(key) + " is added twice");
        return;
    }
    module->second.entries.push_back(EnvEntry{std::move(key), graph});
}

void EnvTableSetBuilder::addImport(std::string fromModule, std::string targetModule) {
    if (impl_->built || impl_->failed()) {
        return;
    }
    if (fromModule.empty() || targetModule.empty()) {
        impl_->fail("an environment import names an empty module");
        return;
    }
    impl_->pendingImports.emplace_back(std::move(fromModule), std::move(targetModule));
}

std::shared_ptr<const EnvTableSet> EnvTableSetBuilder::build() {
    if (impl_->built) {
        impl_->fail("the environment table builder has already been built");
        return nullptr;
    }
    impl_->built = true;
    if (impl_->failed()) {
        return nullptr;
    }

    for (const auto &[from, target] : impl_->pendingImports) {
        const auto fromModule = impl_->modules.find(from);
        if (fromModule == impl_->modules.end()) {
            impl_->fail("environment import names unknown source module '" + from + "'");
            return nullptr;
        }
        const auto targetModule = impl_->modules.find(target);
        if (targetModule == impl_->modules.end()) {
            impl_->fail(
                "environment import of module '" + from + "' names unknown target module '" +
                target + "'");
            return nullptr;
        }
        if (from == target) {
            // A module importing itself is allowed and has no effect: its own entry is looked up
            // first, and a second link to itself would copy nothing.
            continue;
        }
        fromModule->second.imports.insert(target);
    }

    std::map<std::string, std::shared_ptr<EnvTable>> tables;
    for (auto &[moduleKey, module] : impl_->modules) {
        std::vector<std::pair<std::string, EnvEntry>> sorted;
        sorted.reserve(module.entries.size());
        for (EnvEntry &entry : module.entries) {
            sorted.emplace_back(envEntryKey(entry.key), std::move(entry));
        }
        std::sort(sorted.begin(), sorted.end(), [](const auto &left, const auto &right) {
            return left.first < right.first;
        });
        std::vector<EnvEntry> entries;
        std::vector<std::string> encodedKeys;
        entries.reserve(sorted.size());
        encodedKeys.reserve(sorted.size());
        for (auto &[encoded, entry] : sorted) {
            encodedKeys.push_back(std::move(encoded));
            entries.push_back(std::move(entry));
        }
        tables.emplace(
            moduleKey,
            std::shared_ptr<EnvTable>(
                new EnvTable(moduleKey, std::move(entries), std::move(encodedKeys))));
    }

    for (auto &[moduleKey, table] : tables) {
        std::vector<std::pair<std::string, const EnvTable *>> imports;
        for (const std::string &target : impl_->modules.at(moduleKey).imports) {
            imports.emplace_back(target, tables.at(target).get());
        }
        table->setImports(std::move(imports));
    }

    std::vector<std::shared_ptr<const EnvTable>> ordered;
    ordered.reserve(tables.size());
    for (auto &[moduleKey, table] : tables) {
        (void)moduleKey;
        ordered.push_back(std::move(table));
    }
    return std::shared_ptr<const EnvTableSet>(new EnvTableSet(std::move(ordered)));
}

std::shared_ptr<const EnvTableSet> remapEnvTableGraphs(
    const EnvTableSet &tables, const std::unordered_map<const GCGraph *, GCGraph *> &fresh) {
    EnvTableSetBuilder builder;
    for (const std::shared_ptr<const EnvTable> &table : tables.all()) {
        if (table == nullptr) {
            continue;
        }
        builder.addModule(table->moduleKey());
    }
    for (const std::shared_ptr<const EnvTable> &table : tables.all()) {
        if (table == nullptr) {
            continue;
        }
        for (const EnvEntry &entry : table->entries()) {
            GCGraph *graph = entry.graph;
            if (const auto mapped = fresh.find(graph); mapped != fresh.end()) {
                graph = mapped->second;
            }
            builder.addEntry(entry.key, graph);
        }
        for (const auto &[target, targetTable] : table->imports()) {
            (void)targetTable;
            builder.addImport(table->moduleKey(), target);
        }
    }
    return builder.build();
}

} // namespace camel::runtime