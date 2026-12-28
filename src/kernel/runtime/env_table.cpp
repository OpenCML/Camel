// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/env_table.h"
#include "camel/core/mm.h"

#include <algorithm>
#include <map>
#include <new>
#include <set>
#include <stdexcept>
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

std::string_view envEntryKeyModule(std::string_view encodedKey) {
    std::size_t at     = 0;
    std::size_t length = 0;
    while (at < encodedKey.size() && encodedKey[at] >= '0' && encodedKey[at] <= '9') {
        length = length * 10 + static_cast<std::size_t>(encodedKey[at] - '0');
        ++at;
    }
    if (at == 0 || at >= encodedKey.size() || encodedKey[at] != ':' ||
        length > encodedKey.size() - at - 1) {
        return {};
    }
    return encodedKey.substr(at + 1, length);
}

std::string envEntryKey(const EnvEntryKey &key) {
    std::string out;
    appendField(out, key.module);
    appendField(out, key.qualifiedName);
    appendField(out, key.signature);
    appendField(out, key.overload);
    appendList(out, key.typeArguments);
    appendList(out, key.constArguments);
    if (!key.expandedArguments.empty()) {
        appendList(out, key.expandedArguments);
    }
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

bool EnvTable::equals(
    const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
    bool deep) const {
    (void)type;
    (void)deep;
    return other == this;
}

camel::core::rtdata::Object *EnvTable::clone(
    camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type, bool deep) const {
    (void)allocator;
    (void)type;
    (void)deep;
    throw std::logic_error("An environment table is not cloned.");
}

void EnvTable::print(std::ostream &os, const camel::core::type::Type *type) const {
    (void)type;
    os << "EnvTable(module=" << moduleKey_ << ", entries=" << entries_.size() << ")";
}

void EnvTable::updateRefs(
    const camel::core::rtdata::Object::RefRelocator &relocate,
    const camel::core::type::Type *type) {
    (void)type;
    using namespace camel::core;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        GCGraph *graph = entries_[i].graph;
        if (graph == nullptr || !mm::graphSpace().isAllocated(static_cast<Object *>(graph))) {
            continue;
        }
        entries_[i].graph = static_cast<GCGraph *>(relocate(
            static_cast<Object *>(graph),
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = nullptr,
                .slotType  = nullptr,
                .ownerKind = "EnvTable",
                .slotName  = "entry",
                .slotIndex = i,
            }));
    }
    for (std::size_t i = 0; i < imports_.size(); ++i) {
        const EnvTable *target = imports_[i].second;
        if (target == nullptr || !mm::graphSpace().isAllocated(const_cast<EnvTable *>(target))) {
            continue;
        }
        imports_[i].second = static_cast<const EnvTable *>(relocate(
            const_cast<EnvTable *>(target),
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = nullptr,
                .slotType  = nullptr,
                .ownerKind = "EnvTable",
                .slotName  = "import",
                .slotIndex = i,
            }));
    }
}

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

const EnvEntry *EnvTable::lookup(std::string_view encodedKey, const EnvTable **owner) const {
    if (owner != nullptr) {
        *owner = nullptr;
    }
    if (const EnvEntry *own = findOwn(encodedKey)) {
        if (owner != nullptr) {
            *owner = this;
        }
        return own;
    }
    for (const auto &[targetModule, table] : imports_) {
        (void)targetModule;
        if (table == nullptr) {
            continue;
        }
        if (const EnvEntry *target = table->findOwn(encodedKey)) {
            if (owner != nullptr) {
                *owner = table;
            }
            return target;
        }
    }
    return nullptr;
}

EnvTableSet::EnvTableSet(std::vector<const EnvTable *> tables) : tables_(std::move(tables)) {
    std::sort(tables_.begin(), tables_.end(), [](const EnvTable *left, const EnvTable *right) {
        return left->moduleKey() < right->moduleKey();
    });
    // The entries are settled: every table is complete and no entry changes after this. Record
    // which table names each entry graph now, once, so a reader of a graph's table does not walk
    // the tables and their entries for it. The first table that names a graph keeps it.
    for (std::size_t index = 0; index < tables_.size(); ++index) {
        const EnvTable *table = tables_[index];
        if (table == nullptr) {
            continue;
        }
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph == nullptr) {
                continue;
            }
            graphTables_.try_emplace(entry.graph, index);
        }
    }
}

bool EnvTableSet::equals(
    const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
    bool deep) const {
    (void)type;
    (void)deep;
    return other == this;
}

