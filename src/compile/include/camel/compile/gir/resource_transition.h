// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The bridge the effect-masking transition needs (docs/design/effects/README.cn.md, step 5).
 *
 * Masking -- a function's own variable is not one of its caller's resources, and a closure that
 * stays inside the call is not either (design principles 3.3, "效应遮蔽") -- is implemented twice
 * today: in the compiler's walk (effect_analysis.cpp#placeCapturedUse, #placeCalleeCapture) and in
 * the runtime's walk (runtime/resources.cpp#FootprintWalk, which drops an access whose origin is
 * `Fresh`, and #call). One analysis is meant to replace both; until then a case that asks both
 * sides keeps the two from drifting apart unseen.
 *
 * Such a case needs one thing neither side publishes today. The runtime's answer is a fact about a
 * frozen graph (`runtime::footprintOf`, the walk over a frozen graph; its counterpart over a body
 * under construction is `Builder::footprintOf`, and both apply the one rule,
 * `core::sem::conservativeResources`), which does not exist while the bodies are built, and the
 * builder's answer for a body is not the signature its type carries: a measured set that names a
 * class the clause language has no word for (`anyOf`) is deliberately not written onto the type
 * (effect_analysis.cpp#settleInferredResources), and a body that wrote a clause keeps the clause
 * there rather than its measurement. So the effect analysis hands the settled reach of every body
 * it measured over here, keyed by the GraphId the frozen graph keeps, and the test-only pass
 * `test::resource_transition` reads it back beside the runtime's footprint of the same graph.
 *
 * TEST-ONLY: nothing in a run reads this table. It is deleted with the effect analysis's walk when
 * R3 lands, together with the pass that asks it.
 */

#pragma once

#include "camel/core/graph_id.h"
#include "camel/core/resource_semantics.h"

#include <cstdint>
#include <functional>

namespace camel::graph {
class Graph;
}

namespace camel::compile::gir {

namespace sem = camel::core::sem;

/// TEST-ONLY (see the file comment): what the builder's walk measured the body of `graph` to
/// reach. An earlier entry for the same id is replaced.
void publishMeasuredReach(camel::runtime::GraphId graph, const sem::ResourceSignature &reach);

/// TEST-ONLY: the reach published for `graph`, or nullptr when this compile measured no body with
/// that id (the graph is not a body the front end built, or another compile in this process built
/// it).
const sem::ResourceSignature *measuredReachOf(camel::runtime::GraphId graph);

/// TEST-ONLY: forget every published reach. A compile calls this before it measures, because a
/// GraphId belongs to one program (core/graph_id.h) and a later compile in the same process may
/// give the same id to another body.
void clearMeasuredReaches();

/// TEST-ONLY: the graphs `graph` reaches directly, reported through `add`; the builder's footprint
/// cache walks this relation to hash a graph's whole reachable closure.
using ClosureDependencies = std::function<void(
    const camel::graph::Graph &, const std::function<void(const camel::graph::Graph &)> &add)>;

/// TEST-ONLY: the revision the builder's footprint cache gives `graph` (see `resource_owner.cpp`).
/// Two graphs that reach each other get the same revision, and a change to either moves both.
std::uint64_t closureRevisionOf(
    const camel::graph::Graph &graph, const ClosureDependencies &dependencies,
    std::uint64_t generation);

} // namespace camel::compile::gir