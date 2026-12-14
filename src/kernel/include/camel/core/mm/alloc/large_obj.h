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
 * A block is the object: no allocator header stands in front of the payload, so
 * the size a block holds is the size its kind states, and a walk hands the
 * objects themselves to its visitor. What a header would have recorded -- the
 * capacity a block was taken with -- is kept beside the block, in the table of
 * blocks this space has handed out, which the release path consults anyway.
 */

#pragma once

#include "allocator.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"

#ifndef NDEBUG
#include "camel/core/mm/debug_hook.h"
#endif

#include <bit>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <limits> // for std::numeric_limits
#include <mutex>
#include <new> // for ::operator new / ::operator delete
#include <unordered_map>
#include <vector>

namespace camel::core::mm {

class LargeObjectAllocator : public IAllocator {
  public:
    explicit LargeObjectAllocator(const char *debugRegion = nullptr) : debugRegion_(debugRegion) {}

    ~LargeObjectAllocator() override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &entry : allocated_) {
            releaseBlock(entry.first);
        }
        allocated_.clear();
        dropCachedBlocks();
    }

    void *alloc(size_t size, size_t align = alignof(slot_t)) override {
#ifndef NDEBUG
        AllocationDebugScope debugScope;
#endif
        std::lock_guard<std::mutex> lock(mutex_);
        GUARD(align == alignof(slot_t), "Alignment other than 8 bytes is not supported");

        const size_t capacity = sizeClass(size);
        EXEC_WHEN_DEBUG({
            if (debugRegion_) {
                invokePreAllocHook(PreAllocEvent{capacity, debugRegion_});
            }
        });
        void *const block = acquireBlock(capacity);
        allocated_.emplace(block, capacity);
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
        EXEC_WHEN_DEBUG({
            GUARD(
                it->second == sizeClass(payloadSize),
                "The payload size stated at release does not match the block that was handed out");
        });
        const size_t capacity = it->second;
        allocated_.erase(it);
        recycleBlock(payload, capacity);
    }

    void reset() override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &entry : allocated_) {
            releaseBlock(entry.first);
        }
        allocated_.clear();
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
            EXEC_WHEN_DEBUG({
                GUARD(
                    it->second == sizeClass(request.payloadSize),
                    "The payload size stated at release does not match the block that was handed "
                    "out");
            });
            const size_t capacity = it->second;
            allocated_.erase(it);
            recycleBlock(request.payload, capacity);
        }
    }

    /// Walks the objects this space holds. Each block is its payload, so there is no header to hand
    /// a visitor and no size to read from one: the visitor reads the size from the object's kind.
    /// A template rather than a `std::function` so the object type is complete where the walk is
    /// written, and no indirect call stands between the space and its visitor.
    template <typename Visitor> void iterateObjects(Visitor &&visitor) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &entry : allocated_) {
            visitor(static_cast<rtdata::Object *>(entry.first));
        }
    }

    /// The interface's header visitor, which this space cannot serve: a block here has no header.
    /// Refuses in every build -- a walk that quietly visited nothing would read as a space holding
    /// nothing, and the sweep would then count every large object dead.
    void iterateAllocated(const std::function<void(ObjectHeader *)> &visitor) const override {
        (void)visitor;
        std::fprintf(
            stderr,
            "[camel] the large-object space keeps no headers; walk its objects with "
            "iterateObjects()\n");
        std::abort();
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
        return ::operator new(capacity, std::align_val_t(alignof(slot_t)));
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

    static void releaseBlock(void *block) {
        ::operator delete(block, std::align_val_t(alignof(slot_t)));
    }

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
    /// The blocks this space has handed out, and the capacity each was taken with -- the number a
    /// header in front of the payload would have recorded.
    std::unordered_map<void *, size_t> allocated_;
    std::unordered_map<size_t, std::vector<void *>> cachedBlocks_; // capacity -> free blocks
    size_t cachedBytes_ = 0;
    mutable std::mutex mutex_;
};

} // namespace camel::core::mm