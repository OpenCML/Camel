// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "allocator.h"
#include "asan_region.h"
#include "camel/core/mm/value_size.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"

#include "camel/core/mm/debug_hook.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
#include <deque>
#endif
#include <format>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::core::mm {

#ifndef NDEBUG
/// How many bytes a value space writes its record short by, when a test asks for it: the record of
/// a block's length says that length minus this, so the comparison at the release can be shown to
/// fail instead of being taken on trust. The `test::short_record` pass sets it, and it stays zero
/// unless that pass is named. The shipping build derives the size and keeps no second copy of it,
/// so nothing there reads this -- the whole switch is inside `#ifndef NDEBUG` -- and it is never an
/// answer to a question about the heap.
size_t shortRecordBytesForTest() noexcept;
/// Set that number. The one caller is the test pass that carries the switch.
void setShortRecordBytesForTest(size_t bytes) noexcept;
#endif

/// The length of a block a free-list space hands out: the common rounding (`totalFor`) with this
/// space's floor under it. A block here has to describe itself once it is free -- a length and a
/// next pointer -- so a block is at least one free block long. Without the floor an empty payload
/// rounds to a single slot, which is half a free block: the allocation hands it out and the release
/// cannot link it back. The checked build found that on all eight counted-box cases under
/// `test/cases/para/core`, each of which boxes a value, 8 of 8 aborting in the insert. The
/// allocation, both releases and
/// both walks go through this one function, so their numbers agree in every build.
inline constexpr size_t kFreeBlockBytes = 2 * sizeof(slot_t);

inline constexpr size_t freeListBlockBytes(size_t payloadSize) {
    return totalFor(payloadSize) < kFreeBlockBytes ? kFreeBlockBytes : totalFor(payloadSize);
}

// The floor, proved: an empty payload takes a whole free block (not one slot) and a payload of
// exactly one free block takes exactly one. A header term coming back, or the floor being dropped,
// fails to build here instead of aborting the first time such a block is released.
static_assert(
    freeListBlockBytes(0) == kFreeBlockBytes,
    "an empty payload takes a whole free block: a released block has to describe itself");
static_assert(
    freeListBlockBytes(kFreeBlockBytes) == kFreeBlockBytes,
    "a payload of one whole free block pays exactly that");

class FreeListAllocator : public IAllocator {
  public:
    explicit FreeListAllocator(
        size_t capacity, const char *debugRegion = nullptr, bool payloadIsValue = false)
        : capacity_(capacity), debugRegion_(debugRegion), payloadIsValue_(payloadIsValue) {
        size_t aligned_capacity = alignUp(capacity, alignof(slot_t));
        size_t num_units        = aligned_capacity / sizeof(slot_t);

        // Avoid value-initializing the whole arena: allocator metadata initializes blocks lazily.
        buffer_ = std::unique_ptr<slot_t[]>(new slot_t[num_units]);
        start_  = reinterpret_cast<std::byte *>(buffer_.get());
        end_    = start_ + aligned_capacity;

        freeList_       = reinterpret_cast<FreeBlock *>(start_);
        freeList_->size = aligned_capacity;
        freeList_->next = nullptr;
        // ASAN: the arena starts out entirely free. Only the first link of the free list stays
        // readable; every byte the allocator has not handed out is unreadable from here on, so a
        // write into it is reported where it happens (`asan_region.h`).
        poisonFreePayload(freeList_);
    }

