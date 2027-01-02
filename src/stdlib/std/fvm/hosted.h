// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Running bytecode on behalf of another scheduler.
//
// FastVMSchedPass is a scheduler of its own: it compiles a whole program and runs it on one
// thread. A *host* (the parallel scheduler, src/stdlib/std/prl) evaluates graphs itself
// and wants only some of them run as bytecode, on any of its threads. This file is the whole
// interface it needs:
//
//   FastVMHostImage            the bytecode of the graphs the host chose, compiled once
//   FastVMSchedPass(ctx, {}, &image.codes())
//                              an interpreter over the image; one per host thread
//   acquireHostedFrame / callHosted (fastvm.h)
//                              one call of a compiled graph
//   FastVmSafepointScope       routes the interpreter's safepoints to the host while a hosted
//                              call runs on the thread
//
// Lifetime and sharing: the host owns the image and the interpreters and destroys the
// interpreters first. build() writes the image before any interpreter runs. When the run allows
// the interpreter to meet a graph created at run time, that graph is compiled and appended to the
// image under the image's append mutex; its codes never move (the image reserves capacity up
// front), its entry is published in the image's own table under a shared lock, and an interpreter
// looks it up there rather than in process-shared version state. Otherwise the image is read-only
// and the threads need no lock for it. A graph appended at run time was absent from this program's
// image (the linker skips a graph the image already holds for it), so no interpreter of the run is
// executing its old entry; another program's entry for the same version is a different entry and
// is not cleared. Everything else an interpreter has (frame pool, call stack, counters) belongs to
// its thread.

#pragma once

