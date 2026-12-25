// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What the bytecode engine records about the code it made for one graph version.
 *
 * The plan of a version is a fact: one immutable value, computed once and kept by the store
 * (camel/runtime/exec_plan.h). What FastVM writes while it runs is not part of that value -- where
 * its bytecode starts, how long it is, the JIT entry it made, the flags it set, how often an
 * indirect call left it, the bytecode range the version holds in the interpreter's code space, and
 * the pc table the --gc-check anchor reads. Those are the engine's own state about a version, so
 * they live here, in an object keyed by the plan: the plan is what a version is, and the store
 * frees it when the graph goes.
 *
 * One table for the process, one mutex, and an entry that keeps a weak reference to its plan. The
 * address of a plan the store freed can be handed to the next plan, so an entry found under that
 * address but holding another plan is dropped rather than answered. An entry whose plan is gone is
 * dropped when a version next asks for its own, which is also when the bytecode range the version
 * held goes back to the code space (CodeLease::onRelease).
 */

#pragma once

#include "camel/runtime/exec_plan.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace camel::runtime {

class Program;
class EnvTableSet;

/// The bytecode, JIT entry and anchor tables made for one graph version under one program's
/// environment table. A version can be held by an old and a new program with different bindings,
/// and its function values can name either; each program's entry is kept beside the other so a
/// call through one does not take away the machine code made for the other.
struct FastVmCodeEntry {
    /// Where this entry's bytecode starts and how long it is, each stored plus one (0 is "not
    /// compiled"), the JIT entry and the flags. `jitEntry` and `flags` are written while another
    /// thread of the process may be reading them (a compile publishes them; a run looks them up),
    /// so every access to those two words goes through a `std::atomic_ref`: the flags (the shape
    /// of the code among them) are published first and the entry second, both with release, and a
    /// reader loads the entry with acquire before it reads the flags.
    uintptr_t entryPc     = 0;
    uintptr_t graphLength = 0;
    uintptr_t jitEntry    = 0;
    uintptr_t flags       = 0;
    /// The environment-table generation the bytecode (and the JIT entry made from it) was
    /// compiled under. A by-name call's target is a table binding a commit may replace; when the
    /// process generation moves, an entry from the earlier generation is rebuilt from the new plan
    /// rather than reused, and its old JIT entry is dropped.
    std::uint64_t planEpoch = 0;
    /// The program whose table the bytecode was compiled under.
    const Program *program = nullptr;
    /// The table set of that program the code resolved its names in. A program can install a new
    /// table without changing identity, so the table is part of what the entry was made for.
    const EnvTableSet *tables = nullptr;
    /// Keeps the bytecode range of this entry in the interpreter's code space, and gives it back
    /// when the entry goes.
    std::shared_ptr<void> codeLease;

    /// The anchor's side table, kept for the reason the fields above are: the compiler knows what
    /// the run needs later, and the run reads it while it runs. The anchor's pc form -- a back end
    /// that runs bytecode holds a pc where the node form holds a node -- asks which node an
    /// instruction belongs to at the moment a counted box is made, which is after the compile that
    /// knew the answer is over.
    ///
    /// Empty unless `--gc-check` asked for the counted blocks: a compile that is not asked fills
    /// nothing, allocates nothing for it, and every reader of it finds an empty table.
    ///
    /// `nodeAtPc` is keyed by the graph's own pc numbering as the compiler emitted it, and the
    /// optimizer moves those keys with the instructions, in the same call that moves the origin
    /// table (`BytecodeOptimizer::optimize`), so a pc an interpreter holds in hand finds the row of
    /// the instruction it is pointing at and never the row of one that was there before the move.
    /// `countedEntryPc` is where that numbering starts in the image the run executes, so an image
    /// pc can be brought back to a key of `nodeAtPc`.
    std::unordered_map<size_t, gc_node_ref_t> nodeAtPc;
    size_t countedEntryPc = 0;
    /// The node an instruction belongs to, by the graph's own local pc. A fault is recorded at the
    /// node the faulting instruction belongs to, and the instructions of a node that does not run
    /// because a value it reads has no value are skipped up to the end of that node's run. Every
    /// node-emitted instruction has a row; the control instructions that are not a node's own work
    /// (arm and loop jumps, RETN) have none. The optimizer moves the keys with the instructions,
    /// in the call that moves the origin table, so the table and the image never disagree.
    std::unordered_map<size_t, gc_node_ref_t> faultNodeAtPc;
    /// Set only after the compiler has filled the fields above and the bytecode range has been
    /// published. A reader that finds an entry through the version state before this is set must
    /// not read the compiler's fields: the compiler writes them on the thread that made the entry.
    std::atomic<bool> ready{false};
};

