// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Allocator for objects above the generational size threshold.
 *
 * Each object is a separate block. Freed blocks are kept in a size-class
 * cache (four classes per power of two, so at most 25% slack) up to
 * kMaxCachedBytes and reused by later allocations of the same class. Tensor
 * workloads free and reallocate same-sized buffers continuously; returning
 * them to the system allocator and faulting fresh pages back in dominated the
 * cost of medium-sized allocations.
 *
 * A block is the object: nothing stands in front of the payload, so in a shipping
 * build the size a block holds is the size its kind states, and a walk hands the
 * objects themselves to its visitor. A checked build also records the payload
 * length each block was asked for, so a heap snapshot can walk a block whose
 * value is still being formed. The space records which blocks it has handed out;
 * the capacity a block was taken with is derived from the size again when the
 * block goes back, by the same size class the allocation used.
 */

#pragma once

#include "allocator.h"
#include "camel/core/mm/value_size.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"

#include "camel/core/mm/debug_hook.h"

#include <bit>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <limits> // for std::numeric_limits
#include <mutex>
#include <new> // for ::operator new / ::operator delete
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::core::mm {

class LargeObjectAllocator : public IAllocator {
  public:
    /// `alignment` is the alignment of the blocks the space hands out: 8 for values, 64 for the
    /// data block space, whose payload is the block itself.
    explicit LargeObjectAllocator(
        const char *debugRegion = nullptr, size_t alignment = alignof(slot_t))
        : debugRegion_(debugRegion), alignment_(alignment) {}

    ~LargeObjectAllocator() override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (void *payload : allocated_) {
            releaseRecorded(payload);
        }
        allocated_.clear();
#ifndef NDEBUG
        allocatedSizes_.clear();
#endif
        dropCachedBlocks();
    }

    void *alloc(size_t size, size_t align = alignof(slot_t)) override {
#ifndef NDEBUG
        AllocationDebugScope debugScope;
#endif
        std::lock_guard<std::mutex> lock(mutex_);
        GUARD(
            align == alignment_ || align == alignof(slot_t),
            "Alignment other than the space's alignment is not supported");

        const size_t capacity = sizeClass(size);
        EXEC_WHEN_DEBUG({
            if (debugRegion_) {
                invokePreAllocHook(PreAllocEvent{capacity, debugRegion_});
            }
        });
        void *const block = acquireBlock(capacity);
        allocated_.insert(block);
#ifndef NDEBUG
        allocatedSizes_[block] = size;
#endif
        EXEC_WHEN_DEBUG({
            if (debugRegion_) {
                invokePostAllocHook(AllocEvent{block, capacity, debugRegion_});
            }
        });
        return block;
    }

    void free(void *payload, size_t payloadSize) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (UNLIKELY(payload == nullptr)) {
            return;
        }

        auto it = allocated_.find(payload);
        if (LIKELY(it == allocated_.end())) {
            return;
        }
        allocated_.erase(it);
#ifndef NDEBUG
        allocatedSizes_.erase(payload);
#endif
        recycleBlock(payload, sizeClass(payloadSize));
    }

    void reset() override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (void *payload : allocated_) {
            releaseRecorded(payload);
        }
        allocated_.clear();
#ifndef NDEBUG
        allocatedSizes_.clear();
