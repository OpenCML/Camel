// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The generic rewrite helpers, as a module outside `std.cxx.opt` reads them: the merge key of an
 * expression, and the three judgements a graph transaction makes about the place a node stands in
 * before it is replaced or erased.
 *
 * The graph module's `graph.merge_attributes`, `graph.replace` and `graph.erase` kernels act on a
 * transaction a caller may fill with any rewrite it likes, so the judgement they need -- may this
 * node go, is that one downstream, and which ordering must a replacement inherit -- is the opt
 * module's, stated once there and called from here (docs/design/operators/permissions.cn.md 5).
 *
 * The definitions are the module's: this header declares what another module calls, so a caller
 * states the dependency it has instead of reaching into the module's own headers.
 */

#pragma once

#include "camel/core/operator_semantics.h"
#include "camel/core/type/base.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"

#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace camel::passes::generic {

using camel::runtime::gc_node_ref_t;

/// The identity of an expression for the merge of two: its operator, its type, what it reads (past
/// the gates that only forward), the region it stands in and the numeric permissions it was
/// granted. The permissions are part of the key: two otherwise identical operations granted
/// different permissions (design principles 8.5) may compute different bits, and merging them
/// would give one of them permissions it was not granted, or take some away. They are not merged
/// (docs/design/operators/permissions.cn.md 5). The node attributes are not part of the key: each attribute's
/// key says whether two nodes that differ in it may become one and what the one keeps
/// (attr::merge).
using MergeKey = std::tuple<
    std::string, camel::core::type::Type *, std::vector<camel::runtime::gc_node_ref_t>,
    std::vector<camel::runtime::gc_node_ref_t>, std::vector<uint64_t>, uint8_t>;

/// The merge key of node `id` in `graph`, built the same way whether `graph` is a draft the merge
/// edits or the frozen graph a screen reads: one construction of the key, so that the passes and
/// the screens that must admit their rewrites cannot drift apart (the fold screen admits a graph
/// holding two expressions of one key, and `mergeIntoEarlier` merges exactly those).
///
/// A template, because it walks whichever view the graph offers; its definition is in the module's
/// own header, beside the walk it opens.
template <class Graph>
MergeKey mergeKeyOf(
    const Graph &graph, camel::runtime::gc_node_ref_t id, std::vector<uint64_t> region,
    const camel::core::sem::PermissionMask permissions);

/// True unless `id` anchors the graph (exit, output, return, or a branch-arm head/tail).
bool isReplaceable(const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id);

/// True when `to` is reachable from `from` along value or control edges (to is downstream).
bool reaches(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t from, gc_node_ref_t to);

/// Replaces node `id` by `replacement` (or just removes it when `replacement` is invalid, which
/// requires `id` to have no value users) and erases it. Ordering is preserved: every user of `id`,
/// value or control, inherits `id`'s control predecessors, because a pure node on a control chain
/// still orders its dependents after the effects before it, and the ordered nodes `id`'s value was
/// computed from (calls, effects, gates that wait), because reading a value orders code after its
/// producer and a constant replacing it would not. This cannot create a cycle (predecessors run
/// before `id`, which runs before its users). The caller must ensure `replacement` is not
/// downstream of `id` (see reaches()).
void replaceNode(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, gc_node_ref_t replacement);

} // namespace camel::passes::generic