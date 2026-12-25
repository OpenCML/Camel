// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/mm.h"
#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/rtdata/base.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <typeinfo>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::compile::gir {

class GraphArena {
  public:
    enum class Region { Draft, Frozen };
    struct Metrics {
        size_t peakBytes       = 0;
        size_t wasteBytes      = 0;
        size_t blockCount      = 0;
        size_t draftFreedBytes = 0;
    };

    explicit GraphArena(size_t initialBlockBytes)
        : nextDraftBlockBytes_(std::max(initialBlockBytes, kMinBlockBytes_)),
          nextFrozenBlockBytes_(std::max(initialBlockBytes, kMinBlockBytes_)),
          draftAllocator_(this, Region::Draft), frozenAllocator_(this, Region::Frozen) {}
    ~GraphArena() {
        runTrackedDestructors(frozenTrackedDtors_);
        runTrackedDestructors(draftTrackedDtors_);
        releaseRegion(Region::Frozen);
        releaseRegion(Region::Draft);
    }

    camel::core::mm::IAllocator &allocator() { return frozenAllocator_; }
    const camel::core::mm::IAllocator &allocator() const { return frozenAllocator_; }
    camel::core::mm::IAllocator &draftAllocator() { return draftAllocator_; }
    camel::core::mm::IAllocator &frozenAllocator() { return frozenAllocator_; }

    void *alloc(size_t size, size_t align = alignof(std::max_align_t)) {
        return allocInRegion(Region::Frozen, size, align);
    }
    void *allocDraft(size_t size, size_t align = alignof(std::max_align_t)) {
        return allocInRegion(Region::Draft, size, align);
    }
    void *allocFrozen(size_t size, size_t align = alignof(std::max_align_t)) {
        return allocInRegion(Region::Frozen, size, align);
    }

    template <typename T, typename... Args> T *construct(Args &&...args) {
        void *ptr = allocFrozen(sizeof(T), alignof(T));
        return ::new (ptr) T(std::forward<Args>(args)...);
    }
    template <typename T, typename... Args> T *constructTracked(Args &&...args) {
        return constructTrackedInRegion<T>(Region::Frozen, std::forward<Args>(args)...);
    }
    template <typename T, typename... Args>
    T *constructTrackedInRegion(Region region, Args &&...args) {
        void *ptr   = allocInRegion(region, sizeof(T), alignof(T));
        T *obj      = ::new (ptr) T(std::forward<Args>(args)...);
        auto &dtors = (region == Region::Draft) ? draftTrackedDtors_ : frozenTrackedDtors_;
        dtors.push_back(
            TrackedDtor{
                .destroy   = &destroyTracked<T>,
                .ptr       = obj,
                .debugType = typeid(T).name(),
            });
        return obj;
    }

    /// Runs `object`'s destructor when this arena dies. Objects an arena hands out through its
    /// allocator are reclaimed with the block as a whole, so a destructor of theirs runs only if
    /// the arena was told about it. Any object with a member that owns something (a shared_ptr,
    /// a vector) is one: freeing its bytes without destroying it leaves what it owned alive.
    template <typename T> void trackDestructor(T *object) {
        GUARD(object != nullptr, "Tracked destructor contains null pointer.");
        frozenTrackedDtors_.push_back(
            TrackedDtor{
                .destroy   = &destroyTracked<T>,
                .ptr       = static_cast<void *>(object),
                .debugType = typeid(T).name(),
            });
    }

    /// Runs `object`'s finalizer and then its destructor when this arena dies. A value that owns a
    /// block outside the arena registers itself through `noteFinalizable`; the block outlives the
    /// storage that handed the value out unless the storage runs the finalizer before reclaiming
    /// the value. Registering the same value again (a growing array notes every new block) keeps
    /// the one entry: the finalizer runs once, as `finalizeOnce` promises.
    void trackFinalizable(camel::core::rtdata::Object *object) {
        GUARD(object != nullptr, "Tracked finalizer contains null pointer.");
        if (!finalizableObjects_.insert(static_cast<const void *>(object)).second) {
            return;
        }
        frozenTrackedDtors_.push_back(
            TrackedDtor{
                .destroy   = &finalizeAndDestroy,
                .ptr       = static_cast<void *>(object),
                .debugType = typeid(*object).name(),
            });
    }

    /// The arena whose allocator `allocator` is, or null when it is nobody's.
    static GraphArena *arenaOf(camel::core::mm::IAllocator &allocator) {
        auto *region = dynamic_cast<RegionAllocator *>(&allocator);
        return region != nullptr ? region->arena_ : nullptr;
    }

    void releaseDraftRegion() { releaseRegion(Region::Draft, false); }
    void reserveFrozenBytes(size_t expectedBytes) {
        if (availableInRegion(Region::Frozen) >= expectedBytes) {
            return;
        }
        allocateBlock(Region::Frozen, expectedBytes);
    }

