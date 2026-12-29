// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm/gen.h"

#include "camel/core/mm/block.h"
#include "camel/core/mm/deferred.h"
#include "camel/core/mm/poison.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/mm/value_size.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/slot_contract.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/profile/allocation.h"

#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"
#include "camel/utils/log.h"
#include <cstdio>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <exception>
#include <format>
#include <iostream>
#include <map>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Core allocation, collection, relocation, and mark/sweep implementation for the
// generational GC. Debug configuration and heap verification live in gc_debug.cpp.

namespace camel::core::mm {

namespace {

constexpr std::string_view kCauseLargeBudget      = "large object budget";
constexpr std::string_view kCauseElderExhausted   = "elder space budget";
constexpr std::string_view kCauseElderBlockBudget = "promoted block budget";
constexpr std::string_view kCauseHeapLimit        = "heap limit";
constexpr const char *kHeapLimitSetting           = "--gc heap_limit_mb=";

double megabytes(uint64_t bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); }

GradedAllocator::Config countValueConfig(size_t largeThreshold) {
    GradedAllocator::Config config;
    config.name        = "auto.count";
    config.holds       = "run-time values";
    config.debugRegion = "auto.count";
    config.alignment   = alignof(slot_t);
    // Mark-sweep never hands out a count-space block: one class builds the space and no page or
    // segment is mapped until a block is asked for. Count mode's classes reach the large-object
    // threshold (a payload above the last class goes to the large-object space, as it does when
    // the threshold is raised past what a page's block area can hold).
    const size_t largest = std::min(largeThreshold, BlockSpace::kLargestClass);
    config.classSizes =
        GradedAllocator::valueClassSizes(collectorMode() == CollectorMode::Count ? largest : 8);
    return config;
}

} // namespace

GenerationalAllocatorWithGC::GenerationalAllocatorWithGC(const Config &config)
    : elderGenSpace_(
          GrowableSpaceConfig{
              .name            = "auto.elder",
              .holds           = "run-time values",
              .segmentBytes    = config.elderGenSize,
              .maxSegmentBytes = 256 * MB,
              // No limit of its own: the heap limit, when one is set, covers the elder and
              // the large-object space together (checkHeapLimitUnlocked).
              .limitBytes     = static_cast<size_t>(1) << 46,
              .limitEnv       = "",
              .payloadIsValue = true,
          }),
      largeObjSpace_("auto.large"), countValues_(countValueConfig(config.largeObjThreshold)),
      largeObjThreshold_(config.largeObjThreshold),
      largeObjMinBudget_(config.largeObjCollectionBudget),
      largeObjGrowthPercent_(config.largeObjGrowthPercent),
      largeObjBudget_(config.largeObjCollectionBudget), elderMinBudget_(config.elderGenSize),
      elderBudget_(config.elderGenSize), elderBlockBudget_(config.largeObjCollectionBudget),
      heapLimitBytes_(config.heapLimitBytes) {
    countMode_ = collectorMode() == CollectorMode::Count;
    // A heap limit is read per page, so the fast path never updates the reading the limit
    // checks: with the limit on, allocation takes the allocator lock and the page count is
    // exact at every allocation.
    countLocked_ = countMode_ && heapLimitBytes_ != 0;

    // Reserve the first elder segment now (untouched pages cost nothing), so the space shows
    // up in snapshots from the start as it did when it was a single block. The slot is a
    // reservation and not a value: it is released by the path that checks the stated size against
    // the block's header, rather than asking a value for its size as every other release from this
    // space does (its payloads are values).
    elderGenSpace_.releaseReservation(elderGenSpace_.alloc(sizeof(slot_t)), sizeof(slot_t));
}

void *GenerationalAllocatorWithGC::alloc(size_t payloadSize, size_t align) {
#ifndef NDEBUG
    AllocationDebugScope debugScope;
#endif
    if (LIKELY(countMode_ && !countLocked_)) {
        // The count collector's value: a page of the thread's own cache (or the large-object
        // space above the threshold). No mutex: the page's free list and used count are this
        // thread's, and a page a thread keeps empty is taken again without the pool's lock.
        const camel::profile::AllocationScope allocation(payloadSize, false);
        if (UNLIKELY(payloadSize > largeObjThreshold_ || payloadSize > BlockSpace::kLargestClass)) {
            std::lock_guard<std::mutex> lock(mutex_);
            return allocCountLocked(payloadSize, align);
        }
        return countValues_.alloc(payloadSize, align);
    }
    const camel::profile::AllocationScope allocation(payloadSize, false);
    std::lock_guard<std::mutex> lock(mutex_);
    if (countMode_) {
        return allocCountLocked(payloadSize, align);
    }
    return allocUnlocked(payloadSize, align);
}

void *GenerationalAllocatorWithGC::allocCountLocked(size_t payloadSize, size_t align) {
    GUARD(align == alignof(slot_t), "Alignment other than 8 bytes is not supported");
    ++stats_.allocations;
    if (debugConfig_.stressEveryNAllocations != 0 &&
        stats_.allocations % debugConfig_.stressEveryNAllocations == 0) {
        requestStressCollectionUnlocked("allocation interval");
    }
    if (UNLIKELY(payloadSize > largeObjThreshold_ || payloadSize > BlockSpace::kLargestClass)) {
        return allocLargeUnlocked(payloadSize, align);
    }
    checkHeapLimitUnlocked(payloadSize);
    // The count space counts its own requests (countSpaceReadings().requestedBytes); stats()
    // reads that reading in Count mode instead of adding here, so the two paths (this one and
    // the lock-free one) report the same bytes.
    return countValues_.alloc(payloadSize, align);
}

void GenerationalAllocatorWithGC::free(void *payload, size_t payloadSize) {
    // A value whose count reached zero outside a collection is released in `CollectorMode::Count`
    // (rtdata/release.cpp). The small and large spaces both take an individual block back; the
    // collector's own freeBulk path still frees a whole unreachable set at a time.
    if (LIKELY(countMode_ && !countLocked_)) {
        // Count mode, no diagnostic: the page is found by the address, and only the page's owner
        // touches the page; another thread's release is queued for the owner. The large-object
        // space is the one path that takes the lock.
        if (UNLIKELY(payloadSize > largeObjThreshold_ || payloadSize > BlockSpace::kLargestClass)) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (largeObjSpace_.contains(payload)) {
                largeObjSpace_.free(payload, payloadSize);
                largeBytesSinceSweep_ -= std::min(largeBytesSinceSweep_, payloadSize);
                return;
            }
            ASSERT(
                false,
                "GenerationalAllocatorWithGC was asked to free a pointer it does not own");
            std::abort();
        }
        countValues_.free(payload, payloadSize);
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (countMode_) {
        if (payloadSize > largeObjThreshold_ || payloadSize > BlockSpace::kLargestClass) {
            if (largeObjSpace_.contains(payload)) {
                largeObjSpace_.free(payload, payloadSize);
                largeBytesSinceSweep_ -= std::min(largeBytesSinceSweep_, payloadSize);
                return;
            }
        } else if (countValues_.contains(payload)) {
            countValues_.free(payload, payloadSize);
            return;
        }
        ASSERT(false, "GenerationalAllocatorWithGC was asked to free a pointer it does not own");
        std::abort();
    }
    if (elderGenSpace_.contains(payload)) {
        elderGenSpace_.free(payload, payloadSize);
        return;
    }
    if (largeObjSpace_.contains(payload)) {
        largeObjSpace_.free(payload, payloadSize);
        // What the large space holds since the last sweep is what is still allocated in it: a
        // block handed back one at a time leaves that count, as the mark-sweep sweep's own count
        // of it (largeLiveBytes_, largeBytesSinceSweep_) leaves the sweep. In Count mode nothing
        // sweeps a value, so without this the count only ever grew and the heap limit
        // (oldBytesHeldUnlocked) would count bytes the space had already given back.
        largeBytesSinceSweep_ -= std::min(largeBytesSinceSweep_, payloadSize);
        return;
    }
    ASSERT(false, "GenerationalAllocatorWithGC was asked to free a pointer it does not own");
    std::abort();
}

