// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which kind a node is and which node a reference names: the vocabulary the questions `graph.h` and
 * `graph_placement.h` are asked in. The kinds themselves -- `GCNodeKind` -- are stated in
 * `camel/graph/stored_kinds.h`, with the graph model's values (docs/design/graph-model, section 3.5);
 * a `gc_node_ref_t` names one node of a frozen graph by its index.
 *
 * These declarations live here rather than in `camel/runtime/graph.h` so a header that only names a
 * kind or a node id -- a table of node ids, a function that hands one on, a question asked about a
 * kind -- does not have to hold the frozen graph's layout. `graph.h` includes this header, so a
 * reader of the graph still gets the kinds; what it does not get is the reverse: this header knows
 * nothing of `GCGraph`.
 */

#pragma once

#include "camel/graph/stored_kinds.h"

#include <cstdint>

namespace camel::runtime {

using gc_node_ref_t = uint32_t;
using gc_slot_idx_t = int32_t;
using gc_data_idx_t = gc_slot_idx_t;
using gc_off_t      = uint32_t;
using gc_cnt_t      = uint32_t;

constexpr gc_node_ref_t kInvalidNodeRef = static_cast<gc_node_ref_t>(-1);
constexpr gc_off_t kInvalidOffset       = static_cast<gc_off_t>(-1);


} // namespace camel::runtime