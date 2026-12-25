// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program graph face of a ResourceOwner: forwarding to the owner's graph callbacks and the
 * reachability walk over them. It resolves and enumerates graphs only; the resource and effect
 * computations stay in resources.cpp and core_facts.cpp.
 */

#include "camel/runtime/resources.h"

#include <deque>
#include <unordered_set>

namespace camel::runtime {

const GCGraph *ownerRoot(const ResourceOwner &owner) { return owner.root ? owner.root() : nullptr; }

std::vector<const GCGraph *> ownerGraphs(const ResourceOwner &owner) {
    return owner.graphs ? owner.graphs() : std::vector<const GCGraph *>{};
}

const GCGraph *ownerGraphById(const ResourceOwner &owner, GraphId id) {
    return owner.graph ? owner.graph(id) : nullptr;
}

bool ownerHolds(const ResourceOwner &owner, const GCGraph &graph) {
    return owner.holds && owner.holds(graph);
}

std::vector<const GCGraph *> ownerReferences(const ResourceOwner &owner, const GCGraph &graph) {
    return owner.references ? owner.references(graph) : std::vector<const GCGraph *>{};
}

std::vector<const GCGraph *> ownerReachableGraphs(const ResourceOwner &owner, const GCGraph *root) {
    std::vector<const GCGraph *> graphs;
    if (root == nullptr)
        return graphs;
    std::deque<const GCGraph *> worklist{root};
    std::unordered_set<const GCGraph *> seen;
    while (!worklist.empty()) {
        const GCGraph *graph = worklist.front();
        worklist.pop_front();
        if (graph == nullptr || !seen.insert(graph).second)
            continue;
        graphs.push_back(graph);
        for (const GCGraph *next : ownerReferences(owner, *graph)) {
            if (next != nullptr && !seen.contains(next))
                worklist.push_back(next);
        }
    }
    return graphs;
}

} // namespace camel::runtime