camel::core::rtdata::Object *EnvTableSet::clone(
    camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type, bool deep) const {
    (void)allocator;
    (void)type;
    (void)deep;
    throw std::logic_error("An environment table set is not cloned.");
}

void EnvTableSet::print(std::ostream &os, const camel::core::type::Type *type) const {
    (void)type;
    os << "EnvTableSet(tables=" << tables_.size() << ")";
}

void EnvTableSet::updateRefs(
    const camel::core::rtdata::Object::RefRelocator &relocate,
    const camel::core::type::Type *type) {
    (void)type;
    using namespace camel::core;
    for (std::size_t i = 0; i < tables_.size(); ++i) {
        const EnvTable *table = tables_[i];
        if (table == nullptr || !mm::graphSpace().isAllocated(const_cast<EnvTable *>(table))) {
            continue;
        }
        tables_[i] = static_cast<const EnvTable *>(relocate(
            const_cast<EnvTable *>(table),
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = nullptr,
                .slotType  = nullptr,
                .ownerKind = "EnvTableSet",
                .slotName  = "table",
                .slotIndex = i,
            }));
    }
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
        return tables_[low];
    }
    return nullptr;
}

const EnvTable *EnvTableSet::tableOwning(const GCGraph *graph) const {
    if (graph == nullptr) {
        return nullptr;
    }
    const auto found = graphTables_.find(graph);
    return found != graphTables_.end() ? tables_[found->second] : nullptr;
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

EnvTableSet *EnvTableSetBuilder::build() {
    using namespace camel::core;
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

    // The tables and the set are objects of the graph space: allocated there so the graph-space
    // sweep frees what nothing reaches, and built in place (an EnvTable carries its own vectors
    // and strings, so its destructor runs when the sweep gives the memory back).
    std::map<std::string, EnvTable *> tables;
    const auto freeTables = [&tables]() {
        for (auto &[moduleKey, table] : tables) {
            (void)moduleKey;
            table->~EnvTable();
            mm::graphSpace().freeRecorded(table);
        }
        tables.clear();
    };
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
        void *mem = mm::graphSpace().alloc(sizeof(EnvTable), alignof(EnvTable));
        if (mem == nullptr) {
            freeTables();
            throw std::bad_alloc();
        }
        try {
            tables.emplace(
                moduleKey,
                new (mem) EnvTable(moduleKey, std::move(entries), std::move(encodedKeys)));
        } catch (...) {
            mm::graphSpace().freeRecorded(mem);
            freeTables();
            throw;
        }
    }

    for (auto &[moduleKey, table] : tables) {
        std::vector<std::pair<std::string, const EnvTable *>> imports;
        for (const std::string &target : impl_->modules.at(moduleKey).imports) {
            imports.emplace_back(target, tables.at(target));
        }
        table->setImports(std::move(imports));
    }

    std::vector<const EnvTable *> ordered;
    ordered.reserve(tables.size());
    for (auto &[moduleKey, table] : tables) {
        (void)moduleKey;
        ordered.push_back(table);
    }
    void *mem = mm::graphSpace().alloc(sizeof(EnvTableSet), alignof(EnvTableSet));
    if (mem == nullptr) {
        freeTables();
        throw std::bad_alloc();
    }
    return new (mem) EnvTableSet(std::move(ordered));
}

namespace {

/// The content of a graph the program holds: the graph answers for itself. The walk of a
/// `remapEnvTableGraphs` whose caller passes no content reads every graph this way.
class GraphSelfContent final : public EnvTableGraphContent {
  public:
    void eachReached(
        const GCGraph *graph, const std::function<void(const GCGraph *)> &visit) const override {
        if (graph == nullptr) {
            return;
        }
        for (const GCGraph *target : graph->refs()) {
            visit(target);
        }
        for (const GCGraph *target : graph->ruleGraphs()) {
            visit(target);
        }
        if (!graph->hasNodePayload()) {
            return;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            if (graph->calleeNameOf(it.ref()) == camel::core::kEmptySym) {
                visit(graph->calleeGraphOf(it.ref()));
            }
        }
    }

    void eachCalleeName(
        const GCGraph *graph, const std::function<void(std::string_view)> &visit) const override {
        if (graph == nullptr || !graph->hasNodePayload()) {
            return;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const camel::core::SymId name = graph->calleeNameOf(it.ref());
            if (name != camel::core::kEmptySym) {
                visit(camel::core::symbolText(name));
            }
        }
    }
};

} // namespace

