// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The region of an `atomic` block and the resources it locks
 * (docs/design/evaluation/concurrency.cn.md 4).
 *
 * An Atomic region is an annotation region: it changes no order and is looked through wherever a
 * region only says where code came from, like a Block. What it adds is the lock set, which is
 * stored in the region record itself so that every copy, rewrite and freeze that already carries a
 * region's ports and parameter type carries it:
 *
 *   regionPorts   one entry per lock: the node whose value is the handle to lock, or
 *                 kInvalidNodeRef for an ambient resource (and for a handle whose node a rewrite
 *                 removed, which locks nothing any more);
 *   params        the same entries as ordinary parameters of a function type, in the same order:
 *                 the name is the lock as written (`account`) or the resource's key (`console`),
 *                 and the type is the node's type, or `void` for an ambient resource.
 *
 * This is the one place that spells that encoding. The reader serves the run-time lock manager
 * (execute/atomic_locks.h) and the dumps; the writer serves the graph builder.
 */

#pragma once

#include "camel/runtime/draft_fwd.h"
#include "camel/runtime/graph.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace camel::runtime {

/// One resource an atomic region locks.
struct AtomicLock {
    /// The lock as the program names it (a handle's expression text) or, for an ambient resource,
    /// the resource's key (`console`, `mod::name`).
    std::string name;
    /// The node whose value is the handle to lock; kInvalidNodeRef for an ambient resource.
    gc_node_ref_t value = kInvalidNodeRef;
    bool ambient        = false;
    /// The type of the handle value; only the writer reads it (an ambient lock has none).
    camel::core::type::Type *type = nullptr;

    bool operator==(const AtomicLock &) const = default;
};

/// The locks of the Atomic region `region` of a frozen graph, in the order stored. A handle lock
/// whose node a rewrite removed is not returned.
std::vector<AtomicLock> atomicLocksOf(const GCGraph &graph, uint32_t region);

/// The same, read from a draft that is still being built.
std::vector<AtomicLock> atomicLocksOf(const GraphDraft &draft, uint32_t region);

/// Writes the lock set of the Atomic region `region` of `draft`.
void setAtomicLocks(GraphDraft &draft, uint32_t region, std::span<const AtomicLock> locks);

/// Whether `region` is an Atomic region or inside one, looking out through the regions around it.
/// Returns the Atomic region's id, or 0 when there is none.
uint32_t atomicRegionAround(const GCGraph &graph, uint32_t region);

/// The locks as one line, `[account, console]`, for the dumps and the diagnostics.
std::string atomicLocksText(std::span<const AtomicLock> locks);

/// The first Atomic region of `graph` that does not stand inside the body of an each-family node,
/// with the region around it. `do atomic` is a property of the rounds of an `each` or `each
/// arrived` body (docs/design/evaluation/concurrency.cn.md 4): the region carries the locks those
/// rounds take, and a region anywhere else carries locks no round takes, so no back end would ever
/// release them. The reading looks out through the regions that only say where code came from
/// (`Block`, `Inline`): what decides the place is the first control region around the block.
struct AtomicPlacement {
    uint32_t region = 0; // the Atomic region
    uint32_t around = 0; // the region it stands in; 0 is the graph's body
};

std::optional<AtomicPlacement> atomicRegionOutsideEachBody(const GCGraph &graph);

} // namespace camel::runtime
