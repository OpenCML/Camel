// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "allocator.h"
#include "camel/utils/brpred.h"
#include "growable.h"
#include "large_obj.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace camel::core::mm {

/// One size class of a graded space: the block a stated payload size takes.
struct GradedClass {
    size_t classBytes = 0;
    size_t capacity   = 0; // blocks a page of the class holds (after the page header)
};

/// What one graded space has done and holds. Read by the allocator's own owner (the heap-limit
/// reading, the stats line) and by tests that pin the allocator's shape: the number of pages it
/// holds decides the heap limit, `lockEntries` counts the process-wide locks it took, so a tight
/// make-and-drop loop can be shown to take a constant number of them.
struct GradedReadings {
    size_t segments          = 0; // 4 MiB segments mapped from the OS (pooled ones included)
    size_t mappedBytes       = 0; // segments * kSegmentBytes
    size_t pagesHeld         = 0; // pages a cache owns, retained empty pages included
    size_t heldBytes         = 0; // pagesHeld * kPageBytes -- what the heap limit counts
    size_t handedOutBytes    = 0; // class bytes of the blocks handed out and not yet given back
    size_t requestedBytes    = 0; // payload bytes asked for over the space's life
    size_t retainedEmpty     = 0; // empty pages a cache keeps for its next make
    size_t pooledSegments    = 0; // fully empty segments kept mapped for the next page
    size_t caches            = 0; // thread caches the space knows (parked ones included)
    size_t parkedCaches      = 0; // caches on the free-cache table, taken by the next new thread
    uint64_t allocations     = 0; // blocks handed out in the space's life
    uint64_t frees           = 0; // blocks given back in the space's life
    uint64_t pagesAcquired   = 0; // pages taken for a cache
    uint64_t pagesReturned   = 0; // pages given back to the pool
    uint64_t deferredQueued  = 0; // blocks another thread handed to a page's owner
    uint64_t deferredDrained = 0; // blocks the owner took back out of its queues
    uint64_t quarantineBytes = 0; // ASAN build only: bytes held back before a block is reused
    uint64_t lockEntries     = 0; // process-wide lock entries (page pool, cache table)
};

/// A size-classed allocator for one family of equally aligned blocks.
///
/// Memory is mapped in 4 MiB segments and cut into 64 KiB pages aligned to 64 KiB; a page is
/// owned by one thread's cache for its whole life and holds blocks of one class. A thread keeps,
/// per class, the pages with room in them, the pages it filled, and one empty page; a page that
/// becomes empty while that slot is taken goes back to the pool, and a segment goes back to the OS
/// only when it is wholly empty and the pool is over its cap. A block released by a thread other
/// than its page's owner is pushed onto the owner's per-class deferred queue and only the owner
/// moves it into its page, so a page's free list and its used count are one thread's to write.
///
/// A destroyed instance may be used from the calling thread only: a cache another thread holds
/// names the space it belongs to.
class GradedAllocator final : public IAllocator {
  public:
    static constexpr size_t kPageBytes       = 64 * KB;
    static constexpr size_t kPageHeaderBytes = 128;
    static constexpr size_t kSegmentBytes    = 4 * MB;
    static constexpr size_t kPagesPerSegment = kSegmentBytes / kPageBytes;
    static constexpr size_t kMaxSegments     = 4096;
    /// Fully empty segments kept mapped for the next page request, per space: 16 MiB. Beyond
    /// that an empty segment is unmapped, and a page request maps a new one.
    static constexpr size_t kMaxPooledSegments = 4;

    struct Config {
        const char *name        = "graded";
        const char *holds       = "graded blocks";
        const char *debugRegion = nullptr; // allocation-breakpoint region, null for none
        std::vector<size_t> classSizes;
        size_t alignment = alignof(slot_t);
        /// Limit on the mapped bytes (0: none). A page request past it throws MemoryExhausted.
        size_t limitBytes        = 0;
        const char *limitSetting = "";
    };

    explicit GradedAllocator(Config config);
    ~GradedAllocator() override;

    GradedAllocator(const GradedAllocator &)            = delete;
    GradedAllocator &operator=(const GradedAllocator &) = delete;

