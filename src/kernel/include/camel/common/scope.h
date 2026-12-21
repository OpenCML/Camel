// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <concepts>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "camel/utils/template.h"

template <typename T>
concept HasToStringDirect = requires(const T &t) {
    { t.toString() } -> std::convertible_to<std::string>;
};

template <typename T>
concept HasToStringViaPtr = requires(const T &t) {
    { t->toString() } -> std::convertible_to<std::string>;
};

template <typename T>
concept HasToString = HasToStringDirect<T> || HasToStringViaPtr<T>;

namespace detail {
template <typename V>
std::string valueToString(const V &value)
    requires HasToStringDirect<V>
{
    return value.toString();
}

template <typename V>
std::string valueToString(const V &value)
    requires HasToStringViaPtr<V> && (!HasToStringDirect<V>)
{
    return value->toString();
}
} // namespace detail

template <typename T>
concept HasEmpty = requires(T t) {
    { t.empty() } -> std::convertible_to<bool>;
};

template <typename T>
concept HashableAndHasEmpty = Hashable<T> && HasEmpty<T>;

template <Hashable Key, typename Val, HashableAndHasEmpty Name = std::string>
class Scope : public std::enable_shared_from_this<Scope<Key, Val, Name>> {
  protected:
    using scope_ptr_t = std::shared_ptr<Scope<Key, Val, Name>>;
    mutable std::shared_mutex rwMutex_;
    std::unordered_map<Key, Val> map_;
    scope_ptr_t outer_;
    std::vector<scope_ptr_t> innerScopes_;
    std::unordered_map<Name, scope_ptr_t> innerScopeMap_;

  public:
    Scope() = default;
    Scope(std::unordered_map<Key, Val> map, std::shared_ptr<Scope<Key, Val>> outer = nullptr)
        : map_(std::move(map)), outer_(std::move(outer)) {}
    Scope(scope_ptr_t outer) : map_(), outer_(std::move(outer)) {}

    scope_ptr_t &outer() { return outer_; }

    std::unordered_map<Key, Val> &map() { return map_; }

    bool has(const Key &k, bool recursive = true) const {
        // std::shared_lock<std::shared_mutex> lock(rwMutex_);
        if (map_.count(k) != 0) {
            return true;
        } else if (recursive && outer_) {
            // lock.unlock(); // Release the shared lock before calling outer->has
            return outer_->has(k, recursive);
        }
        return false;
    }

    std::optional<Val> get(const Key &k, bool recursive = true) {
        // std::shared_lock<std::shared_mutex> lock(rwMutex_);
        auto it = map_.find(k);
        if (it != map_.end()) {
            return it->second;
        } else if (recursive && outer_) {
            return (*outer_).get(k, recursive);
        } else {
            return std::nullopt;
        }
    }

    void insert(const Key &k, const Val &v) {
        // this method won't check if the key already exists
        // keep in mind that the insertion is successful
        // even if the key already exists in the outer scope
        // std::unique_lock<std::shared_mutex> lock(rwMutex_);
        map_.insert({k, v});
    }

    bool erase(const Key &k, bool recursive = true) {
        // std::unique_lock<std::shared_mutex> lock(rwMutex_);
        auto c = map_.erase(k);
        if (recursive && outer_) {
            // lock.unlock(); // Release the exclusive lock before calling outer->erase
            return outer_->erase(k, recursive) || c;
        } else {
            return c;
        }
    }

    bool empty() const {
        // std::shared_lock<std::shared_mutex> lock(rwMutex_);
        return map_.empty() && innerScopes_.empty();
    }

    void clear() {
        // std::unique_lock<std::shared_mutex> lock(rwMutex_);
        map_.clear();
        if (outer_) {
            // lock.unlock(); // Release the exclusive lock before calling outer->clear
            outer_->clear();
        }
    }

    scope_ptr_t root() {
        // std::shared_lock<std::shared_mutex> lock(rwMutex_);
        scope_ptr_t current = this->shared_from_this();
        while (current->outer_) {
            current = current->outer_;
        }
        return current;
    }
    bool isRoot() const { return !outer_; }

    std::unordered_map<Key, Val> self() const { return map_; }

