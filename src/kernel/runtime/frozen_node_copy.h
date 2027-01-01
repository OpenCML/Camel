// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a node of a frozen graph carries into a draft.
 *
 * A copy of a node is its operator, type, labels, origin, permissions and runtime flags, its slot
 * in the graph's value tables and the payload the node kind reads. This is the one place that
 * reads them from a frozen node: the transaction's copy of a node and the whole-graph clone both
 * come through here, so the two copies cannot disagree about what a node is.
 */

#pragma once

#include "camel/core/type.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <unordered_map>
#include <vector>

namespace camel::runtime::frozen {

/// The slot a node has none of: the copy of that node cannot be made.
inline constexpr gc_slot_idx_t kNoSlot = std::numeric_limits<gc_slot_idx_t>::min();

/// The value type of a frozen node: its own, or the slot's when the node records none.
camel::core::type::Type *nodeType(const GCGraph &source, const GCNode *node);

/// The slots the copies of one frozen graph read and write: a runtime slot of the draft for a
/// runtime slot, a static value borrowed into a slot of the draft for a constant.
class SlotCopy {
  public:
    /// The slot of `owner` that stands for the slot `node` reads and writes, or `kNoSlot` when
    /// the source node's type or slot is not there.
    gc_slot_idx_t slot(GraphDraft &owner, const GCGraph &source, const GCNode *node);

  private:
    std::unordered_map<gc_slot_idx_t, gc_slot_idx_t> runtime_;
    std::unordered_map<gc_slot_idx_t, gc_slot_idx_t> static_;
};

/// The payload of the copy of a frozen node: the source's, with a callee or a loop's parts written
/// in the draft's reference table.
std::vector<std::byte>
nodePayload(GraphDraft &owner, const GCGraph &source, gc_node_ref_t ref, const GCNode *node);

/// The node the copy makes. Everything the node carries is the frozen source node's; the region it
/// stands in is the copy's. `payload` is only read while the node is made: the caller keeps the
/// bytes it came from alive until `addNode` has returned.
DraftNodeInit nodeInit(
    const GCGraph &source, gc_node_ref_t ref, const GCNode *node, gc_slot_idx_t dataIndex,
    std::span<const std::byte> payload, uint32_t region);

} // namespace camel::runtime::frozen
