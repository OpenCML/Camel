// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/base.h"

#include <mutex>
#include <vector>

namespace camel::core::type {
class Type;
}

namespace camel::runtime {

class EnvTable;
class GCGraph;
class Program;

/// The closure programs of one graph version: one program per environment table, determined by
/// the pair (graph version, table). A program is built on the first ask for its pair and kept by
/// the graph version itself, so it lives and dies with the version; the graph traces it and its
/// tables (`GCGraph::updateRefs`), and no holder or run keeps a list of its own.
class ClosurePrograms {
  public:
    ClosurePrograms()                                   = default;
    ClosurePrograms(const ClosurePrograms &)            = delete;
    ClosurePrograms &operator=(const ClosurePrograms &) = delete;

    /// The closure program of `table`, or nullptr when the pair has none yet.
    Program *find(const EnvTable *table) const;
    /// Attaches `program` as the closure program of `table`. The caller has already ensured the
    /// pair has none.
    void add(const EnvTable *table, Program *program);
    /// Traces every closure program and the table its pair names, as a graph version's own
    /// references. Called from `GCGraph::updateRefs` while the graph is marked or relocated.
    void trace(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type, const GCGraph &graph);

  private:
    struct Entry {
        const EnvTable *table = nullptr;
        Program *program      = nullptr;
    };

    mutable std::mutex mutex_;
    std::vector<Entry> entries_;
};

} // namespace camel::runtime