    void *alloc(size_t size, size_t align = alignof(slot_t)) override;
    void free(void *payload, size_t payloadSize) override;
    void freeBulk(const std::vector<FreeRequest> &requests) override;
    bool contains(void *ptr) const override;
    size_t available() const override;
    void iterateAllocated(
        const std::function<void(void *payload, size_t blockBytes)> &visitor) const override;
    void iterateObjects(
        const std::function<void(camel::core::rtdata::Object *)> &visitor) const override;

    GradedReadings readings() const;
    size_t mappedBytes() const noexcept { return mappedBytes_.load(std::memory_order_relaxed); }
    size_t heldBytes() const noexcept { return heldBytes_.load(std::memory_order_relaxed); }
    const char *name() const noexcept { return name_; }
    size_t alignment() const noexcept { return alignment_; }
    size_t classCount() const noexcept { return classes_.size(); }
    GradedClass classAt(size_t index) const noexcept { return classes_[index]; }
    /// The class a stated payload size takes, the same answer an allocation and a release get.
    /// Returns classes_.size() for a payload no class holds.
    size_t classIndexFor(size_t payloadSize) const noexcept;

    /// Drains the calling thread's cache and gives its empty pages back to the pool (a page with
    /// a block in it stays with its owner cache). A thread's exit does the same before parking
    /// the cache on the space's free-cache table.
    void settleCurrentThread();
    /// Run exit: settles every cache the space knows (the calling thread's and the parked ones),
    /// gives the empty pages back and unmaps the pooled segments. A cache left with no page is
    /// destroyed. What is still held by a live block stays mapped.
    void releaseIdleAtExit();

    /// The value size classes: 8..128 by 8, then per doubling eight steps of a sixteenth of the
    /// lower power of two (144..256 by 16, 288..512 by 32, ...), up to `largest`.
    static std::vector<size_t> valueClassSizes(size_t largest);

  private:
    struct PageHeader;
    struct Segment;
    struct ThreadCache;
    struct ClassState;
    struct TlsSlot;
    struct TlsState;
    struct QuarantineEntry {
        void *payload    = nullptr;
        PageHeader *page = nullptr;
        uint32_t size    = 0;
    };

    static TlsState &tlsState();
    static PageHeader *pageOf(void *payload) noexcept;

    ThreadCache *currentCache();
    ThreadCache *currentCacheSlow();
    ThreadCache *newCache();
    void destroyCache(ThreadCache *cache);
    bool cacheHasPages(const ThreadCache *cache) const;
    void threadExit(ThreadCache *cache);
    void settleCacheLocked(ThreadCache *cache);

    void *allocSlowLocked(ThreadCache *cache, size_t classIndex);
    void *popBlockLocked(ThreadCache *cache, PageHeader *page, size_t classIndex);
    void pushAvailLocked(ClassState &state, PageHeader *page);
    void unlinkLocked(ClassState &state, PageHeader *page);
    void recycleLocked(ThreadCache *cache, PageHeader *page, void *payload, size_t size);
    void pageEmptiedLocked(ThreadCache *cache, PageHeader *page);
    void deferBlock(ThreadCache *owner, size_t classIndex, void *payload, size_t size);
    void drainDeferredLocked(ThreadCache *cache, size_t classIndex);

    PageHeader *takePageLocked(ThreadCache *cache, size_t classIndex);
    void returnPageLocked(ThreadCache *cache, PageHeader *page);
    Segment *mapSegmentLocked();
    void unmapSegmentLocked(Segment *segment);

    void quarantineFreeLocked(PageHeader *page, void *payload, size_t size);
    void flushQuarantineLocked(size_t targetBytes);
    size_t handedOutBytes() const;

    const char *name_;
    const char *holds_;
    const char *debugRegion_;
    const char *limitSetting_;
    size_t alignment_;
    size_t limitBytes_;
    std::vector<GradedClass> classes_;
    std::vector<size_t> classSizes_;
    uint32_t tlsSlot_  = 0;
    uint64_t tlsEpoch_ = 0; // the acquisition this space's TLS slot was made for