    static scope_ptr_t create(scope_ptr_t outer = nullptr) {
        return std::make_shared<Scope<Key, Val, Name>>(outer);
    }

    static scope_ptr_t create(std::unordered_map<Key, Val> map, scope_ptr_t outer = nullptr) {
        return std::make_shared<Scope<Key, Val, Name>>(map, outer);
    }

    scope_ptr_t enter(Name name = Name()) {
        scope_ptr_t newScope;
        if (!name.empty()) {
            auto it = innerScopeMap_.find(name);
            if (it != innerScopeMap_.end()) {
                return it->second;
            }
            newScope = std::make_shared<Scope<Key, Val, Name>>(this->shared_from_this());
            innerScopeMap_[name] = newScope;
        } else {
            newScope = std::make_shared<Scope<Key, Val, Name>>(this->shared_from_this());
        }
        innerScopes_.push_back(newScope);
        return newScope;
    }

    scope_ptr_t leave() {
        // TODO: Shall we free the scope?
        return outer();
    }

    /// Release what this scope and every scope entered below it hold, and cut the parent/child
    /// links between them. A parent owns its entered children and a child owns its parent, and a
    /// generic template owns the scopes it was declared in while the template scope's map owns
    /// the template; a tree no builder reaches any more would otherwise keep itself alive. A
    /// finished program calls this when scopes will not be read again. Scopes another owner still
    /// holds stay valid, now empty and detached.
    void releaseTree() {
        std::vector<scope_ptr_t> pending;
        pending.push_back(this->shared_from_this());
        while (!pending.empty()) {
            scope_ptr_t scope = std::move(pending.back());
            pending.pop_back();
            scope->outer_.reset();
            scope->map_.clear();
            scope->innerScopeMap_.clear();
            for (scope_ptr_t &child : scope->innerScopes_) {
                pending.push_back(std::move(child));
            }
            scope->innerScopes_.clear();
        }
    }

    void dump(std::ostream &os, int indentLevel = 0) const
        requires HasToString<Val>
    {
        std::string indent(indentLevel * 2, ' ');

        bool hasContent = !map_.empty();
        for (const auto &child : innerScopes_) {
            if (child && !child->empty()) {
                hasContent = true;
                break;
            }
        }
        if (!hasContent) {
            os << indent << "{}\n";
            return;
        }

        os << indent << "{\n";

        if constexpr (HasEmpty<Name>) {
            for (const auto &[name, scope] : innerScopeMap_) {
                if (scope.get() == this) {
                    os << indent << "  (named: " << name << ")\n";
                    break;
                }
            }
        }

        for (const auto &[key, value] : map_) {
            os << indent << "  " << key << " : " << detail::valueToString(value) << "\n";
        }

        for (const auto &child : innerScopes_) {
            if (child && !child->empty()) {
                child->dump(os, indentLevel + 1);
            }
        }

        os << indent << "}\n";
    }

    template <typename ValDumper>
    void dump(std::ostream &os, ValDumper &&valDumper, int indentLevel = 0) const {
        std::string indent(indentLevel * 2, ' ');

        bool hasContent = !map_.empty();
        for (const auto &child : innerScopes_) {
            if (child && !child->empty()) {
                hasContent = true;
                break;
            }
        }
        if (!hasContent) {
            os << indent << "{}\n";
            return;
        }

        os << indent << "{\n";

        if constexpr (HasEmpty<Name>) {
            for (const auto &[name, scope] : innerScopeMap_) {
                if (scope.get() == this) {
                    os << indent << "  (named: " << name << ")\n";
                    break;
                }
            }
        }

        for (const auto &[key, value] : map_) {
            os << indent << "  " << key << " : ";
            std::invoke(std::forward<ValDumper>(valDumper), os, key, value);
            os << "\n";
        }

        for (const auto &child : innerScopes_) {
            if (child && !child->empty()) {
                child->dump(os, std::forward<ValDumper>(valDumper), indentLevel + 1);
            }
        }

        os << indent << "}\n";
    }
};

template <typename Key, typename Val, typename Name = std::string>
using scope_ptr_t = std::shared_ptr<Scope<Key, Val, Name>>;
