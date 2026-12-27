// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/base.h"

#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace camel::core::type {
class Type;
}

namespace camel::runtime {

class EnvTable;
class FreedGraphWatch;
class GCGraph;
class GCGraphManager;
class Program;

/// The closure programs of one graph version: one program per environment table, determined by
/// the pair (graph version, table). A program is built on the first ask for its pair and traced
/// by the graph version, so it lives and dies with the version; the cache that keeps the entry
/// belongs to the context and is told when the version ends (`ClosureProgramCache`).
class ClosurePrograms {
  public:
    explicit ClosurePrograms(std::recursive_mutex *mutex) : mutex_(mutex) {}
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

    std::recursive_mutex *mutex_;
    std::vector<Entry> entries_;
};

/// The context's closure programs, by graph version and environment table. The context keeps the
/// entries and their lock: a graph version is identified by its address, so the cache holds a
/// watch over the graphs the context frees and drops their entries before a new graph can be
/// placed at the same address. The cache owns no program: the graph version traces the programs
/// it keeps, and the collector frees one the version no longer reaches.
class ClosureProgramCache {
  public:
    explicit ClosureProgramCache(GCGraphManager &manager);
    ~ClosureProgramCache();
    ClosureProgramCache(const ClosureProgramCache &)            = delete;
    ClosureProgramCache &operator=(const ClosureProgramCache &) = delete;

    /// The closure program of the pair, or nullptr when it has none yet.
    Program *find(const GCGraph *graph, const EnvTable *table);
    /// Attaches `program` as the closure program of the pair. The caller has already ensured the
    /// pair has none.
    void add(const GCGraph *graph, const EnvTable *table, Program *program);
    /// Serializes the first build of a closure program for a pair across the context.
    std::mutex &fillMutex() { return fillMutex_; }

  private:
    void forgetFreedLocked();
    ClosurePrograms *bucketLocked(const GCGraph *graph, bool create);

    std::recursive_mutex mutex_;
    std::mutex fillMutex_;
    std::unordered_map<const GCGraph *, std::unique_ptr<ClosurePrograms>> graphs_;
    std::unique_ptr<FreedGraphWatch> watch_;
};

} // namespace camel::runtime