void GenerationalAllocatorWithGC::noteBlockHeld(rtdata::Object *owner, Block *block) {
    if (owner == nullptr || block == nullptr) {
        return;
    }
    if (countMode_) {
        // Count mode paces nothing by the block bytes: a value dies at its count, and a block by
        // its holders' count, so there is no collection to ask for. The caller's array takes the
        // block without a lock.
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    // The block of a large object is measured by the large-object budget instead.
    if (!elderGenSpace_.contains(owner)) {
        return;
    }
    noteElderBlockBytesUnlocked(block);
}

void GenerationalAllocatorWithGC::noteFinalizable(void *payload) {
    if (payload == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (finalizables_.insert(static_cast<rtdata::Object *>(payload)).second) {
        finalizableCount_.fetch_add(1, std::memory_order_relaxed);
    }
}

void GenerationalAllocatorWithGC::forgetFinalizable(void *payload) {
    if (payload == nullptr) {
        return;
    }
    // A run that registered no finalizable value never takes the allocator's lock on release: the
    // count is the single atomic the release path reads (rtdata/release.cpp calls this for every
    // value whose count reached zero).
    if (finalizableCount_.load(std::memory_order_acquire) == 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (finalizables_.erase(static_cast<rtdata::Object *>(payload)) != 0) {
        finalizableCount_.fetch_sub(1, std::memory_order_relaxed);
    }
}

void GenerationalAllocatorWithGC::finalizeValuesAtExit() {
    std::vector<rtdata::Object *> live;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        live.assign(finalizables_.begin(), finalizables_.end());
        finalizables_.clear();
        finalizableCount_.store(0, std::memory_order_relaxed);
    }
    for (rtdata::Object *object : live) {
        if (object == nullptr || object->kind() == rtdata::ValueKind::Foreign) {
            // A foreign handle's exit path is disposeAllForeignResources: it releases the resource
            // and counts the lifetime in the foreign report, and the handle's own finalizer already
            // defers the release for the collector's path.
            continue;
        }
        object->releaseExternal();
        object->finalizeOnce();
    }
    runDeferredReleases();
}

void GenerationalAllocatorWithGC::noteElderBlockBytesUnlocked(Block *block) {
    if (block == nullptr) {
        return;
    }
    const size_t added = block->claimPacingBytes();
    if (added == 0) {
        return;
    }
    elderBlockBytesSinceSweep_ += added;
    if (valueVolumeAsksForCollection() &&
        UNLIKELY(elderBlockBytesSinceSweep_ >= elderBlockBudget_) &&
        pendingSafepointCollection_ != CollectionKind::Major) {
        requestCollectionAtSafepointUnlocked(CollectionKind::Major, kCauseElderBlockBudget);
    }
}

void GenerationalAllocatorWithGC::registerObjectRootSet(
    const void *owner, std::string name, std::vector<rtdata::Object *> *rootSet) {
    std::lock_guard<std::mutex> lock(mutex_);
    ASSERT(owner != nullptr, "An object root set must name its owner.");
    ASSERT(!name.empty(), "An object root set must have a name.");
    auto it =
        std::find_if(objectRootSets_.begin(), objectRootSets_.end(), [owner](const auto &entry) {
            return entry.owner == owner;
        });
    if (it != objectRootSets_.end()) {
        // The same owner re-registering: its entry is updated, nobody else's is touched.
        it->name = std::move(name);
        it->set  = rootSet;
        return;
    }
    objectRootSets_.push_back(ObjectRootSetEntry{owner, std::move(name), rootSet});
}

void GenerationalAllocatorWithGC::unregisterObjectRootSet(const void *owner) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(objectRootSets_, [owner](const auto &entry) { return entry.owner == owner; });
}

void GenerationalAllocatorWithGC::registerGraphSweeper(
    const void *owner, std::string name, std::function<void()> sweeper) {
    std::lock_guard<std::mutex> lock(mutex_);
    ASSERT(owner != nullptr, "A graph sweeper must name its owner.");
    ASSERT(!name.empty(), "A graph sweeper must have a name.");
    ASSERT(static_cast<bool>(sweeper), "A graph sweeper cannot be empty.");
    auto it =
        std::find_if(graphSweepers_.begin(), graphSweepers_.end(), [owner](const auto &entry) {
            return entry.owner == owner;
        });
    if (it != graphSweepers_.end()) {
        it->name    = std::move(name);
        it->sweeper = std::move(sweeper);
        return;
    }
    graphSweepers_.push_back(GraphSweeperEntry{owner, std::move(name), std::move(sweeper)});
}

void GenerationalAllocatorWithGC::unregisterGraphSweeper(const void *owner) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(graphSweepers_, [owner](const auto &entry) { return entry.owner == owner; });
}

void GenerationalAllocatorWithGC::collectGraphSpace() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        markPhase(collectorMode() != CollectorMode::Count);
        for (const auto &entry : graphSweepers_) {
            entry.sweeper();
        }
    }
    // The collection is over and the allocator unlocked: what the sweepers queued to run after
    // it (a graph's pool giving its counts back under the count mode, where the drop that reaches
    // zero frees the value) runs here, as it does after the safepoint and manual collections.
    runDeferredReleases();
}

void GenerationalAllocatorWithGC::requestMajorCollection(std::string_view reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    explicitCollectionPending_.store(true, std::memory_order_relaxed);
    requestCollectionAtSafepointUnlocked(CollectionKind::Major, reason);
}

bool GenerationalAllocatorWithGC::explicitCollectionPending() const noexcept {
    return explicitCollectionPending_.load(std::memory_order_relaxed);
}

void GenerationalAllocatorWithGC::registerExternalRootTracer(
    const void *owner, std::string name, ExternalRootTracer tracer) {
    std::lock_guard<std::mutex> lock(mutex_);
    ASSERT(owner != nullptr, "External GC root tracer owner cannot be null.");
    ASSERT(!name.empty(), "External GC root tracer name cannot be empty.");
    ASSERT(static_cast<bool>(tracer), "External GC root tracer cannot be empty.");
    auto it = std::find_if(
        externalRootTracers_.begin(),
        externalRootTracers_.end(),
        [owner](const auto &entry) { return entry.owner == owner; });
    if (it != externalRootTracers_.end()) {
        it->name   = std::move(name);
        it->tracer = std::move(tracer);
        return;
    }
    externalRootTracers_.push_back(
        ExternalRootTracerEntry{owner, std::move(name), std::move(tracer)});
}

