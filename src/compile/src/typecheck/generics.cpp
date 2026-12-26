// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "generics.h"

#include "camel/utils/phase_timer.h"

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
    // Shape A: the copy's records are the declaration tree's records at the copy's node ids.
    (void)record;
    const gct::TypedTree::TypedNode *typed = tree != nullptr ? tree->typed().find(id) : nullptr;
    camel::utils::phase::count("gir.instances.table_reads", 1);
    if (port != nullptr) {
        camel::utils::phase::count(std::string("gir.instances.table_reads.") + port, 1);
    }
    return typed;
}

} // namespace camel::compile::typecheck