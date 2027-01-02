// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/base.h"

#include <atomic>
#include <cstdint>
#include <functional>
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

/// The closure programs one graph version keeps alive: the programs it was asked about and the
/// ones it found already built for a pair it asked about. The version holds only the program
/// objects (the pair they answer for is a number, not a table in another program), and the cache
/// that owns the entries drops the pairs this version was the first to ask for when the version
/// ends (`ClosureProgramCache`).
///
/// The version's looks are served by a record it publishes: a read-only table from environment
/// number to program, built once and replaced whole -- never edited -- when the version anchors
/// another program or a collection moves the programs it keeps. A reader loads the record the
/// version currently names and looks its environment up without the cache's lock and without a
/// hash; only a pair the record does not name takes the lock.
class ClosurePrograms {
  public:
    /// One program this graph version keeps: the pair it answers for -- the graph version's
    /// revision and the environment's number -- and whether this version created the pair.
    struct Anchor {
        std::uint64_t revision = 0;
        std::uint64_t envId    = 0;
        Program *program       = nullptr;
        bool owner             = false;
    };

    explicit ClosurePrograms(std::recursive_mutex *mutex) : mutex_(mutex) {}
    ClosurePrograms(const ClosurePrograms &)            = delete;
    ClosurePrograms &operator=(const ClosurePrograms &) = delete;

    /// The program of `envId` in the record this version publishes, or nullptr when the record
    /// names none for the environment. A hit reads no lock. The record loaded is the whole read: a
    /// relocation that publishes a new record between the two reads of the generation makes the
    /// reader load again, so the program it returns is the one the record of a whole generation
    /// names.
    Program *programFor(std::uint64_t envId) const;
    /// Keeps `program` as the program of the pair and publishes a record naming it. A pair is
    /// anchored once; the first anchor that created the program is its owner. A second program for
    /// a pair the version already keeps is an internal error: the version would have to take one
    /// of the two, and which one is not the caller's to choose.
    void addAnchor(std::uint64_t revision, std::uint64_t envId, Program *program, bool owner);
    /// Visits every anchor, in the order the version asked for them.
    void eachAnchor(const std::function<void(const Anchor &)> &visit) const;
    /// Traces every closure program this graph version keeps, as a graph version's own
    /// references. Called from `GCGraph::updateRefs` while the graph is marked or relocated. The
    /// pair is numbers, so the program is the one reference to trace; a relocation that moved one
    /// publishes the version's record again, with the moved programs.
    void trace(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type, const GCGraph &graph);

  private:
    /// One environment number's program in a published record.
    struct Entry {
        std::uint64_t envId = 0;
        Program *program    = nullptr;
    };
    /// One publication of the version's environment-number-to-program table: sorted by the
    /// environment number, immutable after the record is stored. Records already published stay in
    /// `records_` until the version ends, so a reader that loaded one before a later publication
    /// never reads a freed record.
    struct Record {
        std::vector<Entry> entries;
    };

    /// Publishes a record naming the programs of `anchors_` (the smallest environment number
    /// first). Caller holds `*mutex_`.
    void publishLocked();

    std::recursive_mutex *mutex_;
    std::vector<Anchor> anchors_;
    std::vector<std::unique_ptr<Record>> records_;
    std::atomic<const Record *> record_{nullptr};
    /// Counts the publications of `record_`: a reader reads it on both sides of the record load to
    /// see that no later record was published (and no relocation fell) inside its read.
    std::atomic<std::uint64_t> generation_{0};
};

/// The context's closure programs, by the pair (graph revision, environment number): a closure
/// program is determined by the graph version's content and the environment a function value
/// carries, not by the table object, which every program builds for itself. The cache owns no
/// program: the graph version that created the pair traces the program, so it lives and dies with
/// the version; the context keeps the entries and their lock, and drops a version's pairs when the
/// graph version ends (`FreedGraphWatch`). The graph revision names the content, so two graph
/// objects of one content share the pair; an environment number is process-wide and never reused,
/// so pairs stay distinct across freed and rebuilt tables.
///
/// A version's repeated asks for a pair it already keeps are answered by the version's published
/// record (`ClosurePrograms::programFor`): no lock and no hash. The cache's lock and tables are the
/// slow path for a pair the version has not kept yet, and the one place the freed versions are
/// dropped, so `forgetFreedLocked` runs no later than the next ask a version's record does not
/// answer.
class ClosureProgramCache {
  public:
    explicit ClosureProgramCache(GCGraphManager &manager);
    ~ClosureProgramCache();
    ClosureProgramCache(const ClosureProgramCache &)            = delete;
    ClosureProgramCache &operator=(const ClosureProgramCache &) = delete;

    /// The closure program of `graph`'s revision in the environment numbered `envId`, or nullptr
    /// when the pair has none yet. A version whose published record names the program reads the
    /// record alone; one that finds it in the cache's table anchors it so that it keeps the program
    /// alive too (the version that created the pair already does).
    Program *find(const GCGraph *graph, std::uint64_t envId);
    /// Attaches `program` as the closure program of the pair, with `graph` as its owner. The caller
    /// has already ensured the pair has none.
    void add(const GCGraph *graph, std::uint64_t envId, Program *program);
    /// Serializes the first build of a closure program for a pair across the context.
    std::mutex &fillMutex() { return fillMutex_; }

  private:
    struct PairKey {
        std::uint64_t revision = 0;
        std::uint64_t envId    = 0;
        bool operator==(const PairKey &other) const {
            return revision == other.revision && envId == other.envId;
        }
    };
    struct PairHash {
        std::size_t operator()(const PairKey &key) const noexcept {
            return std::hash<std::uint64_t>{}(
                key.revision * 0x9e3779b97f4a7c15ULL ^ (key.envId << 1 | key.envId >> 63));
        }
    };

    void forgetFreedLocked();
    ClosurePrograms *bucketLocked(const GCGraph *graph, bool create);

    std::recursive_mutex mutex_;
    std::mutex fillMutex_;
    /// The program of each pair, and the pairs a graph version was the first to ask for. Only the
    /// versions' anchors keep a program alive; dropping a version's owned pairs follows its own
    /// anchors.
    std::unordered_map<PairKey, Program *, PairHash> programs_;
    std::unordered_map<const GCGraph *, std::unique_ptr<ClosurePrograms>> graphs_;
    std::unique_ptr<FreedGraphWatch> watch_;
};

} // namespace camel::runtime