void GenerationalAllocatorWithGC::linkRootHandle(RootHandle *handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    handle->prev_ = nullptr;
    handle->next_ = rootHandles_;
    if (rootHandles_) {
        rootHandles_->prev_ = handle;
    }
    rootHandles_ = handle;
    ++rootHandleCount_;
}

void GenerationalAllocatorWithGC::unlinkRootHandle(RootHandle *handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (handle->prev_) {
        handle->prev_->next_ = handle->next_;
    } else {
        rootHandles_ = handle->next_;
    }
    if (handle->next_) {
        handle->next_->prev_ = handle->prev_;
    }
    handle->prev_ = handle->next_ = nullptr;
    --rootHandleCount_;
}

void GenerationalAllocatorWithGC::forEachRootSourceUnlocked(
    const std::function<void(
        std::string_view name, const std::function<void(const RefRelocator &)> &trace)> &visit) {
    for (const auto &entry : externalRootTracers_) {
        visit(entry.name, entry.tracer);
    }
    for (RootHandle *handle = rootHandles_; handle != nullptr; handle = handle->next_) {
        visit(handle->name_, [handle](const RefRelocator &relocate) { handle->trace(relocate); });
    }
}

void GenerationalAllocatorWithGC::unregisterExternalRootTracer(const void *owner) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(externalRootTracers_, [owner](const auto &entry) {
        return entry.owner == owner;
    });
}

void GenerationalAllocatorWithGC::publishSafepointSlowPathUnlocked() {
    // The one predicate the schedulers read before they enter the allocator (gen.h).
    detail::autoSpaceSafepointSlowPath.store(
        debugConfig_.stressEveryNAllocations != 0 || debugConfig_.stressEveryNSafepoints != 0 ||
            pendingSafepointCollection_ != CollectionKind::None,
        std::memory_order_release);
}

namespace {

// Marks the allocator as standing at a safepoint for the life of the guard.
class SafepointScope {
  public:
    explicit SafepointScope(bool &flag) : flag_(flag), previous_(flag) { flag_ = true; }
    ~SafepointScope() { flag_ = previous_; }

  private:
    bool &flag_;
    bool previous_;
};

} // namespace

void GenerationalAllocatorWithGC::safepoint(std::string_view reason) {
#ifndef NDEBUG
    // Before the inhibit check and before any collection: the invariant the observer watches
    // is about what is open while Camel code runs, not about whether this safepoint collects.
    observeSafepoint(reason);
    AllocationDebugScope debugScope;
#endif
    CollectionKind requested = CollectionKind::None;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        SafepointScope atSafepoint(atSafepoint_);
        ++stats_.safepoints;
        if (debugConfig_.stressEveryNSafepoints != 0 &&
            stats_.safepoints % debugConfig_.stressEveryNSafepoints == 0) {
            requestStressCollectionUnlocked("safepoint interval");
        }
        if (detail::nativeCodeDepth.load(std::memory_order_relaxed) != 0) [[unlikely]] {
            throw std::logic_error(
                std::format(
                    "GC invariant violated: safepoint '{}' reached while JIT-compiled code is "
                    "on the stack (native frames have no stack maps)",
                    reason));
        }
        if (collectionInhibit_.load() != 0) {
            // A NoCollectionScope is open: native code holds raw pointers across this
            // safepoint. Whatever was asked for stays pending.
            ++stats_.inhibitedSafepoints;
            return;
        }

        requested                       = pendingSafepointCollection_;
        pendingSafepointCollection_     = CollectionKind::None;
        explicitCollectionPending_.store(false, std::memory_order_relaxed);
        const std::string_view gcReason = reason.empty() ? std::string_view{"safepoint"} : reason;
        collectAtSafepointUnlocked(requested, gcReason);
        pendingCause_ = {};
        publishSafepointSlowPathUnlocked();
    }
    // The collection is over and the allocator unlocked: release what the wrappers it
    // found dead were holding (see ForeignResourceObject::finalize), then start the next
    // pacing window from what remains.
    runDeferredReleases();
    if (requested != CollectionKind::None) {
        noteBlockBytesAfterDeferredReleases();
    }
}

void GenerationalAllocatorWithGC::majorGC() {
#ifndef NDEBUG
    observeSafepoint("manual major GC");
    AllocationDebugScope debugScope;
#endif
    {
        std::lock_guard<std::mutex> lock(mutex_);
        SafepointScope atSafepoint(atSafepoint_);
        ++stats_.safepoints;
        requestCollectionAtSafepointUnlocked(CollectionKind::Major, "manual major GC");
        CollectionKind requested    = pendingSafepointCollection_;
        pendingSafepointCollection_ = CollectionKind::None;
        explicitCollectionPending_.store(false, std::memory_order_relaxed);
        collectAtSafepointUnlocked(requested, "manual major GC");
        pendingCause_ = {};
        publishSafepointSlowPathUnlocked();
    }
    // The collection is over and the allocator unlocked: release what the wrappers it
    // found dead were holding (see ForeignResourceObject::finalize), then start the next
    // pacing window from what remains.
    runDeferredReleases();
    noteBlockBytesAfterDeferredReleases();
}

void *GenerationalAllocatorWithGC::allocUnlocked(size_t payloadSize, size_t align) {
    // The same check the two segment allocators make in every build: a slot is written at the
    // alignment of a `slot_t` throughout the collected heap, so a caller asking for another one
    // would get a store that is not a single store.
    GUARD(align == alignof(slot_t), "Alignment other than 8 bytes is not supported");
    ++stats_.allocations;
    if (debugConfig_.stressEveryNAllocations != 0 &&
        stats_.allocations % debugConfig_.stressEveryNAllocations == 0) {
        requestStressCollectionUnlocked("allocation interval");
    }

    // Large objects use the large-object allocator directly.
    if (UNLIKELY(payloadSize > largeObjThreshold_)) {
        return allocLargeUnlocked(payloadSize, align);
    }

    return allocElderUnlocked(payloadSize, align);
}

size_t GenerationalAllocatorWithGC::oldBytesHeldUnlocked() const {
    if (countMode_) {
        // Count mode: the pages the caches hold (each page counted whole, 64 KiB -- a page's
        // blocks are not summed per thread), the large values, and the live data blocks.
        return countValues_.heldBytes() + largeLiveBytes_ + largeBytesSinceSweep_ +
               camel::core::mm::blockBytesLive();
    }
    return elderGenSpace_.usage().usedBytes + largeLiveBytes_ + largeBytesSinceSweep_ +
           camel::core::mm::blockBytesLive();
}

size_t GenerationalAllocatorWithGC::blockBytesGrowthUnlocked() const {
    const size_t live = camel::core::mm::blockBytesLive();
    return live > blockBytesAtCollection_ ? live - blockBytesAtCollection_ : 0;
}

bool GenerationalAllocatorWithGC::valueVolumeAsksForCollection() const {
    // A collection paced by the bytes the value spaces took since the last one can bound what
    // those bytes hold only in MarkSweep, where the collection marks and sweeps the values. In
    // Count mode a value dies when its count reaches zero, so the spaces hold no garbage of
    // theirs to bound, and the collection such a request would run sweeps the graph space alone
    // (majorGCUnlocked, Count branch) -- which is paced by its own budget (GCGraphManager's
    // noteGrowth, --gc graph_mb). The three value-volume budgets ask nothing there.
    return collectorMode() != CollectorMode::Count;
}

