// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "types.h"

#include <functional>

namespace camel::compile::gir {

/*
 * Reachability here follows the semantic graph closure used by execution and
 * bytecode linking:
 * - named subgraphs
 * - dependency edges
 * - direct FUNC body graphs
 * - function-valued DATA constants
 *
 * The traversal is pre-order DFS and visits each graph at most once.
 */
std::vector<graph_ptr_t> collectReachableGraphs(const graph_ptr_t &root);

/// With `rootSubGraphs`, the root's own subgraphs are taken from that list instead of the root's:
/// a program's root holds the subgraphs its units wrote, and another program's declarations laid
/// on the same root are not reached from it.
void forEachReachableGraph(
    const graph_ptr_t &root, const std::function<void(const graph_ptr_t &)> &visitor,
    const std::vector<graph_ptr_t> *rootSubGraphs = nullptr);

} // namespace camel::compile::gir
