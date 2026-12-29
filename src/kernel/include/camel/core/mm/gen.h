// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "alloc/bump_ptr.h"
#include "alloc/free_list.h"
#include "alloc/graded.h"
#include "alloc/growable.h"
#include "alloc/large_obj.h"
#include "camel/core/mm/debug_hook.h"
#include "camel/core/rtdata/base.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ============================================================================
// Mark-sweep memory layout
// ============================================================================
//
// Every value lives in one of two spaces and keeps its address for as long as it
// lives: nothing in this file copies an object, forwards one, or keeps a record of
// which older object points at a newer one.
//
//  ┌────────────────────────────────────┐
//  │          Elder space               │  objects below the large-object threshold
//  ├────────────────────────────────────┤
//  │  elderGenSpace_                    │  free-list allocator, grows by segments
//  │  ┌─────┐ ┌────┐ ┌──────┐ ┌─────┐   │  [Mark-sweep: mark what is reachable,
//  │  │ Obj │ │Free│ │ Obj  │ │ Obj │   │   sweep the rest]
//  │  └─────┘ └────┘ └──────┘ └─────┘   │
//  └────────────────────────────────────┘
//
//  ┌────────────────────────────────────┐
//  │         Large Object Space         │  payloads at or above the threshold
//  ├────────────────────────────────────┤
//  │  largeObjSpace_                    │  [Mark-sweep on the same cycle]
//  └────────────────────────────────────┘
//
// Allocation never collects and never moves: it can only ask for a collection, and
// the collection runs at the next safepoint.
//
// The file keeps the name it had when it also ran a copying young generation
// (`gen.h`): the class is the auto space's allocator, and the value allocator of
// the later step replaces it as a whole.
// ============================================================================

namespace camel::core::mm {

namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

// The two state words below are read from outside the kernel (the fast VM and the parallel
// scheduler), so the shared-library shapes need to say whether this translation unit defines them
// or imports them. Shape (b) defines the kernel export macro for every block because one library
// carries them all; shape (c) defines it for the kernel only, and std/compiler see imports.
#if defined(_WIN32) && defined(CAMEL_KERNEL_EXPORTS)
#define CAMEL_MM_DATA_API __declspec(dllexport)
#elif defined(_WIN32)
#define CAMEL_MM_DATA_API __declspec(dllimport)
#else
#define CAMEL_MM_DATA_API
#endif

namespace detail {
// Set only when diagnostic GC stress or a deferred safepoint collection can require real work.
// Hot schedulers use this as the single cheap predicate before taking the allocator mutex.
extern CAMEL_MM_DATA_API std::atomic_bool autoSpaceSafepointSlowPath;
// Activations of JIT-compiled code now on a native stack. Compiled code has no stack maps, so
// no collection may run while one exists: a safepoint reached with this above zero is refused
// (GenerationalAllocatorWithGC::safepoint).
extern CAMEL_MM_DATA_API std::atomic<uint32_t> nativeCodeDepth;
#undef CAMEL_MM_DATA_API
} // namespace detail

GrowableFreeListAllocator &graphSpace();
GrowableBumpAllocator &permSpace();

class RootHandle;

class GenerationalAllocatorWithGC : public IAllocator {
  public:
    using RefRelocator       = rtdata::Object::RefRelocator;
    using ExternalRootTracer = std::function<void(const RefRelocator &)>;

    enum class CollectionKind {
        None,
        Major,
    };

    struct Config {
        size_t elderGenSize;
        size_t largeObjThreshold;
        // Minimum bytes of large-object allocation between collections.
        size_t largeObjCollectionBudget;
        // Growth allowed between two collections, in percent of the large-object volume the
        // last sweep left: the budget is the larger of largeObjCollectionBudget and
        // live * percent / 100. 100 lets the space double before it is collected again.
        size_t largeObjGrowthPercent;
        // Old-space bytes (elder + large) the heap may hold; 0: no limit but the host's
        // memory (--gc heap_limit_mb). See allocation and safepoint for how it is enforced.
        size_t heapLimitBytes;
    };