void GenerationalAllocatorWithGC::checkBlockBytes(size_t bytes) {
    // Without a limit there is nothing to count: a block taken by a Count-mode array (or any
    // block-space allocation) costs no lock here.
    if (LIKELY(heapLimitBytes_ == 0)) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    checkHeapLimitUnlocked(bytes);
}

void GenerationalAllocatorWithGC::checkHeapLimitUnlocked(size_t requestBytes) {
    if (LIKELY(heapLimitBytes_ == 0)) {
        return;
    }
    const size_t held = oldBytesHeldUnlocked();
    if (LIKELY(held + requestBytes <= heapLimitBytes_)) {
        return;
    }
    // Over the limit. Part of what is held may be garbage, but nothing can be collected here
    // (an allocation site is no safepoint), so the allocation is let through and a major
    // collection is asked for; the safepoint that runs it fails if the limit is still
    // exceeded afterwards. What is refused on the spot is what no collection can make fit (a
    // request larger than the limit) and a run past one and a half times the limit before any
    // safepoint is reached.
    if (requestBytes > heapLimitBytes_ ||
        held + requestBytes > heapLimitBytes_ + heapLimitBytes_ / 2) {
        throw MemoryExhausted(
            "auto",
            "run-time values",
            requestBytes,
            held,
            heapLimitBytes_,
            kHeapLimitSetting);
    }
    if (!heapLimitExceeded_) {
        heapLimitExceeded_ = true;
        heapLimitRequest_  = requestBytes;
        requestCollectionAtSafepointUnlocked(CollectionKind::Major, kCauseHeapLimit);
    }
}

void *GenerationalAllocatorWithGC::allocLargeUnlocked(size_t payloadSize, size_t align) {
    checkHeapLimitUnlocked(payloadSize);
    // The large-object space takes its blocks from the host and has no limit of its own: a
    // failure here is the host running out of memory. It is told as such, with the volume the
    // space holds, instead of as a bare std::bad_alloc.
    void *ptr = nullptr;
    try {
        ptr = largeObjSpace_.alloc(payloadSize, align);
    } catch (const std::bad_alloc &) {
        ptr = nullptr;
    }
    if (UNLIKELY(!ptr)) {
        throw MemoryExhausted(
            "auto",
            "run-time values",
            payloadSize,
            oldBytesHeldUnlocked(),
            0,
            {});
    }
    // A large block has no allocator header: what names a large object is the kind it states. The
    // type table holds the elder space's objects, so no entry here stands for one of these.
    // Large objects never exhaust a space, so pace their reclamation by volume:
    // once the budget is spent, ask for a major collection at the next safepoint. The request is
    // made once per pending collection, as allocElderUnlocked() makes it: a program whose arrays
    // are hundreds of megabytes spends the budget on every large allocation after the first, and
    // asking again for a collection that is already pending asks for nothing new -- it only counts
    // the same pressure again in deferredCollections.
    largeBytesSinceSweep_ += payloadSize;
    stats_.largeBytesAllocated += payloadSize;
    stats_.largeHighWaterMark =
        std::max(stats_.largeHighWaterMark, largeLiveBytes_ + largeBytesSinceSweep_);
    if (valueVolumeAsksForCollection() &&
        largeBytesSinceSweep_ + blockBytesGrowthUnlocked() >= largeObjBudget_ &&
        pendingSafepointCollection_ != CollectionKind::Major) {
        requestCollectionAtSafepointUnlocked(CollectionKind::Major, kCauseLargeBudget);
    }
    return ptr;
}

void *GenerationalAllocatorWithGC::allocElderUnlocked(size_t payloadSize, size_t align) {
    checkHeapLimitUnlocked(payloadSize);
    // The elder space grows by segments when no block fits, so this neither fails (short of
    // the host refusing memory, which the space reports as MemoryExhausted) nor collects:
    // an allocation site is not a safepoint, and the caller can hold objects that no root
    // reaches yet. Array::create, for one, allocates the Array and then its backing store; a
    // sweep during the second allocation would free the first.
    //
    // Collections are paced by volume instead, as for large objects: once the space took its
    // budget since the last sweep, a major collection is asked for at the next safepoint. The
    // budget follows what the sweep left alive (sweepOldGen), so a program whose elder space
    // is full of live objects is not marked again and again for nothing.
    void *ptr = elderGenSpace_.alloc(payloadSize, align);
    elderBytesSinceSweep_ += payloadSize;
    stats_.elderBytesAllocated += payloadSize;
    // The space may hand out an address a dead object used; a stale entry would name the new object
    // with the dead one's type.
    objectTypes_.erase(static_cast<rtdata::Object *>(ptr));
    if (valueVolumeAsksForCollection() &&
        UNLIKELY(elderBytesSinceSweep_ + blockBytesGrowthUnlocked() >= elderBudget_) &&
        pendingSafepointCollection_ != CollectionKind::Major) {
        requestCollectionAtSafepointUnlocked(CollectionKind::Major, kCauseElderExhausted);
    }
    return ptr;
}

void GenerationalAllocatorWithGC::requestStressCollectionUnlocked(std::string_view reason) {
    requestCollectionAtSafepointUnlocked(debugConfig_.stressCollection, reason);
}

void GenerationalAllocatorWithGC::requestCollectionAtSafepointUnlocked(
    CollectionKind kind, std::string_view reason) {
    if (kind == CollectionKind::None) {
        return;
    }
    ++stats_.deferredCollections;
    if (pendingSafepointCollection_ == CollectionKind::None) {
        pendingCause_ = reason;
        if (reason == kCauseLargeBudget) {
            ++stats_.largeBudgetRequests;
        } else if (reason == kCauseElderExhausted) {
            ++stats_.elderExhaustedRequests;
        } else if (reason == kCauseElderBlockBudget) {
            ++stats_.elderBlockBudgetRequests;
        } else {
            ++stats_.otherRequests;
        }
    }
    pendingSafepointCollection_ = kind;
    // The request waits for an explicit safepoint, where the roots the program holds are known, so
    // publish that pending work to scheduler-level safepoint polls.
    detail::autoSpaceSafepointSlowPath.store(true, std::memory_order_release);
}

