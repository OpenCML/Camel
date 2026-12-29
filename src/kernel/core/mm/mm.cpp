// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm.h"

#include "camel/core/mm/block.h"
#include "camel/core/mm/deferred.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>

namespace camel::core::mm {

namespace detail {
std::atomic_bool autoSpaceSafepointSlowPath{false};
std::atomic<uint32_t> nativeCodeDepth{0};
} // namespace detail

namespace {

// --gc and --spaces: what the command line chose before the allocator existed (0: the default).
std::atomic<bool> autoSpaceCreated{false};

// --gc and --spaces: the sizing and the checks the command line chose before the
// auto space existed. A number nobody set is 0, which the sizing reads as "the default".
AllocatorSizing selectedSizing{};
AllocatorChecks selectedChecks{};
std::atomic<bool> sizingSelected{false};
std::atomic<bool> checksSelected{false};
std::atomic<CollectorMode> selectedCollectorMode{CollectorMode::MarkSweep};

// --spaces block_mb: what the command line chose before the block space existed (0: the default).
std::atomic<size_t> selectedBlockLimitBytes{0};
std::atomic<bool> blockSpaceCreated{false};

// std::profile gc_stats=<level>: the statistics asked for, kept until the allocator exists.
std::atomic<int> requestedStatsLevel{0};
std::once_flag statsAtExitOnce;

// std::profile block_trace=true: count live blocks per size class and snapshot the counts at the
// live-byte peak. Read by the block allocator (block.cpp), set by the pass; off unless asked for.
std::atomic<bool> requestedBlockTrace{false};

// What the sweeps of the graph space left alive (noteGraphSpaceCollection).
struct GraphSpaceLedger {
    std::atomic<uint64_t> collections{0};
    std::atomic<uint64_t> nanoseconds{0};
    std::atomic<uint64_t> programsMax{0};
    std::atomic<uint64_t> programsFinal{0};
    std::atomic<uint64_t> versionsMax{0};
    std::atomic<uint64_t> versionsFinal{0};
    // The live set a graph space holds, counted where a version is bound or freed rather than only
    // at a collection: a run whose space never collects still has a reading. `versionsMax` stays
    // the largest set a collection saw (the criterion the plans read); these two are the set as it
    // stands, and the flag says whether the reading was taken at all -- a zero would claim no
    // version was ever alive.
    std::atomic<uint64_t> liveVersionsMax{0};
    std::atomic<uint64_t> liveVersionsFinal{0};
    std::atomic<bool> versionsRecorded{false};
};
GraphSpaceLedger graphLedger;

void raiseTo(std::atomic<uint64_t> &slot, uint64_t value) {
    uint64_t seen = slot.load(std::memory_order_relaxed);
    while (seen < value && !slot.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {
    }
}

// The allocator whose statistics are printed at exit.
GenerationalAllocatorWithGC *statsInstance = nullptr;

void installStatsAtExit() {
    std::call_once(statsAtExitOnce, [] {
        std::atexit([] {
            if (statsInstance != nullptr) {
                statsInstance->reportStats(std::cerr);
            }
            reportSpaceUsage(std::cerr);
            reportBlockUsage(std::cerr);
        });
    });
}

// The floor under the volume-paced large-object budget and under the block bytes promoted to the
// elder space (--gc large_budget_mb). It is a floor: a program whose live volume is large already
// collects on `growth_percent` of it. On a program that allocates hundreds of megabytes a second
// into arrays the birth space never holds, the floor is the trigger by itself, and at 4 MB it asks
// for a world stop every handful of milliseconds.
size_t largeObjectBudget() {
    const size_t megabytes = selectedSizing.largeBudgetMb;
    return (megabytes != 0 ? megabytes : 64) * 1024 * 1024;
}

// Growth of a paced space between two collections, in percent of what the last sweep left alive
// (--gc growth_percent): the budget above its floor is this share of the live volume, so a program
// is collected once per that share of what it allocates and holds at most that share more than it
// holds alive.
size_t largeObjectGrowthPercent() {
    const size_t percent = selectedSizing.growthPercent;
    return percent != 0 ? percent : 400;
}

GenerationalAllocatorWithGC::DebugConfig debugConfig() {
    GenerationalAllocatorWithGC::DebugConfig config{};
    config.stressEveryNAllocations = selectedChecks.stressEveryAllocations;
    config.stressEveryNSafepoints  = selectedChecks.stressEverySafepoints;
    config.stressCollection        = GenerationalAllocatorWithGC::CollectionKind::Major;
    config.checkMarks              = selectedChecks.markCheck;
    config.verifyBeforeGC          = selectedChecks.verifyBefore;
    config.verifyAfterGC           = selectedChecks.verifyAfter;
    config.checkCounts             = selectedChecks.checkCounts;
    return config;
}

const char *collectionKindName(GenerationalAllocatorWithGC::CollectionKind kind) {
    switch (kind) {
    case GenerationalAllocatorWithGC::CollectionKind::None:
        return "none";
    case GenerationalAllocatorWithGC::CollectionKind::Major:
        return "major";
    }
    return "unknown";
}

void maybePrintDebugConfig(const GenerationalAllocatorWithGC::DebugConfig &config) {
    if (!selectedChecks.printConfig) {
        return;
    }
    std::cerr << "[camel] GC config:"
              << " verifyBefore=" << (config.verifyBeforeGC ? "true" : "false")
              << " verifyAfter=" << (config.verifyAfterGC ? "true" : "false")
              << " stressAlloc=" << config.stressEveryNAllocations
              << " stressSafepoint=" << config.stressEveryNSafepoints
              << " stressMode=" << collectionKindName(config.stressCollection)
              << " mark=" << (config.checkMarks ? "true" : "false")
              << " counts=" << (config.checkCounts ? "true" : "false") << '\n';
}

} // namespace


bool selectAllocatorSizing(const AllocatorSizing &sizing) {
    if (autoSpaceCreated.load(std::memory_order_acquire)) {
        return false;
    }
    selectedSizing = sizing;
    sizingSelected.store(true, std::memory_order_release);
    return true;
}

bool selectAllocatorChecks(const AllocatorChecks &checks) {
    if (autoSpaceCreated.load(std::memory_order_acquire)) {
        return false;
    }
    selectedChecks = checks;
    checksSelected.store(true, std::memory_order_release);
    return true;
}

const AllocatorChecks &allocatorChecks() { return selectedChecks; }

bool freeListDiagnosticsEnabled() noexcept { return selectedChecks.checkFree; }

bool selectBlockSpaceLimit(size_t bytes) {
    if (blockSpaceCreated.load(std::memory_order_acquire)) {
        return false;
    }
    selectedBlockLimitBytes.store(bytes, std::memory_order_release);
    return true;
}

void enableStatsReport(int level) {
    if (level <= 0) {
        return;
    }
    requestedStatsLevel.store(level, std::memory_order_release);
    if (autoSpaceCreated.load(std::memory_order_acquire)) {
        autoSpace().setStatsLevel(level);
        statsInstance = &autoSpace();
        installStatsAtExit();
    }
}

bool statsReportEnabled() { return requestedStatsLevel.load(std::memory_order_acquire) != 0; }

void enableBlockTrace(bool on) { requestedBlockTrace.store(on, std::memory_order_release); }

bool blockTraceEnabled() noexcept { return requestedBlockTrace.load(std::memory_order_acquire); }

// Managed automatically by the GC system and must remain reachable from roots.
GenerationalAllocatorWithGC &autoSpace() {
    static auto *allocator = [] {
        const auto debug = debugConfig();
        autoSpaceCreated.store(true, std::memory_order_release);
        // What counts as a large object (--gc large_threshold_kb): a payload at or above it gets
        // a block of its own and is swept with the large-object space.
        const size_t thresholdKb = selectedSizing.largeThresholdKb;
        const size_t largeThreshold = thresholdKb != 0 ? thresholdKb * KB : 4 * KB;
        auto *instance              = new GenerationalAllocatorWithGC(
            GenerationalAllocatorWithGC::Config{
                .elderGenSize      = 32 * MB,
                .largeObjThreshold = largeThreshold,
                // Large-object bytes between collections (--gc large_budget_mb overrides).
                .largeObjCollectionBudget = largeObjectBudget(),
                .largeObjGrowthPercent    = largeObjectGrowthPercent(),
                .heapLimitBytes           = selectedSizing.heapLimitMb * MB});
        instance->configureDebug(debug);
        maybePrintDebugConfig(debug);
        // std::profile gc_stats=1: one line of pacing statistics on stderr at exit; =2: also
        // one line per major collection. The request is kept until the allocator exists, since
        // the pass may run before the heap is first used.
        if (const int level = requestedStatsLevel.load(std::memory_order_acquire); level != 0) {
            instance->setStatsLevel(level);
            statsInstance = instance;
            installStatsAtExit();
        }
        return instance;
    }();
    return *allocator;
}

bool autoSpaceExists() { return autoSpaceCreated.load(std::memory_order_acquire); }

std::optional<CollectorMode> parseCollectorMode(std::string_view word) {
    if (word == "mark-sweep") {
        return CollectorMode::MarkSweep;
    }
    if (word == "count") {
        return CollectorMode::Count;
    }
    return std::nullopt;
}

bool selectCollectorMode(CollectorMode mode) {
    if (autoSpaceCreated.load(std::memory_order_acquire)) {
        return false;
    }
    selectedCollectorMode.store(mode, std::memory_order_release);
    return true;
}

CollectorMode collectorMode() { return selectedCollectorMode.load(std::memory_order_acquire); }

// The three spaces below hold what the program is made of, so they grow with it: segment by
// segment, up to a limit that only guards against a compiler that never stops allocating (see
// alloc/growable.h). The first segment of each is as large as a whole fixed-size space would be, so a
// program that fits in one segment sees the same addresses-never-move contract.

namespace {

/// The limit of a space in bytes: what the command line chose (`--spaces graph_mb` and the
/// like), or the default when it chose nothing.
struct SpaceLimit {
    size_t fromOption;    // megabytes; 0 is the default
    const char *option;   // the option that sets it, for the line that names it
};

size_t spaceLimitMb(const SpaceLimit &limit, size_t defaultBytes) {
    return limit.fromOption != 0 ? limit.fromOption * MB : defaultBytes;
}

GrowableSpaceConfig spaceConfig(
    const char *name, const char *holds, size_t segmentBytes, size_t defaultLimitBytes,
    SpaceLimit limit) {
    GrowableSpaceConfig config;
    config.name       = name;
    config.holds      = holds;
    config.limitBytes = spaceLimitMb(limit, defaultLimitBytes);
    // --spaces segment_kb sets the first segment of every growable space. It is a test
    // control: with small segments a small program makes the spaces grow, so growth can be
    // exercised under heap verification and collection stress.
    if (const size_t kilobytes = selectedSizing.spaceSegmentKb; kilobytes != 0) {
        segmentBytes = kilobytes * KB;
    }
    config.segmentBytes = std::min(segmentBytes, config.limitBytes);
    config.limitEnv     = limit.option;
    return config;
}

void printSpaceUsage(std::ostream &os, const char *name, const SpaceUsage &usage) {
    os << ' ' << name << "_used_kb=" << usage.usedBytes / KB << ' ' << name
       << "_peak_kb=" << usage.peakUsedBytes / KB << ' ' << name
       << "_reserved_mb=" << usage.reservedBytes / MB << ' ' << name
       << "_segments=" << usage.segments << ' ' << name << "_allocs=" << usage.allocations << ' '
       << name << "_limit_mb=" << usage.limitBytes / MB;
}

} // namespace

// Metadata space: manually managed allocation and release (compile-time graph arenas).
GrowableFreeListAllocator &metaSpace() {
    // The process-level meta space uses an intentionally-leaked singleton to avoid static
    // destruction order problems: some global objects may still call metaSpace().free() during
    // shutdown.
    static auto *allocator = new GrowableFreeListAllocator(spaceConfig(
        "meta",
        "constants and function objects of the graphs being compiled",
        16 * MB,
        kDefaultMetaSpaceLimitBytes,
        {selectedSizing.metaSpaceLimitMb, "--spaces meta_mb="}));
    return *allocator;
}

// Graph space: runtime graphs, released one by one by GCGraphManager.
GrowableFreeListAllocator &graphSpace() {
    static auto *allocator = new GrowableFreeListAllocator(spaceConfig(
        "graph",
        "runtime graphs",
        64 * MB,
        kDefaultGraphSpaceLimitBytes,
        {selectedSizing.graphSpaceLimitMb, "--spaces graph_mb="}));
    return *allocator;
}

// Data blocks: a graded space of 64-byte classes on 64 KiB pages, so a block is released as soon
// as its last owner value is gone and a size class's blocks are reused whole. It is not the
// collected heap: data does not move and a pointer handed out stays valid.
BlockSpace &blockSpace() {
    static auto *allocator = new BlockSpace(
        ([] {
            // The block space holds data, not program text: one run that builds several models in
            // one process legitimately needs hundreds of megabytes, and the space gives memory back
            // as soon as the last owner goes, so its limit only has to catch a runaway allocation.
            // Its default is therefore of the same order as the collected heap, not the 256 MB of
            // the program spaces; --spaces block_mb raises it before the space exists.
            const size_t selected = selectedBlockLimitBytes.load(std::memory_order_acquire);
            blockSpaceCreated.store(true, std::memory_order_release);
            return selected != 0 ? selected : kDefaultBlockSpaceLimitBytes;
        })(),
        "--spaces block_mb=");
    return *allocator;
}

GradedReadings countValueSpaceReadings() {
    return autoSpaceExists() ? autoSpace().countSpaceReadings() : GradedReadings{};
}

GradedReadings blockSpaceReadings() { return blockSpace().readings(); }

void releaseSpacesAtExit() {
    if (autoSpaceExists()) {
        autoSpace().releaseCountedSpaceAtExit();
    }
    blockSpace().releaseIdleAtExit();
}

// Permanent space: allocate only, never free (types and layouts).
GrowableBumpAllocator &permSpace() {
    static auto *allocator = new GrowableBumpAllocator(spaceConfig(
        "permanent",
        "types and layouts",
        32 * MB,
        kDefaultPermSpaceLimitBytes,
        {selectedSizing.permSpaceLimitMb, "--spaces perm_mb="}));
    return *allocator;
}

void noteGraphSpaceCollection(size_t programs, size_t versions, uint64_t nanoseconds) {
    graphLedger.collections.fetch_add(1, std::memory_order_relaxed);
    graphLedger.nanoseconds.fetch_add(nanoseconds, std::memory_order_relaxed);
    raiseTo(graphLedger.programsMax, programs);
    raiseTo(graphLedger.versionsMax, versions);
    graphLedger.programsFinal.store(programs, std::memory_order_relaxed);
    graphLedger.versionsFinal.store(versions, std::memory_order_relaxed);
}

void noteGraphVersionCount(size_t versions) {
    raiseTo(graphLedger.liveVersionsMax, versions);
    graphLedger.liveVersionsFinal.store(versions, std::memory_order_relaxed);
    graphLedger.versionsRecorded.store(true, std::memory_order_relaxed);
}

void reportSpaceUsage(std::ostream &os) {
    os << "[camel] spaces:";
    printSpaceUsage(os, "graph", graphSpace().usage());
    os << " graph_collections=" << graphLedger.collections.load()
       << " graph_sweep_ms=" << graphLedger.nanoseconds.load() / 1000000.0
       << " graph_programs_max=" << graphLedger.programsMax.load()
       << " graph_programs_final=" << graphLedger.programsFinal.load();
    // A reading that was never taken says so: printing zero would claim no version was alive.
    if (graphLedger.versionsRecorded.load(std::memory_order_relaxed)) {
        os << " graph_versions_max=" << graphLedger.versionsMax.load()
           << " graph_versions_final=" << graphLedger.versionsFinal.load()
           << " graph_versions_live_max=" << graphLedger.liveVersionsMax.load()
           << " graph_versions_live_final=" << graphLedger.liveVersionsFinal.load();
    } else {
        os << " graph_versions: not recorded (no counter built)";
    }
    printSpaceUsage(os, "perm", permSpace().usage());
    printSpaceUsage(os, "meta", metaSpace().usage());
    os << '\n';
}

void reportBlockUsage(std::ostream &os) {
    os << "[camel] blocks: live=" << blockLiveCount() << " bytes=" << blockBytesLive()
       << " peak=" << blockBytesPeak() << " created=" << blockCreations()
       << " freed=" << blockFrees() << " deferred_pending=" << deferredReleasePendingCount()
       << '\n';
    // The queue's own two totals beside the space's: a block that is unreachable but whose
    // release has not run yet shows up here and not in `freed`.
    os << "[camel] blocks-deferred: queued=" << deferredReleaseQueued()
       << " ran=" << deferredReleaseRan() << " pending=" << deferredReleasePendingCount() << '\n';
    if (const uint64_t atPeak = blockTraceLiveAtPeak(); atPeak != 0) {
        os << "[camel] blocks-at-peak: blocks=" << atPeak << " of " << blockCreations()
           << " created\n";
    }
    std::array<BlockTraceEntry, 8> entries{};
    const size_t written = blockTraceAtPeak(entries.data(), entries.size());
    for (size_t i = 0; i < written; ++i) {
        const BlockTraceEntry &entry = entries[i];
        // A class is a range: `size=0KB..256KB` is the class that holds everything under 256 KB,
        // and its first class starts at zero while its blocks hold real bytes. The per-block
        // figure is therefore the class's mean, and `classBytes` is that mean times the count, so
        // the line can be checked by multiplying: classBytes == blocks * bytesPerBlock, and bytes
        // is what the class really held (between classBytes and classBytes + blocks, rounding).
        const uint64_t perBlock = entry.blocks == 0 ? 0 : entry.bytes / entry.blocks;
        os << "[camel] blocks-at-peak: size=" << (entry.sizeLoBytes / 1024) << "KB";
        if (entry.sizeHiBytes != 0) {
            os << ".." << ((entry.sizeHiBytes - 1) / 1024) << "KB";
        } else {
            os << "..larger";
        }
        os << " blocks=" << entry.blocks << " bytes=" << entry.bytes
           << " bytesPerBlock=" << perBlock << " classBytes=" << (entry.blocks * perBlock) << '\n';
    }
}

} // namespace camel::core::mm
