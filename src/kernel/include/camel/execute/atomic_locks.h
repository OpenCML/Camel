// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The locks of an `atomic` block (docs/design/evaluation/concurrency.cn.md 4), taken at the block's
 * entry and given back at its exit.
 *
 * A resource is locked by its identity: an ambient resource by its name, a handle by the object it
 * names -- a `ValueKind::Ref` handle by the address of its kernel `RefBox` (what a `state::Ref`
 * value is), a foreign handle by the address `ForeignResourceObject::resource()` answers -- never
 * by the slot that holds it.
 * A block takes every resource it locks at its entry, in one canonical order -- ambient resources
 * by name, then handles by address -- so two blocks that lock the same resources in any written
 * order wait for each other in the same order and cannot deadlock. The guard gives them all back
 * when it is left, whether by the block's end or by a fault; nothing is rolled back.
 *
 * A block cannot be entered while the work it is entered for already runs inside one (the language
 * refuses a written nesting; a call into a function that has a block of its own is refused here):
 * the one-step acquisition is what makes the order a proof, and a second step would be a second
 * order. The work, not the thread, is what the guard asks: a chain or an activation handed over
 * from inside a block still runs inside it, on whichever thread takes it, while a thread that
 * holds another work's block holds nothing of its own.
 *
 * The sequential back ends run the block as an ordinary block and take no lock; the parallel
 * scheduler takes `atomicLockTargets` of the region at the region's entry.
 */

#pragma once

#include "camel/core/source/ids.h"
#include "camel/runtime/atomic_region.h"

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace camel::execute {

/// One resource to lock: an ambient resource by name, or the object a handle names.
struct LockTarget {
    bool ambient = false;
    std::string name;
    const void *identity = nullptr;

    bool operator==(const LockTarget &) const = default;
};

/// The canonical order of two targets: ambient resources first by name, then handles by address.
bool lockTargetBefore(const LockTarget &a, const LockTarget &b);

/// The targets of a lock set, sorted into the canonical order with duplicates removed. A handle
/// lock is resolved by `identityOf`, which answers the object the handle's value names at run time
/// (null when the value names none: such a lock is dropped, there is nothing to wait for).
std::vector<LockTarget> atomicLockTargets(
    std::span<const camel::runtime::AtomicLock> locks,
    const std::function<const void *(camel::runtime::gc_node_ref_t)> &identityOf);

/// The work a block is entered for: an activation, a chain, a range -- whatever a thread runs on
/// behalf of someone. Whether a block is already held is a fact of the work and travels with it
/// when the work is handed to another thread; it is not a fact of the thread that runs it.
class AtomicWork {
  public:
    virtual ~AtomicWork() = default;
    /// Whether this work already runs inside a block.
    virtual bool holdsAtomicBlock() const noexcept = 0;
};

/// Holds the targets it was made with until it is destroyed.
class AtomicGuard {
  public:
    /// Takes every target, in the order given -- which must be the canonical one
    /// (`atomicLockTargets`) -- waiting for each in turn. `work` is the work the block is entered
    /// for: when it already runs inside a block, the entry is refused before any target is taken.
    /// `origin` is the place the block is written in; it is the position the refusal of a nested
    /// block is reported at.
    explicit AtomicGuard(
        const std::vector<LockTarget> &targets, const AtomicWork &work,
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId);
    ~AtomicGuard();
    AtomicGuard(const AtomicGuard &)            = delete;
    AtomicGuard &operator=(const AtomicGuard &) = delete;

    /// The number of resources held.
    size_t size() const;

  private:
    struct Held;
    void release() noexcept;
    std::vector<Held> held_;
};

} // namespace camel::execute