#include "camel/runtime/program_hold.h"
#include "fastvm.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class FastVMHostImage {
  public:
    FastVMHostImage() = default;
    FastVMHostImage(const FastVMHostImage &)            = delete;
    FastVMHostImage &operator=(const FastVMHostImage &) = delete;
    /// Releases the image's instruction origins in the context's debug map with the image: rows
    /// published for a graph's range live as long as the image that holds the range.
    ~FastVMHostImage();

    /// Compiles `graphs` with the strategy of std::fvm and links them. The list must be closed
    /// under direct calls: every graph a listed graph calls with FUNC or TAIL is listed. Called
    /// once, by one thread, before any interpreter over the image runs. Also registers the
    /// source origin of every pc in the context's debug map (fault positions), under a code image
    /// the image opens for itself: the rows are released when the image is destroyed, and graphs
    /// appended at run time by appendGraph() publish into the same image. With
    /// `allowRuntimeGraphs`, the image reserves space and lets an interpreter append a graph it
    /// meets for the first time at run time through appendGraph().
    void build(
        const ctx::context_ptr_t &context, const camel::runtime::Program &program,
        std::span<camel::runtime::GCGraph *const> graphs, bool allowRuntimeGraphs = false,
        bool emitWaits = false);

    /// The entry pc of every compiled graph, as of now. The map is owned by the image; a caller
    /// that runs while an interpreter may append must use entryOf() instead.
    const std::unordered_map<camel::runtime::GCGraph *, size_t> &entries() const {
        static const std::unordered_map<camel::runtime::GCGraph *, size_t> none;
        return programs_.empty() ? none : programs_.front()->entries;
    }
    /// The entry pc of `graph` in the image built for the program the image names, or nullopt when
    /// it is not in the image. Reads the current table under the image's shared lock.
    std::optional<size_t> entryOf(const camel::runtime::GCGraph *graph) const;
    /// The entry pc of `graph` for a particular program: a graph version held by more than one
    /// program has one entry per program, because a by-name callee in it is read in the table of
    /// the program that is running. nullopt when this program has no entry for the graph yet.
    std::optional<size_t>
    entryOf(const camel::runtime::GCGraph *graph, const camel::runtime::Program *program) const;
    /// Compiles `graph` and every graph reachable from it that this program has no entry for yet,
    /// appends their bytecode (which never moves existing codes), publishes their entries and loop
    /// places, and answers the entry of `graph`. Only valid after build(...,
    /// allowRuntimeGraphs=true). An entry made for another program does not answer for this one.
    /// Compile and capacity failures propagate.
    size_t appendGraph(
        const ctx::context_ptr_t &context, const camel::runtime::Program &program,
        camel::runtime::GCGraph *graph);
    /// Whether this image accepts graphs created at run time.
    bool appendAllowed() const { return appendAllowed_; }
    /// The program the image was built for; null before build.
    const camel::runtime::Program *program() const { return program_.get(); }
    /// What an interpreter is constructed over.
    bytecode_vec_t &codes() { return codes_; }
    /// The row sites of the image, by pc and flat (bytecode.h, RowSite). The image carries the
    /// sites of the graphs it holds; a pc outside its ranges answers none.
    const std::vector<PcRowSites> &pcRowSites() const { return pcRowSites_; }
    const std::vector<RowSite> &rowSites() const { return rowSites_; }
    /// How many bytecodes the image has published. `appendGraph` writes the vector while other
    /// threads read the ranges already in it, so readers take the count from here rather than
    /// from the vector's own end pointer.
    size_t codeCount() const { return codeCount_.load(std::memory_order_acquire); }
    /// The image as a reading sees it: where each graph's bytecode sits in `codes()`.
    std::span<const BytecodeIndex> graphs() const { return graphs_; }
    /// The loop places of `graph` for the bytecode range of this image that holds `pc`, or nullptr
    /// when `pc` is not in one of the graph's ranges here. A graph version's loops sit at different
    /// places in each program's bytecode, and a frame runs one program's range, so the caller names
    /// the pc it is running rather than a program some compile selected last.
    const std::vector<LoopPc> *loopPcsOfAtPc(const camel::runtime::GCGraph *graph, size_t pc) const;
    /// The loop places of `graph`'s entry for `program`, or nullptr.
    const std::vector<LoopPc> *
    loopPcsOf(const camel::runtime::GCGraph *graph, const camel::runtime::Program *program) const;
    /// Graphs appended to the image after build() whose version was made during the run, each
    /// version counted once. A graph that already existed when the image started its run is
    /// compiled on its first call and appended too, but it is not a graph the run made and is not
    /// counted; the reading is about run-time graph versions, not about appended bytecode.
    size_t appendedGraphs() const { return appendedGraphs_.load(std::memory_order_relaxed); }
    /// The compiler's node table of the graph whose bytecode holds `pc` in this image, for the
    /// program that entry belongs to; null when `pc` is not in a graph of this image. The
    /// interpreter records faults and skips the rest of a faulted node through these tables.
    const camel::runtime::FastVmCodeEntry *
    compileEntryAtPc(const camel::runtime::GCGraph *graph, size_t pc) const;

  private:
    // The debug map image the ranges of this code image publish their rows under. The id is
    // opened by build() and released with the image, before the rows could outlive the ranges
    // they name; a host image never reclaims a graph's bytecode range, so no range release is
    // needed and the whole set goes with the image.
    camel::source::code_image_id_t pcOriginsImage_ = camel::source::kInvalidCodeImageId;
    std::weak_ptr<camel::source::SourceContext> pcOriginsSource_;
    /// The program the image was built for, rooted for the image's whole life: the image's codes
    /// and entries are that program's, and nothing else keeps it for as long as the run holds
    /// the image.
    camel::runtime::ProgramHold program_;
    bool appendAllowed_ = false;
    // Whether the graphs in this image carry OPER's kArrivesLater flag. Only the single-threaded
    // parallel host asks for it; graphs appended at run time use the same answer as build().
    bool emitWaits_ = false;
    bytecode_vec_t codes_;
    // The image's row sites: by pc and flat. Appending only adds to them, and the capacity is
    // reserved before any interpreter runs so a reader's view stays where it is, as codes_.
    std::vector<PcRowSites> pcRowSites_;
    std::vector<RowSite> rowSites_;
    std::vector<BytecodeIndex> graphs_;
    /// One program the image has bytecode for: the entry of each graph version in this image and
    /// the loop places of that entry. A graph version can be held by several programs and each
    /// has its own bytecode, keyed by the program whose table its by-name callees are read in.
    /// The program is rooted through its record for as long as the record is, so the entries a
    /// record names outlive the image's own root of the program. The records are owned by pointer
    /// so a record's maps keep their addresses while another program's record is added.
    struct ProgramBytecode {
        camel::runtime::ProgramHold program;
        std::unordered_map<camel::runtime::GCGraph *, size_t> entries;
        std::unordered_map<camel::runtime::GCGraph *, std::vector<LoopPc>> loopPcs;
    };
    /// Every program's entries, including the ones appended for a function value's program: the
    /// program build() was given first, then each program a recorded append named.
    std::vector<std::unique_ptr<ProgramBytecode>> programs_;
    /// The record of the program named, or null when this image holds no bytecode for it.
    /// Caller holds `tableMutex_`.
    const ProgramBytecode *bytecodeOf(const camel::runtime::Program *program) const {
        for (const auto &record : programs_) {
            if (record->program.get() == program) {
                return record.get();
            }
        }
        return nullptr;
    }
    mutable std::shared_mutex tableMutex_;
    std::mutex appendMutex_;
    /// The latest graph revision when the run started (build() finished): every version made
    /// before the run is at or below it, and a version made during the run is above it. Set by
    /// build() before any interpreter over the image runs; read under appendMutex_.
    uint64_t runBaselineRevision_ = 0;
    /// Revisions of the run-time graph versions appendGraph() has counted, so one version
    /// appended for several programs is counted once. Guarded by appendMutex_.
    std::unordered_set<uint64_t> appendedRuntimeRevisions_;
    std::atomic<size_t> appendedGraphs_{0};
    /// Number of codes_ published for readers; updated only under appendMutex_ after an insert.
    std::atomic<size_t> codeCount_{0};
    /// Which program's bytecode a pc is: the bytecode range of `graph` that holds `pc`, and the
    /// program whose entry for the graph that range is. The ranges are laid out in the order the
    /// compiler wrote them, each starting where the previous one ends, so the range is found by
    /// its start, and the start names the program. Caller holds `tableMutex_`.
    struct PcProgram {
        size_t start = 0;
        // program-holder-exempt: borrow-or-foreign-type -- a transient view of the image's
        // program entries; the image and its run hold the program.
        const camel::runtime::Program *program = nullptr;
    };
    std::optional<PcProgram> programAtPc(const camel::runtime::GCGraph *graph, size_t pc) const;
};

/// Installs `hook` as the calling thread's safepoint hook for its lifetime and puts back what
/// was installed before (hosted calls may nest on a thread).
class FastVmSafepointScope {
  public:
    explicit FastVmSafepointScope(FastVmSafepointHook hook) : saved_(fastVmSafepointHook()) {
        fastVmSafepointHook() = hook;
    }
    ~FastVmSafepointScope() { fastVmSafepointHook() = saved_; }
    FastVmSafepointScope(const FastVmSafepointScope &)            = delete;
    FastVmSafepointScope &operator=(const FastVmSafepointScope &) = delete;

  private:
    FastVmSafepointHook saved_;
};