    size_t used() const { return usedInRegion(Region::Draft) + usedInRegion(Region::Frozen); }
    size_t capacity() const {
        return capacityInRegion(Region::Draft) + capacityInRegion(Region::Frozen);
    }
    size_t usedDraft() const { return usedInRegion(Region::Draft); }
    size_t usedFrozen() const { return usedInRegion(Region::Frozen); }
    const Metrics &metrics() const { return metrics_; }

  private:
    class RegionAllocator : public camel::core::mm::IAllocator {
      public:
        RegionAllocator(GraphArena *arena, Region region) : arena_(arena), region_(region) {}
        void *alloc(size_t size, size_t align = alignof(slot_t)) override {
            return arena_->allocInRegion(region_, size, align);
        }
        void free(void * /*payload*/, size_t /*payloadSize*/) override {}
        void reset() override {
            if (region_ == Region::Draft) {
                arena_->releaseDraftRegion();
            }
        }
        size_t available() const override { return arena_->availableInRegion(region_); }
        bool contains(void *ptr) const override { return arena_->containsInRegion(region_, ptr); }
        // The arena owns the compile-time values it hands out for its whole life: static storage,
        // not a value region.
        bool isStaticValueStorage() const noexcept override { return true; }
        // The arena outlives every value it hands out, so it is the one that runs their
        // finalizers: a block a value took outside the arena is released only here.
        void noteFinalizable(void *payload) override {
            arena_->trackFinalizable(static_cast<camel::core::rtdata::Object *>(payload));
        }

      private:
        friend class GraphArena;
        GraphArena *arena_;
        Region region_;
    };
    struct TrackedDtor {
        void (*destroy)(void *) = nullptr;
        void *ptr               = nullptr;
        const char *debugType   = nullptr;
    };
    struct Block {
        std::byte *basePayload = nullptr;
        std::byte *payload     = nullptr;
        size_t used            = 0;
        // The length the block was taken with, which is what the space gave it and what goes back
        // to the space: the arena's own record, since nothing in front of the payload states it.
        size_t rawCapacity = 0;
        size_t capacity    = 0;
    };
    // A block is at least this large, each further block of a region doubles, up to the
    // maximum. The minimum is small on purpose: every graph that owns a constant object or a
    // function value has an arena (a function, a lambda, a branch arm), and what most of them
    // put in it is a few dozen bytes.
    static constexpr size_t kMinBlockBytes_ = 1024;
    static constexpr size_t kMaxBlockBytes_ = 1024 * 1024;
    static constexpr size_t kGuardBytes_    = 64;
    static constexpr uint8_t kGuardPattern_ = 0xA5;

    static size_t alignUp(size_t value, size_t align) { return (value + align - 1) & ~(align - 1); }

    std::vector<Block> &blocksOf(Region region) {
        return region == Region::Draft ? draftBlocks_ : frozenBlocks_;
    }
    const std::vector<Block> &blocksOf(Region region) const {
        return region == Region::Draft ? draftBlocks_ : frozenBlocks_;
    }

    size_t &nextBlockBytesOf(Region region) {
        return region == Region::Draft ? nextDraftBlockBytes_ : nextFrozenBlockBytes_;
    }

    Block &allocateBlock(Region region, size_t minBytes) {
        auto &nextBytes           = nextBlockBytesOf(region);
        const size_t requestBytes = std::max({kMinBlockBytes_, minBytes, nextBytes});
        // The block's capacity is the number asked for here: the space hands out at least these
        // bytes, and the guards are laid out inside them.
        const size_t rawCapacity = requestBytes + kGuardBytes_ * 2;
        // Throws mm::MemoryExhausted when the meta space is at its limit.
        void *basePayload    = camel::core::mm::metaSpace().alloc(rawCapacity, alignof(slot_t));
        std::byte *payload   = static_cast<std::byte *>(basePayload) + kGuardBytes_;
        const size_t userCap = rawCapacity - kGuardBytes_ * 2;
        std::memset(static_cast<std::byte *>(basePayload), kGuardPattern_, kGuardBytes_);
        std::memset(payload + userCap, kGuardPattern_, kGuardBytes_);
        auto &blocks = blocksOf(region);
        blocks.push_back(
            Block{
                .basePayload = static_cast<std::byte *>(basePayload),
                .payload     = payload,
                .used        = 0,
                .rawCapacity = rawCapacity,
                .capacity    = userCap});
        metrics_.blockCount++;
        nextBytes = std::min(kMaxBlockBytes_, requestBytes * 2);
        return blocks.back();
    }

    void *allocInRegion(Region region, size_t size, size_t align) {
        ASSERT(align > 0 && (align & (align - 1)) == 0, "Alignment must be power-of-two.");
        auto &blocks = blocksOf(region);
        if (blocks.empty()) {
            allocateBlock(region, size + align);
        }
        auto *block        = &blocks.back();
        size_t alignedUsed = alignUp(block->used, align);
        if (alignedUsed + size > block->capacity) {
            block       = &allocateBlock(region, size + align);
            alignedUsed = alignUp(block->used, align);
        }
        ASSERT(alignedUsed + size <= block->capacity, "GraphArena block allocation overflow.");
        metrics_.wasteBytes += (alignedUsed - block->used);
        std::byte *ret     = block->payload + alignedUsed;
        block->used        = alignedUsed + size;
        metrics_.peakBytes = std::max(metrics_.peakBytes, used());
        return ret;
    }

