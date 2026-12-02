// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Payload observations in an outlined program with ordinary resident arrays.

#pragma once

#include "camel/runtime/graph.h"
#include <optional>
#include <span>
#include <vector>

namespace camel::runtime {
class Program;
}

namespace camel::tiles {

struct BlockObservation {
    const runtime::GCGraph *graph;
    runtime::gc_node_ref_t value;
    /// An invalid reader marks a value that crosses the program's host return boundary.
    runtime::gc_node_ref_t reader;
    runtime::PortRole role;
    /// For a private closure at an opaque call, materialize this capture and rebuild the
    /// closure on the reader's edge. All other captures are forwarded as they were.
    runtime::gc_node_ref_t hostCapture = runtime::kInvalidNodeRef;
};

/// Same-typed replacement operands for a FunctionClosure FILL in the prepared graph.
struct BlockCaptureInputs {
    const runtime::GCGraph *graph;
    runtime::gc_node_ref_t capture;
    std::vector<runtime::gc_node_ref_t> inputs;
};

/// Solve placements over ordinary array leaves before inserting host transfers. Failure means
/// a resident value crossed a boundary without a typed materialization available there.
std::optional<std::vector<BlockObservation>> planBlockObservations(
    const runtime::Program &program, const runtime::GCGraph &root,
    std::span<const BlockCaptureInputs> captures = {});

} // namespace camel::tiles
