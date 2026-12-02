// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "ssa_env.h"

#include <algorithm>

#include "camel/utils/assert.h"

namespace camel::compile::gir {

void SsaEnv::ArmWrites::record(decl_key_t decl, node_handle_t value) {
    // A second write of the same declaration in one arm replaces the first: what the arm ends with
    // is what the JOIN carries, and the order is the order it first wrote it in.
    if (const auto [at, fresh] = values_.emplace(decl, value); !fresh) {
        at->second = value;
        return;
    }
    order_.push_back(decl);
}

node_handle_t SsaEnv::ArmWrites::valueOf(decl_key_t decl) const {
    const auto found = values_.find(decl);
    return found == values_.end() ? nullptr : found->second;
}

node_handle_t SsaEnv::ArmWrites::before(decl_key_t decl) const {
    const auto found = before_.find(decl);
    return found == before_.end() ? nullptr : found->second;
}

SsaEnv::decl_key_t SsaEnv::declare(
    const node_scope_ptr_t &region, const std::string &name, const GCT::Node *decl, Type *type) {
    Region &table = regions_[region];
    decl_key_t key{};
    if (const auto bound = table.bindings.find(name); bound != table.bindings.end()) {
        // The region already declares the name. A region declares one name once, so this is the
        // same declaration, taking the value the region has since bound the name to.
        key = bound->second;
    } else {
        key = nextKey_++;
        table.bindings.emplace(name, key);
    }
    Entry &entry = table.entries[key];
    entry.key    = key;
    entry.name   = name;
    entry.type   = type;
    entry.decl   = decl;
    entry.port   = nullptr;
    entry.slotPayload = nullptr;
    entry.region = region;
    decls_[key]  = &entry;
    return key;
}

void SsaEnv::declarePort(
    const node_scope_ptr_t &region, const std::string &name, node_handle_t port, Type *type) {
    // A port is the region's own binding of the name, so the declaration of the enclosing region is
    // not the one this region means: the name is this region's, and the head's port is the value the
    // region binds it to. The write the head hands on is recorded against the port, which is why the
    // port is kept on the entry and not only as its value: the value moves with every write of the
    // body.
    // A generator local keeps being one inside the loop that carries it: the port holds the same
    // slot the enclosing declaration does.
    const Entry *enclosing =
        region != nullptr && region->outer() != nullptr ? find(region->outer(), name) : nullptr;
    Type *slotPayload                  = enclosing != nullptr ? enclosing->slotPayload : nullptr;
    const decl_key_t key               = declare(region, name, nullptr, type);
    regions_[region].entries[key].port = port;
    regions_[region].entries[key].slotPayload = slotPayload;
    ports_.insert(port);
}

const SsaEnv::Entry *SsaEnv::entryOf(decl_key_t key) const {
    const auto found = decls_.find(key);
    return found == decls_.end() ? nullptr : found->second;
}

SsaEnv::Entry *SsaEnv::entryOf(decl_key_t key) {
    const auto found = decls_.find(key);
    return found == decls_.end() ? nullptr : found->second;
}

const SsaEnv::Entry *SsaEnv::find(const node_scope_ptr_t &from, const std::string &name) const {
    // The innermost region that declares the name decides: a region that declares the name and
    // holds no SSA value for it (a `let`, a cell, a parameter) answers "no", and the regions
    // outside it are not asked -- the name here is that declaration, not theirs.
    for (node_scope_ptr_t scope = from; scope != nullptr; scope = scope->outer()) {
        if (!scope->has(name, false)) {
            continue;
        }
        const auto table = regions_.find(scope);
        if (table == regions_.end()) {
            return nullptr;
        }
        const auto bound = table->second.bindings.find(name);
        return bound == table->second.bindings.end() ? nullptr : entryOf(bound->second);
    }
    return nullptr;
}

SsaEnv::Entry *SsaEnv::mutableFind(const node_scope_ptr_t &from, const std::string &name) {
    return const_cast<Entry *>(static_cast<const SsaEnv *>(this)->find(from, name));
}

node_handle_t SsaEnv::valueOf(const Entry *entry) const {
    if (entry == nullptr || entry->region == nullptr) {
        return nullptr;
    }
    // The declaration's own region's binding of the name, and nothing outside it: a region that
    // shadows the name holds another declaration, which is not this one's value.
    return entry->region->get(entry->name, false).value_or(nullptr);
}

node_handle_t SsaEnv::portOf(const node_scope_ptr_t &from, const std::string &name) const {
    const Entry *entry = find(from, name);
    return entry == nullptr ? nullptr : entry->port;
}

std::vector<node_handle_t> SsaEnv::portsInScope(const node_scope_ptr_t &from) const {
    std::vector<node_handle_t> ports;
    for (node_scope_ptr_t scope = from; scope != nullptr; scope = scope->outer()) {
        const auto table = regions_.find(scope);
        if (table == regions_.end()) {
            continue;
        }
        for (const auto &entry : table->second.entries) {
            if (entry.second.port != nullptr) {
                ports.push_back(entry.second.port);
            }
        }
    }
    return ports;
}

bool SsaEnv::within(const node_scope_ptr_t &region, const node_scope_ptr_t &scope) {
    for (node_scope_ptr_t at = region; at != nullptr; at = at->outer()) {
        if (at == scope) {
            return true;
        }
    }
    return false;
}

void SsaEnv::rebind(const node_scope_ptr_t &from, const std::string &name, node_handle_t value) {
    Entry *entry = mutableFind(from, name);
    GUARD(entry != nullptr, "An SSA `var` is written where its declaration is in scope.");
    // A write inside an arm to a declaration made outside it is the arm's own: the arm keeps the
    // value the declaration had where it began, taken at its first write, so the binding can be
    // given back when the arm ends (`endArm`) and the branch's join can hand that value to an arm
    // that wrote nothing.
    ArmWrites *arm = nullptr;
    if (!arms_.empty() && !within(entry->region, arms_.back().scope)) {
        arm = arms_.back().writes;
        arm->before_.emplace(entry->key, valueOf(entry));
    }
    // The write itself, in the one place the value lives: the region's own binding of the name,
    // which is the binding every read of it takes -- the read of a use site, a capture, a recorder,
    // the scan of a loop's carried state. Nothing else is kept in step with it.
    for (node_scope_ptr_t scope = from; scope != nullptr; scope = scope->outer()) {
        if (!scope->has(name, false)) {
            continue;
        }
        scope->map()[name] = value;
        // What the arm ends a declaration with is what the branch's JOIN carries.
        if (arm != nullptr) {
            arm->record(entry->key, value);
        }
        return;
    }
    GUARD(false, "An SSA `var` is written where its declaration is in scope.");
}

void SsaEnv::beginArm(ArmWrites *writes, const node_scope_ptr_t &scope) {
    arms_.push_back(OpenArm{writes, scope});
}

void SsaEnv::endArm() {
    GUARD(!arms_.empty(), "An arm ends where one was begun.");
    const ArmWrites &writes = *arms_.back().writes;
    for (const decl_key_t key : writes.order()) {
        const Entry *entry = entryOf(key);
        if (entry != nullptr && entry->region != nullptr) {
            entry->region->map()[entry->name] = writes.before(key);
        }
    }
    arms_.pop_back();
}

const SsaEnv::Entry *SsaEnv::liveEntryOf(const node_scope_ptr_t &from, decl_key_t key) const {
    const Entry *entry = entryOf(key);
    if (entry == nullptr) {
        return nullptr;
    }
    // The declaration is still the one these names denote.
    return find(from, entry->name) == entry ? entry : nullptr;
}

std::optional<SsaEnv::BranchCarry> SsaEnv::branchCarry(
    const std::vector<const ArmWrites *> &arms, const node_scope_ptr_t &from,
    const type_of_t &typeOf) const {
    // Every declaration the arms wrote, in declaration order: a region's value puts its own value
    // first and the names it carries after it in the order they were declared (the design page's
    // rule 1). A key is the counter the declaration was made with, so sorting by it is that order.
    // The join carries all of them, as a tuple of one value slot when there is more than one.
    std::vector<decl_key_t> carried;
    for (const ArmWrites *arm : arms) {
        if (arm == nullptr) {
            continue;
        }
        for (const decl_key_t key : arm->order()) {
            if (std::find(carried.begin(), carried.end(), key) == carried.end()) {
                carried.push_back(key);
            }
        }
    }
    std::sort(carried.begin(), carried.end());
    if (carried.empty()) {
        return std::nullopt;
    }
    // The value a declaration had where the branch was entered: every arm began from it, so any
    // arm that wrote the declaration knows it.
    const auto beforeOf = [&](decl_key_t key) -> node_handle_t {
        for (const ArmWrites *arm : arms) {
            if (arm != nullptr && arm->wrote(key)) {
                return arm->before(key);
            }
        }
        return nullptr;
    };
    BranchCarry carry;
    for (const decl_key_t key : carried) {
        const Entry *entry = liveEntryOf(from, key);
        GUARD(entry != nullptr, "A declaration an arm wrote is one the branch found in scope.");
        const node_handle_t before = beforeOf(key);
        Type *carriedType          = before != nullptr ? typeOf(before) : nullptr;
        if (carriedType == nullptr) {
            carry.complete = false;
        }
        carry.names.push_back(entry->name);
        carry.types.push_back(carriedType);
    }
    if (!carry.complete) {
        return carry;
    }
    for (const ArmWrites *arm : arms) {
        std::vector<node_handle_t> handed;
        handed.reserve(carried.size());
        for (size_t i = 0; i < carried.size(); ++i) {
            const node_handle_t value = arm != nullptr && arm->wrote(carried[i])
                                            ? arm->valueOf(carried[i])
                                            : beforeOf(carried[i]);
            // Every arm has to hand the join a value of the one type for this name.
            if (value == nullptr || typeOf(value) != carry.types[i]) {
                carry.complete = false;
                return carry;
            }
            handed.push_back(value);
        }
        carry.values.push_back(std::move(handed));
    }
    return carry;
}

size_t SsaEnv::holdersOf(node_handle_t node) const {
    size_t holders = 0;
    for (const auto &[key, entry] : decls_) {
        if (valueOf(entry) == node) {
            ++holders;
        }
    }
    return holders;
}

void SsaEnv::noteWrite(node_handle_t value, camel::source::origin_id_t origin) {
    writes_[value] = origin;
}

} // namespace camel::compile::gir