void GenerationalAllocatorWithGC::collectAtSafepointUnlocked(
    CollectionKind kind, std::string_view reason) {
    if (kind == CollectionKind::None) {
        return;
    }
    // The invariant every holder of a raw object pointer relies on: objects are moved and
    // freed at safepoints only. Checked in release builds too; it costs one test per
    // collection.
    if (!atSafepoint_) [[unlikely]] {
        throw std::logic_error(
            std::format(
                "GC invariant violated: a collection ({}) was started outside a safepoint",
                reason));
    }
    ++stats_.requestedCollections;

    if (debugConfig_.verifyBeforeGC) {
        throwIfVerificationFailed(verifyHeapUnlocked(), std::format("before {}", reason));
    }

    const auto begin = std::chrono::steady_clock::now();
    try {
        switch (kind) {
        case CollectionKind::Major:
            majorGCUnlocked();
            break;
        case CollectionKind::None:
            break;
        }
    } catch (...) {
        // A collection that throws stops half way: some of its steps have run and some have not, so
        // the marks, the ledger and what the spaces hold no longer agree. The heap is not a heap
        // any more, and the exception travels into ordinary fault handling (`attempt`, a macro
        // evaluation, a per-element fault boundary) as if the program could go on.
        // The one thing a half-collected heap can say is that it stopped, so it is fatal here, and
        // the diagnostics of the process can name what was being collected.
        reportFatalCollectionFailure(kind, reason);
    }
    {
        const auto pause =
            static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - begin)
                                      .count());
        stats_.majorPauseNs += pause;
        stats_.majorPauseMaxNs = std::max(stats_.majorPauseMaxNs, pause);
    }
    // The pacing base is *not* taken here: the finalizers this collection ran only queued the
    // blocks of the arrays they found dead (see Block::releaseFromFinalizer), and those bytes
    // are still live right now. Taking the base before the queue runs would pace the next
    // window against a volume that includes this collection's own garbage; with a workload that
    // recycles the same working set the trigger then needs more and more growth to fire, and the
    // high-water mark climbs as if nothing were ever released. The callers take the base after
    // runDeferredReleases() (see noteBlockBytesAfterDeferredReleases).

    if (heapLimitBytes_ != 0) {
        // A major collection has run. What the heap still holds is alive; if that alone
        // exceeds the limit the program does not fit.
        heapLimitExceeded_ = false;
        if (const size_t held = oldBytesHeldUnlocked(); held > heapLimitBytes_) {
            throw MemoryExhausted(
                "auto",
                "run-time values",
                heapLimitRequest_,
                held,
                heapLimitBytes_,
                kHeapLimitSetting);
        }
    }

    if (debugConfig_.verifyAfterGC) {
        throwIfVerificationFailed(verifyHeapUnlocked(), std::format("after {}", reason));
    }
}

void GenerationalAllocatorWithGC::noteBlockBytesAfterDeferredReleases() {
    // Runs on the collecting thread after the deferred queue has been drained, so the blocks the
    // collection found dead are already out of the live count. Re-read it rather than subtracting
    // per-release amounts: the queue also runs releases queued by earlier work.
    std::lock_guard<std::mutex> lock(mutex_);
    blockBytesAtCollection_ = camel::core::mm::blockBytesLive();
}

void GenerationalAllocatorWithGC::reportFatalCollectionFailure(
    CollectionKind kind, std::string_view reason) {
    const char *what = kind == CollectionKind::Major ? "major" : "unrequested";
    try {
        std::string detail = "an unnamed exception";
        if (std::exception_ptr current = std::current_exception()) {
            try {
                std::rethrow_exception(current);
            } catch (const std::exception &error) {
                detail = error.what();
            } catch (...) {
                // Keep the fallback text.
            }
        }
        std::cerr << std::format(
            "camel: fatal: the {} collection started for '{}' threw ({}); the heap cannot be "
            "used again\n",
            what,
            reason,
            detail);
        std::cerr.flush();
    } catch (...) {
        // Reporting must not hide the stop.
    }
    std::terminate();
}

void GenerationalAllocatorWithGC::majorGCUnlocked() {
    ++stats_.majorCollections;

    if (collectorMode() == CollectorMode::Count) {
        // Count mode: a value dies when its count reaches zero, not when a trace cannot reach it.
        // The graph space still owns Programs and versions, which have no counts, so it is marked
        // and swept; values and their references are left alone. Nothing here sweeps a value, so
        // the bytes the value spaces take do not ask for this collection either
        // (valueVolumeAsksForCollection); the graph space is paced by its own budget.
        //
        // --gc-check counts: the count alone decides a value's lifetime here, so the check is the
        // one place that traces the values, and the graph mark it runs under reaches a value the
        // external-holder rule roots the way any other collection does. A disagreement ends the
        // run there and then: a count that no longer states what the program holds is not a heap
        // the rest of the run can be read on.
        const bool countsCheck = debugConfig_.checkCounts;
        markPhase(countsCheck);
        for (const GraphSweeperEntry &entry : graphSweepers_) {
            entry.sweeper();
        }
        if (countsCheck) {
            const CountsCheckResult counts = reportCountMismatchesUnlocked(true);
            if (counts.premature != 0 || counts.leak != 0) {
                throw std::runtime_error(
                    std::format(
                        "the counts check found {} value(s) whose count disagrees with what is "
                        "reachable: premature={} leak={}",
                        counts.premature + counts.leak,
                        counts.premature,
                        counts.leak));
            }
        }
        return;
    }

    // Mark all reachable objects.
    markPhase(true);

    // The graph space holds Programs and graph versions: the unmarked ones are freed, by every
    // owner that registered a sweeper (one context's collection keeps every context's graphs).
    for (const GraphSweeperEntry &entry : graphSweepers_) {
        entry.sweeper();
    }

    // --gc-check counts: both spaces are still intact and marked, so a reachable value whose count
    // is zero and an unreachable value whose count is still positive can be named.
    if (debugConfig_.checkCounts) {
        reportCountMismatchesUnlocked(false);
    }

    // Sweep old generation (mark-sweep; no compaction here).
    sweepOldGen();

    // Sweep large-object space.
    sweepLargeObjects();
}