    void *alloc(size_t size, size_t align = alignof(slot_t)) override {
#ifndef NDEBUG
        AllocationDebugScope debugScope;
#endif
        std::lock_guard<std::mutex> lock(mutex_);
        GUARD(align == alignof(slot_t), "Alignment other than 8 bytes is not supported");

        size_t total_size = freeListBlockBytes(size);

        FreeBlock **prevPtr = &freeList_;
        FreeBlock *curr     = freeList_;
        EXEC_WHEN_DEBUG(validateFreeListUnlocked(std::format("an allocation of {} bytes", size)));

        while (curr) {
            GUARD(curr->size >= sizeof(FreeBlock), "Corrupted free block");
            GUARD(curr->size % alignof(slot_t) == 0, "Unaligned free block");

            // A block goes out only where what is left of it can be described: the exact fit, or a
            // remainder that still stands as a free block. A remainder below `sizeof(FreeBlock)`
            // cannot, and handing the whole block over would write its own, larger size into the
            // header, which the releasing side cannot know: it states the size it asked for. The
            // block is then never handed out with a header that disagrees with that statement, and
            // a remainder too small to describe stays in the list rather than being lost.
            const bool fitsExactly = curr->size == total_size;
            const bool leavesFreeBlock =
                curr->size > total_size && curr->size - total_size >= sizeof(FreeBlock);
            if (LIKELY(fitsExactly || leavesFreeBlock)) {
                EXEC_WHEN_DEBUG({
                    if (debugRegion_) {
                        invokePreAllocHook(PreAllocEvent{total_size, debugRegion_});
                    }
                });
                std::byte *blockStart = reinterpret_cast<std::byte *>(curr);
                // The header is written over the free block: read its fields first.
                FreeBlock *const next  = curr->next;
                const size_t blockSize = curr->size;
                size_t remaining       = blockSize - total_size;

                // ASAN: the block was unreadable while it was free (its first link only was
                // readable). It is being handed out, so take the poison off before the object
                // header and the caller's payload are written into it; the part that stays free
                // goes back under the shadow below.
                asan_region::unpoison(blockStart, blockSize);

                if (LIKELY(remaining >= sizeof(FreeBlock))) {
                    // Split the block. The remainder becomes a free block; the part handed out
                    // needs nothing written in front of it.
                    FreeBlock *newBlock = reinterpret_cast<FreeBlock *>(blockStart + total_size);
                    newBlock->size      = remaining;
                    newBlock->next      = next;

                    *prevPtr = newBlock;
                    poisonFreePayload(newBlock);
                } else {
                    // Allocate the whole block.
                    *prevPtr = next;
                }
                void *payloadPtr       = blockStart;
                const size_t allocSize = (remaining >= sizeof(FreeBlock)) ? total_size : blockSize;
                // The space's record of what it has handed out: the block's length, keyed by the
                // payload. For a raw space it is the only answer a release has, so it is kept in
                // every build. For a value space the release derives its length from the kind, and
                // the record is the checked build's second copy to compare that derivation against.
                // The checked build's heap snapshot may run while the value is still being formed
                // (an allocation boundary stop); it walks the record so it never reads a kind that
                // is not written yet. For every completed value the derivation is still the answer.
                if (!payloadIsValue_ || kRecordValueBlocks) {
#ifndef NDEBUG
                    // Short by the number a test asked for, so that the comparison at the release
                    // can be shown to fail instead of being taken on trust. A raw space's record is
                    // an answer, not a copy, so the shift is only ever made to a value space's.
                    const size_t shortBy  = payloadIsValue_ ? shortRecordBytesForTest() : 0;
                    const size_t recorded = allocSize - shortBy;
#else
                    const size_t recorded = allocSize;
#endif
                    allocatedSizes_[payloadPtr] = recorded;
                }
                EXEC_WHEN_DEBUG({
                    if (debugRegion_) {
                        invokePostAllocHook(AllocEvent{payloadPtr, allocSize, debugRegion_});
                    }
                });
                return payloadPtr;
            }

            prevPtr = &(curr->next);
            curr    = curr->next;
        }

        return nullptr;
    }

    /// Checks that every free block lies inside the arena; a violation means some allocation was
    /// written past its end.
    void validateFreeList(std::string_view context) const {
        std::lock_guard<std::mutex> lock(mutex_);
        validateFreeListUnlocked(context);
    }

    void validateFreeListUnlocked(std::string_view context) const {
        for (FreeBlock *fb = freeList_; fb != nullptr; fb = fb->next) {
            const auto *addr = reinterpret_cast<const std::byte *>(fb);
            if (addr < start_ || addr >= end_ || addr + fb->size > end_) {
                throw std::runtime_error(std::format("Free list corrupted after {}.", context));
            }
        }
    }

    void free(void *payload, size_t payloadSize) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (UNLIKELY(!payload))
            return;

        const size_t total_size = freeListBlockBytes(payloadSize);

