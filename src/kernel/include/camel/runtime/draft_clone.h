// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime draft graph clone helpers.
 *
 * Inline-style runtime rewrites need a graph-native way to copy one immutable
 * runtime graph into a mutable owner draft before rewiring ports and exits.
 * This helper provides the first low-level clone primitive: append all nodes of
 * a source runtime graph into the draft an existing transaction holds and return the source ->
 * cloned node-id mapping.
 */

#pragma once

#include "camel/runtime/draft_fwd.h"
#include "camel/runtime/graph.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::runtime {

struct DraftGraphCloneResult {
    std::vector<gc_node_ref_t> sourceToCloned;
    std::vector<gc_node_ref_t> clonedNodes;
    std::vector<gc_node_ref_t> normPorts;
    std::vector<gc_node_ref_t> withPorts;
    std::vector<gc_node_ref_t> closureNodes;
    gc_node_ref_t entryNode  = kInvalidNodeRef;
    gc_node_ref_t exitNode   = kInvalidNodeRef;
    gc_node_ref_t outputNode = kInvalidNodeRef;
    gc_node_ref_t returnNode = kInvalidNodeRef;
    GCReturnKind returnKind  = GCReturnKind::None;
};

/// Clones the nodes of a graph into `owner`. The cloned nodes are in the region `intoRegion` of
/// `owner` (0: the body); the regions the source graph has are made again inside it.
DraftGraphCloneResult cloneRuntimeGraphIntoDraft(
    GraphTransaction &transaction, const GCGraph *sourceGraph, uint32_t intoRegion = 0);
/// Clones a graph whole into the draft a transaction holds, as the same graph under another name:
/// the nodes, then the ports (ordinary, `with`, captures), the closure type, the entry, exit,
/// output and return nodes, and the flags, each registered as the source has it. The caller sets
/// the signature and whatever it changes of the copy (`setFuncType`, a call it retargets).
DraftGraphCloneResult cloneRuntimeGraphWhole(GraphTransaction &transaction, const GCGraph *sourceGraph);
DraftGraphCloneResult cloneDraftGraphIntoDraft(
    GraphTransaction &target, const GraphTransaction &source, uint32_t intoRegion = 0);

/// A clone that leaves some source nodes where they are and places the rest at named target ids.
/// `nodeTargets` gives the target ref of every source node a cloned node may refer to, including a
/// node that is skipped. `skipNodes` names source nodes that are not cloned; their refs travel as
/// `nodeTargets` says. Both are optional and absent from the plain clone above, which keeps its
/// allocation and its mapping exactly as it had them.
struct DraftGraphCloneOptions {
    const std::unordered_map<gc_node_ref_t, gc_node_ref_t> *nodeTargets = nullptr;
    const std::unordered_set<gc_node_ref_t> *skipNodes                  = nullptr;
};

DraftGraphCloneResult cloneDraftGraphIntoDraft(
    GraphTransaction &target, const GraphTransaction &source, uint32_t intoRegion,
    const DraftGraphCloneOptions &options);

} // namespace camel::runtime