GenerationalAllocatorWithGC::CountsCheckResult
GenerationalAllocatorWithGC::reportCountMismatchesUnlocked(bool countMode) const {
    struct Totals {
        uint64_t premature = 0;
        uint64_t leak      = 0;
    };
    std::map<std::string, Totals> byDirectory;
    uint64_t premature = 0;
    uint64_t leak      = 0;
    uint64_t checked   = 0;

    const auto report = [&](rtdata::Object *object, bool isPremature) {
        if (object == nullptr) {
            return;
        }
        // Only a value the value heap counted can disagree with its count: a static value or a
        // region object is owned without a count, so its zero is its ownership, not a release.
        if (!object->isCountedAllocation()) {
            return;
        }
        const uint32_t siteId         = object->allocationSite();
        const rt::AllocationSite site = rt::allocationSite(siteId);
        const bool known              = siteId != 0 && !site.file.empty() && site.file != "unknown";
        const std::string siteLabel =
            known ? std::format("{}:{}", site.file, site.line) : std::string("unknown");
        const std::string directory =
            site.directory.empty() ? std::string("unknown") : std::string(site.directory);
        if (isPremature) {
            ++premature;
            ++byDirectory[directory].premature;
            std::fprintf(
                stderr,
                "[camel] GC counts premature: site=%s directory=%s kind=%u type=%s object=%p "
                "thread=%u\n",
                siteLabel.c_str(),
                directory.c_str(),
                static_cast<unsigned>(object->kind()),
                rtdata::valueKindName(object->kind()),
                static_cast<void *>(object),
                object->owningThread());
        } else {
            ++leak;
            ++byDirectory[directory].leak;
            std::fprintf(
                stderr,
                "[camel] GC counts leak: site=%s directory=%s kind=%u type=%s object=%p "
                "thread=%u\n",
                siteLabel.c_str(),
                directory.c_str(),
                static_cast<unsigned>(object->kind()),
                rtdata::valueKindName(object->kind()),
                static_cast<void *>(object),
                object->owningThread());
        }
    };

    // A value that is unmarked and still counted need not be a leak: a value whose own count
    // already reached zero, waiting for the sweep, still holds its counted children. Keep the
    // remaining count of every unmarked counted value in a side table, start from the values
    // whose count is already zero, and take one count off each reference each of them still
    // holds. A child whose remaining count reaches zero is dead too and continues the chain;
    // only a value with a positive remaining count after that chain stops is reported. This
    // changes only the check: the count, the mark phase and the sweep are left as they are.
    struct Checked {
        rtdata::Object *object;
        bool isPremature;
        size_t unmarkedAt;
    };
    std::vector<Checked> order;
    std::vector<rtdata::Object *> unmarked;
    std::unordered_map<rtdata::Object *, size_t> index;
    std::vector<int32_t> remaining;
    std::vector<size_t> pending;

    forEachLiveValueUnlocked([&](rtdata::Object *object) {
        if (object == nullptr) {
            return;
        }
        // Only a value the value heap counted can disagree with its count: a static value or a
        // region object is owned without a count, so its zero is its ownership, not a release.
        if (!object->isCountedAllocation()) {
            return;
        }
        ++checked;
        if (object->marked()) {
            if (object->count() == 0) {
                order.push_back({object, true, 0});
            }
            return;
        }
        const size_t at = unmarked.size();
        unmarked.push_back(object);
        index.emplace(object, at);
        remaining.push_back(object->count());
        order.push_back({object, false, at});
        if (object->count() == 0) {
            pending.push_back(at);
        }
    });

    const auto trace = [&](rtdata::Object *ref,
                           const type::Type *,
                           const rtdata::RefTraceInfo &) -> rtdata::Object * {
        if (ref != nullptr) {
            const auto it = index.find(ref);
            if (it != index.end()) {
                int32_t &left = remaining[it->second];
                --left;
                if (left == 0) {
                    pending.push_back(it->second);
                }
            }
        }
        return ref;
    };

    // The dead holders are walked with the same `updateRefs` the mark phase uses; they are off
    // that walk, so they carry no slot type and read the layout the value recorded instead.
    for (size_t at = 0; at < pending.size(); ++at) {
        unmarked[pending[at]]->updateRefs(trace, nullptr);
    }

    // Report in the order the live values were visited, so the lines keep their former relative
    // order; only which unmarked values count as leaked has changed.
    for (const Checked &entry : order) {
        if (entry.isPremature) {
            report(entry.object, true);
        } else if (remaining[entry.unmarkedAt] > 0) {
            report(entry.object, false);
        }
    }

    std::fprintf(
        stderr,
        "[camel] GC counts: premature=%llu leak=%llu\n",
        static_cast<unsigned long long>(premature),
        static_cast<unsigned long long>(leak));
    for (const auto &[directory, totals] : byDirectory) {
        std::fprintf(
            stderr,
            "[camel] GC counts directory %s: premature=%llu leak=%llu\n",
            directory.c_str(),
            static_cast<unsigned long long>(totals.premature),
            static_cast<unsigned long long>(totals.leak));
    }
    // The count collector has no trace of its own, so a clean comparison has no other number to
    // show that it ran: it prints how many counted values it put the question to.
    if (countMode && premature == 0 && leak == 0) {
        std::fprintf(
            stderr,
            "[camel] GC counts checked: %llu object(s)\n",
            static_cast<unsigned long long>(checked));
    }
    return CountsCheckResult{premature, leak, checked};
}

void GenerationalAllocatorWithGC::checkCountsAtExit() {
    CountsCheckResult counts{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (collectorMode() != CollectorMode::Count || !debugConfig_.checkCounts) {
            return;
        }
        SafepointScope atSafepoint(atSafepoint_);
        // The same trace a collection makes in this mode: the roots and the live values reach
        // what the run still holds, so a value the program let go with a count left on it is the
        // one thing the trace cannot reach.
        markPhase(true);
        counts = reportCountMismatchesUnlocked(true);
    }
    if (counts.premature == 0 && counts.leak == 0) {
        return;
    }
    std::fprintf(
        stderr,
        "camel: fatal: the counts check at exit found %llu value(s) whose count disagrees with "
        "what is reachable: premature=%llu leak=%llu\n",
        static_cast<unsigned long long>(counts.premature + counts.leak),
        static_cast<unsigned long long>(counts.premature),
        static_cast<unsigned long long>(counts.leak));
    std::fflush(stderr);
    std::terminate();
}

bool GenerationalAllocatorWithGC::isPreciseGCType(const type::Type *objectType) {
    return objectType && objectType->isGCTraced() && objectType->code() != type::TypeCode::Ref;
}

void GenerationalAllocatorWithGC::recordObjectTypeUnlocked(
    rtdata::Object *object, const type::Type *objectType) {
    // The table serves the heap verifier (and is a fallback for a remembered owner that came
    // without a layout). Filling it costs a hash insertion per object marked or promoted, so
    // it is filled only once verification has been asked for. Its key is the object: the space that
    // holds it is the one that can say whether it is an elder object at all.
    if (!recordLayouts_ || !isPreciseGCType(objectType) || !object) {
        return;
    }

    if (countMode_ ? countValues_.contains(object) : elderGenSpace_.contains(object)) {
        objectTypes_[object] = objectType;
    }
}

const type::Type *
GenerationalAllocatorWithGC::knownObjectTypeUnlocked(rtdata::Object *object) const {
    auto it = objectTypes_.find(object);
    return it == objectTypes_.end() ? nullptr : it->second;
}

void GenerationalAllocatorWithGC::finalizeObjects(const std::vector<rtdata::Object *> &objects) {
    for (rtdata::Object *object : objects) {
        if (object == nullptr) {
            continue;
        }
        // The object is being finalized: the references it holds go with it, before the external
        // store is released, so a child that reaches zero only because its owner is collected is
        // seen by the same sweep.
        object->dropReferences(nullptr);
        object->finalizeOnce();
        if (finalizables_.erase(object) != 0) {
            finalizableCount_.fetch_sub(1, std::memory_order_relaxed);
        }
    }
}

void GenerationalAllocatorWithGC::markPhase(bool includeValues) {
    traceValues_ = includeValues;
    // The sizes the sweep and the profiler read come from the kind table, and a kind that was
    // never stated would make the sweep read zero. Stateful check, once, before the first sweep:
    // the kernel's own kinds are stated here, and a module's kind is stated by the first value
    // that class makes.
    static const bool kindsSized = (requireKernelKindsSized(), true);
    (void)kindsSized;
    clearMarks();

    if (!objectRootSets_.empty()) {
        for (const ObjectRootSetEntry &entry : objectRootSets_) {
            if (entry.set == nullptr) {
                continue;
            }
            for (rtdata::Object *root : *entry.set) {
                if (root) {
                    markObject(root, nullptr, traceValues_);
                }
            }
        }
    }
    const RefRelocator markRef = [this](
                                     rtdata::Object *ref,
                                     const type::Type *refType,
                                     const rtdata::RefTraceInfo &) -> rtdata::Object * {
        if (ref) {
            markObject(ref, refType, traceValues_);
        }
        return ref;
    };
    for (const auto &entry : externalRootTracers_) {
        entry.tracer(markRef);
    }
    for (RootHandle *handle = rootHandles_; handle != nullptr; handle = handle->next_) {
        handle->trace(markRef);
    }
}

