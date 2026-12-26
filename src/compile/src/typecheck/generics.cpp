// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "generics.h"

#include "camel/utils/phase_timer.h"

#include <limits>
#include <utility>

namespace camel::compile::typecheck {

namespace {

void appendKeyField(std::string &key, std::string_view field) {
    key += std::to_string(field.size());
    key.push_back(':');
    key.append(field);
}

std::vector<InstanceEntry> &instanceEntries() {
    static thread_local std::vector<InstanceEntry> entries;
    return entries;
}

gct::TypedTree::TypeOfRoundPath &roundPath() {
    static thread_local gct::TypedTree::TypeOfRoundPath path;
    return path;
}

} // namespace

std::string encodeInstanceKey(
    std::string_view moduleIdentity, std::string_view qualifiedName,
    std::string_view declaredSignature, std::string_view overload,
    const std::vector<std::string> &typeArgs, const std::vector<std::string> &constArgs,
    std::string_view declarationIdentity, std::string_view enclosingInstance) {
    std::string key;
    appendKeyField(key, moduleIdentity);
    appendKeyField(key, qualifiedName);
    appendKeyField(key, declaredSignature);
    appendKeyField(key, overload);
    appendKeyField(key, std::to_string(typeArgs.size()));
    for (const std::string &argument : typeArgs) {
        appendKeyField(key, argument);
    }
    appendKeyField(key, std::to_string(constArgs.size()));
    for (const std::string &argument : constArgs) {
        appendKeyField(key, argument);
    }
    if (!declarationIdentity.empty()) {
        appendKeyField(key, declarationIdentity);
        appendKeyField(key, enclosingInstance);
    }
    appendKeyField(key, "instance");
    return key;
}

InstanceRecord *InstanceTable::find(std::string_view key) {
    const auto found = records_.find(std::string(key));
    return found == records_.end() ? nullptr : &found->second;
}

const InstanceRecord *InstanceTable::find(std::string_view key) const {
    const auto found = records_.find(std::string(key));
    return found == records_.end() ? nullptr : &found->second;
}

InstanceRecord &
InstanceTable::request(const InstanceKey &key, const camel::compile::Template *tmpl) {
    camel::utils::phase::count("typecheck.instance.request", 1);
    auto [found, inserted] = records_.try_emplace(key.text);
    if (inserted) {
        found->second.key   = key;
        found->second.tmpl  = tmpl;
        found->second.state = InstanceRecord::State::Pending;
    } else {
        if (found->second.tmpl == nullptr && tmpl != nullptr) {
            found->second.tmpl = tmpl;
        }
        // A body may be requested by its key text before anything named its type arguments (a
        // predicate's constant run asks for the checked body by key). The text is the canonical
        // key, so fill in the arguments the first full request spells; a later request compares
        // them and must not read the record as a different instance.
        if ((found->second.key.typeArgs.empty() || found->second.key.constArgs.empty()) &&
            found->second.key.text == key.text) {
            if (found->second.key.typeArgs.empty()) {
                found->second.key.typeArgs = key.typeArgs;
            }
            if (found->second.key.constArgs.empty()) {
                found->second.key.constArgs = key.constArgs;
            }
        }
    }
    return found->second;
}

const InstanceRecord *InstanceTable::findByBody(const gct::Tree *tree, gct::Tree::NodeId id) const {
    if (tree == nullptr || id == gct::Tree::kInvalidNodeId) {
        return nullptr;
    }
    for (const auto &[text, record] : records_) {
        (void)text;
        if (record.covers(tree, id)) {
            return &record;
        }
    }
    return nullptr;
}

InstanceRecord &InstanceTable::unit(const gct::Tree *tree, gct::Tree::NodeId body) {
    const UnitRecordKey key{tree, body};
    auto [found, inserted] = units_.try_emplace(key);
    if (inserted) {
        found->second = std::make_unique<InstanceRecord>();
        // The unit record covers its tree: a read inside the body finds it by (tree, id), and
        // only the records table says whether it has an answer for the round and the node.
        found->second->bodyTree  = tree;
        found->second->bodyBegin = 0;
        found->second->bodyEnd   = std::numeric_limits<gct::Tree::NodeId>::max();
    }
    return *found->second;
}

InstanceRecord *InstanceTable::findUnit(const gct::Tree *tree, gct::Tree::NodeId body) {
    const auto found = units_.find(UnitRecordKey{tree, body});
    return found == units_.end() ? nullptr : found->second.get();
}

void InstanceTable::releaseAll() {
    for (auto &[text, record] : records_) {
        (void)text;
        releaseRecords(record);
    }
    for (auto &[key, record] : units_) {
        (void)key;
        if (record != nullptr) {
            releaseRecords(*record);
        }
    }
}

void InstanceTable::noteClone() { camel::utils::phase::count("typecheck.instance.clone", 1); }

void InstanceTable::noteCacheHit() {
    camel::utils::phase::count("typecheck.instance.cache_hit", 1);
}

void InstanceTable::noteChecked() { camel::utils::phase::count("typecheck.instance.checked", 1); }

void InstanceTable::noteFailed() { camel::utils::phase::count("typecheck.instance.failed", 1); }

const InstanceEntry *currentInstance() {
    const auto &entries = instanceEntries();
    return entries.empty() ? nullptr : &entries.back();
}

void pushRoundPath(const gct::TypedTree::TypeOfRound &round) { roundPath().push_back(round); }

void popRoundPath() {
    if (!roundPath().empty()) {
        roundPath().pop_back();
    }
}

const gct::TypedTree::TypeOfRoundPath &currentRoundPath() { return roundPath(); }

thread_local int recordReadContext = 0;

void releaseRecords(InstanceRecord &record) {
    if (record.records.empty()) {
        return;
    }
    size_t entries = 0;
    for (const auto &[path, byId] : record.records) {
        (void)path;
        entries += byId.size();
    }
    record.records.clear();
    camel::utils::phase::count("typecheck.records.released", 1);
    camel::utils::phase::count("typecheck.records.entries_released", entries);
}

void InstanceScope::enter(const InstanceTable *table, const InstanceRecord *record) {
    if (entered_) {
        return;
    }
    instanceEntries().push_back({table, record});
    entered_ = true;
}

InstanceScope::~InstanceScope() {
    if (entered_) {
        auto &entries = instanceEntries();
        if (!entries.empty()) {
            entries.pop_back();
        }
    }
}

const InstanceRecord *currentInstanceRecordOf(const gct::Tree *tree, gct::Tree::NodeId id) {
    const InstanceEntry *entry = currentInstance();
    if (entry == nullptr || entry->table == nullptr || tree == nullptr ||
        id == gct::Tree::kInvalidNodeId) {
        return nullptr;
    }
    if (entry->record != nullptr && entry->record->covers(tree, id)) {
        return entry->record;
    }
    return entry->table->findByBody(tree, id);
}

const gct::TypedTree::TypedNode *instanceTyped(
    const InstanceRecord &record, const gct::Tree *tree, gct::Tree::NodeId id, const char *port) {
    // The unit's private records for the round the walk is in come first: an answer the tree's
    // shared typed table cannot hold, because the same node has one per round. A miss falls back
    // to the tree's record at the node's id (Shape A: the copy's ordinary records are there).
    if (const auto round = record.records.find(currentRoundPath()); round != record.records.end()) {
        if (const auto found = round->second.find(id); found != round->second.end()) {
            camel::utils::phase::count("typecheck.record.read.hit", 1);
            if (port != nullptr) {
                camel::utils::phase::count(std::string("typecheck.record.read.hit.") + port, 1);
            }
            return &found->second;
        }
    }
    const gct::TypedTree::TypedNode *typed = tree != nullptr ? tree->typed().find(id) : nullptr;
    if (typed == nullptr) {
        camel::utils::phase::count("typecheck.record.read.miss", 1);
        if (port != nullptr) {
            camel::utils::phase::count(std::string("typecheck.record.read.miss.") + port, 1);
            const std::string kind =
                std::string(
                    record.tmpl == nullptr && record.key.text.empty() ? "unit" : "instance") +
                (record.records.empty() ? ".empty" : "");
            camel::utils::phase::count(
                std::string("typecheck.record.read.miss.") + port + ".in." + kind,
                1);
            camel::utils::phase::count(
                std::string("typecheck.record.read.miss.") + port + ".path" +
                    std::to_string(currentRoundPath().size()),
                1);
            const gct::TypedTree::TypedNode *atOtherRound = nullptr;
            for (const auto &[path, byId] : record.records) {
                (void)path;
                if (byId.find(id) != byId.end()) {
                    atOtherRound = &byId.find(id)->second;
                    break;
                }
            }
            if (atOtherRound != nullptr) {
                camel::utils::phase::count(
                    std::string("typecheck.record.read.miss.") + port + ".at_other_round",
                    1);
            }
            const std::string prefix = std::string("typecheck.record.read.miss.") + port;
            if (const gct::Node *missed = tree != nullptr ? tree->nodeOf(id) : nullptr;
                missed != nullptr) {
                camel::utils::phase::count(
                    prefix + ".kind." + std::to_string(static_cast<int>(missed->type())),
                    1);
            } else {
                camel::utils::phase::count(prefix + ".kind.none", 1);
            }
            for (const char *name :
                 {"is_numeric", "is_ordered", "is_real", "is_complex", "family"}) {
                if (record.key.text.find(name) != std::string::npos) {
                    camel::utils::phase::count(prefix + ".key." + name, 1);
                    break;
                }
            }
            camel::utils::phase::count(
                prefix + ".state." + std::to_string(static_cast<int>(record.state)),
                1);
            camel::utils::phase::count(
                prefix + ".span." + std::to_string(record.bodyEnd - record.bodyBegin),
                1);
            camel::utils::phase::count(
                prefix + ".before." +
                    std::string(
                        id < record.bodyBegin ? "less" : (id < record.bodyEnd ? "inside" : "more")),
                1);
            camel::utils::phase::count(prefix + ".during." + std::to_string(recordReadContext), 1);
        }
    } else {
        camel::utils::phase::count("typecheck.record.read.tree", 1);
        if (port != nullptr) {
            camel::utils::phase::count(std::string("typecheck.record.read.tree.") + port, 1);
        }
    }
    camel::utils::phase::count("gir.instances.table_reads", 1);
    if (port != nullptr) {
        camel::utils::phase::count(std::string("gir.instances.table_reads.") + port, 1);
    }
    return typed;
}

} // namespace camel::compile::typecheck