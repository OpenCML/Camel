// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <optional>
#include <string_view>
#include "mm/alloc/bump_ptr.h"
#include "mm/alloc/free_list.h"
#include "mm/alloc/growable.h"
#include "mm/foreign_handle.h"
#include "mm/gen.h"
#include "mm/root_handle.h"

#include <iosfwd>

namespace camel::core::mm {

// Limits of the growable spaces: the default total and the environment variable that
// overrides it, in megabytes. A function takes about 1 to 2 KB of the graph space, 0.6 to 2 KB
// of the permanent space and, when its graph owns a constant, about 1.2 KB of the meta space,
// so the defaults hold programs of more than a hundred thousand functions. They are kept this
// low because a limit is also what stops a pass that never stops growing the program (an
// unrolling that does not end): the time to reach it grows faster than the limit.
constexpr size_t kDefaultGraphSpaceLimitBytes = 256 * MB;
constexpr size_t kDefaultPermSpaceLimitBytes  = 256 * MB;
constexpr size_t kDefaultMetaSpaceLimitBytes  = 256 * MB;

GenerationalAllocatorWithGC &autoSpace();
/// Whether `autoSpace()` has been created. A process that never made a value has no finalizable
/// list to walk at exit and does not construct the heap just to find it empty.
bool autoSpaceExists();

/// How the collected heap reclaims values. `MarkSweep` is the V1 collector the V2 values live on:
/// it traces values and frees what the roots no longer reach. `Count` is the lifetime the value
/// representation is moving to: the counts alone decide when a value dies, and tracing/sweeping of
/// values is off. The graph space is collected in both. There is no generational mode to select.
enum class CollectorMode { MarkSweep, Count };

/// Reads the word `--gc kind=` takes: `mark-sweep` or `count`. Every other word, including the
/// removed `generational`, is refused.
std::optional<CollectorMode> parseCollectorMode(std::string_view word);

/// Selects the collector mode for this process. Like the sizing, it must be called before the auto
/// space is first used; it returns false when that has already happened.
bool selectCollectorMode(CollectorMode mode);
CollectorMode collectorMode();

GrowableFreeListAllocator &metaSpace();
GrowableFreeListAllocator &graphSpace();
GrowableBumpAllocator &permSpace();

/// The data block space (core/mm/block.h). A size-classed space of 64-KiB pages, like the meta
/// space never moving: a data pointer handed to a kernel, DLPack or Python stays valid until the
/// last reference drops. Its limit is `--spaces block_mb=<megabytes>` (default 2048 MB), chosen
/// before the space exists; like the other space limits it only catches a runaway allocation, and
/// a program that builds several large models in one process legitimately needs it higher.
constexpr size_t kDefaultBlockSpaceLimitBytes = 2048 * MB;
BlockSpace &blockSpace();

/// What the count collector's value space has done (pages held -- what the heap limit counts --
/// segments mapped, locks taken, blocks handed out). Meaningful only under `--gc kind=count`; the
/// space holds nothing under mark-sweep, where the elder free list and the large-object space do.
GradedReadings countValueSpaceReadings();
/// What the data block space has done: the graded part's readings.
GradedReadings blockSpaceReadings();
/// Run exit: drains the caches and gives the empty pages and the pooled segments back to the OS,
/// drops the large-object caches, and reports what a space still holds. Called once by the CLI's
/// exit path after the values are finalized and the foreign resources disposed of.
void releaseSpacesAtExit();

/// Selects the limit of the block space for this process (`--spaces block_mb`). It has to be called
/// before the block space is first used; it returns false, and changes nothing, when that has
/// already happened (the space is laid out once).
bool selectBlockSpaceLimit(size_t bytes);

/// One line with the occupancy of the graph, permanent and meta spaces (`[camel] spaces: ...`):
/// bytes in use now and at the high-water mark, bytes reserved, segments, allocations, limit.
/// Printed at exit after the collector's line when the statistics were turned on with
/// `std::profile gc_stats=...`. The graph space's part also carries what the collections of the
/// graph space left (`noteGraphSpaceCollection`).
void reportSpaceUsage(std::ostream &os);

/// What one sweep of the graph space left alive: the Programs and the graph versions it kept, and
/// the nanoseconds the sweep took. The graph space's manager reports it after every sweep (the
/// explicit collection between passes and the major collection of a running program both end in
/// one); `reportSpaceUsage` prints the number of sweeps, their total time, and the largest and the
/// last counts of live Programs and versions.
void noteGraphSpaceCollection(size_t programs, size_t versions, uint64_t nanoseconds);

/// The live set a graph space holds, recorded where a version is bound or freed rather than only at
/// a collection: a run that never collects a graph space still has a reading, and a reading that
/// was never taken says so instead of printing zero (a zero is "no version was alive", a claim
/// about the run). Counts the versions a program holds, not the ones a pass has encoded and no
/// program bound yet. Same switch as the rest of the allocator's statistics line.
void noteGraphVersionCount(size_t versions);

/// One line with the block space's counters (`[camel] blocks: ...`): blocks alive now, the bytes
/// they hold, the high-water mark of those bytes, and how many blocks were ever created and
/// released. A block's bytes are the data the program holds, so this line answers what the data
/// of a run costs and what it peaked at, which the collector's line (bytes of collected objects)
/// does not. Printed at exit after the spaces' line when the statistics were turned on with
/// `std::profile gc_stats=...`.
void reportBlockUsage(std::ostream &os);


/// Asks for the allocator's statistics at exit, the way `std::profile gc_stats=<level>` does:
/// 1 prints one line of pacing statistics and the occupancy of the spaces, 2 also prints one
/// line per major collection. May be called before the auto space exists (the request is kept)
/// or after it (it is applied at once).
void enableStatsReport(int level);

/// True once enableStatsReport asked for the statistics; other diagnostics (the FastVM's code
/// counters) print their line under the same switch.
bool statsReportEnabled();

/// Asks where the block space's bytes go, the way `std::profile block_trace=true` does: live blocks
/// are counted per size class and the counts are copied when the live-byte peak is reached, so the
/// `blocks-at-peak:` lines of reportBlockUsage say what was alive at the high-water mark rather
/// than what is alive at exit (which is usually a tenth of it). Off by default, and nothing runs
/// while it is off. It is a pass parameter and not an environment variable because what a run
/// records is decided by the program and its command line (design principles 10.3), and because the
/// ledger of environment switches this project keeps may only shrink.
void enableBlockTrace(bool on);

/// True once enableBlockTrace(true) was called: the block allocator's per-size-class counters are
/// the only thing that reads it (camel/core/mm/block.h, blockTraceAtPeak).
bool blockTraceEnabled() noexcept;

/// How the allocator is sized: the collected spaces and the block space's first segment. A zero
/// is "the default", the meaning these numbers have always had (`--gc large_threshold_kb`,
/// `large_budget_mb`, `growth_percent`, `heap_limit_mb`, `--spaces segment_kb`).
struct AllocatorSizing {
    size_t largeThresholdKb = 0; // what counts as a large object, default 4 KB
    size_t largeBudgetMb =
        0; // the floor of the large-object bytes between collections, default 64 MB
    size_t growthPercent     = 0; // growth of the large-object space above the floor, default 400 %
    size_t heapLimitMb      = 0; // the heap limit, default none
    size_t spaceSegmentKb   = 0; // the first segment of every growable space, default as it was
    size_t metaSpaceLimitMb  = 0; // the meta space's limit (--spaces meta_mb)
    size_t graphSpaceLimitMb = 0; // the graph space's limit (--spaces graph_mb)
    size_t permSpaceLimitMb  = 0; // the permanent space's limit (--spaces perm_mb)
};

/// Selects the sizing for this process. It has to be called before the auto space is first used
/// and returns false when that has already happened.
bool selectAllocatorSizing(const AllocatorSizing &sizing);

/// What a run asks the collector to do beyond collecting: the stress collection and the readings
/// (`--gc-stress`, `--gc-check`). They are what was set from the environment, made settable
/// before the heap exists.
struct AllocatorChecks {
    size_t stressEveryAllocations = 0; // collect every N allocations (0: never)
    size_t stressEverySafepoints  = 0; // collect every N safepoints (0: never)
    bool verifyBefore             = false; // check the invariants before a collection
    bool verifyAfter              = false; // ... and after
    bool markCheck                = false; // compare the cleared marks with the graph space
    // After a collection's marking, report a reachable value whose count is zero and an unreachable
    // value whose count is still positive (`--gc-check counts`): in the mark-sweep collector the
    // ordinary marking already has both; the count collector, which does not trace values, makes
    // the trace for this check, at every collection and at the end of the run, and a disagreement
    // then ends the run there.
    bool checkCounts              = false; // report count and mark disagreements
    // Check every individual release against the block the space allocated: the block must not be
    // in the free list, its length must match the allocation record, and the free-list neighbours
    // must still describe themselves (`--gc-check free`). A diagnostic switch: off unless asked
    // for.
    bool checkFree                = false; // report the first release that does not match its block
    bool printConfig              = false; // print the resolved configuration at start
    // Print the foreign resources the program had not released when it stopped, beside the
    // counters that say how many were made and how many went: the reading of a mechanism that is
    // reclaimed by counting, which is what a `Ref<T>` box is (`--gc-check foreign`).
    bool printForeignResources    = false; // print the counted blocks at exit
};

/// The checks this process selected, as the run asked for them: the reading side of
/// `selectAllocatorChecks`, for the one place that reports at exit.
const AllocatorChecks &allocatorChecks();

/// Selects the checks for this process, under the same rule as the sizing.
bool selectAllocatorChecks(const AllocatorChecks &checks);

} // namespace camel::core::mm
