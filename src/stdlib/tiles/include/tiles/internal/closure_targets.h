// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Resolve closure calls and record the call sites and escapes of each target.

#pragma once

#include "camel/runtime/graph.h"

#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::runtime {
struct ResourceOwner;
}

namespace camel::tiles {

struct ClosureCallSite {
    const runtime::GCGraph *graph;
    runtime::gc_node_ref_t call;
};

enum class ClosureTargetScope { RuntimeCalls, GraphDependencies };

class ClosureTargets {
  public:
    ClosureTargets(
        const runtime::ResourceOwner &graphs, const runtime::GCGraph &root,
        ClosureTargetScope scope = ClosureTargetScope::RuntimeCalls);

    const runtime::GCGraph *at(const runtime::GCGraph &graph, runtime::gc_node_ref_t call) const;
    /// Whether the flow proved what this call reaches: a finite set of function graphs with no
    /// member it could not name. An empty answer and an answer holding the unnamed value the
    /// analysis keeps for a parameter or an unresolved read are both *not* proof, and "not proven"
    /// is never read as "proven to be the device": it is what the placement refusal is made of.
    /// A call can be proven and still have no single target -- a value that may be either of two
    /// closures -- and that is a call the run resolves, not one the pass has to refuse.
    bool proven(const runtime::GCGraph &graph, runtime::gc_node_ref_t call) const;
    std::span<const ClosureCallSite> callers(const runtime::GCGraph &target) const;
    // A closed function value has no callers and cannot reach any external observer,
    // including from a retained dependency. Only whole-dependency analysis proves this.
    bool uninvoked(const runtime::GCGraph &target) const;

    bool escapes(const runtime::GCGraph &target) const;

  private:
    std::unordered_map<const runtime::GCGraph *, std::vector<const runtime::GCGraph *>> targets_;
    std::unordered_map<const runtime::GCGraph *, std::vector<bool>> proven_;
    std::unordered_map<const runtime::GCGraph *, std::vector<ClosureCallSite>> callers_;
    std::unordered_set<const runtime::GCGraph *> escaping_, uninvoked_;
    bool complete_ = false;
};

} // namespace camel::tiles
