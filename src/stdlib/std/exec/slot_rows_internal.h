// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What the uses walk hands to the table, and the table itself (slot_rows.cpp): the rows of one
 * graph per slot-ownership.cn.md. Includes the check, the table has one reader: the plan build
 * (exec_plan.cpp) and the static check read these columns; nothing else does.
 */

#pragma once

#include "camel/runtime/exec_plan.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace camel::runtime {

/// What the uses walk hands to both tables: which value each node carries, who reads a value and
/// where, and which values the program keeps.
/// Declared here because planStorageReuse runs the walk and both of its tables are filled from it.
struct ValueUses {
    std::vector<std::vector<gc_node_ref_t>> carried; // by node ref
    /// By node ref: values a read's answer is carried through by the carriers that pass them on.
    /// A carrier's uses are not the reader of the read node alone: a GATE or a merge hands the slot
    /// on, and the hold comes back at the last reader the chain reaches, not at the first carrier.
    /// The read node's own value is not one of `carried`: it is not the operand's value, so it
    /// travels in this second column beside it.
    std::vector<std::vector<gc_node_ref_t>> further; // by node ref
    std::vector<std::vector<uint32_t>> usesAt;       // by node ref, topo positions
    std::vector<uint8_t> keptByProgram;              // by node ref
    /// By node ref: a value the graph reads but does not own. Formal ports and captures arrive with
    /// the call or the closure; a constant lives in the static area. Such values are not in
    /// `carried` (the storage-reuse walk's answer must not change because they now have uses), so
    /// they travel in their own column to the use rows: a formal read through a GATE is still a use
    /// of the formal, and a capture passed to a call is an external argument.
    std::vector<std::vector<gc_node_ref_t>> incomingCarried; // by node ref
    std::vector<uint8_t> incomingFormal;                     // by node ref: owned formal port
    std::vector<uint8_t> externalValue;                      // by node ref: capture or constant
    /// By node ref: the positions at which a call receives this value as a formal argument. A
    /// handoff replaces the give-back row at that use; the count does not change, the reference
    /// moves. Values not counted, or used as a capture/function value, keep their give-back row.
    std::vector<std::unordered_map<uint32_t, uint32_t>> handoffAt; // by node ref, position -> rows
    /// Constant or capture arguments at calls: the caller retains a copy at the call and hands it
    /// off (design `values-and-memory` 3: a constant read is borrowed, so its pool reference cannot
    /// transfer). `staticValue` says which kind: a static area constant or a captured slot.
    struct ExternalUse {
        gc_node_ref_t value = kInvalidNodeRef;
        uint32_t position   = 0;
        bool staticValue    = false;
    };
    std::vector<ExternalUse> externalUses;
};

bool forwardsItsValue(const camel::graph::GraphView &graph, gc_node_ref_t at);
std::vector<gc_node_ref_t> dataPredecessorsReadAsValues(const GCGraph &graph, gc_node_ref_t at);
bool valueIsCounted(const camel::graph::GraphView &graph, gc_node_ref_t value) noexcept;

/// The rows of one graph, per slot-ownership.cn.md: `planSlotRows` writes them into the plan and
/// the static check (`checkSlotOwnership`) reads them back. The table takes the graph, the plan
/// the uses walk filled, and the callees; a graph whose rows are not written keeps an empty table
/// and a refusal word in `slotRowRefusal`.
void planSlotRows(
    const GCGraph &graph, ExecPlan &plan, const ValueUses &uses,
    const runtime::CalleeGraphOf &calleeOf);

} // namespace camel::runtime
