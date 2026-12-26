// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: the revision this helper gives the reachable closure of a body.
 * `test::resource_closure_revision` asks it while it changes a callee's body and reads its own
 * cache follow the change. Nothing in a run reads this: no cache in a run is keyed by it.
 */

#pragma once

#include "camel/core/graph_id.h"

#include <cstdint>
#include <functional>

namespace camel::graph {
class Graph;
}

namespace camel::compile::gir {

/// The graphs `graph` reaches directly, reported through `add`; the hash walks this relation to
/// cover a graph's whole reachable closure.
using ClosureDependencies = std::function<void(
    const camel::graph::Graph &, const std::function<void(const camel::graph::Graph &)> &add)>;

/// TEST-ONLY: the revision the reachable closure of `graph` is hashed to.
/// Two graphs that reach each other get the same revision, and a change to either moves both.
std::uint64_t closureRevisionOf(
    const camel::graph::Graph &graph, const ClosureDependencies &dependencies,
    std::uint64_t generation);

} // namespace camel::compile::gir