    struct DebugConfig {
        size_t stressEveryNAllocations  = 0;
        size_t stressEveryNSafepoints   = 0;
        CollectionKind stressCollection = CollectionKind::Major;
        bool verifyBeforeGC             = false;
        bool verifyAfterGC              = false;
        bool checkMarks = false; // --gc-check mark: compare the ledger with the graph space
        bool checkCounts = false; // --gc-check counts: report count and mark disagreements
    };

    struct RuntimeStats {
        uint64_t allocations                  = 0;
        uint64_t safepoints                   = 0;
        uint64_t inhibitedSafepoints          = 0; // Reached inside a NoCollectionScope
        uint64_t deferredCollections          = 0;
        uint64_t requestedCollections         = 0;
        uint64_t majorCollections             = 0;
        uint64_t freedElderObjects            = 0;
        uint64_t freedLargeObjects            = 0;
        uint64_t lastTracedRootReferenceCount = 0;
        size_t rootSourceCount                = 0;
        // Pacing (reported with std::profile gc_stats=1). Requests are counted once per collection
        // they lead to, by the cause that asked first; deferredCollections counts every repeat.
        uint64_t largeBudgetRequests      = 0;
        uint64_t elderExhaustedRequests   = 0;
        uint64_t elderBlockBudgetRequests = 0; // Block bytes taken over by elder values, see below
        uint64_t otherRequests            = 0; // Stress settings, explicit calls, a full heap limit
        // Payload bytes handed out, per space.
        uint64_t elderBytesAllocated = 0;
        uint64_t largeBytesAllocated = 0;
        // Large-object space: what the last sweep left, the budget in force, and the most the
        // space held (what the last sweep left plus what was allocated since).
        size_t largeLiveBytes     = 0;
        size_t largeBudgetBytes   = 0;
        size_t largeHighWaterMark = 0;
        size_t largeGrowthPercent = 0;
        // Elder space: what the last sweep left, the budget in force, what is reserved.
        size_t elderLiveBytes     = 0;
        size_t elderBudgetBytes   = 0;
        size_t elderReservedBytes = 0;
        size_t elderSegments      = 0;
        // Blocks held by the values the last sweep left in the elder space, and the budget in
        // force for the block bytes taken over since that sweep.
        size_t elderBlockLiveBytes   = 0;
        size_t elderBlockBudgetBytes = 0;
        // Time the program was stopped for collections (verification excluded).
        uint64_t majorPauseNs    = 0;
        uint64_t majorPauseMaxNs = 0;
    };

    struct HeapVerificationIssue {
        std::string message;
        std::string path;
        std::string owner;
        std::string slotType;
        std::string region;
        uintptr_t object = 0;
        uintptr_t target = 0;
    };

    explicit GenerationalAllocatorWithGC(const Config &config);

    void *alloc(size_t payloadSize, size_t align = alignof(slot_t)) override;

    /// Accounts for `bytes` a core Block is about to take from the Block space. The bytes are
    /// live values (the plan requires them to pace the collector and to
    /// count against --gc heap_limit_mb), but they are allocated outside this allocator, so
    /// the array layer calls this before taking them.
    void checkBlockBytes(size_t bytes);

    void free(void *payload, size_t payloadSize) override;

    /// An array took `block` over after allocation (a growing array, a view of an
    /// inline array, an in-place operation; see mm/alloc/allocator.h). The block's bytes pace a
    /// major collection as if the block had been allocated with the value.
    void noteBlockHeld(rtdata::Object *owner, Block *block) override;

    /// The live values that hold something outside the collected heap. The collector finalizes an
    /// unreachable one as it sweeps; the list is what lets the process finalize the ones still live
    /// when it ends.
    void noteFinalizable(void *payload) override;
    void forgetFinalizable(void *payload) override;
    /// Finalizes the finalizable values that are still live. The external resources with their own
    /// exit path (foreign handles) are left to it; the data blocks and other values go here.
    void finalizeValuesAtExit();

    /// --gc-check counts in the count collector at the end of a run: marks what the roots reach,
    /// values included, and compares every live counted value's count with that mark, the
    /// comparison a collection makes. A disagreement ends the process the way one inside a
    /// collection does; a clean comparison prints how many objects were compared. Nothing here for
    /// another collector or without the check.
    void checkCountsAtExit();