/// One program's entry in the version state's list. Entries are made on the compile path and
/// read by every thread of a `std::prl` run while more graphs may still be appended, so the list
/// is linked through nodes whose addresses never change: a reader walks it without a lock, and
/// an entry is fully constructed before the node is published.
struct FastVmCodeEntryNode {
    FastVmCodeEntry entry;
    std::atomic<FastVmCodeEntryNode *> next{nullptr};
    /// Retired entries belong to an image that has been replaced; the node stays so a reader that
    /// already holds its address still reads valid storage.
    std::atomic<bool> retired{false};
};

/// What the bytecode engine records about one graph version. Only this engine reads and writes it.
struct FastVmVersionState {
    /// Every program's code for this version, and the one the last entry lookup selected.
    std::atomic<FastVmCodeEntryNode *> head_{nullptr};
    std::atomic<FastVmCodeEntry *> active_{nullptr};
    /// Serializes creating or retiring an entry. Readers only walk the immutable links and the
    /// per-node retirement flag, so a run's hot path takes no lock here.
    mutable std::mutex entriesMutex_;
    /// Calls that left this version through a function value, counted for the tier rule. Several
    /// threads run one version (handed-over bytecode on `std::prl`), so the count is an atomic and
    /// every counter takes it with a relaxed add: a count that runs a little high or low is read
    /// by the tier decision alone, never by the run.
    std::atomic<uintptr_t> indirectCallCount{0};

    FastVmVersionState()                                      = default;
    FastVmVersionState(const FastVmVersionState &)            = delete;
    FastVmVersionState &operator=(const FastVmVersionState &) = delete;
    ~FastVmVersionState() {
        FastVmCodeEntryNode *node = head_.load(std::memory_order_relaxed);
        while (node != nullptr) {
            FastVmCodeEntryNode *next = node->next.load(std::memory_order_relaxed);
            delete node;
            node = next;
        }
    }

    /// Whether any entry is current. Callers that need the active entry test this first.
    bool hasEntries() const { return active_.load(std::memory_order_acquire) != nullptr; }

    /// Visits every current entry without holding a lock. Entries retired by a new image are
    /// skipped.
    template <class Fn> void forEachEntry(Fn &&fn) const {
        for (FastVmCodeEntryNode *node = head_.load(std::memory_order_acquire); node != nullptr;
             node                      = node->next.load(std::memory_order_acquire)) {
            if (!node->retired.load(std::memory_order_acquire)) {
                fn(node->entry);
            }
        }
    }