        // The stated size is what goes back into the free list, so a drifted statement links a
        // block of the wrong length and the next allocation can hand out bytes another value still
        // holds. A raw space therefore checks the statement in every build, against the record that
        // is its only answer. A value space checks it in the checked build only, against the copy
        // that build keeps: in the shipping build the derivation (mm/value_size.cpp) is the one
        // answer, and there is nothing to compare it with.
        if (LIKELY(!payloadIsValue_)) {
            auto allocIt = allocatedSizes_.find(payload);
            GUARD(
                allocIt != allocatedSizes_.end(),
                "Free pointer was not allocated by this allocator.");
            GUARD(
                allocIt->second == total_size,
                "The payload size stated at release does not match the size the allocation "
                "recorded");
            allocatedSizes_.erase(allocIt);
        } else if (kRecordValueBlocks) {
            auto allocIt       = allocatedSizes_.find(payload);
            const auto *object = static_cast<const rtdata::Object *>(payload);
            GUARD(
                allocIt != allocatedSizes_.end(),
                std::format(
                    "The released value of kind {} is not a block this space handed out",
                    static_cast<int>(object->kind())));
            GUARD(
                allocIt->second == total_size,
                std::format(
                    "The size derived for the released value of kind {} is {} bytes, and the block "
                    "it is released from was allocated for {} bytes",
                    static_cast<int>(object->kind()),
                    total_size,
                    allocIt->second));
            allocatedSizes_.erase(allocIt);
        }

        releaseBlockLocked(payload, total_size);
    }

    /// Release a block whose length only this space knows, because it recorded the length when it
    /// handed the block out. It is the release of a raw block: nothing at the payload states how
    /// long it is. A pointer this space did not hand out is refused in every build -- guessing a
    /// length there hands back bytes the space never gave, and no caller of this entry has another
    /// way to be told. Returns the length of the block it gave back, the length this space
    /// recorded, so the space that counts its blocks subtracts the bytes it counted.
    size_t freeRecorded(void *payload) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (UNLIKELY(!payload))
            return 0;

        auto allocIt = allocatedSizes_.find(payload);
        GUARD(
            allocIt != allocatedSizes_.end(),
            "freeRecorded() was given a pointer this space did not hand out");
        const size_t total_size = allocIt->second;
        allocatedSizes_.erase(allocIt);
        releaseBlockLocked(payload, total_size);
        return total_size;
    }

    /// The release of a slot that is not a value: the space hands one out and takes it straight
    /// back, so that it has a segment from construction on, and there is no `rtdata::Object` at
    /// that payload whose kind would give a size. The stated size is the length the block goes
    /// back with, and it goes back into the free list by the same steps as `free`. A release of a
    /// value goes through `free`, which derives the size from the value's kind; this entry never
    /// stands in for that one.
    void releaseReservation(void *payload, size_t payloadSize) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (UNLIKELY(!payload))
            return;

        const size_t total_size = freeListBlockBytes(payloadSize);
        if (LIKELY(!payloadIsValue_)) {
            auto allocIt = allocatedSizes_.find(payload);
            GUARD(
                allocIt != allocatedSizes_.end(),
                "Free pointer was not allocated by this allocator.");
            GUARD(
                allocIt->second == total_size,
                "The payload size stated at release does not match the size the allocation "
                "recorded");
            allocatedSizes_.erase(allocIt);
        } else if (kRecordValueBlocks) {
            allocatedSizes_.erase(payload);
        }

        releaseBlockLocked(payload, total_size);
    }

    void freeBulk(const std::vector<FreeRequest> &requests) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (UNLIKELY(requests.empty()))
            return;

        std::vector<std::pair<std::byte *, size_t>> blocks;
        blocks.reserve(requests.size());

        for (const FreeRequest &request : requests) {
            size_t obj_size = freeListBlockBytes(request.payloadSize);
            // The same check as `free`. A raw space compares the stated size against the record
            // that is its only answer, in every build; a value space compares it in the checked
            // build against the copy that build keeps. This is the bulk path every collection
            // releases values by, so it is where a derivation that no longer adds up (a kind whose
            // formula and whose allocation site have parted) shows up.
            if (LIKELY(!payloadIsValue_)) {
                auto allocIt = allocatedSizes_.find(request.payload);
                GUARD(
                    allocIt != allocatedSizes_.end(),
                    "Bulk free pointer was not allocated by this allocator.");
                GUARD(
                    allocIt->second == obj_size,
                    "The payload size stated at release does not match the size the allocation "
                    "recorded");
                allocatedSizes_.erase(allocIt);
            } else if (kRecordValueBlocks) {
                auto allocIt       = allocatedSizes_.find(request.payload);
                const auto *object = static_cast<const rtdata::Object *>(request.payload);
                GUARD(
                    allocIt != allocatedSizes_.end(),
                    std::format(
                        "The released value of kind {} is not a block this space handed out",
                        static_cast<int>(object->kind())));
                GUARD(
                    allocIt->second == obj_size,
                    std::format(
                        "The size derived for the released value of kind {} is {} bytes, and the "
                        "block it is released from was allocated for {} bytes",
                        static_cast<int>(object->kind()),
                        obj_size,
                        allocIt->second));
                allocatedSizes_.erase(allocIt);
            }
            GUARD(obj_size % alignof(slot_t) == 0, "Object size not aligned");
            std::byte *addr = static_cast<std::byte *>(request.payload);
            GUARD(addr >= start_ && addr < end_, "Bulk free pointer is out of allocator range.");
            GUARD(addr + obj_size <= end_, "Bulk free block exceeds allocator range.");
            blocks.emplace_back(addr, obj_size);
        }

        // Sort by address.
        std::sort(blocks.begin(), blocks.end(), [](const auto &a, const auto &b) {
            return a.first < b.first;
        });

        // Check for overlap and duplicates.
        for (size_t i = 1; i < blocks.size(); ++i) {
            GUARD(blocks[i - 1].first != blocks[i].first, "Duplicate blocks in freeBulk");
            GUARD(
                blocks[i - 1].first + blocks[i - 1].second <= blocks[i].first,
                "Overlapping blocks in freeBulk");
        }

        // Detect double frees.
        EXEC_WHEN_DEBUG({
            for (const auto &[addr, size] : blocks) {
                FreeBlock *fb = freeList_;
                while (fb) {
                    std::byte *fb_start  = reinterpret_cast<std::byte *>(fb);
                    std::byte *fb_end    = fb_start + fb->size;
                    std::byte *block_end = addr + size;

                    // Check for overlap.
                    GUARD(!(addr < fb_end && block_end > fb_start), "Double free in bulk");

                    fb = fb->next;
                }
            }
        });

        // Insert and coalesce one block at a time. The blocks come in address order, so each
        // search resumes at the free block the previous one ended in: one pass over the free
        // list for the whole batch. Restarting from the head for every block made a sweep
        // quadratic in the number of dead objects scattered between live ones (56,000 dead
        // arrays, each between two live ones: over 100 s for one sweep).
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
        for (const auto &[addr, size] : blocks) {
            releaseBlockOrQuarantineLocked(addr, size);
        }