    /// What the count collector's value space has done: pages held (what the heap limit counts),
    /// segments mapped, the process-wide locks it took, the blocks it handed out. The elder and
    /// large-object spaces hold the values in mark-sweep mode, and the count space holds nothing
    /// there; the other way round under `--gc kind=count`.
    GradedReadings countSpaceReadings() const;
    /// Gives the calling thread's count-space cache back: deferred blocks into their pages and
    /// empty pages to the pool. A thread's exit does the same before parking the cache.
    void settleCountedValues();
    /// Run exit: settles every count-space cache and gives the empty pages and the pooled
    /// segments back to the OS.
    void releaseCountedSpaceAtExit();

    /// Process-level state is registered by the owner that holds it and unregistered by that same
    /// owner. There is one allocator per process and more than one `Context` may exist at once (a
    /// language server analysing several entries, a tool that builds a second context beside its
    /// main one, the Python binding next to a tool), so a registration never replaces another
    /// owner's: the allocator keeps them all and traces every root set it was given. Unregistering
    /// removes only the caller's own entry, which is what lets one `Context` be destroyed while
    /// another keeps running.
    void registerObjectRootSet(
        const void *owner, std::string name, std::vector<rtdata::Object *> *rootSet);
    void unregisterObjectRootSet(const void *owner);
    /// Called by a major collection once it has marked what it reaches, before the spaces are
    /// swept: the graph space holds Programs and graphs, which it frees when unmarked. One per
    /// owner, for the same reason as the root sets: a second context's sweeper must not replace
    /// the first's, or a graph the first is running is freed as unreachable.
    void registerGraphSweeper(const void *owner, std::string name, std::function<void()> sweeper);
    void unregisterGraphSweeper(const void *owner);
    /// Asks for a major collection at the next safepoint, for a space the collector does not
    /// budget itself (the graph space: Programs and graph versions). This is a request the
    /// program made, not a budget the collector enforces, so a scheduler's safepoint poll lets it
    /// through its pacing: the next safepoint that can collect runs it, as `std::mem::collect()`
    /// promises for the counters the program reads after it.
    void requestMajorCollection(std::string_view reason);
    /// True while a collection asked for by `requestMajorCollection` waits for its safepoint (see
    /// `explicitCollectionPending_`). A scheduler reads it at its safepoint polls.
    bool explicitCollectionPending() const noexcept;
    /// Marks everything the roots, the frames and the handles reach, without sweeping
    /// anything, and gives the graph space to the sweeper: the Programs and graph versions
    /// nothing reaches are freed. For a caller that is not at a safepoint (a pass installing a
    /// program): no object of the auto space is touched, so no raw pointer into it is
    /// invalidated.
    void collectGraphSpace();

    /// Visits every live value of the counted heap: the elder generation and the large-object
    /// space, the two spaces a count-mode value lives in. The one walk the count-mismatch check
    /// and the graph space's external-holder rule share; the caller filters in its callback (the
    /// mismatch check skips values without a count, the root rule keeps every function value).
    /// The caller holds the allocator lock (it runs inside the graph-space root tracer).
    void forEachLiveValueUnlocked(const std::function<void(rtdata::Object *)> &visit) const;

    /// Marks a value root and the closure it reaches, values included, during a graph-space
    /// mark: the count-mode root rule keeps the values, graphs and tables an externally held
    /// value reaches. Unlike the ordinary roots, the value references are traced for this root
    /// alone; the explicit Program roots stay on their ordinary path.
    void markValueClosure(rtdata::Object *root, const camel::core::type::Type *type);

    void registerExternalRootTracer(const void *owner, std::string name, ExternalRootTracer tracer);

    void unregisterExternalRootTracer(const void *owner);

    // RootHandle registration (root_handle.h): constant time, no allocation.
    void linkRootHandle(RootHandle *handle);
    void unlinkRootHandle(RootHandle *handle);

    void configureDebug(DebugConfig config);

    DebugConfig debugConfig() const;

    RuntimeStats stats() const;

