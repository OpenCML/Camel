// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * @file region_kind_table.h
 * @brief What a stored region kind is, as far as a reader of the view cares.
 *
 * `camel/runtime/graph.h` numbers a region's kind for the graph's format, and
 * `graph_view.h` names the kinds a reader of the view has: the two are different enumerations, and
 * the view has fewer values than the store. Both adapters used to state the correspondence in their
 * own `region()` -- two copies of ten cases, the same ten -- so it stands here once instead.
 *
 * Four stored kinds are read as the body, and none of them is a control region:
 * `Inline` (an inlined body is an ordinary region of this graph), `Block` (a tag set, not a place),
 * `Atomic` (a block that also names what it locks), and `Dead` (a tombstone). Their parent, owner
 * and result still say where each one sits, which is all a reader of this stage asks.
 */

#pragma once

#include "camel/graph/graph_view.h"
#include "camel/graph/stored_kinds.h"

namespace camel::graph {

/// A stored region kind and the kind the view gives it.
struct RegionKindPair {
    camel::runtime::GCRegionKind stored;
    RegionKind view;
};

inline constexpr RegionKindPair kRegionKinds[] = {
    {camel::runtime::GCRegionKind::Root, RegionKind::Root},
    {camel::runtime::GCRegionKind::Arm, RegionKind::Arm},
    {camel::runtime::GCRegionKind::LoopCond, RegionKind::LoopCond},
    {camel::runtime::GCRegionKind::LoopBody, RegionKind::LoopBody},
    {camel::runtime::GCRegionKind::LoopFilter, RegionKind::LoopFilter},
    {camel::runtime::GCRegionKind::EachBody, RegionKind::EachBody},
    {camel::runtime::GCRegionKind::EachCond, RegionKind::EachCond},
    {camel::runtime::GCRegionKind::EachKey, RegionKind::EachKey},
    {camel::runtime::GCRegionKind::Inline, RegionKind::Inline},
    {camel::runtime::GCRegionKind::JoinSegment, RegionKind::JoinSegment},
    {camel::runtime::GCRegionKind::Block, RegionKind::Root},
    {camel::runtime::GCRegionKind::Atomic, RegionKind::Root},
    {camel::runtime::GCRegionKind::Dead, RegionKind::Root},
};

/// The view's kind of a stored one. A kind the table does not name answers the body, the value a
/// reader of a region the view does not have gets.
inline constexpr RegionKind regionKindOf(camel::runtime::GCRegionKind stored) {
    for (const RegionKindPair &pair : kRegionKinds) {
        if (pair.stored == stored) {
            return pair.view;
        }
    }
    return RegionKind::Root;
}
// Each row is asserted here, so a kind that is renamed or added cannot quietly answer "Root": the
// table is the one place these two enums are related, and a relation with a hole is how a reader of
// inlined code came to test a condition that was never true.
static_assert(regionKindOf(camel::runtime::GCRegionKind::Root) == RegionKind::Root);
static_assert(regionKindOf(camel::runtime::GCRegionKind::Arm) == RegionKind::Arm);
static_assert(regionKindOf(camel::runtime::GCRegionKind::LoopCond) == RegionKind::LoopCond);
static_assert(regionKindOf(camel::runtime::GCRegionKind::LoopBody) == RegionKind::LoopBody);
static_assert(regionKindOf(camel::runtime::GCRegionKind::LoopFilter) == RegionKind::LoopFilter);
static_assert(regionKindOf(camel::runtime::GCRegionKind::EachBody) == RegionKind::EachBody);
static_assert(regionKindOf(camel::runtime::GCRegionKind::EachCond) == RegionKind::EachCond);
static_assert(regionKindOf(camel::runtime::GCRegionKind::EachKey) == RegionKind::EachKey);
static_assert(regionKindOf(camel::runtime::GCRegionKind::Inline) == RegionKind::Inline);
static_assert(regionKindOf(camel::runtime::GCRegionKind::JoinSegment) == RegionKind::JoinSegment);
static_assert(regionKindOf(camel::runtime::GCRegionKind::Block) == RegionKind::Root);
static_assert(regionKindOf(camel::runtime::GCRegionKind::Atomic) == RegionKind::Root);
static_assert(regionKindOf(camel::runtime::GCRegionKind::Dead) == RegionKind::Root);

} // namespace camel::graph