#else
        FreeBlock *resumeAt = nullptr;
        for (const auto &[addr, size] : blocks) {
            resumeAt = insertAndCoalesce(addr, size, resumeAt);
            poisonFreePayload(resumeAt);
        }
#endif
    }

    /// Whether `payload` is a block this allocator handed out and has not freed. The table is the
    /// raw space's own record; a value space has no answer here in the shipping build.
    bool isAllocated(void *payload) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return allocatedSizes_.contains(payload);
    }

    void reset() override {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t total_capacity = end_ - start_;
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
        asan_region::unpoison(start_, total_capacity);
        quarantine_.clear();
        quarantineByStart_.clear();
        quarantineBytes_ = 0;
#endif
        freeList_             = reinterpret_cast<FreeBlock *>(start_);
        freeList_->size       = total_capacity;
        freeList_->next       = nullptr;
        allocatedSizes_.clear();
        poisonFreePayload(freeList_);
    }

    size_t available() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t total    = 0;
        FreeBlock *curr = freeList_;
        std::unordered_set<const void *> visited;

        while (curr) {
            if (UNLIKELY(visited.find(curr) != visited.end())) {
                throw std::runtime_error("Cyclic free list detected");
            }
            visited.insert(curr);

            GUARD(curr->size >= sizeof(FreeBlock), "Invalid free block size");
            total += curr->size;
            curr = curr->next;
        }
        return total;
    }

    bool contains(void *ptr) const override {
        auto *raw = reinterpret_cast<std::byte *>(ptr);
        return raw >= start_ && raw < end_;
    }

    /// Walk the blocks this space has handed out. A raw space reads its own record, which is the
    /// only answer it has; a value space walks the arena by the step each value's kind gives, the
    /// same step its release states, because the value is at the payload and nothing in front of it
    /// states a length.
    void iterateAllocated(
        const std::function<void(void *payload, size_t blockBytes)> &visitor) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!payloadIsValue_) {
            for (const auto &[payload, blockBytes] : allocatedSizes_) {
                visitor(payload, blockBytes);
            }
            return;
        }

        std::byte *current = start_;
        FreeBlock *fb      = freeList_;

        while (LIKELY(current < end_)) {
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
            if (const auto quarantined = quarantineByStart_.find(current);
                UNLIKELY(quarantined != quarantineByStart_.end())) {
                GUARD(
                    !fb || reinterpret_cast<std::byte *>(fb) > current,
                    "Free list ordering error");
                const size_t step = quarantined->second;
                GUARD(step % alignof(slot_t) == 0, "Quarantined block not aligned");
                GUARD(current + step <= end_, "Quarantined block out of bounds");
                if (fb) {
                    GUARD(
                        current + step <= reinterpret_cast<std::byte *>(fb),
                        "Quarantined block overlaps with free block");
                }
                current += step;
                continue;
            }
#endif
            if (UNLIKELY(fb && reinterpret_cast<std::byte *>(fb) == current)) {
                GUARD(fb->size >= sizeof(FreeBlock), "Free block too small");
                GUARD(fb->size % alignof(slot_t) == 0, "Free block not aligned");
                GUARD(current + fb->size <= end_, "Free block out of bounds");

                current += fb->size;
                fb = fb->next;
            } else {
                GUARD(
                    !fb || reinterpret_cast<std::byte *>(fb) > current,
                    "Free list ordering error");

                auto *object      = reinterpret_cast<rtdata::Object *>(current);
                const size_t step = freeListBlockBytes(sizeForFree(object->kind(), object));

                GUARD(step % alignof(slot_t) == 0, "Object size not aligned");
                GUARD(current + step <= end_, "Object out of bounds");
                if (fb) {
                    GUARD(
                        current + step <= reinterpret_cast<std::byte *>(fb),
                        "Object overlaps with free block");
                }

                visitor(object, step);
                current += step;
            }
        }

        GUARD(current == end_, "Did not reach end");
        GUARD(fb == nullptr, "Free list not fully consumed");
    }

    /// The checked build's walk of a value space, by the block length the allocator recorded when
    /// it handed the block out. A heap snapshot can run while a value is still being formed -- at
    /// an allocation boundary stop the block is already allocated and its kind is not written yet
    /// -- so the snapshot walks the record instead of the kind. A raw space already reads its
    /// record in `iterateAllocated`; returns false there and in a build without the record, and
    /// the caller then uses `iterateAllocated`.
    bool iterateAllocatedRecorded(
        const std::function<void(void *payload, size_t blockBytes)> &visitor) const {
        if (!kRecordValueBlocks) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        if (!payloadIsValue_) {
            return false;
        }
        for (const auto &[payload, blockBytes] : allocatedSizes_) {
            visitor(payload, blockBytes);
        }
        return true;
    }

    /// The same walk, handing over the values this space holds. Its answer to "how long is this
    /// block" is the one the release states: the size the value's kind gives, rounded by
    /// `totalFor`. A block goes out only at exactly that length (`alloc`), and the release check
    /// compares the same two numbers in every build, so the step agrees with the allocation for
    /// every live value.
    void iterateObjects(const std::function<void(rtdata::Object *)> &visitor) const override {
        iterateAllocated([&visitor](void *payload, size_t /*blockBytes*/) {
            visitor(static_cast<rtdata::Object *>(payload));
        });
    }

    bool validate() const {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            // Step 1: validate the free list itself.
            std::unordered_set<const void *> freeBlockSet;
            FreeBlock *curr    = freeList_;
            FreeBlock *prev_fb = nullptr;
            size_t free_total  = 0;

            while (curr) {
                // Detect cycles.
                if (UNLIKELY(freeBlockSet.find(curr) != freeBlockSet.end())) {
                    return false;
                }
                freeBlockSet.insert(curr);

                std::byte *curr_start = reinterpret_cast<std::byte *>(curr);
                if (UNLIKELY(curr_start < start_ || curr_start >= end_)) {
                    return false;
                }
                std::byte *curr_end = curr_start + curr->size;

                // Boundary checks.
                if (UNLIKELY(curr_start < start_ || curr_end > end_)) {
                    return false;
                }

                // Size and alignment checks.
                if (UNLIKELY(curr->size < sizeof(FreeBlock) || curr->size % alignof(slot_t) != 0)) {
                    return false;
                }

                // Check sorting and absence of overlap.
                if (UNLIKELY(prev_fb)) {
                    std::byte *prev_start = reinterpret_cast<std::byte *>(prev_fb);
                    std::byte *prev_end   = prev_start + prev_fb->size;

                    if (UNLIKELY(prev_start >= curr_start)) {
                        return false; // Not sorted.
                    }
                    if (UNLIKELY(prev_end > curr_start)) {
                        return false; // Overlap.
                    }
                    // Check whether adjacent blocks should be merged.
                    if (UNLIKELY(prev_end == curr_start)) {
                        return false; // Adjacent blocks should have been merged.
                    }
                }

                free_total += curr->size;
                prev_fb = curr;
                curr    = curr->next;
            }

            // Step 2: every byte of the arena is either a free block or a block the space recorded.
            // The recorded lengths are the only lengths there are, so the check is that they add up
            // to the rest of the arena and that none of them overlaps a free block.
            size_t allocated_total = 0;
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
            size_t quarantined_total = 0;
#endif
            if (!payloadIsValue_) {
                for (const auto &[payload, blockBytes] : allocatedSizes_) {
                    auto *startOfBlock = static_cast<std::byte *>(payload);
                    if (UNLIKELY(startOfBlock < start_ || startOfBlock >= end_)) {
                        return false;
                    }
                    if (UNLIKELY(blockBytes % alignof(slot_t) != 0)) {
                        return false;
                    }
                    if (UNLIKELY(startOfBlock + blockBytes > end_)) {
                        return false;
                    }
                    for (FreeBlock *fb = freeList_; fb != nullptr; fb = fb->next) {
                        const auto *fbStart = reinterpret_cast<const std::byte *>(fb);
                        if (UNLIKELY(
                                startOfBlock < fbStart + fb->size &&
                                startOfBlock + blockBytes > fbStart)) {
                            return false; // A recorded block overlaps a free block.
                        }
                    }
                    allocated_total += blockBytes;
                }
            } else {
                std::byte *scan        = start_;
                FreeBlock *expected_fb = freeList_;
                while (UNLIKELY(scan < end_)) {
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
                    if (const auto quarantined = quarantineByStart_.find(scan);
                        UNLIKELY(quarantined != quarantineByStart_.end())) {
                        const size_t step = quarantined->second;
                        if (UNLIKELY(step % alignof(slot_t) != 0 || scan + step > end_)) {
                            return false;
                        }
                        if (UNLIKELY(expected_fb)) {
                            std::byte *next_fb_start = reinterpret_cast<std::byte *>(expected_fb);
                            if (UNLIKELY(scan + step > next_fb_start)) {
                                return false;
                            }
                        }
                        scan += step;
                        continue;
                    }
#endif
                    if (UNLIKELY(
                            expected_fb && reinterpret_cast<std::byte *>(expected_fb) == scan)) {
                        scan += expected_fb->size;
                        expected_fb = expected_fb->next;
                    } else {
                        if (UNLIKELY(
                                expected_fb && reinterpret_cast<std::byte *>(expected_fb) < scan)) {
                            return false; // Free-list order is incorrect.
                        }
                        auto *object      = reinterpret_cast<rtdata::Object *>(scan);
                        const size_t step = freeListBlockBytes(sizeForFree(object->kind(), object));
                        if (UNLIKELY(scan + step > end_)) {
                            return false;
                        }
                        if (UNLIKELY(expected_fb)) {
                            std::byte *next_fb_start = reinterpret_cast<std::byte *>(expected_fb);
                            if (UNLIKELY(scan + step > next_fb_start)) {
                                return false;
                            }
                        }
                        allocated_total += step;
                        scan += step;
                    }
                }
                if (UNLIKELY(scan != end_)) {
                    return false;
                }
                if (UNLIKELY(expected_fb != nullptr)) {
                    return false;
                }
            }
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
            for (const auto &[startOfBlock, blockBytes] : quarantineByStart_) {
                if (UNLIKELY(
                        startOfBlock < start_ || startOfBlock >= end_ ||
                        blockBytes % alignof(slot_t) != 0 || startOfBlock + blockBytes > end_)) {
                    return false;
                }
                for (FreeBlock *fb = freeList_; fb != nullptr; fb = fb->next) {
                    const auto *fbStart = reinterpret_cast<const std::byte *>(fb);
                    if (UNLIKELY(
                            startOfBlock < fbStart + fb->size &&
                            startOfBlock + blockBytes > fbStart)) {
                        return false; // A quarantined block overlaps a free block.
                    }
                }
                quarantined_total += blockBytes;
            }
#endif

            // Step 3: final checks.
            // Check the total sum.
            size_t total_capacity = end_ - start_;
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
            if (UNLIKELY(free_total + allocated_total + quarantined_total != total_capacity)) {
#else
            if (UNLIKELY(free_total + allocated_total != total_capacity)) {
#endif
                return false;
            }

            return true;

        } catch (...) {
            return false;
        }
    }

    std::byte *start() const { return start_; }
    std::byte *end() const { return end_; }

  private:
    struct FreeBlock {
        size_t size;
        FreeBlock *next;
    };
    // The floor above is stated in slots; this is the tie to the structure that needs it. Growing
    // the free block -- a third field, a counter, a colour -- stops the build here rather than
    // letting the floor fall short of the block it has to describe.
    static_assert(
        sizeof(FreeBlock) == kFreeBlockBytes,
        "the free-list floor is one free block, and a free block is a length and a next pointer");

    size_t capacity_;
    const char *debugRegion_{nullptr}; // Used for debug hooks.
    std::unique_ptr<slot_t[]> buffer_;
    std::byte *start_;
    std::byte *end_;
    FreeBlock *freeList_;
    mutable std::mutex mutex_;
    std::unordered_map<void *, size_t> allocatedSizes_;
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
    struct QuarantineBlock {
        std::byte *address;
        size_t size;
    };
    static constexpr size_t kQuarantineLimitBytes = 64 * 1024 * 1024;
    std::deque<QuarantineBlock> quarantine_;
    std::unordered_map<const std::byte *, size_t> quarantineByStart_;
    size_t quarantineBytes_ = 0;