    // 0: silent; 1: reportStats is meant to be called at exit; 2: also one line on stderr per
    // major collection (std::profile gc_stats=<level>).
    void setStatsLevel(int level);

    // One line: collections, requests by cause, bytes allocated per space, the large-object
    // space after the last sweep, its high-water mark and the budget in force.
    void reportStats(std::ostream &os) const;

    std::vector<std::string> rootSourceDescriptions() const;

    /// One line per registered graph sweeper (`name`): for diagnostics and for the process-state
    /// test, which reads how many owners the allocator is holding state for.
    std::vector<std::string> graphSweeperDescriptions() const;

    std::vector<HeapVerificationIssue> verifyHeap();

    void verifyHeapOrThrow(std::string_view where);

    // The only place a collection may start (together with majorGC below, which is a safepoint
    // of its caller). Allocation never collects: it can only ask for a collection at the next
    // safepoint. collectAtSafepointUnlocked checks this (atSafepoint_), in release builds too.
    void safepoint(std::string_view reason = {});

    // Debugger / profiler: expose sub-regions (e.g. memory visualization).
    const GrowableFreeListAllocator &elderGenSpace() const { return elderGenSpace_; }
    const LargeObjectAllocator &largeObjSpace() const { return largeObjSpace_; }
    /// Whether `pointer` is inside a space this mode's values live in: the count space in Count
    /// mode, the elder space otherwise, and the large-object space in both. A caller that has a
    /// word and no type asks this to classify it (rtdata's `contentOfSlot`); a caller naming a
    /// space (the debugger, a sweep) asks that space.
    bool valueSpaceHolds(void *pointer) const;

    // Major GC: collect the entire heap.
    void majorGC();

    // See NoCollectionScope.
    void inhibitCollections() noexcept { collectionInhibit_.fetch_add(1); }
    void allowCollections() noexcept { collectionInhibit_.fetch_sub(1); }

  private:
    void *allocUnlocked(size_t payloadSize, size_t align = alignof(slot_t));

    void *allocLargeUnlocked(size_t payloadSize, size_t align);

    // The count collector's allocation under the allocator lock: the same stats, stress request
    // and heap-limit check as the mark-sweep path, then the count space's graded allocation (or
    // the large-object space above the threshold). Used when a diagnostic needs the lock-held
    // walk of the values to be exclusive with allocation.
    void *allocCountLocked(size_t payloadSize, size_t align);

    // Small-object allocation in the elder space, which grows by segments. It never
    // collects: collection happens at safepoints only (see the definition).
    void *allocElderUnlocked(size_t payloadSize, size_t align);

    // Old-space bytes in use: elder blocks plus large objects.
    size_t oldBytesHeldUnlocked() const;

    // Block bytes allocated since the end of the last collection (see blockBytesAtCollection_).
    size_t blockBytesGrowthUnlocked() const;

    // Whether the bytes a value space took since the last collection may ask for a major
    // collection. Only MarkSweep frees what they may hold: in Count mode a value dies at its
    // count and the collection sweeps the graph space alone (majorGCUnlocked), so the elder,
    // promoted-block and large-object budgets ask nothing there; the graph space is paced by
    // its own budget (GCGraphManager::noteGrowth, --gc graph_mb).
    bool valueVolumeAsksForCollection() const;

    // Adds the bytes `block` has not been counted for to the block budget and asks
    // for a major once the window is full. A block reached through several views is thus
    // counted once, by identity, and a growth after the takeover adds only the delta.
    void noteElderBlockBytesUnlocked(Block *block);

    // Enforces heapLimitBytes for an old-space allocation of `requestBytes` (see definition).
    void checkHeapLimitUnlocked(size_t requestBytes);

    void requestStressCollectionUnlocked(std::string_view reason);

    // `reason` must be a string literal: it is kept until the collection runs.
    void requestCollectionAtSafepointUnlocked(CollectionKind kind, std::string_view reason);

    void collectAtSafepointUnlocked(CollectionKind kind, std::string_view reason);

    // Restarts the block-bytes pacing window from the live volume. Called after a collection's
    // deferred releases have run: until then the blocks it found dead are still counted, and a
    // base that includes them makes every following window larger than the last.
    void noteBlockBytesAfterDeferredReleases();

