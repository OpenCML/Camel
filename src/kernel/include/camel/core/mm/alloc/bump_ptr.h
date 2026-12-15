// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "allocator.h"
#include "asan_region.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"
#include "camel/utils/log.h"

#ifndef NDEBUG
#include "camel/core/mm/debug_hook.h"
#endif

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring> // for std::memset
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace camel::core::mm {

class BumpPointerAllocator : public IAllocator {
  public:
    BumpPointerAllocator(size_t capacity, const char *debugRegion = nullptr)
        : capacity_(capacity), debugRegion_(debugRegion) {
        // Capacity is measured in bytes and rounded up.
        size_t aligned_capacity = alignUp(capacity, alignof(slot_t));
        size_t num_units        = aligned_capacity / sizeof(slot_t);

        // Avoid value-initializing the whole arena: headers are installed explicitly on demand.
        buffer_ = std::unique_ptr<slot_t[]>(new slot_t[num_units]);
        start_  = reinterpret_cast<std::byte *>(buffer_.get());
        begin_  = start_;
        top_.store(start_, std::memory_order_relaxed);
        end_ = start_ + aligned_capacity; // Actual usable byte count.
        // ASAN: nothing has been handed out yet, so the whole space is unreadable; `alloc` takes
        // the poison off the block it hands out (`asan_region.h`).
        asan_region::poison(start_, aligned_capacity);
    }

    void *alloc(size_t size, size_t align = alignof(slot_t)) override {
#ifndef NDEBUG
        AllocationDebugScope debugScope;
#endif
        GUARD(align == alignof(slot_t), "Alignment other than 8 bytes is not supported");
        SharedOperationGuard guard(*this);

        // The block's total size, rounded up.
        // This keeps top_ aligned at all times, so no allocation has to align it afterwards.
        size_t total_size = totalFor(size);
        EXEC_WHEN_DEBUG({
            invokePreAllocHook(PreAllocEvent{total_size, debugRegion_ ? debugRegion_ : "bump"});
        });
        std::byte *currentTop = nullptr;
        std::byte *newTop     = nullptr;

        while (true) {
            currentTop = top_.load(std::memory_order_relaxed);
            newTop     = currentTop + total_size;
            if (UNLIKELY(newTop > end_)) {
                return nullptr;
            }

            if (LIKELY(top_.compare_exchange_weak(
                    currentTop,
                    newTop,
                    std::memory_order_acq_rel,
                    std::memory_order_relaxed))) {
                break;
            }
        }

        // ASAN: the bytes above the old top are poisoned; this block is being handed out, so take
        // the poison off before the caller's payload is written into it (`asan_region.h`).
        asan_region::unpoison(currentTop, total_size);

        // The block is its payload: nothing is written in front of it, so the space records the
        // length it handed out -- the only answer a release or a walk has.
        std::byte *result = currentTop;
        {
            std::lock_guard<std::mutex> lock(recordsMutex_);
            blocks_.push_back(BlockRecord{result, total_size});
        }

        EXEC_WHEN_DEBUG({
            CAMEL_LOG_DEBUG_S(
                "BumpPtr",
                "[{}] Allocated {} bytes ({}) from {}, obj size {}, now top at {}",
                formatAddress(start_, true),
                total_size,
                formatAddress(result, true),
                formatAddress(currentTop, true),
                size,
                formatAddress(newTop, true));

            // In debug builds, fill only the payload (result to newTop) with
            // 0xDEADBEAF and leave the header untouched.
            std::size_t bytes_to_fill = static_cast<std::size_t>(newTop - result);
            std::size_t words         = bytes_to_fill / sizeof(uint32_t);
            uint32_t *p               = reinterpret_cast<uint32_t *>(result);
            for (std::size_t i = 0; i < words; ++i) {
                p[i] = 0xDEADBEAF;
            }

            // Handle any trailing bytes if the end is not 4-byte aligned.
            std::size_t remain = bytes_to_fill % sizeof(uint32_t);
            if (remain > 0) {
                std::byte *byteTail = reinterpret_cast<std::byte *>(p + words);
                std::memset(byteTail, 0xCD, remain);
            }
        });

        EXEC_WHEN_DEBUG({
            // All bump allocations trigger the debug breakpoint, including
            // perm/meta, so alloc-step works in every region.
            invokePostAllocHook(
                AllocEvent{result, total_size, debugRegion_ ? debugRegion_ : "bump"});
        });
        return result;
    }

    void free(void *payload, size_t payloadSize) override {
        withExclusiveAccess([&] {
            GUARD(containsUnlocked(payload), "Pointer does not belong to this allocator");

            // The record this space keeps is the only answer a release has; a statement that
            // disagrees with it is caught here rather than rolling the top back past a block the
            // space did not hand out at that length.
            {
                std::lock_guard<std::mutex> lock(recordsMutex_);
                GUARD(!blocks_.empty(), "Free pointer was not allocated by this allocator");
                GUARD(
                    blocks_.back().payload == payload &&
                        blocks_.back().bytes == totalFor(payloadSize),
                    "The payload size stated at release does not match the block the allocation "
                    "recorded");
                blocks_.pop_back();
            }

            // Roll top_ back to where the block starts: the block is its payload.
            auto *newTop = reinterpret_cast<std::byte *>(payload);

            EXEC_WHEN_DEBUG({
                auto *oldTop = top_.load(std::memory_order_relaxed);
                CAMEL_LOG_DEBUG_S(
                    "BumpPtr",
                    "[{}] Freeing object at {}, now top at {}",
                    formatAddress(start_, true),
                    formatAddress(payload, true),
                    formatAddress(newTop, true));

                // In debug builds, fill the released space (newTop to oldTop)
                // with 0xDEADBEEF.
                std::size_t bytes_to_fill = static_cast<std::size_t>(oldTop - newTop);
                std::size_t words         = bytes_to_fill / sizeof(uint32_t);

                uint32_t *p = reinterpret_cast<uint32_t *>(newTop);
                for (std::size_t i = 0; i < words; ++i) {
                    p[i] = 0xDEADBEEF;
                }

                // Handle any trailing bytes if the end is not 4-byte aligned.
                std::size_t remain = bytes_to_fill % sizeof(uint32_t);
                if (remain > 0) {
                    std::byte *byteTail = reinterpret_cast<std::byte *>(p + words);
                    std::memset(byteTail, 0xEF, remain);
                }
            });

            // ASAN: the space has just taken the block back, so the bytes above the new top go
            // back under the shadow; a write through a pointer that still names them (or a write
            // past the end of the block that is handed out next) is reported at the write.
            asan_region::poison(
                newTop,
                static_cast<size_t>(top_.load(std::memory_order_relaxed) - newTop));
            top_.store(newTop, std::memory_order_release);
        });
    }

    void reset() override {
        withExclusiveAccess([&] {
            begin_ = start_;
            {
                std::lock_guard<std::mutex> lock(recordsMutex_);
                blocks_.clear();
            }
            // ASAN: after a reset nothing is handed out; the whole space goes back under the
            // shadow, and `alloc` takes the poison off the blocks it hands out.
            asan_region::poison(start_, capacity());
            top_.store(start_, std::memory_order_release);
        });
    }

    // Safepoint poisoning (--gc-check poison, see gen.h). Empties the space like reset(), but
    // first overwrites every word of the blocks it held with `poisonWord`, and then keeps
    // allocating above them while at least `minFreeBytes` remain, so the addresses of the
    // objects that were just evacuated are not handed out again until the space has been
    // walked once to its end. A pointer that still names one of them reads the poison.

    // Before the space receives the survivors of a collection in poison mode: starts over at
    // the base when fewer than `neededBytes` remain above the current top. The space must be
    // empty.

    size_t capacity() const { return static_cast<size_t>(end_ - start_); }

    // Bytes held by the blocks, each block being its payload.
    size_t used() const {
        return static_cast<size_t>(top_.load(std::memory_order_acquire) - begin_);
    }

    // Whether `ptr` lies inside the blocks the space holds now. contains() is true for the
    // whole reservation, including what a reset left behind.

    size_t available() const override {
        std::byte *top = top_.load(std::memory_order_acquire);
        return top <= end_ ? static_cast<size_t>(end_ - top) : 0;
    }

    bool contains(void *ptr) const override { return containsUnlocked(ptr); }

    std::byte *start() const { return start_; }
    std::byte *top() const { return top_.load(std::memory_order_acquire); }
    std::byte *end() const { return end_; }

    void iterateAllocated(
        const std::function<void(void *payload, size_t blockBytes)> &visitor) const override {
        withExclusiveAccess([&] {
            std::lock_guard<std::mutex> lock(recordsMutex_);
            std::byte *topSnapshot = top_.load(std::memory_order_relaxed);
            for (const BlockRecord &block : blocks_) {
                GUARD(block.bytes % alignof(slot_t) == 0, "Object size not aligned");
                GUARD(block.payload + block.bytes <= topSnapshot, "Object extends beyond top");
                visitor(block.payload, block.bytes);
            }
        });
    }

    void freeBulk(const std::vector<FreeRequest> & /*requests*/) override {
        throw std::runtime_error("Bump pointer allocator does not support bulk free");
    }

    void swap(BumpPointerAllocator &other) {
        if (this == &other) {
            return;
        }

        std::scoped_lock lock(exclusiveMutex_, other.exclusiveMutex_);
        exclusiveMode_.store(true, std::memory_order_release);
        other.exclusiveMode_.store(true, std::memory_order_release);
        waitForExclusiveQuiescence();
        other.waitForExclusiveQuiescence();

        using std::swap;
        swap(capacity_, other.capacity_);
        swap(debugRegion_, other.debugRegion_);
        swap(buffer_, other.buffer_);
        swap(start_, other.start_);
        swap(begin_, other.begin_);
        {
            std::scoped_lock recordsLock(recordsMutex_, other.recordsMutex_);
            blocks_.swap(other.blocks_);
        }
        std::byte *thisTop  = top_.load(std::memory_order_relaxed);
        std::byte *otherTop = other.top_.load(std::memory_order_relaxed);
        top_.store(otherTop, std::memory_order_relaxed);
        other.top_.store(thisTop, std::memory_order_relaxed);
        swap(end_, other.end_);

        exclusiveMode_.store(false, std::memory_order_release);
        other.exclusiveMode_.store(false, std::memory_order_release);
    }

  private:
    /// One block this space has handed out: where its payload is, and how long the block is. The
    /// space records it when it hands the block out, because nothing in front of the payload states
    /// the length and a release or a walk has no other answer.
    struct BlockRecord {
        std::byte *payload = nullptr;
        size_t bytes       = 0;
    };

    size_t capacity_;
    const char *debugRegion_{nullptr}; // Used for debug hooks; nullptr means no hook.
    std::unique_ptr<slot_t[]> buffer_;
    std::byte *start_;
    // First block the space holds. It is start_ except in poison mode.
    std::byte *begin_;
    std::atomic<std::byte *> top_;
    std::byte *end_;
    std::vector<BlockRecord> blocks_;
    mutable std::mutex recordsMutex_;
    mutable std::atomic<bool> exclusiveMode_{false};
    mutable std::atomic<size_t> activeOps_{0};
    mutable std::mutex exclusiveMutex_;

    class SharedOperationGuard {
      public:
        explicit SharedOperationGuard(const BumpPointerAllocator &owner) : owner_(owner) {
            owner_.beginSharedOperation();
        }

        ~SharedOperationGuard() { owner_.endSharedOperation(); }

      private:
        const BumpPointerAllocator &owner_;
    };

    bool containsUnlocked(void *ptr) const {
        auto *raw = reinterpret_cast<std::byte *>(ptr);
        return raw >= start_ && raw < end_;
    }

    void beginSharedOperation() const {
        for (;;) {
            while (exclusiveMode_.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }

            activeOps_.fetch_add(1, std::memory_order_acq_rel);
            if (!exclusiveMode_.load(std::memory_order_acquire)) {
                return;
            }

            activeOps_.fetch_sub(1, std::memory_order_acq_rel);
        }
    }

    void endSharedOperation() const { activeOps_.fetch_sub(1, std::memory_order_acq_rel); }

    void waitForExclusiveQuiescence() const {
        while (activeOps_.load(std::memory_order_acquire) != 0) {
            std::this_thread::yield();
        }
    }

    template <typename Fn> void withExclusiveAccess(Fn &&fn) const {
        std::lock_guard<std::mutex> lock(exclusiveMutex_);
        exclusiveMode_.store(true, std::memory_order_release);
        waitForExclusiveQuiescence();

        try {
            std::forward<Fn>(fn)();
            exclusiveMode_.store(false, std::memory_order_release);
        } catch (...) {
            exclusiveMode_.store(false, std::memory_order_release);
            throw;
        }
    }
};

} // namespace camel::core::mm