#endif
    // Whether a payload here is an `rtdata::Object`. A value space states this: its releases derive
    // a size from the value's kind and its own fields, and the release names a disagreement that
    // way. A space that holds raw memory (data blocks) keeps it false: there is no object at the
    // payload, the record above is the only length there is, and a release either states the same
    // number or is refused. A value space keeps the record only in the checked build, where the
    // release compares the derivation against it. The checked build's heap snapshot walks the
    // record for a block whose value is not formed yet; the derivation remains the answer for
    // every completed value.
    bool payloadIsValue_ = false;

    // Whether a checked build keeps every block's length, values included.
#ifndef NDEBUG
    static constexpr bool kRecordValueBlocks = true;
#else
    static constexpr bool kRecordValueBlocks = false;
#endif

    // The steps that put an allocated block back into the free list, shared by the release entries
    // above: the alignment and range checks, the double-free check, and the insert with its
    // coalescing. Assumes the mutex is held and that the block's stated length has already been
    // checked against the record the space keeps for it.
    void releaseBlockLocked(void *payload, size_t total_size) {
        GUARD(total_size % alignof(slot_t) == 0, "Object size not aligned");
        GUARD(total_size > 0, "Invalid object size");

        std::byte *blockData = static_cast<std::byte *>(payload);
        GUARD(blockData >= start_ && blockData < end_, "Free pointer is out of allocator range.");
        GUARD(blockData + total_size <= end_, "Free block exceeds allocator range.");

        // Detect double frees by checking overlap with any free block.
        EXEC_WHEN_DEBUG({
            FreeBlock *fb = freeList_;
            while (fb) {
                std::byte *fb_addr = reinterpret_cast<std::byte *>(fb);
                GUARD(
                    fb_addr >= start_ && fb_addr < end_,
                    "Free list pointer is out of allocator range.");
                GUARD(fb->size >= sizeof(FreeBlock), "Free list block size is invalid.");
                GUARD(fb_addr + fb->size <= end_, "Free list block exceeds allocator range.");
                std::byte *fb_start  = reinterpret_cast<std::byte *>(fb);
                std::byte *fb_end    = fb_start + fb->size;
                std::byte *block_end = blockData + total_size;

                // Check for overlap, excluding adjacency.
                GUARD(!(blockData < fb_end && block_end > fb_start), "Double free detected");

                fb = fb->next;
            }
        });

        // ASAN: what the space has just taken back becomes unreadable again, so the next write
        // through a pointer that still names it is reported there (`asan_region.h`).
#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
        releaseBlockOrQuarantineLocked(blockData, total_size);
#else
        poisonFreePayload(insertAndCoalesce(blockData, total_size));
#endif
    }