    size_t availableInRegion(Region region) const {
        const auto &blocks = blocksOf(region);
        if (blocks.empty()) {
            return 0;
        }
        const auto &back = blocks.back();
        return back.capacity - back.used;
    }
    size_t usedInRegion(Region region) const {
        size_t total = 0;
        for (const auto &b : blocksOf(region)) {
            total += b.used;
        }
        return total;
    }
    size_t capacityInRegion(Region region) const {
        size_t total = 0;
        for (const auto &b : blocksOf(region)) {
            total += b.capacity;
        }
        return total;
    }
    bool containsInRegion(Region region, void *ptr) const {
        auto *p = static_cast<std::byte *>(ptr);
        for (const auto &b : blocksOf(region)) {
            if (p >= b.payload && p < b.payload + b.capacity) {
                return true;
            }
        }
        return false;
    }

    template <typename T> static void destroyTracked(void *ptr) {
        if (ptr != nullptr) {
            static_cast<T *>(ptr)->~T();
        }
    }
    static void finalizeAndDestroy(void *ptr) noexcept {
        if (ptr != nullptr) {
            auto *object = static_cast<camel::core::rtdata::Object *>(ptr);
            object->finalizeOnce();
            object->~Object();
        }
    }
    static void runTrackedDestructors(std::vector<TrackedDtor> &dtors) {
        EXEC_WHEN_DEBUG({
            std::unordered_set<void *> seen;
            seen.reserve(dtors.size());
            for (const auto &dtor : dtors) {
                ASSERT(dtor.ptr != nullptr, "Tracked destructor contains null pointer.");
                ASSERT(
                    seen.insert(dtor.ptr).second,
                    "Tracked destructor list has duplicate object pointer.");
            }
        });
        for (auto it = dtors.rbegin(); it != dtors.rend(); ++it) {
            if (it->destroy != nullptr) {
                it->destroy(it->ptr);
            }
        }
        dtors.clear();
    }
    void releaseRegion(Region region, bool recycleMemory = true) {
        auto &blocks = blocksOf(region);
        if (region == Region::Draft) {
            metrics_.draftFreedBytes += usedInRegion(Region::Draft);
            runTrackedDestructors(draftTrackedDtors_);
            if (!recycleMemory) {
                // The Draft region is logically released after export, but returning
                // the physical memory to metaSpace would let any dangling pointer
                // immediately corrupt the free list. Defer this to GraphArena
                // destruction and reclaim it there in one place.
                return;
            }
        }
        if (!blocks.empty()) {
            auto &meta = camel::core::mm::metaSpace();
            // The structural check walks the whole meta space, so it belongs to debug builds:
            // run for every arena in a release build it made the release of the arenas
            // quadratic in their number (a program of 8000 functions with a string constant
            // took 4.9 s with the check and 3.0 s without).
            EXEC_WHEN_DEBUG({
                ASSERT(meta.validate(), "metaSpace is corrupted before GraphArena recycle.");
                for (const auto &blk : blocks) {
                    ASSERT(
                        blk.capacity + kGuardBytes_ * 2 == blk.rawCapacity,
                        "GraphArena block capacity/guard layout mismatch.");
                    ASSERT(
                        blk.capacity >= blk.used,
                        "GraphArena block capacity is smaller than recorded used bytes.");
                    for (size_t i = 0; i < kGuardBytes_; ++i) {
                        ASSERT(
                            blk.basePayload[i] == static_cast<std::byte>(kGuardPattern_),
                            "GraphArena front guard corrupted (buffer underrun).");
                    }
                    for (size_t i = 0; i < kGuardBytes_; ++i) {
                        ASSERT(
                            blk.payload[blk.capacity + i] == static_cast<std::byte>(kGuardPattern_),
                            "GraphArena tail guard corrupted (buffer overflow).");
                    }
                }
            });
            for (const auto &blk : blocks) {
                meta.free(blk.basePayload, blk.rawCapacity);
            }
            EXEC_WHEN_DEBUG(
                ASSERT(meta.validate(), "metaSpace is corrupted after GraphArena recycle."));
        }
        blocks.clear();
    }

    std::vector<Block> draftBlocks_;
    std::vector<Block> frozenBlocks_;

    size_t nextDraftBlockBytes_;
    size_t nextFrozenBlockBytes_;
    RegionAllocator draftAllocator_;
    RegionAllocator frozenAllocator_;
    std::vector<TrackedDtor> draftTrackedDtors_;
    std::vector<TrackedDtor> frozenTrackedDtors_;
    // The values registered through trackFinalizable, so noting a growing array again is a lookup.
    std::unordered_set<const void *> finalizableObjects_;
    Metrics metrics_;
};

using graph_arena_ptr_t = std::shared_ptr<GraphArena>;

} // namespace camel::compile::gir