#endif
        dropCachedBlocks();
    }

    size_t available() const override { return std::numeric_limits<size_t>::max(); }

    bool contains(void *ptr) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (UNLIKELY(ptr == nullptr)) {
            return false;
        }
        return allocated_.find(ptr) != allocated_.end();
    }

    void freeBulk(const std::vector<FreeRequest> &requests) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const FreeRequest &request : requests) {
            if (request.payload == nullptr) {
                continue;
            }
            auto it = allocated_.find(request.payload);
            if (it == allocated_.end()) {
                continue;
            }
            allocated_.erase(it);
#ifndef NDEBUG
            allocatedSizes_.erase(request.payload);
#endif
            recycleBlock(request.payload, sizeClass(request.payloadSize));
        }
    }

    /// Walks the objects this space holds. Each block is its payload, so there is no header to hand
    /// a visitor and no size to read from one: the visitor reads the size from the object's kind.
    void iterateObjects(const std::function<void(rtdata::Object *)> &visitor) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (void *payload : allocated_) {
            visitor(static_cast<rtdata::Object *>(payload));
        }
    }

    /// The checked build's walk, with the payload length recorded at allocation. A heap snapshot
    /// can run while the value is still being formed -- at an allocation boundary stop the block
    /// is already allocated and its kind is not written yet -- so it walks the record instead of
    /// the kind. Returns false in a build without the record; the caller then uses
    /// `iterateObjects` and reads the kind.
    bool iterateObjectsWithRecordedSize(
        const std::function<void(rtdata::Object *object, size_t bytes)> &visitor) const {
#ifndef NDEBUG
        std::lock_guard<std::mutex> lock(mutex_);
        for (void *payload : allocated_) {
            visitor(static_cast<rtdata::Object *>(payload), allocatedSizes_.at(payload));
        }
        return true;
#else
        (void)visitor;
        return false;
#endif
    }

    /// The interface's header visitor, which this space cannot serve: a block here has no header.
    /// Refuses in every build -- a walk that quietly visited nothing would read as a space holding
    /// nothing, and the sweep would then count every large object dead.
    void iterateAllocated(
        const std::function<void(void *payload, size_t blockBytes)> &visitor) const override {
        (void)visitor;
        std::fprintf(
            stderr,
            "[camel] the large-object space keeps no headers; walk its objects with "
            "iterateObjects()\n");
        std::abort();
    }

    /// Hands the cached blocks back to the system: run exit, once nothing is allocated. The
    /// cached blocks of a large-object space are the reuse pool for the next request, not live
    /// data, so a run that ends sees the space give its mapping back.
    void releaseIdle() {
        std::lock_guard<std::mutex> lock(mutex_);
        dropCachedBlocks();
    }

  private:
    static constexpr size_t kMaxCachedBytes = 256u << 20;

    /// Block capacity for a request of `bytes`: rounded up to a quarter of its power of two.
    static size_t sizeClass(size_t bytes) {
        const size_t octave = std::bit_floor(bytes);
        const size_t step   = octave >= 4 ? octave / 4 : 1;
        return (bytes + step - 1) / step * step;
    }

    void *acquireBlock(size_t capacity) {
        auto it = cachedBlocks_.find(capacity);
        if (it != cachedBlocks_.end() && !it->second.empty()) {
            void *block = it->second.back();
            it->second.pop_back();
            cachedBytes_ -= capacity;
            return block;
        }
        return ::operator new(capacity, std::align_val_t(alignment_));
    }

    /// Returns a dead object's block to the cache, or to the system when the cache is full.
    void recycleBlock(void *block, size_t capacity) {
        if (cachedBytes_ + capacity <= kMaxCachedBytes) {
            cachedBlocks_[capacity].push_back(block);
            cachedBytes_ += capacity;
            return;
        }
        releaseBlock(block);
    }

    /// Give back a block the space recorded, when the caller holds the pointer and not the length:
    /// the block's value states its own size, so the capacity comes from the kind by the same size
    /// class the allocation used. Only the container's own reclaim (reset, the destructor) is
    /// such a caller -- a release of a value states its size and goes through free.
    void releaseRecorded(void *payload) {
        auto *object = static_cast<rtdata::Object *>(payload);
        recycleBlock(payload, sizeClass(sizeForFree(object->kind(), object)));
    }

    void releaseBlock(void *block) const { ::operator delete(block, std::align_val_t(alignment_)); }

    void dropCachedBlocks() {
        for (auto &[capacity, blocks] : cachedBlocks_) {
            for (void *block : blocks) {
                releaseBlock(block);
            }
        }
        cachedBlocks_.clear();
        cachedBytes_ = 0;
    }

    const char *debugRegion_{nullptr}; // Used for debug hooks.
    size_t alignment_{alignof(slot_t)};
    /// The blocks this space has handed out. The pointer is the whole record: the capacity a
    /// block was taken with is the size class its value's size gives, both at allocation and at
    /// release.
    std::unordered_set<void *> allocated_;
#ifndef NDEBUG
    // Payload length asked for at allocation, so a heap snapshot can walk a block whose value is
    // still being formed; the release still derives the capacity from the value's kind.
    std::unordered_map<void *, size_t> allocatedSizes_;
#endif
    std::unordered_map<size_t, std::vector<void *>> cachedBlocks_; // capacity -> free blocks
    size_t cachedBytes_ = 0;
    mutable std::mutex mutex_;
};

} // namespace camel::core::mm
