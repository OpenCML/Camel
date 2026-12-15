// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "allocator.h"
#include "asan_region.h"
#include "camel/core/mm/value_size.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"
#include "header.h"

#ifndef NDEBUG
#include "camel/core/mm/debug_hook.h"
#endif

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <format>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::core::mm {

class FreeListAllocator : public IAllocator {
  public:
    explicit FreeListAllocator(
        size_t capacity, const char *debugRegion = nullptr, bool sizesFromHeaders = false,
        bool payloadIsValue = false)
        : capacity_(capacity), debugRegion_(debugRegion), sizesFromHeaders_(sizesFromHeaders),
          payloadIsValue_(payloadIsValue) {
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

        size_t total_size = totalFor(size);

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
                    // Split the block.
                    installHeader(blockStart, total_size);

                    FreeBlock *newBlock = reinterpret_cast<FreeBlock *>(blockStart + total_size);
                    newBlock->size      = remaining;
                    newBlock->next      = next;

                    *prevPtr = newBlock;
                    poisonFreePayload(newBlock);
                } else {
                    // Allocate the whole block.
                    installHeader(blockStart, blockSize);
                    *prevPtr = next;
                }
                void *payloadPtr = blockStart + sizeof(ObjectHeader);
                size_t allocSize = (remaining >= sizeof(FreeBlock)) ? total_size : blockSize;
                if (!sizesFromHeaders_) {
                    allocatedSizes_[payloadPtr] = allocSize;
                }
                EXEC_WHEN_DEBUG({
                    if (debugRegion_) {
                        invokePostAllocHook(
                            AllocEvent{blockStart + sizeof(ObjectHeader), allocSize, debugRegion_});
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

        const size_t total_size = totalFor(payloadSize);

        // While the block's own record still exists too, a releasing site whose size statement has
        // drifted shows up here instead of taking the wrong number of bytes out of the space. The
        // check is in every build: the stated size is what goes back into the free list, so a
        // drifted statement links a block of the wrong length and the next allocation can hand out
        // bytes another value still holds. A debug-only check would report the defect only in the
        // build that does not ship.
        if (sizesFromHeaders_) {
            // The block's header is the length the allocation recorded, and the stated size is
            // what the releasing site derived: for a value, from its kind and its own fields (no
            // value records its size any more, mm/value_size.cpp). The two answers are independent
            // -- neither is computed from the other -- so both a drifted derivation (the sweep
            // states the wrong number) and a drifted statement show up here. A payload of a space
            // that holds raw memory has no object at all, and the same comparison is what catches
            // its stated size.
            if (payloadIsValue_) {
                const auto *object = static_cast<const rtdata::Object *>(payload);
                GUARD(
                    headerOf(payload)->size() == total_size,
                    std::format(
                        "The size derived for the released value of kind {} is {} bytes, and the "
                        "block it is released from was allocated for {}: {} bytes with the "
                        "header, against the {} this derivation needs",
                        static_cast<int>(object->kind()),
                        payloadSize,
                        headerOf(payload)->objSize(),
                        headerOf(payload)->size(),
                        total_size));
            } else {
                GUARD(
                    headerOf(payload)->size() == total_size,
                    "The payload size stated at release does not match the block's header");
            }
        } else {
            auto allocIt = allocatedSizes_.find(payload);
            GUARD(
                allocIt != allocatedSizes_.end(),
                "Free pointer was not allocated by this allocator.");
            GUARD(
                allocIt->second == total_size,
                "The payload size stated at release does not match the size the allocation "
                "recorded");
            allocatedSizes_.erase(allocIt);
        }

        releaseBlockLocked(payload, total_size);
    }

    /// The release of a slot that is not a value: the space hands one out and takes it straight
    /// back, so that it has a segment from construction on, and there is no `rtdata::Object` at
    /// that payload whose kind would give a size. The stated size is checked against the block's
    /// own header -- which every allocated payload has -- and the block goes back into the free
    /// list by the same steps as `free`. A release of a value goes through `free`, which derives
    /// the size from the value's kind; this entry never stands in for that one.
    void releaseReservation(void *payload, size_t payloadSize) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (UNLIKELY(!payload))
            return;

        const size_t total_size = totalFor(payloadSize);
        if (sizesFromHeaders_) {
            GUARD(
                headerOf(payload)->size() == total_size,
                "The payload size stated at release does not match the block's header");
        } else {
            auto allocIt = allocatedSizes_.find(payload);
            GUARD(
                allocIt != allocatedSizes_.end(),
                "Free pointer was not allocated by this allocator.");
            GUARD(
                allocIt->second == total_size,
                "The payload size stated at release does not match the size the allocation "
                "recorded");
            allocatedSizes_.erase(allocIt);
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
            std::byte *hdr  = reinterpret_cast<std::byte *>(request.payload) - sizeof(ObjectHeader);
            size_t obj_size = totalFor(request.payloadSize);
            // The same check as `free`, and in every build for the same reason: the stated size is
            // the length this block takes back out of the space.
            if (sizesFromHeaders_) {
                // The same check as in `free`: the block's header against the size the sweep
                // derived for the value. This is the bulk path every collection releases values
                // by, so it is where a derivation that no longer adds up (a kind whose formula
                // and whose allocation site have parted) shows up.
                if (payloadIsValue_) {
                    const auto *object = static_cast<const rtdata::Object *>(request.payload);
                    GUARD(
                        headerOf(request.payload)->size() == obj_size,
                        std::format(
                            "The size derived for the released value of kind {} is {} bytes, and "
                            "the block it is released from was allocated for {}: {} bytes with "
                            "the header, against the {} this derivation needs",
                            static_cast<int>(object->kind()),
                            request.payloadSize,
                            headerOf(request.payload)->objSize(),
                            headerOf(request.payload)->size(),
                            obj_size));
                }
            } else {
                auto allocIt = allocatedSizes_.find(request.payload);
                GUARD(
                    allocIt != allocatedSizes_.end(),
                    "Bulk free pointer was not allocated by this allocator.");
                GUARD(
                    allocIt->second == obj_size,
                    "The payload size stated at release does not match the size the allocation "
                    "recorded");
                allocatedSizes_.erase(allocIt);
            }
            GUARD(obj_size % alignof(slot_t) == 0, "Object size not aligned");
            GUARD(obj_size >= sizeof(ObjectHeader), "Invalid object size");
            std::byte *addr = hdr;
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
        FreeBlock *resumeAt = nullptr;
        for (const auto &[addr, size] : blocks) {
            resumeAt = insertAndCoalesce(addr, size, resumeAt);
            poisonFreePayload(resumeAt);
        }
    }

    /// Whether `payload` is a block this allocator handed out and has not freed. Only for an
    /// allocator that keeps its table of sizes (not sizesFromHeaders).
    bool isAllocated(void *payload) const {
        std::lock_guard<std::mutex> lock(mutex_);
        GUARD(!sizesFromHeaders_, "isAllocated() needs the table of sizes");
        return allocatedSizes_.contains(payload);
    }

    void reset() override {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t total_capacity = end_ - start_;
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

    void iterateAllocated(const std::function<void(ObjectHeader *)> &visitor) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::byte *current = start_;
        FreeBlock *fb      = freeList_;

        while (LIKELY(current < end_)) {
            // Is the current position a free block?
            if (UNLIKELY(fb && reinterpret_cast<std::byte *>(fb) == current)) {
                // Skip the free block.
                GUARD(fb->size >= sizeof(FreeBlock), "Free block too small");
                GUARD(fb->size % alignof(slot_t) == 0, "Free block not aligned");
                GUARD(current + fb->size <= end_, "Free block out of bounds");

                current += fb->size;
                fb = fb->next;
            } else {
                // Must be an allocated object.
                GUARD(
                    !fb || reinterpret_cast<std::byte *>(fb) > current,
                    "Free list ordering error");

                ObjectHeader *header = reinterpret_cast<ObjectHeader *>(current);
                size_t obj_size      = header->size();

                GUARD(obj_size >= sizeof(ObjectHeader), "Invalid object size");
                GUARD(obj_size % alignof(slot_t) == 0, "Object not aligned");
                GUARD(current + obj_size <= end_, "Object out of bounds");

                // Ensure we do not overlap the next free block.
                if (fb) {
                    GUARD(
                        current + obj_size <= reinterpret_cast<std::byte *>(fb),
                        "Object overlaps with free block");
                }

                visitor(header);
                current += obj_size;
            }
        }

        GUARD(current == end_, "Did not reach end");
        GUARD(fb == nullptr, "Free list not fully consumed");
    }

    /// The same walk, handing over the values this space holds. Its answer to "how long is this
    /// block" is the one the release states: the size the value's kind gives, rounded by
    /// `totalFor`. A block goes out only at exactly that length (`alloc`), and the release check
    /// compares the same two numbers in every build, so the step agrees with the allocation for
    /// every live value.
    void iterateObjects(const std::function<void(rtdata::Object *)> &visitor) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::byte *current = start_;
        FreeBlock *fb      = freeList_;

        while (LIKELY(current < end_)) {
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

                auto *object = payloadOf<rtdata::Object>(reinterpret_cast<ObjectHeader *>(current));
                const size_t step = totalFor(sizeForFree(object->kind(), object));

                GUARD(step % alignof(slot_t) == 0, "Object size not aligned");
                GUARD(current + step <= end_, "Object out of bounds");
                if (fb) {
                    GUARD(
                        current + step <= reinterpret_cast<std::byte *>(fb),
                        "Object overlaps with free block");
                }

                visitor(object);
                current += step;
            }
        }

        GUARD(current == end_, "Did not reach end");
        GUARD(fb == nullptr, "Free list not fully consumed");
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

            // Step 2: scan the entire memory region.
            std::byte *scan        = start_;
            size_t allocated_total = 0;
            FreeBlock *expected_fb = freeList_;

            while (UNLIKELY(scan < end_)) {
                // Check whether the current position is a free block.
                if (UNLIKELY(expected_fb && reinterpret_cast<std::byte *>(expected_fb) == scan)) {
                    std::byte *expected_addr = reinterpret_cast<std::byte *>(expected_fb);
                    if (UNLIKELY(expected_addr < start_ || expected_addr >= end_)) {
                        return false;
                    }
                    // It is a free block.
                    scan += expected_fb->size;
                    expected_fb = expected_fb->next;
                } else {
                    // It should be an allocated object.
                    if (UNLIKELY(
                            expected_fb && reinterpret_cast<std::byte *>(expected_fb) < scan)) {
                        return false; // Free-list order is incorrect.
                    }

                    ObjectHeader *header = reinterpret_cast<ObjectHeader *>(scan);
                    size_t obj_size      = header->size();

                    // Basic validation.
                    if (UNLIKELY(
                            obj_size < sizeof(ObjectHeader) || obj_size % alignof(slot_t) != 0 ||
                            scan + obj_size > end_)) {
                        return false;
                    }

                    // Ensure it does not overlap the next free block.
                    if (UNLIKELY(expected_fb)) {
                        std::byte *next_fb_start = reinterpret_cast<std::byte *>(expected_fb);
                        if (UNLIKELY(scan + obj_size > next_fb_start)) {
                            return false;
                        }
                    }

                    allocated_total += obj_size;
                    scan += obj_size;
                }
            }

            // Step 3: final checks.
            if (UNLIKELY(scan != end_)) {
                return false; // Not fully scanned.
            }

            if (UNLIKELY(expected_fb != nullptr)) {
                return false; // Free list still has leftovers.
            }

            // Check the total sum.
            size_t total_capacity = end_ - start_;
            if (UNLIKELY(free_total + allocated_total != total_capacity)) {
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

    size_t capacity_;
    const char *debugRegion_{nullptr}; // Used for debug hooks.
    std::unique_ptr<slot_t[]> buffer_;
    std::byte *start_;
    std::byte *end_;
    FreeBlock *freeList_;
    mutable std::mutex mutex_;
    std::unordered_map<void *, size_t> allocatedSizes_;
    // The size of a block being freed is read from its header instead of from allocatedSizes_,
    // which is then not kept: one hash insertion less per allocation. For a space whose blocks
    // are freed only by a collector that walks the headers anyway (the elder space). The
    // manually freed spaces keep the table, which also catches a pointer freed twice.
    bool sizesFromHeaders_ = false;
    // Whether a payload here is an `rtdata::Object`. A value space states this: its releases derive
    // a size from the value's kind and its own fields, and the release names a disagreement that
    // way. A space that holds raw memory (data blocks) keeps it false: there is no object at the
    // payload, and the stated size is the only one. Both arms compare the statement against the
    // block's header in every build -- the record the allocation wrote -- so the flag says what the
    // payload is, not where the check comes from.
    bool payloadIsValue_ = false;

    // Helper: get the object header from a user pointer.
    ObjectHeader *headerOf(void *ptr) const {
        return reinterpret_cast<ObjectHeader *>(
            static_cast<std::byte *>(ptr) - sizeof(ObjectHeader));
    }

    // The steps that put an allocated block back into the free list, shared by both release
    // entries above: the alignment and range checks, the double-free check, and the insert with its
    // coalescing. Assumes the mutex is held and that the block's stated length has already been
    // checked against the second answer the space keeps for it.
    void releaseBlockLocked(void *payload, size_t total_size) {
        GUARD(total_size % alignof(slot_t) == 0, "Object size not aligned");
        GUARD(total_size >= sizeof(ObjectHeader), "Invalid object size");

        std::byte *blockData = static_cast<std::byte *>(payload) - sizeof(ObjectHeader);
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
        poisonFreePayload(insertAndCoalesce(blockData, total_size));
    }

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
