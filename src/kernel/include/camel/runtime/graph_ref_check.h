// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <camel/runtime/graph.h>

#include <string>
#include <vector>

namespace camel::runtime {

/**
 * The references a graph's numbering can break, checked on one frozen graph: a region's `owner` and
 * `result` are `kInvalidNodeRef` or nodes of this graph.
 *
 * One function with two callers, because a graph is judged twice in its life and both judgments
 * must be the same judgment: `EdgeChecker` runs it on a frozen graph, and `encodeDraftGraph` runs
 * it on the graph it is about to publish. A draft whose numbers do not resolve is refused where it
 * would be written rather than where a later reader trips over them.
 *
 * Each violation is one sentence naming the graph, the region, and the reference that does not
 * resolve. An empty result means every one holds.
 *
 * The check is a range test that the encoder cannot be made to fail: `setRegionResult(id, 9999)` is
 * not refused either, because the number is remapped to a node of the graph on the way in. A branch
 * holds no node reference in its payload (it owns its arms through the region table), so there is
 * nothing of it to check here.
 */
std::vector<std::string> checkGraphCrossReferences(const GCGraph &graph);

} // namespace camel::runtime