    void publishSafepointSlowPathUnlocked();

    void majorGCUnlocked();

    /// A collection that threw. There is no state to go on from: this names what was being
    /// collected and why it failed, and ends the process. Called from the one place a
    /// collection is started (collectAtSafepointUnlocked), so an exception from a collection
    /// never reaches ordinary fault handling as if the heap were still usable.
    [[noreturn]] static void
    reportFatalCollectionFailure(CollectionKind kind, std::string_view reason);

    // ============================================================================
    // Elder space — free list, mark-sweep
    // ============================================================================
    // FreeList manages fragmentation; good density, slower allocation than bump.
    // Major GC runs mark-sweep over this region.
    // ============================================================================
    GrowableFreeListAllocator elderGenSpace_;

    // ============================================================================
    // Large object space — separate region
    // ============================================================================
    // Allocates payloads at or above largeObjThreshold_ directly.
    // Managed in its own area; mark-sweep on major GC.
    // ============================================================================
    LargeObjectAllocator largeObjSpace_;

    // ============================================================================
    // Count value space — graded pages, count mode only
    // ============================================================================
    // The values below the large threshold under `--gc kind=count`: a size-classed allocator over
    // 64 KiB pages, one cache per thread, pages moving back to the pool only when they are empty
    // and the cache already keeps one empty page of the class. Constructed in every mode and empty
    // until a Count-mode value is made, so the mode read is the only difference.
    // ============================================================================
    GradedAllocator countValues_;
    bool countMode_   = false; // collectorMode() == Count, fixed at construction
    bool countLocked_ = false; // a diagnostic turns the count path into the lock-held one
    /// Values with a finalizer registered (noteFinalizable minus forgetFinalizable and the
    /// finalization at exit): a release asks the count before it takes the lock, so a run with no
    /// finalizable value never takes the allocator's lock on the make-and-drop path.
    std::atomic<uint64_t> finalizableCount_{0};

    // ============================================================================
    // GC tuning parameters
    // ============================================================================
    size_t largeObjThreshold_;        // Objects larger than this go to large-object space
    size_t largeObjMinBudget_;        // Floor of the large-object allocation budget
    size_t largeObjGrowthPercent_;    // Budget above the floor: this share of the live volume
    size_t largeObjBudget_;           // Large-object bytes allowed before requesting a major GC
    size_t largeBytesSinceSweep_ = 0; // Large-object bytes the space holds since the last sweep
    size_t largeLiveBytes_       = 0; // Large-object bytes the last sweep left
    // Elder-space pacing, the same rule as for large objects: a major collection is asked for
    // once the space took elderBudget_ bytes since the last sweep, and after a sweep the
    // budget is the larger of the floor (the first segment) and the growth percentage of what
    // the sweep left alive.
    size_t elderMinBudget_;
    size_t elderBudget_;
    size_t elderBytesSinceSweep_ = 0; // Bytes the elder space took since the last sweep
    size_t elderLiveBytes_       = 0; // Elder bytes the last sweep left
    // Blocks held by elder values are freed only by a major collection. The block bytes taken
    // over since the last sweep therefore request a major on the same rule as the large-object
    // space: once they grow past the larger of the large-object floor
    // (--gc large_budget_mb) and the growth percentage (--gc growth_percent) of the block
    // bytes the last sweep left in elder values.
    size_t elderBlockBudget_;
    size_t elderBlockBytesSinceSweep_ = 0; // Block bytes taken over since the last sweep
    size_t elderBlockLiveBytes_       = 0; // Block bytes the last sweep left
    // Identifies one sweep when the live base is summed; a block shared by several surviving
    // views is added once, by identity (Block::claimSweepGeneration).
    uint64_t blockSweepGeneration_ = 1;
    size_t heapLimitBytes_;           // 0: none
    bool heapLimitExceeded_  = false; // Set by an allocation; resolved at the next safepoint
    size_t heapLimitRequest_ = 0;     // ...the allocation that crossed the limit
    // Live data-block bytes at the end of the last collection (core/mm/block.h). The blocks
    // are outside the collected heap, so their growth since then is added to the elder and
    // large-object pacing: without it a program that keeps making large values that turn
    // into garbage would never fill the collected heap and would never release the
    // blocks. The live volume itself is not added, or a program holding one large array would
    // ask for a collection on every allocation.
    size_t blockBytesAtCollection_ = 0;