#if defined(CAMEL_MM_ASAN_REGIONS) && CAMEL_MM_ASAN_REGIONS
    // ASAN: a block the space has taken back stays entirely unreadable until the quarantine is
    // full. A block returned to the free list at once could be handed out again, and a touch
    // through the old name would read the new value instead of reporting; keeping the whole
    // block under the shadow moves the report to the touch that followed the release. The queue
    // is FIFO and capped by bytes: the oldest block goes back to the free list first.
    void flushQuarantineLocked() {
        while (!quarantine_.empty()) {
            QuarantineBlock oldest = quarantine_.front();
            quarantine_.pop_front();
            quarantineByStart_.erase(oldest.address);
            quarantineBytes_ -= oldest.size;
            asan_region::unpoison(oldest.address, oldest.size);
            poisonFreePayload(insertAndCoalesce(oldest.address, oldest.size));
        }
    }

    void releaseBlockOrQuarantineLocked(std::byte *blockData, size_t total_size) {
        if (total_size > kQuarantineLimitBytes) {
            flushQuarantineLocked();
            poisonFreePayload(insertAndCoalesce(blockData, total_size));
            return;
        }
        while (!quarantine_.empty() && quarantineBytes_ + total_size > kQuarantineLimitBytes) {
            QuarantineBlock oldest = quarantine_.front();
            quarantine_.pop_front();
            quarantineByStart_.erase(oldest.address);
            quarantineBytes_ -= oldest.size;
            asan_region::unpoison(oldest.address, oldest.size);
            poisonFreePayload(insertAndCoalesce(oldest.address, oldest.size));
        }
        quarantine_.push_back(QuarantineBlock{blockData, total_size});
        quarantineByStart_[blockData] = total_size;
        quarantineBytes_ += total_size;
        asan_region::poison(blockData, total_size);
    }
