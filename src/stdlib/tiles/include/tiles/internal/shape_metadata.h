// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Prove that a host list is built from tensor extents and static scalar arguments.

#pragma once

#include "camel/runtime/graph.h"

namespace camel::runtime {
struct ResourceOwner;
}

namespace camel::tiles {

class HostValues;

/// Every direct call supplies the formal with a tensor's shape.
bool extentListPort(
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph,
    runtime::gc_node_ref_t port);

/// A range (possibly mapped by scalar arithmetic) used only to build plan attributes.
std::optional<runtime::gc_node_ref_t>
planRange(const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph);

/// Include shape-only branch predicates and their constant, non-returning error arms.
void appendShapeGuards(
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph,
    std::vector<runtime::gc_node_ref_t> &metadata, const HostValues *host = nullptr);

/// The nodes that prove `node` is an integer-list plan value the host has before the segment runs.
std::optional<std::vector<runtime::gc_node_ref_t>> shapeMetadataNodes(
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph,
    runtime::gc_node_ref_t node, const HostValues *host = nullptr);

} // namespace camel::tiles
