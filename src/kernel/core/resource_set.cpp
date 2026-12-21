// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/resource_set.h"

#include <algorithm>
#include <utility>

namespace camel::core::sem {
namespace resource {
namespace {

std::string join(const std::vector<std::string> &parts, std::string_view separator) {
    std::string text;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) {
            text += separator;
        }
        text += parts[i];
    }
    return text;
}

const char *nameOf(Direction direction) {
    switch (direction) {
    case Direction::ReadWrite:
        return "readwrite";
    case Direction::ReadOnly:
        return "readonly";
    case Direction::Observed:
        return "observed";
    }
    return "readwrite";
}

const char *nameOf(Decorum decorum) {
    switch (decorum) {
    case Decorum::Unordered:
        return "unordered";
    case Decorum::Idempotent:
        return "idempotent";
    case Decorum::Overwriting:
        return "overwriting";
    }
    return "unordered";
}

} // namespace

bool decorumSatisfies(Decorum required, Decorum actual, Direction resource) {
    // A write to an `observed` resource is also the host's write: nothing is claimed about it, so
    // it stands where any decorum is asked for (spec 2.1).
    if (resource == Direction::Observed) {
        return true;
    }
    switch (required) {
    case Decorum::Unordered:
        return true;
    case Decorum::Idempotent:
        return actual == Decorum::Idempotent || actual == Decorum::Overwriting;
    case Decorum::Overwriting:
        return actual == Decorum::Overwriting;
    }
    return false;
}

// --- ResourceKey -------------------------------------------------------------------------------

ResourceKey::ResourceKey(ResourceKeyKind kind, std::string name, size_t index)
    : kind_(kind), name_(std::move(name)), index_(index) {}

ResourceKey ResourceKey::external(std::string qualifiedName) {
    return ResourceKey(ResourceKeyKind::External, std::move(qualifiedName), 0);
}

ResourceKey ResourceKey::handle(size_t origin) {
    return ResourceKey(ResourceKeyKind::Handle, {}, origin);
}

ResourceKey ResourceKey::parameter(size_t index) {
    return ResourceKey(ResourceKeyKind::Parameter, {}, index);
}

bool ResourceKey::operator==(const ResourceKey &other) const noexcept {
    return kind_ == other.kind_ && name_ == other.name_ && index_ == other.index_;
}

std::string ResourceKey::toString() const {
    switch (kind_) {
    case ResourceKeyKind::External:
        return name_;
    case ResourceKeyKind::Handle:
        return "handle#" + std::to_string(index_);
    case ResourceKeyKind::Parameter:
        return "param#" + std::to_string(index_);
    }
    return {};
}

// --- ResourceFacts ----------------------------------------------------------------------------