    mutable std::mutex poolMutex_;   // segments, page pool, segment pool
    mutable std::mutex cachesMutex_; // the free-cache table and the list of caches
    mutable std::mutex asanMutex_;   // the ASAN build's one lock: every operation takes it

    // Under poolMutex_.
    std::vector<Segment *> segments_;
    std::vector<PageHeader *> freePages_;
    std::vector<Segment *> pooledSegments_;

    // The mapped segment bases, dense from slot 0 and zero after the last one: the lock-free
    // answer `contains` gives, the question a slot's content classification asks of every call
    // whose result is dropped (camel/core/rtdata/slot_contract.cpp). Written under poolMutex_ (a
    // mapped segment takes the first empty slot, an unmapped one gives the last slot's base to
    // its own and clears that last slot); read without the lock. A reader that sees a base just
    // cleared only compares addresses -- never dereferences -- so a stale entry says "inside a
    // segment that was unmapped", which no live block is.
    std::atomic<uintptr_t> segmentBases_[kMaxSegments]{};

    // Under cachesMutex_.
    ThreadCache *parkedCaches_ = nullptr;
    ThreadCache *liveCaches_   = nullptr;

    // Readings; atomics so a reading never needs the lock the operations take.
    std::atomic<size_t> mappedBytes_{0};
    std::atomic<size_t> heldBytes_{0};
    std::atomic<size_t> retainedEmpty_{0};
    std::atomic<uint64_t> pagesAcquired_{0};
    std::atomic<uint64_t> pagesReturned_{0};
    std::atomic<uint64_t> lockEntries_{0};
    // Space-lifetime totals of the cross-thread queue: blocks another thread handed to a page's
    // owner, and blocks the owner took back out. Not per cache: a cache that ends empty is
    // destroyed, and what crossed threads is a statement about the space, not about one thread.
    std::atomic<uint64_t> deferredQueued_{0};
    std::atomic<uint64_t> deferredDrained_{0};
    std::atomic<size_t> parkedCacheCount_{0};
    size_t liveCacheCount_ = 0; // under cachesMutex_: caches in liveCaches_

    // ASAN build only: blocks handed back wait here before they rejoin a page's free list, so a
    // use after a release is read by the sanitizer. Under asanMutex_.
    std::vector<QuarantineEntry> quarantine_;
    size_t quarantineBytes_                       = 0;
    size_t quarantineHead_                        = 0;
    static constexpr size_t kQuarantineLimitBytes = 64 * MB;

    void noteLock() noexcept { lockEntries_.fetch_add(1, std::memory_order_relaxed); }
};

/// The data block space: payloads up to 4 KiB from a 64-byte class graded allocator, the rest
/// from the large-object space with the same 64-byte alignment. A block is the allocation itself
/// (its data pointer is the block pointer), so the 64 bytes the old layout spent on aligning the
/// payload are gone; blocks are freed when their holder count reaches zero, in both collector
/// modes, because the block space is not swept.
class BlockSpace final : public IAllocator {
  public:
    static constexpr size_t kLargeThresholdBytes = 4 * KB;
    static constexpr size_t kBlockClassStep      = 64;
    static constexpr size_t kLargestClass        = 32 * KB;

    BlockSpace(size_t limitBytes, const char *limitSetting);
    ~BlockSpace() override;

    void *alloc(size_t size, size_t align = alignof(slot_t)) override;
    void free(void *payload, size_t payloadSize) override;
    bool contains(void *ptr) const override;
    size_t available() const override;
    void iterateAllocated(
        const std::function<void(void *payload, size_t blockBytes)> &visitor) const override;

    SpaceUsage usage() const;
    GradedReadings readings() const;
    /// Run exit: settles the graded space and gives its pooled pages back to the OS.
    void releaseIdleAtExit();

  private:
    GradedAllocator graded_;
    LargeObjectAllocator large_;
    size_t limitBytes_        = 0;
    const char *limitSetting_ = "";
    std::atomic<size_t> largeBytes_{0};
    std::atomic<size_t> largeAllocations_{0};
    std::atomic<size_t> largePeakBytes_{0};
};

} // namespace camel::core::mm