    // ============================================================================
    // GC state and roots
    // ============================================================================
    bool inGC_ = false; // Reentrancy guard for nested GC
    // Set while safepoint() or majorGC() runs. A collection that starts anywhere
    // else (an allocation) would free objects under C++ code that holds
    // them; it is refused with a logic error instead.
    bool atSafepoint_ = false;
    // Open NoCollectionScopes. While it is not zero a safepoint collects nothing; what was
    // asked for stays pending.
    std::atomic<uint32_t> collectionInhibit_{0};
    // Untyped roots are reserved for graph carriers whose updateRefs implementation owns its
    // layout. Runtime frames and temporary values must register typed external tracers instead.
    // One entry per owner: see registerObjectRootSet.
    struct ObjectRootSetEntry {
        const void *owner = nullptr;
        std::string name;
        std::vector<rtdata::Object *> *set = nullptr;
    };
    std::vector<ObjectRootSetEntry> objectRootSets_;
    struct GraphSweeperEntry {
        const void *owner = nullptr;
        std::string name;
        std::function<void()> sweeper;
    };
    std::vector<GraphSweeperEntry> graphSweepers_;
    struct ExternalRootTracerEntry {
        const void *owner = nullptr;
        std::string name;
        ExternalRootTracer tracer;
    };
    std::vector<ExternalRootTracerEntry> externalRootTracers_;
    RootHandle *rootHandles_ = nullptr; // Intrusive list, newest first
    size_t rootHandleCount_  = 0;
    // Calls every registered root source: the external tracers and the root handles. `visit`
    // receives the name of the source and a function that traces it with a relocator.
    void forEachRootSourceUnlocked(
        const std::function<void(
            std::string_view name, const std::function<void(const RefRelocator &)> &trace)> &visit);
    std::unordered_map<rtdata::Object *, const type::Type *> objectTypes_;
    // The live values that must be finalized at exit (mm/alloc/allocator.h: noteFinalizable).
    std::unordered_set<rtdata::Object *> finalizables_;
    // markPhase's input: in count mode the graph space is marked, and value references are traced
    // only for the counts check (gen.cpp, the count collector's branch of the major collection).
    bool traceValues_   = true;
    bool recordLayouts_ = false; // objectTypes_ is being filled (see recordObjectTypeUnlocked)
    // Every object markObject has marked since the last clearMarks(): the ledger the collector
    // clears marks from. It has to outlive a collection -- an object marked through a root set in
    // one cycle may be in no root set in the next, and then no root path reaches its mark. Entries
    // are only unmarked after isAllocated() says the address is still a live graph-space object:
    // an address that was freed and reused must not be unmarked.
    std::unordered_set<rtdata::Object *> markedSinceClear_;

    struct TraceEntry {
        rtdata::Object *object = nullptr;
        const type::Type *type = nullptr;
    };

    DebugConfig debugConfig_{};
    RuntimeStats stats_{};
    CollectionKind pendingSafepointCollection_ = CollectionKind::None;
    // A request from `requestMajorCollection` is among what is pending: one that the program made
    // itself, which a scheduler's safepoint poll does not hold back by its pacing. It is set under
    // the mutex with the request and cleared when the request is taken; a poll reads it without the
    // lock (relaxed is enough: the poll got here through `autoSpaceSafepointSlowPath`, stored with
    // release after the flag, so it sees the flag as it was when the request was published).
    std::atomic<bool> explicitCollectionPending_{false};
    // Why the pending collection was first asked for. Always a string literal.
    std::string_view pendingCause_{};
    int statsLevel_ = 0;
    mutable std::mutex mutex_;

    static bool isPreciseGCType(const type::Type *objectType);

    void recordObjectTypeUnlocked(rtdata::Object *object, const type::Type *objectType);

    const type::Type *knownObjectTypeUnlocked(rtdata::Object *object) const;