EnvTableSet *remapEnvTableGraphs(
    const EnvTableSet &tables, const std::unordered_map<const GCGraph *, GCGraph *> &fresh,
    const EnvTableGraphContent *content) {
    const GraphSelfContent self;
    const EnvTableGraphContent &read = content != nullptr ? *content : self;
    EnvTableSetBuilder builder;
    for (const EnvTable *table : tables.all()) {
        if (table == nullptr) {
            continue;
        }
        builder.addModule(table->moduleKey());
    }
    for (const EnvTable *table : tables.all()) {
        if (table == nullptr) {
            continue;
        }
        for (const EnvEntry &entry : table->entries()) {
            GCGraph *graph = entry.graph;
            if (const auto mapped = fresh.find(graph); mapped != fresh.end()) {
                graph = mapped->second;
            }
            builder.addEntry(entry.key, graph);
            // A graph a transform rewrote can now call a name its module did not import before
            // (an inlined body from another module). The caller's table has to reach the table
            // that owns the name, exactly as the load's import links do for the calls it read.
            read.eachCalleeName(graph, [&](std::string_view callee) {
                const std::string_view targetModule = envEntryKeyModule(callee);
                if (targetModule.empty() || targetModule == table->moduleKey() ||
                    tables.table(targetModule) == nullptr) {
                    return;
                }
                builder.addImport(table->moduleKey(), std::string(targetModule));
            });
        }
        for (const auto &[target, targetTable] : table->imports()) {
            (void)targetTable;
            builder.addImport(table->moduleKey(), target);
        }
    }
    // A graph a transform made has no entry of its own: it reads its names in the table of the
    // entry graph that holds it. Walk from every entry graph to the graphs it reaches, so a
    // generated graph's by-name call also brings its name's module table into the table it
    // reads in. Without this the graph is reached but the table it reads in cannot resolve its
    // call.
    std::unordered_map<const GCGraph *, const EnvTable *> graphHome;
    std::vector<const GCGraph *> pending;
    for (const EnvTable *table : tables.all()) {
        if (table == nullptr) {
            continue;
        }
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph == nullptr) {
                continue;
            }
            if (graphHome.emplace(entry.graph, table).second) {
                pending.push_back(entry.graph);
            }
        }
    }
    for (size_t at = 0; at < pending.size(); ++at) {
        const GCGraph *graph = pending[at];
        const EnvTable *home = graphHome.at(graph);
        const auto push      = [&](const GCGraph *next) {
            if (next == nullptr || graphHome.contains(next)) {
                return;
            }
            graphHome.emplace(next, home);
            pending.push_back(next);
        };
        read.eachReached(graph, push);
        read.eachCalleeName(graph, [&](std::string_view callee) {
            const std::string_view targetModule = envEntryKeyModule(callee);
            if (!targetModule.empty() && targetModule != home->moduleKey() &&
                tables.table(targetModule) != nullptr) {
                builder.addImport(home->moduleKey(), std::string(targetModule));
            }
        });
    }
    return builder.build();
}

EnvTableSet *copyEnvTableSet(const EnvTableSet &tables) {
    EnvTableSetBuilder builder;
    for (const EnvTable *table : tables.all()) {
        if (table != nullptr) {
            builder.addModule(table->moduleKey());
        }
    }
    for (const EnvTable *table : tables.all()) {
        if (table == nullptr) {
            continue;
        }
        for (const EnvEntry &entry : table->entries()) {
            builder.addEntry(entry.key, entry.graph);
        }
        for (const auto &[target, targetTable] : table->imports()) {
            (void)targetTable;
            builder.addImport(table->moduleKey(), target);
        }
    }
    return builder.build();
}

EnvTableSet *copyEnvTableClosure(
    const EnvTable *root, const std::unordered_map<const GCGraph *, GCGraph *> &fresh) {
    if (root == nullptr) {
        return nullptr;
    }
    std::vector<const EnvTable *> tables;
    std::unordered_set<const EnvTable *> seen;
    const auto addTable = [&](const EnvTable *table) {
        if (table != nullptr && seen.insert(table).second) {
            tables.push_back(table);
        }
    };
    addTable(root);
    for (size_t i = 0; i < tables.size(); ++i) {
        for (const auto &[target, targetTable] : tables[i]->imports()) {
            (void)target;
            addTable(targetTable);
        }
    }
    EnvTableSetBuilder builder;
    for (const EnvTable *table : tables) {
        builder.addModule(table->moduleKey());
    }
    for (const EnvTable *table : tables) {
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
    EnvTableSet *set = builder.build();
    if (set == nullptr) {
        throw std::runtime_error(
            "the table set of a function value could not be rebuilt: " + builder.error());
    }
    return set;
}

} // namespace camel::runtime