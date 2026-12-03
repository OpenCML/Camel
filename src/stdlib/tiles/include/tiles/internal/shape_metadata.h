// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Prove that a host list is built from tensor extents and static scalar arguments.

#pragma once

#include "camel/runtime/graph.h"

namespace camel::runtime {
class Program;
}

namespace camel::tiles {

std::optional<std::vector<runtime::gc_node_ref_t>> shapeMetadataNodes(
    const runtime::Program &program, const runtime::GCGraph &graph, runtime::gc_node_ref_t node);

} // namespace camel::tiles
