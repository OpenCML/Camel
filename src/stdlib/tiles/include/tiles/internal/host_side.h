// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Values a device scope keeps on the host: the ones that decide its plan, its shapes or its
// control, and the computations on scalar values that only a host effect reads.

#pragma once

#include "camel/runtime/graph.h"

#include <functional>
#include <memory>

namespace camel::runtime {
struct ResourceOwner;
}

namespace camel::tiles {

/// Where a value comes from, for the host side of a device scope. `Constant` is a value the graph
/// embeds; `Host` is a value computed from constants, facts about the invocation (a shape or a
/// length query, a static index into one, an extent), results of host effects, and other host
/// values, through pure operations on them. A value that reads program payload is `Unknown`:
/// computing it on the host would be the silent fallback a scope may not make.
enum class ValueSource : int { Unknown = 0, Constant = 1, Host = 2 };

/// The source of every value of every graph the program holds, and which of them may stay on the
/// host. One object answers both because both are the same walk over the program's calls,
/// closures, loops and repetitions.
class HostValues {
  public:
    HostValues(const runtime::ResourceOwner &graphs, const runtime::GCGraph &root);
    ~HostValues();
    HostValues(HostValues &&) noexcept;
    HostValues &operator=(HostValues &&) noexcept;
    HostValues(const HostValues &)            = delete;
    HostValues &operator=(const HostValues &) = delete;

    ValueSource source(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) const;

    /// Ask which nodes the device runs, and which nodes a device scope covers. Called once the
    /// analysis of every graph is known, because a use by a device segment is what keeps a host
    /// value from staying on the host. A host effect outside every device scope is the host
    /// reading a value the scope produced, not an observation the scope may make itself: the value
    /// it reads is not one the host may compute for the scope.
    void classify(
        const std::function<bool(const runtime::GCGraph &, runtime::gc_node_ref_t)> &device,
        const std::function<bool(const runtime::GCGraph &, runtime::gc_node_ref_t)> &inScope);

    /// Whether `node` is a computation that may stay on the host: its value is host-proven and
    /// every use of it stays on the host side (a plan or shape position, a guard, a loop's
    /// delivered-sequence bookkeeping, a host effect on a scalar, string or tuple, or another
    /// computation that stays), or it computes on scalar, string or tuple values whose only
    /// readers are host effects. Only a node that would otherwise be refused is asked; a node the
    /// device runs keeps its place in the segment.
    bool staysHost(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) const;

    struct Data;

  private:
    std::unique_ptr<Data> data_;
};

} // namespace camel::tiles