#endif

    // ASAN: a block's free-list link (size and next, at its start) has to stay readable -- the
    // allocator walks it, and a report from inside the allocator would name the allocator rather
    // than the write that corrupted it. Everything after the link is memory the space has taken
    // back, so it goes under the shadow: a write there is reported at the write, and the stack
    // that handed the block out says which graph held it before (`asan_region.h`).
    static void poisonFreePayload(FreeBlock *block) noexcept {
        if (block == nullptr || block->size <= sizeof(FreeBlock)) {
            return;
        }
        asan_region::poison(
            reinterpret_cast<std::byte *>(block) + sizeof(FreeBlock),
            block->size - sizeof(FreeBlock));
    }

    // Core helper: insert and coalesce a free block. Returns the free block that now holds it.
    // `from`, when given, is a free block that starts below `blockData` (what an earlier call
    // returned for a lower address): the search for the insertion point starts there instead of
    // at the head of the list.
    FreeBlock *
    insertAndCoalesce(std::byte *blockData, size_t total_size, FreeBlock *from = nullptr) {
        GUARD(total_size >= sizeof(FreeBlock), "Block too small");
        GUARD(blockData >= start_ && blockData + total_size <= end_, "Block out of bounds");
        GUARD(
            !from || reinterpret_cast<std::byte *>(from) < blockData,
            "The resume block must start below the block being freed");

        FreeBlock **prevPtr = from ? &(from->next) : &freeList_;
        FreeBlock *prev     = from;
        FreeBlock *curr     = from ? from->next : freeList_;

        // Find the insertion point while preserving address order.
        while (curr && reinterpret_cast<std::byte *>(curr) < blockData) {
            prev    = curr;
            prevPtr = &(curr->next);
            curr    = curr->next;
        }

        std::byte *blockEnd = blockData + total_size;

        // Check whether we can merge with the next block.
        if (LIKELY(curr) && UNLIKELY(blockEnd == reinterpret_cast<std::byte *>(curr))) {
            total_size += curr->size;
            curr = curr->next;
        }

        // Check whether we can merge with the previous block.
        if (LIKELY(prev)) {
            std::byte *prevEnd = reinterpret_cast<std::byte *>(prev) + prev->size;
            if (UNLIKELY(prevEnd == blockData)) {
                prev->size += total_size;
                prev->next = curr;
                return prev;
            }
        }

        // Otherwise, create a new free block.
        FreeBlock *newBlock = reinterpret_cast<FreeBlock *>(blockData);
        newBlock->size      = total_size;
        newBlock->next      = curr;
        *prevPtr            = newBlock;
        return newBlock;
    }
};

} // namespace camel::core::mm