void GenerationalAllocatorWithGC::clearMarks() {
    elderGenSpace_.iterateObjects([](rtdata::Object *object) { object->unmark(); });
    largeObjSpace_.iterateObjects([](rtdata::Object *object) { object->unmark(); });
    if (countMode_) {
        countValues_.iterateObjects([](rtdata::Object *object) { object->unmark(); });
    }

    // The marks a root path cannot reach: markObject recorded every object it marked, and an object
    // marked through a root set in an earlier cycle may be in no root set now (the contexts clear
    // and refill gcRoots_), so walking the roots cannot find it. Unmark the ledger instead of
    // scanning the whole graph space, and check the address first: an entry whose object was freed
    // and whose address was reused must not be unmarked.
    // Two things are worth stating here, because this replaced a whole-space scan. The bit: this
    // runs from markPhase() alone, as its first statement, so every mark it clears is recomputed in
    // the same cycle before anything reads it -- clearing one too many changes no decision, and the
    // scan existed because clearing too few does. The address: isAllocated() is not about the bit,
    // it is there because a freed address may have been handed out again since, and the record
    // no longer naming it is the difference between a stale pointer and a live object.
    std::vector<rtdata::Object *> unmarkedLedger;
    unmarkedLedger.reserve(markedSinceClear_.size());
    for (rtdata::Object *marked : markedSinceClear_) {
        if (marked != nullptr && graphSpace().isAllocated(marked)) {
            unmarkedLedger.push_back(marked);
            marked->unmark();
        }
    }
    markedSinceClear_.clear();

    // --gc-check mark compares the ledger with the whole-space scan it replaced. Off by default:
    // the scan is the cost the ledger exists to avoid, so this is a check and not a fallback --
    // a survivor is reported, never repaired by clearing more.
    if (debugConfig_.checkMarks) {
        size_t survivors = 0;
        graphSpace().iterateAllocated([&survivors](void *payload, size_t blockBytes) {
            if (!static_cast<rtdata::Object *>(payload)->marked()) {
                return;
            }
            ++survivors;
            if (survivors <= 8) {
                std::fprintf(
                    stderr,
                    "[gc] mark check: graph-space object survived the ledger: block=%p size=%zu\n",
                    payload,
                    blockBytes);
            }
        });
        std::fprintf(
            stderr,
            "[gc] mark check: ledger=%zu survivors=%zu %s\n",
            unmarkedLedger.size(),
            survivors,
            survivors == 0 ? "P==W" : "P!=W");
    }

    for (const ObjectRootSetEntry &entry : objectRootSets_) {
        if (entry.set == nullptr) {
            continue;
        }
        for (rtdata::Object *root : *entry.set) {
            if (!root) {
                continue;
            }
            // The walks above clear every mark in the spaces the mode's values live in (elder and
            // large in mark-sweep, count and large in count mode); this clears the marks of the
            // roots that live anywhere else (young space, graph space).
            if (elderGenSpace_.contains(root) || largeObjSpace_.contains(root) ||
                (countMode_ && countValues_.contains(root))) {
                continue;
            }
            root->unmark();
        }
    }
}

void GenerationalAllocatorWithGC::forEachLiveValueUnlocked(
    const std::function<void(rtdata::Object *)> &visit) const {
    // Count mode has no young generation: a counted value lives in the count space or the
    // large-object space (allocator selection, gen.cpp). The count-mismatch check and the graph
    // space's external-holder rule walk exactly the spaces the mode's values live in; the other
    // value spaces hold nothing in that mode.
    if (countMode_) {
        countValues_.iterateObjects(visit);
        largeObjSpace_.iterateObjects(visit);
        return;
    }
    elderGenSpace_.iterateObjects(visit);
    largeObjSpace_.iterateObjects(visit);
}

bool GenerationalAllocatorWithGC::valueSpaceHolds(void *pointer) const {
    // The question the mark walks ask of each space, asked once for the mode: a word a type does
    // not name is an object when a space that holds this mode's values holds it.
    if (largeObjSpace_.contains(pointer)) {
        return true;
    }
    return countMode_ ? countValues_.contains(pointer) : elderGenSpace_.contains(pointer);
}

GradedReadings GenerationalAllocatorWithGC::countSpaceReadings() const {
    return countValues_.readings();
}

void GenerationalAllocatorWithGC::settleCountedValues() { countValues_.settleCurrentThread(); }

void GenerationalAllocatorWithGC::releaseCountedSpaceAtExit() { countValues_.releaseIdleAtExit(); }

void GenerationalAllocatorWithGC::markValueClosure(
    rtdata::Object *root, const camel::core::type::Type *type) {
    markObject(root, type, /*includeValues=*/true);
}

void GenerationalAllocatorWithGC::markObject(
    rtdata::Object *obj, const type::Type *objType, bool includeValues) {
    if (!obj)
        return;

    std::vector<TraceEntry> markStack;
    markStack.push_back(TraceEntry{obj, objType});

    while (!markStack.empty()) {
        TraceEntry entry        = markStack.back();
        rtdata::Object *current = entry.object;
        markStack.pop_back();

        if (!current)
            continue;

        // In count mode the value lifetime is not traced: only the graph space (Programs, their
        // versions and the environment tables) is marked, so its sweeper can free what no root
        // reaches. A value root the external-holder rule found is marked with its closure
        // (`markValueClosure`), which is the one path that traces values in count mode.
        if (!includeValues && !graphSpace().isAllocated(current))
            continue;

        if (current->marked())
            continue;

        current->mark();
        markedSinceClear_.insert(current);
        recordObjectTypeUnlocked(current, entry.type);

        // The parent layout supplies refType wherever static slot metadata is available.
        current->updateRefs(
            [&markStack](
                rtdata::Object *ref,
                const type::Type *refType,
                const rtdata::RefTraceInfo &) -> rtdata::Object * {
                if (ref) {
                    markStack.push_back(TraceEntry{ref, refType});
                }
                return ref;
            },
            entry.type);
    }
}