bool ResourceFacts::hasTag(std::string_view tag) const {
    return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

// --- Access -----------------------------------------------------------------------------------

std::optional<Decorum> Access::effectiveDecorum(const ResourceFacts &facts) const {
    if (kind != AccessKind::Write) {
        return std::nullopt;
    }
    return decorum.has_value() ? decorum : std::optional<Decorum>(facts.writeDecorum);
}

bool Access::operator==(const Access &other) const noexcept {
    return key == other.key && kind == other.kind && decorum == other.decorum;
}

std::string Access::toString() const {
    std::string text = kind == AccessKind::Write ? "write " : "read ";
    text += key.toString();
    if (kind == AccessKind::Write && decorum.has_value()) {
        text += " ";
        text += nameOf(*decorum);
    }
    return text;
}

// --- ResourceSet ------------------------------------------------------------------------------

void ResourceSet::add(Access access) {
    if (std::find(accesses_.begin(), accesses_.end(), access) == accesses_.end()) {
        accesses_.push_back(std::move(access));
    }
}

void ResourceSet::unite(const ResourceSet &other) {
    if (other.global_) {
        global_ = true;
    }
    for (const Access &access : other.accesses_) {
        add(access);
    }
}

bool ResourceSet::contains(const Access &access) const noexcept {
    return std::find(accesses_.begin(), accesses_.end(), access) != accesses_.end();
}

bool ResourceSet::operator==(const ResourceSet &other) const noexcept {
    if (global_ != other.global_ || accesses_.size() != other.accesses_.size()) {
        return false;
    }
    for (const Access &access : other.accesses_) {
        if (!contains(access)) {
            return false;
        }
    }
    return true;
}

std::string ResourceSet::toString() const {
    std::vector<std::string> parts;
    parts.reserve(accesses_.size() + (global_ ? 1 : 0));
    if (global_) {
        parts.emplace_back("global");
    }
    for (const Access &access : accesses_) {
        parts.push_back(access.toString());
    }
    if (parts.empty()) {
        return "{}";
    }
    return "{" + join(parts, ", ") + "}";
}

// --- Selector ---------------------------------------------------------------------------------

Selector Selector::any(bool writable) {
    Selector selector;
    selector.writable_ = writable;
    return selector;
}

Selector Selector::handles(bool writable) {
    Selector selector;
    selector.kind_     = SelectorKind::Handle;
    selector.writable_ = writable;
    return selector;
}

Selector Selector::named(std::string qualifiedName, bool writable) {
    Selector selector;
    selector.kind_     = SelectorKind::Name;
    selector.name_     = std::move(qualifiedName);
    selector.writable_ = writable;
    return selector;
}

Selector Selector::properties(
    std::optional<Direction> direction, std::optional<Decorum> decorum,
    std::optional<std::string> tag, bool writable) {
    Selector selector;
    selector.kind_      = SelectorKind::Properties;
    selector.direction_ = direction;
    selector.decorum_   = decorum;
    selector.tag_       = std::move(tag);
    selector.writable_  = writable;
    return selector;
}

bool Selector::matches(const Access &access, const ResourceFacts &facts) const {
    if (access.kind == AccessKind::Write && !writable_) {
        return false; // a selector without `var` allows reads only
    }
    switch (kind_) {
    case SelectorKind::Star:
        return true;
    case SelectorKind::Handle:
        return access.key.kind() == ResourceKeyKind::Handle;
    case SelectorKind::Name:
        return access.key.kind() == ResourceKeyKind::External &&
               access.key.qualifiedName() == name_;
    case SelectorKind::Properties: {
        if (direction_.has_value()) {
            const Direction asked = *direction_;
            const bool matchesDirection =
                facts.direction == asked ||
                (asked == Direction::ReadWrite && facts.direction == Direction::Observed);
            if (!matchesDirection) {
                return false;
            }
        }
        if (decorum_.has_value()) {
            const std::optional<Decorum> written = access.effectiveDecorum(facts);
            if (!written.has_value() || !decorumSatisfies(*decorum_, *written, facts.direction)) {
                return false;
            }
        }
        if (tag_.has_value() && !facts.hasTag(*tag_)) {
            return false;
        }
        return true;
    }
    }
    return false;
}

bool Selector::operator==(const Selector &other) const noexcept {
    return kind_ == other.kind_ && writable_ == other.writable_ && name_ == other.name_ &&
           direction_ == other.direction_ && decorum_ == other.decorum_ && tag_ == other.tag_;
}

std::string Selector::toString() const {
    const std::string prefix = writable_ ? "var " : "";
    switch (kind_) {
    case SelectorKind::Star:
        return prefix + "*";
    case SelectorKind::Handle:
        return prefix + "handle";
    case SelectorKind::Name:
        return prefix + name_;
    case SelectorKind::Properties: {
        std::vector<std::string> parts;
        if (direction_.has_value()) {
            parts.emplace_back(std::string("direction=") + nameOf(*direction_));
        }
        if (decorum_.has_value()) {
            parts.emplace_back(std::string("decorum=") + nameOf(*decorum_));
        }
        if (tag_.has_value()) {
            parts.push_back("tag=" + *tag_);
        }
        return prefix + "{" + join(parts, ", ") + "}";
    }
    }
    return prefix + "*";
}

// --- ResourceClause ---------------------------------------------------------------------------

ResourceClause ResourceClause::open() { return ResourceClause(); }

ResourceClause ResourceClause::atLeast(ResourceSet required) {
    ResourceClause clause;
    clause.form_     = ClauseForm::AtLeast;
    clause.required_ = std::move(required);
    return clause;
}

ResourceClause ResourceClause::only(std::vector<Selector> selectors) {
    ResourceClause clause;
    clause.form_      = ClauseForm::Only;
    clause.selectors_ = std::move(selectors);
    return clause;
}

ResourceClause ResourceClause::pure() { return only({Selector::any()}); }

bool ResourceClause::isPure() const {
    return form_ == ClauseForm::Only && selectors_.size() == 1 &&
           selectors_.front().kind() == SelectorKind::Star && !selectors_.front().writable();
}

bool ResourceClause::accepts(const ResourceSet &given, std::span<const ResourceFacts> facts) const {
    if (given.accesses().size() != facts.size()) {
        return false;
    }
    switch (form_) {
    case ClauseForm::Open:
        return true;
    case ClauseForm::AtLeast: {
        if (required_.isGlobal() && !given.isGlobal()) {
            return false;
        }
        for (const Access &access : required_.accesses()) {
            if (!given.contains(access)) {
                return false;
            }
        }
        return true;
    }
    case ClauseForm::Only: {
        // An unknown set cannot be shown to fall inside a list: "global" says the accesses are not
        // known, and a clause that lists what may be touched is a claim about all of them.
        if (given.isGlobal()) {
            return false;
        }
        size_t index = 0;
        for (const Access &access : given.accesses()) {
            bool matched = false;
            for (const Selector &selector : selectors_) {
                if (selector.matches(access, facts[index])) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                return false;
            }
            ++index;
        }
        return true;
    }
    }
    return false;
}

bool ResourceClause::operator==(const ResourceClause &other) const noexcept {
    if (form_ != other.form_) {
        return false;
    }
    if (form_ == ClauseForm::AtLeast) {
        return required_ == other.required_;
    }
    if (form_ == ClauseForm::Only) {
        return selectors_ == other.selectors_;
    }
    return true;
}

std::string ResourceClause::toString() const {
    switch (form_) {
    case ClauseForm::Open:
        return "open";
    case ClauseForm::AtLeast:
        return "at least " + required_.toString();
    case ClauseForm::Only: {
        std::vector<std::string> parts;
        parts.reserve(selectors_.size());
        for (const Selector &selector : selectors_) {
            parts.push_back(selector.toString());
        }
        if (isPure()) {
            return "pure";
        }
        return "only [" + join(parts, ", ") + "]";
    }
    }
    return "open";
}

} // namespace resource
} // namespace camel::core::sem