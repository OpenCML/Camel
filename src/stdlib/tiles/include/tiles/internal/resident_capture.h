// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Reuse a demanded resident input when an outlined graph captures the same array.

#pragma once

#include "camel/core/oper_id.h"
#include "camel/runtime/committed_graphs.h"
#include "tiles/internal/resident_flow.h"

namespace camel::core::context {
class Context;
}

namespace camel::runtime {
class RuntimeGraphDraftSession;
struct ResourceOwner;
}

namespace camel::tiles {

class ClosureTargets;

bool mayWriteCapturedObjects(
    const runtime::ResourceOwner &graphs, const ClosureTargets &targets,
    const runtime::GCGraph &root);

// When `out` is non-null it receives the handoff from the versions of `program` to the versions
// the commit delivered; empty when the call made no commit.
const runtime::Program *carryRecursiveResidentInputs(
    core::context::Context &context, const runtime::Program *program, core::OperId retain,
    runtime::CommittedGraphs *out = nullptr);

// As above, for the host capture reads this call shares.
const runtime::Program *shareHostCaptureReads(
    core::context::Context &context, const runtime::Program *program, core::OperId download,
    runtime::CommittedGraphs *out = nullptr);

struct RegionInputCapture {
    runtime::gc_node_ref_t closure;
    size_t input;
};

std::vector<RegionInputCapture> regionInputCaptures(
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph,
    std::span<const size_t> members, std::span<const size_t> inputs);

struct OriginalCapture {
    runtime::GCGraph *graph;
    runtime::gc_node_ref_t closure;
    std::vector<runtime::gc_node_ref_t> inputs;
};

bool preservesCaptureObservations(
    runtime::RuntimeGraphDraftSession &session, const runtime::ResourceOwner &graphs,
    const runtime::GCGraph &root, std::span<const OriginalCapture> originals);

std::optional<std::vector<BlockObservation>> reuseResidentCaptures(
    runtime::RuntimeGraphDraftSession &session, const runtime::ResourceOwner &graphs,
    const runtime::GCGraph &root, core::OperId retain);

} // namespace camel::tiles
