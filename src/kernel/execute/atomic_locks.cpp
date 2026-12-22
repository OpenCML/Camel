// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The lock table of the `atomic` blocks: one mutex per resource identity, taken in canonical order.

#include "camel/execute/atomic_locks.h"

#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/error/runtime.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>

namespace camel::execute {

namespace {

/// The table key of a target, ordered the way `lockTargetBefore` states.
struct Key {
    bool ambient;
    std::string name;
    const void *identity;

    bool operator<(const Key &other) const {
        if (ambient != other.ambient) {
            return ambient; // ambient resources first
        }
        if (ambient) {
            return name < other.name;
        }
        return std::less<const void *>{}(identity, other.identity);
    }
};

Key keyOf(const LockTarget &target) { return Key{target.ambient, target.name, target.identity}; }

/// One resource's mutex and the number of guards that hold or wait for it. An entry goes when its
/// last user leaves, so a program that makes many handles does not grow the table.
struct Entry {
    std::mutex mutex;
    size_t users = 0;
};

class Table {
  public:
    Entry &enter(const Key &key) {
        std::lock_guard<std::mutex> lock(tableMutex_);
        auto &entry = entries_[key];
        if (!entry) {
            entry = std::make_unique<Entry>();
        }
        ++entry->users;
        return *entry;
    }

    void leave(const Key &key) {
        std::lock_guard<std::mutex> lock(tableMutex_);
        const auto found = entries_.find(key);
        if (found != entries_.end() && --found->second->users == 0) {
            entries_.erase(found);
        }
    }

  private:
    std::mutex tableMutex_;
    std::map<Key, std::unique_ptr<Entry>> entries_;
};

Table &table() {
    static Table instance;
    return instance;
}

/// Whether the calling thread holds a block's locks: a second block cannot be entered under it.
thread_local bool holdsAtomic = false;

} // namespace

struct AtomicGuard::Held {
    Key key;
    Entry *entry;
};

bool lockTargetBefore(const LockTarget &a, const LockTarget &b) { return keyOf(a) < keyOf(b); }

std::vector<LockTarget> atomicLockTargets(
    std::span<const camel::runtime::AtomicLock> locks,
    const std::function<const void *(camel::runtime::gc_node_ref_t)> &identityOf) {
    std::vector<LockTarget> targets;
    for (const camel::runtime::AtomicLock &lock : locks) {
        if (lock.ambient) {
            targets.push_back(LockTarget{.ambient = true, .name = lock.name});
        } else if (const void *identity = identityOf(lock.value); identity != nullptr) {
            targets.push_back(LockTarget{.ambient = false, .name = {}, .identity = identity});
        }
    }
    std::sort(targets.begin(), targets.end(), lockTargetBefore);
    targets.erase(
        std::unique(
            targets.begin(),
            targets.end(),
            [](const LockTarget &a, const LockTarget &b) { return a == b; }),
        targets.end());
    return targets;
}

AtomicGuard::AtomicGuard(
    const std::vector<LockTarget> &targets, camel::source::origin_id_t origin) {
    if (holdsAtomic) {
        // Entering a block through a function value is not known where the outer block is
        // compiled; the inner block's own place is what the report names.
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::AtomicNested,
            {},
            "",
            nullptr,
            camel::core::error::ExecutionSiteHint{.cachedOrigin = origin});
    }
    GUARD(
        std::is_sorted(targets.begin(), targets.end(), lockTargetBefore),
        "the resources of an atomic block are taken in the canonical order");
    holdsAtomic = true;
    held_.reserve(targets.size());
    for (const LockTarget &target : targets) {
        const Key key = keyOf(target);
        Entry &entry  = table().enter(key);
        try {
            entry.mutex.lock();
        } catch (...) {
            table().leave(key);
            release();
            throw;
        }
        held_.push_back(Held{key, &entry});
    }
}

size_t AtomicGuard::size() const { return held_.size(); }

void AtomicGuard::release() noexcept {
    // In the reverse of the order taken.
    for (auto at = held_.rbegin(); at != held_.rend(); ++at) {
        at->entry->mutex.unlock();
        table().leave(at->key);
    }
    held_.clear();
    holdsAtomic = false;
}

AtomicGuard::~AtomicGuard() { release(); }

} // namespace camel::execute