    void finalizeObjects(const std::vector<rtdata::Object *> &objects);

    size_t rootSourceCountUnlocked() const;

    static std::string formatVerificationIssue(const HeapVerificationIssue &issue);

    static HeapVerificationIssue makeIssue(
        std::string message, std::string path = {}, std::string owner = {},
        std::string slotType = {}, std::string region = {}, uintptr_t object = 0,
        uintptr_t target = 0);

    void throwIfVerificationFailed(
        const std::vector<HeapVerificationIssue> &issues, std::string_view where) const;

    bool autoRegionContainsPayload(
        const GrowableFreeListAllocator &allocator, rtdata::Object *object,
        std::string_view regionName, std::vector<HeapVerificationIssue> &issues,
        std::string_view path) const;

    bool autoRegionContainsPayload(
        const LargeObjectAllocator &allocator, rtdata::Object *object,
        std::vector<HeapVerificationIssue> &issues, std::string_view path) const;

    bool knownObjectPointer(
        rtdata::Object *object, std::vector<HeapVerificationIssue> &issues,
        std::string_view path) const;

    void validateAllocatedHeaders(
        std::vector<HeapVerificationIssue> &issues, const GrowableFreeListAllocator &allocator,
        std::string_view regionName) const;

    void validateAllocatedHeaders(
        std::vector<HeapVerificationIssue> &issues, const LargeObjectAllocator &allocator) const;

    std::vector<HeapVerificationIssue> verifyHeapUnlocked();

    // Mark phase: depth-first mark all reachable objects.
    void markPhase(bool includeValues);

    void clearMarks();

    void markObject(rtdata::Object *obj, const type::Type *objType, bool includeValues);
    // --gc-check counts: names the values whose count and mark disagree, per allocation site and
    // per site directory. Runs after marking, before either value space is swept, and at exit in
    // the count collector. Returns what it found and how many counted values it compared;
    // `countMode` asks for the count-mode report, which prints the number compared when the
    // comparison is clean.
    struct CountsCheckResult {
        uint64_t premature = 0;
        uint64_t leak      = 0;
        uint64_t checked   = 0;
    };
    CountsCheckResult reportCountMismatchesUnlocked(bool countMode) const;

    // Sweep unmarked objects from the elder space.
    void sweepOldGen();

    // Sweep unmarked objects from the large-object space.
    void sweepLargeObjects();
};

GenerationalAllocatorWithGC &autoSpace();

/// While one is alive, safepoints do not collect: requests stay pending and are served by the
/// first safepoint after the last scope has closed.
///
/// For native code that holds raw object pointers and, in the same call, runs something that
/// reaches safepoints which it cannot make hold handles instead: an operator that runs passes
/// or the macro evaluator over values it was given (onnx::model). It bounds nothing:
/// what is allocated inside the scope is not reclaimed before it closes, so it must not be
/// held around work whose allocation is not bounded by the size of its input, and never
/// around the execution of a program. It is not a substitute for RootHandle.
class NoCollectionScope final {
  public:
    NoCollectionScope() : allocator_(autoSpace()) { allocator_.inhibitCollections(); }
    ~NoCollectionScope() { allocator_.allowCollections(); }
    NoCollectionScope(const NoCollectionScope &)            = delete;
    NoCollectionScope &operator=(const NoCollectionScope &) = delete;

  private:
    GenerationalAllocatorWithGC &allocator_;
};

inline bool autoSpaceSafepointSlowPathEnabled() noexcept {
    return detail::autoSpaceSafepointSlowPath.load(std::memory_order_acquire);
}

inline void safepoint(std::string_view reason = {}) {
    if (autoSpaceSafepointSlowPathEnabled()) {
        // The allocator's safepoint observes the Debug-only safepoint hook itself, before it
        // decides whether to collect.
        autoSpace().safepoint(reason);
    }
#ifndef NDEBUG
    else {
        // A safepoint that does not have to enter the allocator still lets a Debug-only
        // observer check invariants (the runtime draft-root check). Release has no hook and
        // does not even call this branch.
        observeSafepoint(reason);
    }
#endif
}

} // namespace camel::core::mm