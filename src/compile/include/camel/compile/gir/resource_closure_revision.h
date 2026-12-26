// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: the revision the builder's footprint cache gives the reachable closure of a body.
 * `test::resource_closure_revision` asks it while it changes a callee's body and reads the cache
 * follow the change. Nothing in a run reads this; the builder itself uses the same revision
 * internally (`resource_owner.cpp#closureRevisionOfGraphs`) for its footprint cache.
 */

#pragma once

#include "camel/core/graph_id.h"

#include <cstdint>
#include <functional>

namespace camel::graph {
class Graph;
}

namespace camel::compile::gir {

/// The graphs `graph` reaches directly, reported through `add`; the builder's footprint cache
/// walks this relation to hash a graph's whole reachable closure.
using ClosureDependencies = std::function<void(
    const camel::graph::Graph &, const std::function<void(const camel::graph::Graph &)> &add)>;

/// TEST-ONLY: the revision the builder's footprint cache gives `graph` (see `resource_owner.cpp`).
/// Two graphs that reach each other get the same revision, and a change to either moves both.
std::uint64_t closureRevisionOf(
    const camel::graph::Graph &graph, const ClosureDependencies &dependencies,
    std::uint64_t generation);

} // namespace camel::compile::gir
