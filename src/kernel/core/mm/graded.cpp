// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm/alloc/graded.h"

#include "camel/core/mm/alloc/asan_region.h"
#include "camel/core/mm/alloc/large_obj.h"
#include "camel/core/mm/block.h"
#include "camel/core/mm/debug_hook.h"
#include "camel/utils/assert.h"
#include "camel/utils/debug.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace camel::core::mm {

namespace {

constexpr uint32_t kMaxTlsSlots = 16;

#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
constexpr bool kAsanQuarantine = true;
#else
constexpr bool kAsanQuarantine = false;
#endif

/// Where a page is in its owner's lists. The value is written only by the owning thread (for a
/// cross-thread release the owner moves it when it takes the block out of its deferred queue), so
/// no page's list field is shared while a page is in a cache.
enum class PageList : uint32_t { None = 0, Avail = 1, Full = 2, Retained = 3 };

std::byte *mapSegmentMemory() noexcept {
    constexpr size_t kPage    = GradedAllocator::kPageBytes;
    constexpr size_t kSegment = GradedAllocator::kSegmentBytes;
#ifdef _WIN32
    void *memory = ::VirtualAlloc(nullptr, kSegment, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    return memory == nullptr ? nullptr : static_cast<std::byte *>(memory);
#else
    // One page more than the segment, so an aligned window can be cut out of it and the head and
    // tail given back.
    const size_t request = kSegment + kPage;
    void *raw =
        ::mmap(nullptr, request, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) {
        return nullptr;
    }
    const uintptr_t base    = reinterpret_cast<uintptr_t>(raw);
    const uintptr_t aligned = (base + (kPage - 1)) & ~static_cast<uintptr_t>(kPage - 1);
    if (aligned != base) {
        ::munmap(raw, aligned - base);
    }
    const uintptr_t end = aligned + kSegment;
    if (end < base + request) {
        ::munmap(reinterpret_cast<void *>(end), base + request - end);
    }
    return reinterpret_cast<std::byte *>(aligned);
#endif
}

void unmapSegmentMemory(std::byte *base) noexcept {
#ifdef _WIN32
    ::VirtualFree(base, 0, MEM_RELEASE);
#else
    ::munmap(base, GradedAllocator::kSegmentBytes);
#endif
}

std::mutex gTlsSlotMutex;
uint32_t gTlsSlotsUsed = 0;
std::vector<uint32_t> gTlsSlotsFree;
// Every acquisition of a slot takes a new epoch and publishes it; a thread's TLS entry names the
// epoch it was made for, so an entry left behind by a destroyed space (a test's space, a space
// that gave its slot back) is never taken for the space that holds the slot now.
std::atomic<uint64_t> gTlsSlotEpoch[kMaxTlsSlots];
uint64_t gTlsNextEpoch = 0;

uint32_t acquireTlsSlot(uint64_t &epoch) {
    std::lock_guard<std::mutex> lock(gTlsSlotMutex);
    uint32_t slot = kMaxTlsSlots;
    if (!gTlsSlotsFree.empty()) {
        slot = gTlsSlotsFree.back();
        gTlsSlotsFree.pop_back();
    } else if (gTlsSlotsUsed < kMaxTlsSlots) {
        slot = gTlsSlotsUsed++;
    }
    if (slot < kMaxTlsSlots) {
        epoch = ++gTlsNextEpoch;
        gTlsSlotEpoch[slot].store(epoch, std::memory_order_release);
    }
    return slot;
}

void releaseTlsSlot(uint32_t slot) {
    std::lock_guard<std::mutex> lock(gTlsSlotMutex);
    gTlsSlotEpoch[slot].store(0, std::memory_order_release);
    gTlsSlotsFree.push_back(slot);
}

std::vector<size_t> makeBlockClasses() {
    std::vector<size_t> sizes;
    for (size_t size = BlockSpace::kBlockClassStep; size <= BlockSpace::kLargeThresholdBytes;
         size += BlockSpace::kBlockClassStep) {
        sizes.push_back(size);
    }
    return sizes;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// The page, the cache and the segment. A page header sits at the page's first byte, is 128 bytes
// long and is never moved: a block's page is the payload's address rounded down to 64 KiB.
// ---------------------------------------------------------------------------------------------

struct GradedAllocator::PageHeader {
    GradedAllocator *allocator = nullptr;
    ThreadCache *owner         = nullptr; // null: the page is in the space's pool
    Segment *segment           = nullptr;
    void *freeList             = nullptr;
    PageHeader *next           = nullptr;
    PageHeader *prev           = nullptr;
    uint32_t classIndex        = 0;
    uint32_t capacity          = 0;
    uint32_t used              = 0;
    uint32_t list              = 0;
    /// The header is 128 bytes long so the block area starts on a 128-byte boundary; the fields
    /// above use the first 64.
    uint64_t reserved[8] = {};
};

struct GradedAllocator::ClassState {
    PageHeader *avail    = nullptr; // pages with room, newest first
    PageHeader *full     = nullptr;
    PageHeader *retained = nullptr;        // the one empty page kept for the next make
    std::atomic<void *> deferred{nullptr}; // blocks released by other threads (MPSC stack)
};

struct GradedAllocator::ThreadCache {
    // Counters on their own cache lines: every make and drop adds here, no other thread writes.
    std::atomic<uint64_t> allocations{0};
    std::atomic<uint64_t> requestedBytes{0};
    std::atomic<uint64_t> handedOutBytes{0};
    std::atomic<uint64_t> frees{0};

    GradedAllocator *allocator = nullptr;
    ClassState *classes        = nullptr;
    uint32_t classCount        = 0;
    ThreadCache *nextParked    = nullptr; // the free-cache table
    ThreadCache *nextLive      = nullptr; // the space's list of caches
};

struct GradedAllocator::Segment {
    std::byte *base  = nullptr;
    Segment *next    = nullptr;
    size_t freePages = 0; // pages owned by no cache: in the pool, or the whole segment when pooled
};

struct GradedAllocator::TlsSlot {
    GradedAllocator *allocator = nullptr;
    ThreadCache *cache         = nullptr;
    uint64_t epoch             = 0; // the acquisition this entry was made for
};

struct GradedAllocator::TlsState {
    TlsSlot slots[kMaxTlsSlots];
    ~TlsState();
};

GradedAllocator::TlsState::~TlsState() {
    for (uint32_t index = 0; index < kMaxTlsSlots; ++index) {
        TlsSlot &slot = slots[index];
        // A slot whose epoch moved on belonged to a space that gave the slot back (and is gone):
        // its entry is stale, not a cache to hand over.
        if (slot.cache != nullptr && slot.allocator != nullptr &&
            slot.epoch == gTlsSlotEpoch[index].load(std::memory_order_acquire)) {
            slot.allocator->threadExit(slot.cache);
        }
        slot.cache     = nullptr;
        slot.allocator = nullptr;
        slot.epoch     = 0;
    }
}

GradedAllocator::TlsState &GradedAllocator::tlsState() {
    thread_local TlsState state;
    return state;
}

GradedAllocator::PageHeader *GradedAllocator::pageOf(void *payload) noexcept {
    return reinterpret_cast<PageHeader *>(
        reinterpret_cast<uintptr_t>(payload) & ~static_cast<uintptr_t>(kPageBytes - 1));
}

GradedAllocator::ThreadCache *GradedAllocator::currentCache() {
    TlsSlot &slot = tlsState().slots[tlsSlot_];
    if (LIKELY(slot.cache != nullptr && slot.allocator == this && slot.epoch == tlsEpoch_)) {
        return slot.cache;
    }
    return currentCacheSlow();
}

// ---------------------------------------------------------------------------------------------
// Construction and the class table.
// ---------------------------------------------------------------------------------------------

GradedAllocator::GradedAllocator(Config config)
    : name_(config.name), holds_(config.holds), debugRegion_(config.debugRegion),
      limitSetting_(config.limitSetting), alignment_(config.alignment),
      limitBytes_(config.limitBytes) {
    static_assert(
        sizeof(PageHeader) == kPageHeaderBytes,
        "The page header fills the page's header bytes");
    GUARD(
        alignment_ != 0 && (alignment_ & (alignment_ - 1)) == 0,
        "A graded space's alignment is a power of two");
    GUARD(!config.classSizes.empty(), "A graded space has at least one class");
    classSizes_ = config.classSizes;
    std::sort(classSizes_.begin(), classSizes_.end());
    classes_.reserve(classSizes_.size());
    for (const size_t size : classSizes_) {
        GUARD(size % alignment_ == 0, "Every class is a multiple of the space's alignment");
        GUARD(size >= sizeof(void *), "A class holds at least one free-list link");
        GradedClass entry;
        entry.classBytes = size;
        entry.capacity   = (kPageBytes - kPageHeaderBytes) / size;
        GUARD(
            entry.capacity > 0,
            std::format("A class of {} bytes does not fit a page of {}", size, kPageBytes));
        classes_.push_back(entry);
    }
    // The last class must cover everything the space is asked for; the owner routes the rest to
    // its large space. A class table that stops short would make the release's class lookup miss.
    tlsSlot_ = acquireTlsSlot(tlsEpoch_);
    GUARD(tlsSlot_ < kMaxTlsSlots, "Too many graded spaces exist at once");
}

GradedAllocator::~GradedAllocator() {
    // The calling thread's cache and the parked ones are released; nothing may still be using
    // the space from another thread. Everything the space still maps is given back here: a test
    // that frees all it made sees no mapping left.
    {
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
        std::lock_guard<std::mutex> asanLock(asanMutex_);
#endif
        std::vector<ThreadCache *> caches;
        TlsSlot &ownSlot = tlsState().slots[tlsSlot_];
        if (ownSlot.cache != nullptr && ownSlot.allocator == this && ownSlot.epoch == tlsEpoch_) {
            caches.push_back(ownSlot.cache);
        }
        ownSlot.cache     = nullptr;
        ownSlot.allocator = nullptr;
        {
            std::lock_guard<std::mutex> lock(cachesMutex_);
            for (ThreadCache *cache = parkedCaches_; cache != nullptr; cache = cache->nextParked) {
                caches.push_back(cache);
            }
            parkedCaches_ = nullptr;
            parkedCacheCount_.store(0, std::memory_order_relaxed);
        }
        for (ThreadCache *cache : caches) {
            settleCacheLocked(cache);
            destroyCache(cache);
        }
        std::lock_guard<std::mutex> poolLock(poolMutex_);
        for (Segment *segment : segments_) {
            unmapSegmentMemory(segment->base);
            delete segment;
        }
        segments_.clear();
        freePages_.clear();
        pooledSegments_.clear();
        mappedBytes_.store(0, std::memory_order_relaxed);
    }
    releaseTlsSlot(tlsSlot_);
}

size_t GradedAllocator::classIndexFor(size_t payloadSize) const noexcept {
    const size_t want = totalFor(payloadSize);
    const auto it     = std::lower_bound(classSizes_.begin(), classSizes_.end(), want);
    return static_cast<size_t>(it - classSizes_.begin());
}

// ---------------------------------------------------------------------------------------------
// The page pool and the segments.
// ---------------------------------------------------------------------------------------------

GradedAllocator::Segment *GradedAllocator::mapSegmentLocked() {
    const size_t mapped = mappedBytes_.load(std::memory_order_relaxed);
    if (segments_.size() >= kMaxSegments) {
        // The space's own count: a segment table that grew without bound is a leak in its own
        // right, before any OS limit is reached.
        throw MemoryExhausted(
            name_,
            holds_,
            kSegmentBytes,
            handedOutBytes(),
            limitBytes_,
            limitSetting_,
            mapped,
            segments_.size());
    }
    if (limitBytes_ != 0 && mapped + kSegmentBytes > limitBytes_) {
        throw MemoryExhausted(
            name_,
            holds_,
            kSegmentBytes,
            handedOutBytes(),
            limitBytes_,
            limitSetting_,
            mapped,
            segments_.size());
    }
    auto *segment   = new Segment();
    std::byte *base = mapSegmentMemory();
    if (base == nullptr) {
        delete segment;
        throw MemoryExhausted(
            name_,
            holds_,
            kSegmentBytes,
            handedOutBytes(),
            limitBytes_,
            limitSetting_,
            mapped,
            segments_.size());
    }
    segment->base      = base;
    segment->freePages = kPagesPerSegment;
    for (size_t i = 0; i < kPagesPerSegment; ++i) {
        auto *page       = reinterpret_cast<PageHeader *>(base + i * kPageBytes);
        page->allocator  = this;
        page->owner      = nullptr;
        page->segment    = segment;
        page->freeList   = nullptr;
        page->next       = nullptr;
        page->prev       = nullptr;
        page->classIndex = 0;
        page->capacity   = 0;
        page->used       = 0;
        page->list       = static_cast<uint32_t>(PageList::None);
        freePages_.push_back(page);
    }
    segments_.push_back(segment);
    mappedBytes_.fetch_add(kSegmentBytes, std::memory_order_relaxed);
    // The table `contains` reads without the lock: the first empty slot, since the mapped bases
    // stay dense from slot 0 (the count of segments is below kMaxSegments, checked above).
    for (size_t i = 0; i < kMaxSegments; ++i) {
        if (segmentBases_[i].load(std::memory_order_relaxed) == 0) {
            segmentBases_[i].store(
                reinterpret_cast<uintptr_t>(segment->base),
                std::memory_order_release);
            break;
        }
    }
    return segment;
}

void GradedAllocator::unmapSegmentLocked(Segment *segment) {
    // The table gives the base's slot back: the last mapped base moves into the hole and the last
    // slot is cleared, so the bases stay dense from slot 0 and a reader stops at the first empty
    // slot. The moved base is published before the last slot is cleared; a reader that sees
    // either order compares addresses only.
    const uintptr_t base = reinterpret_cast<uintptr_t>(segment->base);
    size_t count         = 0;
    while (count < kMaxSegments && segmentBases_[count].load(std::memory_order_relaxed) != 0) {
        ++count;
    }
    for (size_t i = 0; i < count; ++i) {
        if (segmentBases_[i].load(std::memory_order_relaxed) != base) {
            continue;
        }
        const size_t last = count - 1;
        if (i != last) {
            segmentBases_[i].store(
                segmentBases_[last].load(std::memory_order_relaxed),
                std::memory_order_release);
        }
        segmentBases_[last].store(0, std::memory_order_release);
        break;
    }
    const auto it = std::find(segments_.begin(), segments_.end(), segment);
    if (it != segments_.end()) {
        segments_.erase(it);
    }
    unmapSegmentMemory(segment->base);
    mappedBytes_.fetch_sub(kSegmentBytes, std::memory_order_relaxed);
    delete segment;
}

GradedAllocator::PageHeader *
GradedAllocator::takePageLocked(ThreadCache *cache, size_t classIndex) {
    PageHeader *page = nullptr;
    {
        std::lock_guard<std::mutex> lock(poolMutex_);
        noteLock();
        if (freePages_.empty()) {
            if (!pooledSegments_.empty()) {
                // A segment the pool kept: its pages go back into the free list, the head one is
                // handed out below.
                Segment *segment = pooledSegments_.back();
                pooledSegments_.pop_back();
                segment->freePages = kPagesPerSegment;
                for (size_t i = 0; i < kPagesPerSegment; ++i) {
                    freePages_.push_back(
                        reinterpret_cast<PageHeader *>(segment->base + i * kPageBytes));
                }
            } else {
                (void)mapSegmentLocked(); // every page of the new segment is in freePages_
            }
        }
        page = freePages_.back();
        freePages_.pop_back();
        page->segment->freePages--;
    }
    // The page is this cache's now: make it readable and lay out the class's blocks.
    asan_region::unpoison(page, kPageBytes);
    page->owner       = cache;
    page->classIndex  = static_cast<uint32_t>(classIndex);
    page->capacity    = static_cast<uint32_t>(classes_[classIndex].capacity);
    page->used        = 0;
    page->list        = static_cast<uint32_t>(PageList::Avail);
    page->next        = nullptr;
    page->prev        = nullptr;
    const size_t size = classes_[classIndex].classBytes;
    std::byte *first  = reinterpret_cast<std::byte *>(page) + kPageHeaderBytes;
    // The page's blocks are linked in ascending order: block 0 is handed out first. Every free
    // block keeps its link readable; the bytes after it are under ASAN's poison until it is handed
    // out.
    void *head = nullptr;
    for (size_t i = page->capacity; i > 0; --i) {
        void *block                       = first + (i - 1) * size;
        *reinterpret_cast<void **>(block) = head;
        head                              = block;
    }
    asan_region::poison(first, page->capacity * size);
    for (size_t i = page->capacity; i > 0; --i) {
        asan_region::unpoison(first + (i - 1) * size, sizeof(void *));
    }
    page->freeList = head;
    heldBytes_.fetch_add(kPageBytes, std::memory_order_relaxed);
    pagesAcquired_.fetch_add(1, std::memory_order_relaxed);
    return page;
}

void GradedAllocator::returnPageLocked(ThreadCache *cache, PageHeader *page) {
    (void)cache;
    page->owner    = nullptr;
    page->freeList = nullptr;
    page->next     = nullptr;
    page->prev     = nullptr;
    page->list     = static_cast<uint32_t>(PageList::None);
    heldBytes_.fetch_sub(kPageBytes, std::memory_order_relaxed);
    pagesReturned_.fetch_add(1, std::memory_order_relaxed);
    Segment *segment = page->segment;
    std::lock_guard<std::mutex> lock(poolMutex_);
    noteLock();
    segment->freePages++;
    if (segment->freePages == kPagesPerSegment) {
        // The whole segment is empty: it goes back to the pool, or to the OS when the pool is
        // already at its cap. Its pages were in the free list one by one before the last one
        // arrived; take them out so the pooled segment owns them whole.
        freePages_.erase(
            std::remove_if(
                freePages_.begin(),
                freePages_.end(),
                [segment](PageHeader *candidate) { return candidate->segment == segment; }),
            freePages_.end());
        pooledSegments_.erase(
            std::remove(pooledSegments_.begin(), pooledSegments_.end(), segment),
            pooledSegments_.end());
        if (pooledSegments_.size() < kMaxPooledSegments) {
            pooledSegments_.push_back(segment);
        } else {
            unmapSegmentLocked(segment);
        }
    } else {
        freePages_.push_back(page);
    }
}

// ---------------------------------------------------------------------------------------------
// Cache attach, thread exit, settle.
// ---------------------------------------------------------------------------------------------

GradedAllocator::ThreadCache *GradedAllocator::newCache() {
    auto *cache       = new ThreadCache();
    cache->allocator  = this;
    cache->classCount = static_cast<uint32_t>(classes_.size());
    cache->classes    = new ClassState[classes_.size()]();
    std::lock_guard<std::mutex> lock(cachesMutex_);
    cache->nextLive = liveCaches_;
    liveCaches_     = cache;
    ++liveCacheCount_;
    return cache;
}

GradedAllocator::ThreadCache *GradedAllocator::currentCacheSlow() {
    TlsState &state    = tlsState();
    TlsSlot &slot      = state.slots[tlsSlot_];
    ThreadCache *cache = nullptr;
    {
        std::lock_guard<std::mutex> lock(cachesMutex_);
        noteLock();
        if (parkedCaches_ != nullptr) {
            cache             = parkedCaches_;
            parkedCaches_     = cache->nextParked;
            cache->nextParked = nullptr;
            parkedCacheCount_.fetch_sub(1, std::memory_order_relaxed);
        }
    }
    if (cache == nullptr) {
        cache = newCache();
    }
    slot.allocator = this;
    slot.cache     = cache;
    slot.epoch     = tlsEpoch_;
    return cache;
}

bool GradedAllocator::cacheHasPages(const ThreadCache *cache) const {
    for (size_t c = 0; c < classes_.size(); ++c) {
        const ClassState &state = cache->classes[c];
        if (state.avail != nullptr || state.full != nullptr || state.retained != nullptr) {
            return true;
        }
    }
    return false;
}

void GradedAllocator::destroyCache(ThreadCache *cache) {
    {
        std::lock_guard<std::mutex> lock(cachesMutex_);
        ThreadCache **link = &liveCaches_;
        while (*link != nullptr && *link != cache) {
            link = &(*link)->nextLive;
        }
        if (*link == cache) {
            *link = cache->nextLive;
            --liveCacheCount_;
        }
    }
    delete[] cache->classes;
    delete cache;
}

void GradedAllocator::settleCacheLocked(ThreadCache *cache) {
    if constexpr (kAsanQuarantine) {
        flushQuarantineLocked(0);
    }
    for (size_t c = 0; c < classes_.size(); ++c) {
        ClassState &state = cache->classes[c];
        drainDeferredLocked(cache, c);
        if (state.retained != nullptr) {
            PageHeader *page = state.retained;
            state.retained   = nullptr;
            retainedEmpty_.fetch_sub(1, std::memory_order_relaxed);
            page->list = static_cast<uint32_t>(PageList::None);
            page->next = nullptr;
            page->prev = nullptr;
            returnPageLocked(cache, page);
        }
    }
}

void GradedAllocator::settleCurrentThread() {
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
    std::lock_guard<std::mutex> asanLock(asanMutex_);
#endif
    TlsState &state = tlsState();
    TlsSlot &slot   = state.slots[tlsSlot_];
    if (slot.cache == nullptr || slot.allocator != this || slot.epoch != tlsEpoch_) {
        return;
    }
    settleCacheLocked(slot.cache);
}

void GradedAllocator::threadExit(ThreadCache *cache) {
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
    std::lock_guard<std::mutex> asanLock(asanMutex_);
#endif
    settleCacheLocked(cache);
    std::lock_guard<std::mutex> lock(cachesMutex_);
    noteLock();
    cache->nextParked = parkedCaches_;
    parkedCaches_     = cache;
    parkedCacheCount_.fetch_add(1, std::memory_order_relaxed);
}

void GradedAllocator::releaseIdleAtExit() {
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
    std::lock_guard<std::mutex> asanLock(asanMutex_);
#endif
    TlsSlot &ownSlot = tlsState().slots[tlsSlot_];
    ThreadCache *own = nullptr;
    if (ownSlot.cache != nullptr && ownSlot.allocator == this && ownSlot.epoch == tlsEpoch_) {
        own               = ownSlot.cache;
        ownSlot.cache     = nullptr;
        ownSlot.allocator = nullptr;
        ownSlot.epoch     = 0;
    }
    std::vector<ThreadCache *> caches;
    {
        std::lock_guard<std::mutex> lock(cachesMutex_);
        noteLock();
        while (parkedCaches_ != nullptr) {
            ThreadCache *cache = parkedCaches_;
            parkedCaches_      = cache->nextParked;
            cache->nextParked  = nullptr;
            parkedCacheCount_.fetch_sub(1, std::memory_order_relaxed);
            caches.push_back(cache);
        }
    }
    for (ThreadCache *cache : caches) {
        settleCacheLocked(cache);
        if (cacheHasPages(cache)) {
            std::lock_guard<std::mutex> lock(cachesMutex_);
            cache->nextParked = parkedCaches_;
            parkedCaches_     = cache;
            parkedCacheCount_.fetch_add(1, std::memory_order_relaxed);
        } else {
            destroyCache(cache);
        }
    }
    if (own != nullptr) {
        settleCacheLocked(own);
        if (!cacheHasPages(own)) {
            destroyCache(own);
        } else {
            ownSlot.cache     = own;
            ownSlot.allocator = this;
            ownSlot.epoch     = tlsEpoch_;
        }
    }
    // The pooled segments are the pool's whole content; a run that released everything sees no
    // mapping from the space at all.
    std::lock_guard<std::mutex> lock(poolMutex_);
    noteLock();
    for (Segment *segment : pooledSegments_) {
        unmapSegmentLocked(segment);
    }
    pooledSegments_.clear();
}

// ---------------------------------------------------------------------------------------------
// Take and give back a block.
// ---------------------------------------------------------------------------------------------

void *GradedAllocator::popBlockLocked(ThreadCache *cache, PageHeader *page, size_t classIndex) {
    void *block    = page->freeList;
    page->freeList = *reinterpret_cast<void **>(block);
    asan_region::unpoison(block, classes_[classIndex].classBytes);
    page->used++;
    if (page->freeList == nullptr) {
        // The page is full: it leaves the pages with room for the list of full ones.
        ClassState &state = cache->classes[classIndex];
        if (page->prev != nullptr) {
            page->prev->next = page->next;
        } else {
            state.avail = page->next;
        }
        if (page->next != nullptr) {
            page->next->prev = page->prev;
        }
        page->prev = nullptr;
        page->next = state.full;
        if (state.full != nullptr) {
            state.full->prev = page;
        }
        state.full = page;
        page->list = static_cast<uint32_t>(PageList::Full);
    }
    return block;
}

void GradedAllocator::pushAvailLocked(ClassState &state, PageHeader *page) {
    page->list = static_cast<uint32_t>(PageList::Avail);
    page->prev = nullptr;
    page->next = state.avail;
    if (state.avail != nullptr) {
        state.avail->prev = page;
    }
    state.avail = page;
}

void GradedAllocator::unlinkLocked(ClassState &state, PageHeader *page) {
    if (page->prev != nullptr) {
        page->prev->next = page->next;
    } else if (state.avail == page) {
        state.avail = page->next;
    } else if (state.full == page) {
        state.full = page->next;
    }
    if (page->next != nullptr) {
        page->next->prev = page->prev;
    }
    page->prev = nullptr;
    page->next = nullptr;
}

void *GradedAllocator::allocSlowLocked(ThreadCache *cache, size_t classIndex) {
    ClassState &state = cache->classes[classIndex];
    if (state.avail == nullptr) {
        if (state.retained == nullptr) {
            // Nothing with room: the class's queued blocks may fill a page that is full right now,
            // and may empty one of the pages it feeds.
            drainDeferredLocked(cache, classIndex);
        }
        if (state.retained != nullptr) {
            PageHeader *page = state.retained;
            state.retained   = nullptr;
            retainedEmpty_.fetch_sub(1, std::memory_order_relaxed);
            pushAvailLocked(state, page);
        }
        if (state.avail == nullptr) {
            PageHeader *page = takePageLocked(cache, classIndex);
            pushAvailLocked(state, page);
        }
    }
    return popBlockLocked(cache, state.avail, classIndex);
}

void GradedAllocator::recycleLocked(
    ThreadCache *cache, PageHeader *page, void *payload, size_t size) {
    // The block was handed out (a cross-thread release leaves the page's used count until here).
    asan_region::unpoison(payload, sizeof(void *));
    *reinterpret_cast<void **>(payload) = page->freeList;
    page->freeList                      = payload;
    asan_region::poison(
        reinterpret_cast<std::byte *>(payload) + sizeof(void *),
        size - sizeof(void *));
    ClassState &state  = cache->classes[page->classIndex];
    const bool wasFull = page->used == page->capacity;
    page->used--;
    if (wasFull) {
        // A full page with a block back is a page with room again.
        if (page->prev != nullptr) {
            page->prev->next = page->next;
        } else {
            state.full = page->next;
        }
        if (page->next != nullptr) {
            page->next->prev = page->prev;
        }
        pushAvailLocked(state, page);
    }
    if (page->used == 0) {
        // Empty: take it off the pages with room and keep it for the next make, or give it back.
        unlinkLocked(state, page);
        pageEmptiedLocked(cache, page);
    }
}

void GradedAllocator::pageEmptiedLocked(ThreadCache *cache, PageHeader *page) {
    ClassState &state = cache->classes[page->classIndex];
    if (state.retained == nullptr) {
        state.retained = page;
        page->list     = static_cast<uint32_t>(PageList::Retained);
        page->prev     = nullptr;
        page->next     = nullptr;
        retainedEmpty_.fetch_add(1, std::memory_order_relaxed);
    } else {
        returnPageLocked(cache, page);
    }
}

void GradedAllocator::deferBlock(
    ThreadCache *owner, size_t classIndex, void *payload, size_t size) {
    asan_region::poison(
        reinterpret_cast<std::byte *>(payload) + sizeof(void *),
        size - sizeof(void *));
    std::atomic<void *> &head = owner->classes[classIndex].deferred;
    void *old                 = head.load(std::memory_order_relaxed);
    do {
        *reinterpret_cast<void **>(payload) = old;
    } while (!head.compare_exchange_weak(
        old,
        payload,
        std::memory_order_release,
        std::memory_order_relaxed));
}

void GradedAllocator::drainDeferredLocked(ThreadCache *cache, size_t classIndex) {
    ClassState &state = cache->classes[classIndex];
    void *head        = state.deferred.exchange(nullptr, std::memory_order_acquire);
    if (head == nullptr) {
        return;
    }
    const size_t size = classes_[classIndex].classBytes;
    uint64_t drained  = 0;
    while (head != nullptr) {
        void *next       = *reinterpret_cast<void **>(head);
        PageHeader *page = pageOf(head);
        GUARD(
            page->allocator == this && page->owner == cache,
            "A deferred block names a page of another owner");
        recycleLocked(cache, page, head, size);
        head = next;
        ++drained;
    }
    // The space's total, not the cache's: a cache that empties and goes is destroyed at exit, and
    // "how many blocks crossed threads and came back" is a statement about the space's life.
    deferredDrained_.fetch_add(drained, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------------------------
// ASAN build: a released block waits in the quarantine before it rejoins the page's free list,
// and every operation takes the space's one lock (a plain free list link is written by whoever
// flushes the quarantine, so the owner-only rule is given up in that build only).
// ---------------------------------------------------------------------------------------------

#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS

void GradedAllocator::quarantineFreeLocked(PageHeader *page, void *payload, size_t size) {
    asan_region::poison(payload, size);
    quarantine_.push_back(QuarantineEntry{payload, page, static_cast<uint32_t>(size)});
    quarantineBytes_ += size;
    if (quarantineBytes_ > kQuarantineLimitBytes) {
        flushQuarantineLocked(kQuarantineLimitBytes * 3 / 4);
    }
}

void GradedAllocator::flushQuarantineLocked(size_t targetBytes) {
    while (quarantineBytes_ > targetBytes && quarantineHead_ < quarantine_.size()) {
        const QuarantineEntry entry = quarantine_[quarantineHead_++];
        quarantineBytes_ -= entry.size;
        ThreadCache *owner = entry.page->owner;
        GUARD(owner != nullptr, "A quarantined block names a page that went back to the pool");
        recycleLocked(owner, entry.page, entry.payload, entry.size);
    }
    if (quarantineHead_ >= quarantine_.size()) {
        quarantine_.clear();
        quarantineHead_ = 0;
    }
}

#endif

// ---------------------------------------------------------------------------------------------
// The allocator interface.
// ---------------------------------------------------------------------------------------------

void *GradedAllocator::alloc(size_t size, size_t align) {
    GUARD(
        align == alignment_ || align == alignof(slot_t),
        std::format("Alignment other than {} bytes is not supported", alignment_));
    const size_t classIndex = classIndexFor(size);
    GUARD(
        classIndex < classes_.size(),
        std::format("A payload of {} bytes does not fit a class of the {} space", size, name_));
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
    std::lock_guard<std::mutex> asanLock(asanMutex_);
#endif
#ifndef NDEBUG
    AllocationDebugScope debugScope;
#endif
    EXEC_WHEN_DEBUG({
        if (debugRegion_ != nullptr) {
            invokePreAllocHook(PreAllocEvent{classes_[classIndex].classBytes, debugRegion_});
        }
    });
    ThreadCache *cache = currentCache();
    ClassState &state  = cache->classes[classIndex];
    void *block        = nullptr;
    if (LIKELY(state.avail != nullptr)) {
        block = popBlockLocked(cache, state.avail, classIndex);
    } else {
        block = allocSlowLocked(cache, classIndex);
    }
    cache->allocations.fetch_add(1, std::memory_order_relaxed);
    cache->requestedBytes.fetch_add(size, std::memory_order_relaxed);
    cache->handedOutBytes.fetch_add(classes_[classIndex].classBytes, std::memory_order_relaxed);
    EXEC_WHEN_DEBUG({
        if (debugRegion_ != nullptr) {
            invokePostAllocHook(AllocEvent{block, classes_[classIndex].classBytes, debugRegion_});
        }
    });
    return block;
}

void GradedAllocator::free(void *payload, size_t payloadSize) {
    const size_t classIndex = classIndexFor(payloadSize);
    GUARD(
        classIndex < classes_.size(),
        std::format(
            "A released payload of {} bytes does not fit a class of the {} space",
            payloadSize,
            name_));
    const size_t size = classes_[classIndex].classBytes;
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
    // This build's one lock is taken before anything about the page is read: another operation
    // (a thread's exit, the space's exit) may be moving the page while this thread arrives.
    std::lock_guard<std::mutex> asanLock(asanMutex_);
    PageHeader *page = pageOf(payload);
    GUARD(page->allocator == this, "A block of another space was handed to this space");
    ThreadCache *owner = page->owner;
    GUARD(
        owner != nullptr,
        "A block of a page that went back to the pool was handed to this space");
    GUARD(page->classIndex == classIndex, "A block was released with the class of another size");
    owner->frees.fetch_add(1, std::memory_order_relaxed);
    owner->handedOutBytes.fetch_sub(size, std::memory_order_relaxed);
    quarantineFreeLocked(page, payload, size);
#else
    PageHeader *page = pageOf(payload);
    GUARD(page->allocator == this, "A block of another space was handed to this space");
    ThreadCache *owner = page->owner;
    GUARD(
        owner != nullptr,
        "A block of a page that went back to the pool was handed to this space");
    ThreadCache *cache = currentCache();
    cache->frees.fetch_add(1, std::memory_order_relaxed);
    if (LIKELY(owner == cache)) {
        GUARD(
            page->classIndex == classIndex,
            "A block was released with the class of another size");
        cache->handedOutBytes.fetch_sub(size, std::memory_order_relaxed);
        recycleLocked(cache, page, payload, size);
    } else {
        // Another thread's page: the block goes to the owner's queue and the owner moves it into
        // its page when it needs a block or the thread ends. The owner's page is not touched here.
        owner->handedOutBytes.fetch_sub(size, std::memory_order_relaxed);
        deferredQueued_.fetch_add(1, std::memory_order_relaxed);
        deferBlock(owner, classIndex, payload, size);
    }
#endif
}

void GradedAllocator::freeBulk(const std::vector<FreeRequest> &requests) {
    for (const FreeRequest &request : requests) {
        free(request.payload, request.payloadSize);
    }
}

bool GradedAllocator::contains(void *ptr) const {
    // One address range check per mapped segment, on the dense base table: no lock, as the
    // one-arena spaces' contains is (a dropped call result asks this question on the way out,
    // camel/core/rtdata/slot_contract.cpp).
    const uintptr_t address = reinterpret_cast<uintptr_t>(ptr);
    for (size_t i = 0; i < kMaxSegments; ++i) {
        const uintptr_t base = segmentBases_[i].load(std::memory_order_acquire);
        if (base == 0) {
            return false;
        }
        if (address >= base && address < base + kSegmentBytes) {
            return true;
        }
    }
    return false;
}

size_t GradedAllocator::available() const {
    if (limitBytes_ == 0) {
        return std::numeric_limits<size_t>::max();
    }
    const size_t mapped = mappedBytes_.load(std::memory_order_relaxed);
    return mapped >= limitBytes_ ? 0 : limitBytes_ - mapped;
}

GradedReadings GradedAllocator::readings() const {
    GradedReadings result;
    result.mappedBytes   = mappedBytes_.load(std::memory_order_relaxed);
    result.heldBytes     = heldBytes_.load(std::memory_order_relaxed);
    result.pagesHeld     = result.heldBytes / kPageBytes;
    result.retainedEmpty = retainedEmpty_.load(std::memory_order_relaxed);
    result.pagesAcquired = pagesAcquired_.load(std::memory_order_relaxed);
    result.pagesReturned = pagesReturned_.load(std::memory_order_relaxed);
    result.lockEntries   = lockEntries_.load(std::memory_order_relaxed);
    std::vector<ThreadCache *> caches;
    {
        std::lock_guard<std::mutex> lock(cachesMutex_);
        for (ThreadCache *cache = liveCaches_; cache != nullptr; cache = cache->nextLive) {
            caches.push_back(cache);
        }
    }
    uint64_t handedOut = 0;
    uint64_t requested = 0;
    for (const ThreadCache *cache : caches) {
        result.allocations += cache->allocations.load(std::memory_order_relaxed);
        result.frees += cache->frees.load(std::memory_order_relaxed);
        handedOut += cache->handedOutBytes.load(std::memory_order_relaxed);
        requested += cache->requestedBytes.load(std::memory_order_relaxed);
    }
    result.deferredQueued  = deferredQueued_.load(std::memory_order_relaxed);
    result.deferredDrained = deferredDrained_.load(std::memory_order_relaxed);
    result.handedOutBytes  = static_cast<size_t>(handedOut);
    result.requestedBytes  = static_cast<size_t>(requested);
    {
        std::lock_guard<std::mutex> lock(cachesMutex_);
        result.caches       = liveCacheCount_;
        result.parkedCaches = parkedCacheCount_.load(std::memory_order_relaxed);
    }
    {
        std::lock_guard<std::mutex> lock(poolMutex_);
        result.segments       = segments_.size();
        result.pooledSegments = pooledSegments_.size();
    }
    if constexpr (kAsanQuarantine) {
        std::lock_guard<std::mutex> asanLock(asanMutex_);
        result.quarantineBytes = quarantineBytes_;
    }
    return result;
}

void GradedAllocator::iterateAllocated(
    const std::function<void(void *payload, size_t blockBytes)> &visitor) const {
    if constexpr (kAsanQuarantine) {
        std::lock_guard<std::mutex> asanLock(asanMutex_);
        const_cast<GradedAllocator *>(this)->flushQuarantineLocked(0);
    }
    std::vector<Segment *> segments;
    {
        std::lock_guard<std::mutex> lock(poolMutex_);
        segments = segments_;
    }
    std::vector<uint8_t> freeBlocks;
    for (const Segment *segment : segments) {
        for (size_t i = 0; i < kPagesPerSegment; ++i) {
            const auto *page = reinterpret_cast<const PageHeader *>(segment->base + i * kPageBytes);
            if (page->owner == nullptr || page->used == 0) {
                continue; // in the pool, or nothing handed out
            }
            const size_t size      = classes_[page->classIndex].classBytes;
            const std::byte *first = reinterpret_cast<const std::byte *>(page) + kPageHeaderBytes;
            freeBlocks.assign(page->capacity, 0);
            for (const void *block = page->freeList; block != nullptr;
                 block             = *reinterpret_cast<void *const *>(block)) {
                const size_t index = static_cast<size_t>(
                    (static_cast<const std::byte *>(block) - first) / static_cast<ptrdiff_t>(size));
                if (index < page->capacity) {
                    freeBlocks[index] = 1;
                }
            }
            for (size_t k = 0; k < page->capacity; ++k) {
                if (freeBlocks[k] == 0) {
                    visitor(const_cast<std::byte *>(first + k * size), size);
                }
            }
        }
    }
}

void GradedAllocator::iterateObjects(
    const std::function<void(camel::core::rtdata::Object *)> &visitor) const {
    iterateAllocated([&visitor](void *payload, size_t) {
        visitor(static_cast<camel::core::rtdata::Object *>(payload));
    });
}

// ---------------------------------------------------------------------------------------------
// The data block space.
// ---------------------------------------------------------------------------------------------

namespace {

GradedAllocator::Config blockSpaceConfig(size_t limitBytes, const char *limitSetting) {
    GradedAllocator::Config config;
    config.name         = "block";
    config.holds        = "data blocks";
    config.debugRegion  = "block";
    config.classSizes   = makeBlockClasses();
    config.alignment    = kBlockAlignment;
    config.limitBytes   = limitBytes;
    config.limitSetting = limitSetting;
    return config;
}

std::vector<size_t> makeValueClasses(size_t largest) {
    // 8..128 by 8; then, per doubling, eight steps of a sixteenth of the lower power of two:
    // 144..256 by 16, 288..512 by 32, 576..1024 by 64, 1152..2048 by 128, 2304..4096 by 256, and
    // the same rule further while the large-object threshold is raised. A payload above the last
    // class goes to the large-object space (the page's block area would not hold it).
    std::vector<size_t> sizes;
    for (size_t size = 8; size <= 128; size += 8) {
        sizes.push_back(size);
    }
    size_t power = 128; // the lower power of two of the step
    size_t next  = 144;
    while (next <= largest) {
        const size_t step = power / 8;
        for (size_t size = next; size <= power * 2 && size <= largest; size += step) {
            sizes.push_back(size);
        }
        power *= 2;
        next = power + power / 8;
    }
    return sizes;
}

} // namespace

std::vector<size_t> GradedAllocator::valueClassSizes(size_t largest) {
    return makeValueClasses(largest);
}

size_t GradedAllocator::handedOutBytes() const {
    std::lock_guard<std::mutex> lock(cachesMutex_);
    size_t total = 0;
    for (const ThreadCache *cache = liveCaches_; cache != nullptr; cache = cache->nextLive) {
        total += cache->handedOutBytes.load(std::memory_order_relaxed);
    }
    return total;
}

BlockSpace::BlockSpace(size_t limitBytes, const char *limitSetting)
    : graded_(blockSpaceConfig(limitBytes, limitSetting)), large_("block", kBlockAlignment),
      limitBytes_(limitBytes), limitSetting_(limitSetting) {}

BlockSpace::~BlockSpace() = default;

void *BlockSpace::alloc(size_t size, size_t align) {
    GUARD(
        align == kBlockAlignment || align == alignof(slot_t),
        "Alignment other than 64 bytes is not supported for data blocks");
    const size_t usable = size == 0 ? 1 : size;
    if (UNLIKELY(usable > kLargeThresholdBytes)) {
        const size_t mapped = graded_.mappedBytes() + largeBytes_.load(std::memory_order_relaxed);
        if (limitBytes_ != 0 && mapped + usable > limitBytes_) {
            throw MemoryExhausted(
                "block",
                "data blocks",
                usable,
                usage().usedBytes,
                limitBytes_,
                limitSetting_);
        }
        void *payload = large_.alloc(usable, kBlockAlignment);
        largeBytes_.fetch_add(usable, std::memory_order_relaxed);
        largeAllocations_.fetch_add(1, std::memory_order_relaxed);
        const size_t now = largeBytes_.load(std::memory_order_relaxed);
        size_t peak      = largePeakBytes_.load(std::memory_order_relaxed);
        while (now > peak &&
               !largePeakBytes_.compare_exchange_weak(peak, now, std::memory_order_relaxed)) {
        }
        return payload;
    }
    return graded_.alloc(usable, kBlockAlignment);
}

void BlockSpace::free(void *payload, size_t payloadSize) {
    const size_t usable = payloadSize == 0 ? 1 : payloadSize;
    if (UNLIKELY(usable > kLargeThresholdBytes)) {
        large_.free(payload, usable);
        largeBytes_.fetch_sub(usable, std::memory_order_relaxed);
        return;
    }
    graded_.free(payload, usable);
}

bool BlockSpace::contains(void *ptr) const { return graded_.contains(ptr) || large_.contains(ptr); }

size_t BlockSpace::available() const {
    if (limitBytes_ == 0) {
        return std::numeric_limits<size_t>::max();
    }
    const size_t mapped = graded_.mappedBytes() + largeBytes_.load(std::memory_order_relaxed);
    return mapped >= limitBytes_ ? 0 : limitBytes_ - mapped;
}

void BlockSpace::iterateAllocated(
    const std::function<void(void *payload, size_t blockBytes)> &visitor) const {
    // The graded blocks carry a page's class and are walked by their pages; a block above the
    // threshold is in the large-object space, which keeps no per-block header and records its
    // blocks by pointer only. No caller walks the block space; the walk is here for the checked
    // builds' diagnostics (the graded part).
    graded_.iterateAllocated(visitor);
}

SpaceUsage BlockSpace::usage() const {
    const GradedReadings graded = graded_.readings();
    SpaceUsage result;
    result.segments      = graded.segments;
    result.reservedBytes = graded.mappedBytes + largeBytes_.load(std::memory_order_relaxed);
    result.usedBytes     = graded.handedOutBytes + largeBytes_.load(std::memory_order_relaxed);
    result.peakUsedBytes = result.usedBytes;
    result.allocations   = graded.allocations + largeAllocations_.load(std::memory_order_relaxed);
    result.limitBytes    = limitBytes_;
    return result;
}

GradedReadings BlockSpace::readings() const { return graded_.readings(); }

void BlockSpace::releaseIdleAtExit() {
    graded_.releaseIdleAtExit();
    large_.releaseIdle();
}

} // namespace camel::core::mm