void GenerationalAllocatorWithGC::sweepOldGen() {
    std::vector<rtdata::Object *> unreachable;
    size_t liveBlockBytes          = 0;
    const uint64_t sweepGeneration = blockSweepGeneration_++;

    size_t survived     = 0;
    size_t valuesWalked = 0;
    elderGenSpace_.iterateObjects(
        [&unreachable, &liveBlockBytes, sweepGeneration, &survived, &valuesWalked](
            rtdata::Object *object) {
            ++valuesWalked;
#ifndef NDEBUG
            // Every object in this space is a value, so its kind states its size: a kind nobody
            // stated would make the release below read zero. The graph space is not asked this --
            // a Program and a GCGraph derive from Object but state no kind.
            GUARD(
                object->kind() != rtdata::ValueKind::Unknown,
                "a value in the elder space states no kind");
#endif
            if (!object->marked()) {
                unreachable.push_back(object);
            } else {
                ++survived;
                // The blocks the survivors still hold: only a major collection can release
                // them, so they are the base of the next promoted-block budget. A block can be
                // reached through several views; count it once, by identity.
                Block *block = object->heldBlock();
                if (block != nullptr && block->claimSweepGeneration(sweepGeneration)) {
                    liveBlockBytes += block->bytes();
                }
            }
        });

#ifndef NDEBUG
    // The walk hands over every allocated object once, and the two answers it can give -- release
    // it, or keep it -- add up to what it saw. A mismatch means a visit was lost or counted twice,
    // and the space would keep a dead object or free a live one.
    GUARD(
        valuesWalked == unreachable.size() + survived,
        "the elder sweep did not account for every object it visited");
#endif
    stats_.freedElderObjects += unreachable.size();
    finalizeObjects(unreachable);
    // The sweep states each object's payload size, derived from its kind and its own fields; the
    // release compares that statement with the header the allocation wrote, so a derivation that no
    // longer matches the allocation never takes the wrong number of bytes out of the space.
    std::vector<FreeRequest> release;
    release.reserve(unreachable.size());
    for (rtdata::Object *object : unreachable) {
        objectTypes_.erase(object);
        release.push_back(FreeRequest{object, sizeForFree(object->kind(), object)});
    }
    elderGenSpace_.freeBulk(release);
    // The next budget: the floor, or the growth percentage of what is left alive (the rule
    // of the large-object space, see sweepLargeObjects).
    elderBytesSinceSweep_ = 0;
    elderLiveBytes_       = elderGenSpace_.usage().usedBytes;
    const size_t growth   = elderLiveBytes_ / 100 * largeObjGrowthPercent_ +
                            elderLiveBytes_ % 100 * largeObjGrowthPercent_ / 100;
    elderBudget_          = std::max(elderMinBudget_, growth);
    // The same rule for the blocks held by promoted values: the floor, or the growth
    // percentage of the block bytes this sweep left in the elder space. The bytes promoted
    // since the sweep are what can have turned into garbage that only the next major can free.
    elderBlockBytesSinceSweep_ = 0;
    elderBlockLiveBytes_       = liveBlockBytes;
    const size_t blockGrowth   = liveBlockBytes / 100 * largeObjGrowthPercent_ +
                                 liveBlockBytes % 100 * largeObjGrowthPercent_ / 100;
    elderBlockBudget_          = std::max(largeObjMinBudget_, blockGrowth);
}

void GenerationalAllocatorWithGC::sweepLargeObjects() {
    std::vector<rtdata::Object *> unreachable;
    size_t survived     = 0;
    size_t valuesWalked = 0;

    largeObjSpace_.iterateObjects([&unreachable, &survived, &valuesWalked](rtdata::Object *object) {
        ++valuesWalked;
#ifndef NDEBUG
        // Every object this space holds is a value, so its kind names the class whose `sizeof`
        // its size is derived from: kind 0 has no class and the release below would abort on it,
        // here rather than after the mark phase has already decided what to free.
        GUARD(
            object->kind() != rtdata::ValueKind::Unknown,
            "a value in the large-object space states no kind");
#endif
        if (!object->marked()) {
            unreachable.push_back(object);
        } else {
            ++survived;
        }
    });

#ifndef NDEBUG
    GUARD(
        valuesWalked == unreachable.size() + survived,
        "the large-object sweep did not account for every object it visited");
#endif
    stats_.freedLargeObjects += unreachable.size();
    finalizeObjects(unreachable);
    // Same shape as the elder sweep: the size is derived from the object's kind and its own fields,
    // and the release checks it against the header the allocation wrote.
    std::vector<FreeRequest> release;
    release.reserve(unreachable.size());
    for (rtdata::Object *object : unreachable) {
        release.push_back(FreeRequest{object, sizeForFree(object->kind(), object)});
    }
    largeObjSpace_.freeBulk(release);

    // The next budget scales with the surviving large-object volume, so the amortized cost of
    // collecting stays proportional to allocation: with a growth of g percent a program whose
    // live volume is L is collected once per L * g / 100 bytes it allocates, and holds at most
    // L * (1 + g / 100) plus what it allocates between the request and the next safepoint.
    size_t liveBytes   = 0;
    size_t liveObjects = 0;
    largeObjSpace_.iterateObjects([&](rtdata::Object *object) {
        liveBytes += sizeForFree(object->kind(), object);
        ++liveObjects;
    });
    const size_t heldBefore   = largeLiveBytes_ + largeBytesSinceSweep_;
    const size_t sinceSweep   = largeBytesSinceSweep_;
    const size_t budgetBefore = largeObjBudget_;
    largeBytesSinceSweep_     = 0;
    largeLiveBytes_           = liveBytes;
    // live * percent / 100, split so that it neither overflows nor rounds (100 gives live).
    const size_t growth =
        liveBytes / 100 * largeObjGrowthPercent_ + liveBytes % 100 * largeObjGrowthPercent_ / 100;
    largeObjBudget_ = std::max(largeObjMinBudget_, growth);
    if (statsLevel_ >= 2) {
        std::cerr << std::format(
            "[camel] gc collection: n={} cause=\"{}\" budget_mb={:.1f} since_sweep_mb={:.1f} "
            "large_before_mb={:.1f} large_live_mb={:.1f} large_live_objects={} "
            "freed_large_objects={} next_budget_mb={:.1f} blocks_created={} blocks_freed={} "
            "deferred_pending={}\n",
            stats_.majorCollections,
            pendingCause_.empty() ? std::string_view{"explicit"} : pendingCause_,
            megabytes(budgetBefore),
            megabytes(sinceSweep),
            megabytes(heldBefore),
            megabytes(liveBytes),
            liveObjects,
            unreachable.size(),
            megabytes(largeObjBudget_),
            // The block space's two totals at this collection, and what the deferral queue holds
            // right now: two of these lines are a reading about deltas, not about a moment.
            blockCreations(),
            blockFrees(),
            deferredReleasePendingCount());
    }
}

void GenerationalAllocatorWithGC::setStatsLevel(int level) {
    std::lock_guard<std::mutex> lock(mutex_);
    statsLevel_ = level;
}

void GenerationalAllocatorWithGC::reportStats(std::ostream &os) const {
    const RuntimeStats s = stats();
    os << std::format(
        "[camel] gc: major={} requested={} deferred={} by_large_budget={} by_elder_exhausted={} "
        "by_elder_block_budget={} "
        "by_other={} alloc_elder_mb={:.1f} alloc_large_mb={:.1f} large_live_mb={:.1f} "
        "large_high_water_mb={:.1f} budget_mb={:.1f} growth_percent={} "
        "elder_live_mb={:.1f} elder_reserved_mb={:.1f} elder_segments={} "
        "elder_block_live_mb={:.1f} elder_block_budget_mb={:.1f} "
        "major_pause_ms={:.2f} major_pause_max_ms={:.3f}\n",
        s.majorCollections,
        s.requestedCollections,
        s.deferredCollections,
        s.largeBudgetRequests,
        s.elderExhaustedRequests,
        s.elderBlockBudgetRequests,
        s.otherRequests,
        megabytes(s.elderBytesAllocated),
        megabytes(s.largeBytesAllocated),
        megabytes(s.largeLiveBytes),
        megabytes(s.largeHighWaterMark),
        megabytes(s.largeBudgetBytes),
        s.largeGrowthPercent,
        megabytes(s.elderLiveBytes),
        megabytes(s.elderReservedBytes),
        s.elderSegments,
        megabytes(s.elderBlockLiveBytes),
        megabytes(s.elderBlockBudgetBytes),
        static_cast<double>(s.majorPauseNs) / 1e6,
        static_cast<double>(s.majorPauseMaxNs) / 1e6);
}

} // namespace camel::core::mm