    /// The entry compiled for this program and table, or null when this program has not compiled
    /// the version yet. The entry is keyed by the program's table and not by the process-wide
    /// generation: another program installing a table moves the generation, and that must not
    /// rebuild this program's bytecode and move its entry pc under call sites already using it.
    /// The generation is what a compile checks before it keeps JIT code for the new table.
    FastVmCodeEntry *findEntry(const Program *program, const EnvTableSet *tables) {
        FastVmCodeEntry *found = nullptr;
        forEachEntry([&](FastVmCodeEntry &entry) {
            if (found == nullptr && entry.program == program && entry.tables == tables) {
                found = &entry;
            }
        });
        return found;
    }
    /// The entry a compile of this version for this program and table writes into, made when this
    /// program has none yet. An entry from an earlier generation keeps its generation until the
    /// compiler invalidates it, so the invalidation sees the old JIT entry it has to drop.
    FastVmCodeEntry &
    ensureEntryForCompile(const Program *program, const EnvTableSet *tables, std::uint64_t epoch) {
        std::lock_guard lock(entriesMutex_);
        if (FastVmCodeEntry *found = findEntry(program, tables)) {
            active_.store(found, std::memory_order_release);
            return *found;
        }
        auto *node            = new FastVmCodeEntryNode();
        node->entry.program   = program;
        node->entry.tables    = tables;
        node->entry.planEpoch = epoch;
        node->next.store(head_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        head_.store(node, std::memory_order_release);
        active_.store(&node->entry, std::memory_order_release);
        return node->entry;
    }
    /// Retires entries made for another program or table, dropping their JIT code through
    /// `dropCode`. The entries' nodes remain allocated for readers that already hold an address.
    template <class DropCode>
    void
    retireEntriesExcept(const Program *program, const EnvTableSet *tables, DropCode &&dropCode) {
        std::lock_guard lock(entriesMutex_);
        FastVmCodeEntry *live = nullptr;
        for (FastVmCodeEntryNode *node = head_.load(std::memory_order_acquire); node != nullptr;
             node                      = node->next.load(std::memory_order_acquire)) {
            if (node->retired.load(std::memory_order_acquire)) {
                continue;
            }
            if (node->entry.program == program && node->entry.tables == tables) {
                if (live == nullptr) {
                    live = &node->entry;
                }
                continue;
            }
            node->retired.store(true, std::memory_order_release);
            node->entry.ready.store(false, std::memory_order_release);
            dropCode(node->entry);
            node->entry.codeLease.reset();
        }
        active_.store(live, std::memory_order_release);
    }
    void selectEntry(FastVmCodeEntry &entry) { active_.store(&entry, std::memory_order_release); }
    FastVmCodeEntry &active() { return *active_.load(std::memory_order_acquire); }
    const FastVmCodeEntry &active() const { return *active_.load(std::memory_order_acquire); }
    /// The entry whose bytecode range holds `pc`, or null when `pc` is outside every image this
    /// version has.
    FastVmCodeEntry *entryAtPc(size_t pc) {
        for (FastVmCodeEntryNode *node = head_.load(std::memory_order_acquire); node != nullptr;
             node                      = node->next.load(std::memory_order_acquire)) {
            if (node->retired.load(std::memory_order_acquire)) {
                continue;
            }
            FastVmCodeEntry &entry = node->entry;
            if (!entry.ready.load(std::memory_order_acquire)) {
                continue;
            }
            if (entry.entryPc == 0) {
                continue;
            }
            const size_t start = static_cast<size_t>(entry.entryPc - 1);
            const size_t size =
                entry.graphLength == 0 ? 0 : static_cast<size_t>(entry.graphLength - 1);
            if (pc >= start && pc < start + size) {
                return &entry;
            }
        }
        return nullptr;
    }
    const FastVmCodeEntry *entryAtPc(size_t pc) const {
        return const_cast<FastVmVersionState *>(this)->entryAtPc(pc);
    }
};

/// Publishes one compiled bytecode range into the entry `program` has for its tables in `state`.
/// The range becomes the entry's and the old machine code and code lease are dropped through
/// `dropCode` when the generation differs, or when `dropForSameEpoch` asks (the range replaces an
/// image the entry's code named). The caller adds its own lease and cache cleanup around this.
template <class DropCode>
FastVmCodeEntry &fastVmPublishBytecodeRange(
    FastVmVersionState &state, const Program &program, const EnvTableSet *tables,
    std::uint64_t epoch, size_t offset, size_t length, bool dropForSameEpoch, DropCode &&dropCode) {
    FastVmCodeEntry &entry = state.ensureEntryForCompile(&program, tables, epoch);
    state.selectEntry(entry);
    if (dropForSameEpoch || entry.planEpoch != epoch) {
        dropCode(entry);
        entry.planEpoch = epoch;
        entry.program   = &program;
        entry.tables    = tables;
    }
    entry.entryPc     = static_cast<uintptr_t>(offset) + 1;
    entry.graphLength = static_cast<uintptr_t>(length) + 1;
    entry.ready.store(true, std::memory_order_release);
    return entry;
}

/// The state of `graph`'s version: made on the first ask and kept while the version lives.
FastVmVersionState &fastVmStateOf(const GCGraph &graph);

/// The one lock a JIT compile of the process holds, for the whole compile: the backend's code
/// pages and page table, the version's entry, and the entry words a compile writes on the bytecode
/// are placed under it, so two threads that meet the same graph compile it once and code placed by
/// one is seen whole by the other (`fastvm.cpp#compileAndCacheGraph`). It is held for a compile
/// and released before the code runs: a run never takes it.
std::mutex &jitCompileMutex();

/// The entry a compile of `graph` for `program` writes its anchor tables into. The compiler does
/// not know whether the entry already exists (a first compile makes it), so this is where it is
/// made.
FastVmCodeEntry &
fastVmCompileEntryOf(const GCGraph &graph, const Program &program, const EnvTableSet *tables);

} // namespace camel::runtime