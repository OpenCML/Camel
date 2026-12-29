// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The count collector's value space and the data block space: graded classes over 64 KiB pages
// cut from 4 MiB segments (mm/alloc/graded.h). The cases pin what the shape promises: a thread
// keeps one empty page of a class and returns the rest, a segment goes back to the OS only when
// it is wholly empty and the pool is over its cap, a new thread takes an old cache off the table
// before it makes one, a tight make-and-drop loop takes no process-wide lock, a small alloc-and-free
// loop of the data space takes one block and no process-wide lock, one make walks one block and one
// page per capacity makes at a hundred thousand and at a million live values, a block released by
// another thread does not grow the space, a word's space is answered without the pool's lock, and a
// block is the allocation itself, 64-byte aligned. The two readings of wall clock (the cost from a
// hundred thousand to a million live values, and a small allocation against the locked free list it
// replaced) are ValueSpaceBench cases: they print, and the entries that run them live in
// perf/mm/value_space.plan.toml. What the count pins answer to: a make that walks the live set takes
// more than one block or one pool lock a make, or a page a make, and one that takes the pool's lock
// per small alloc or free moves lock_entries off zero; either moves the counts off the numbers the
// window and the loop pin.

#include "camel/core/mm.h"
#include "camel/core/mm/alloc/graded.h"
#include "camel/core/mm/block.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/base.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <limits>
#include <mutex>
#include <new>
#include <source_location>
#include <thread>
#include <vector>

namespace {

namespace mm     = camel::core::mm;
namespace rtdata = camel::core::rtdata;

using Clock = std::chrono::steady_clock;

double nanosPer(Clock::duration elapsed, size_t count) {
    return std::chrono::duration<double, std::nano>(elapsed).count() /
           static_cast<double>(count);
}

/// A counted value the kernel has no factory for: one holder, no finalizer, no child. Its kind is
/// one the kernel states no size for before the first one is made, so `sizeForFree` reads the size
/// this test made it with.
class Probe final : public rtdata::Object {
  public:
    static Probe *make() {
        return camel::rt::makeSizedAt<Probe>(
            std::source_location::current(),
            sizeof(Probe),
            alignof(Probe),
            [](void *memory) -> Probe * { return new (memory) Probe(); },
            mm::autoSpace());
    }

    /// The one holder's count. Count mode releases the value at zero.
    void drop() noexcept { releaseCount(); }

    void finalize() noexcept override {}
    bool equals(const rtdata::Object *other, const camel::core::type::Type *, bool = false)
        const override {
        return other == this;
    }
    rtdata::Object *clone(mm::IAllocator &, const camel::core::type::Type *, bool = false)
        const override {
        return nullptr;
    }
    void print(std::ostream &os, const camel::core::type::Type *) const override { os << "Probe"; }
    void updateRefs(const rtdata::Object::RefRelocator &, const camel::core::type::Type *) override {}

  private:
    Probe() : rtdata::Object(rtdata::ValueKind::Json, static_cast<uint32_t>(sizeof(Probe))) {}
};

mm::GradedAllocator::Config spaceConfig(std::initializer_list<size_t> classSizes) {
    mm::GradedAllocator::Config config;
    config.name        = "test.graded";
    config.holds       = "graded blocks";
    config.debugRegion = nullptr;
    config.classSizes  = classSizes;
    config.alignment   = alignof(slot_t);
    return config;
}

uintptr_t pageBaseOf(const void *payload) {
    return reinterpret_cast<uintptr_t>(payload) &
           ~static_cast<uintptr_t>(mm::GradedAllocator::kPageBytes - 1);
}

} // namespace

// ---------------------------------------------------------------------------------------------
// The classes and the page.
// ---------------------------------------------------------------------------------------------

TEST(ValueSpace, value_classes_reach_the_large_threshold_and_fill_a_page) {
    const std::vector<size_t> sizes = mm::GradedAllocator::valueClassSizes(4096);
    ASSERT_EQ(sizes.size(), 56u);
    EXPECT_EQ(sizes.front(), 8u);
    EXPECT_EQ(sizes.back(), 4096u);
    for (size_t i = 0; i < sizes.size(); ++i) {
        EXPECT_EQ(sizes[i] % 8, 0u);
        if (i > 0) {
            EXPECT_LT(sizes[i - 1], sizes[i]);
        }
    }
    // 8..128 by 8, then eight steps of a sixteenth of each lower power of two.
    EXPECT_EQ(sizes[15], 128u);
    EXPECT_EQ(sizes[16], 144u);
    EXPECT_EQ(sizes[23], 256u);
    EXPECT_EQ(sizes[24], 288u);

    mm::GradedAllocator space(spaceConfig({8, 64, 4096}));
    EXPECT_EQ(space.classCount(), 3u);
    EXPECT_EQ(space.classAt(0).classBytes, 8u);
    EXPECT_EQ(space.classAt(0).capacity, (mm::GradedAllocator::kPageBytes - 128) / 8);
    EXPECT_EQ(space.classAt(1).capacity, (mm::GradedAllocator::kPageBytes - 128) / 64);
    EXPECT_EQ(space.classAt(2).capacity, (mm::GradedAllocator::kPageBytes - 128) / 4096);
    EXPECT_EQ(space.classIndexFor(1), 0u);
    EXPECT_EQ(space.classIndexFor(8), 0u);
    EXPECT_EQ(space.classIndexFor(9), 1u);
    EXPECT_EQ(space.classIndexFor(64), 1u);
    EXPECT_EQ(space.classIndexFor(65), 2u);
    EXPECT_EQ(space.classIndexFor(4096), 2u);
    EXPECT_EQ(space.classIndexFor(4097), 3u); // no class: the caller sends it to the large space
}

TEST(ValueSpace, a_thread_keeps_one_empty_page_and_returns_the_rest) {
    mm::GradedAllocator space(spaceConfig({64}));
    const size_t capacity = space.classAt(0).capacity;
    ASSERT_GT(capacity, 2u);

    void *first = space.alloc(64, alignof(slot_t));
    ASSERT_NE(first, nullptr);
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.segments, 1u);
        EXPECT_EQ(r.mappedBytes, mm::GradedAllocator::kSegmentBytes);
        EXPECT_EQ(r.pagesHeld, 1u);
        EXPECT_EQ(r.heldBytes, mm::GradedAllocator::kPageBytes);
        EXPECT_EQ(r.handedOutBytes, 64u);
        EXPECT_EQ(r.allocations, 1u);
    }
    const uintptr_t pageBase = pageBaseOf(first);
    EXPECT_GE(
        reinterpret_cast<uintptr_t>(first) - pageBase,
        static_cast<uintptr_t>(mm::GradedAllocator::kPageHeaderBytes));
    EXPECT_EQ(reinterpret_cast<uintptr_t>(first) % 8, 0u);

    space.free(first, 64);
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.pagesHeld, 1u);
        EXPECT_EQ(r.retainedEmpty, 1u); // the empty page stays with the thread's cache
        EXPECT_EQ(r.pagesReturned, 0u);
        EXPECT_EQ(r.handedOutBytes, 0u);
        EXPECT_EQ(r.frees, 1u);
    }

    // The kept empty page is taken again before the pool is asked: no page is acquired.
    void *again = space.alloc(64, alignof(slot_t));
    EXPECT_EQ(again, first);
    EXPECT_EQ(space.readings().pagesAcquired, 1u);

    std::vector<void *> blocks;
    blocks.reserve(capacity);
    blocks.push_back(again);
    for (size_t i = 1; i < capacity; ++i) {
        void *block = space.alloc(64, alignof(slot_t));
        ASSERT_NE(block, nullptr);
        EXPECT_EQ(pageBaseOf(block), pageBase);
        blocks.push_back(block);
    }
    EXPECT_EQ(space.readings().pagesHeld, 1u);

    void *extra = space.alloc(64, alignof(slot_t)); // the page is full: a second page
    ASSERT_NE(extra, nullptr);
    EXPECT_NE(pageBaseOf(extra), pageBase);
    EXPECT_EQ(space.readings().pagesHeld, 2u);
    EXPECT_EQ(space.readings().pagesAcquired, 2u);

    // Freeing the second page's block empties it; the class's one empty page is free, so it stays.
    space.free(extra, 64);
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.pagesHeld, 2u);
        EXPECT_EQ(r.retainedEmpty, 1u);
        EXPECT_EQ(r.pagesReturned, 0u);
    }
    // Freeing the first page's blocks empties it second: the slot is taken, the page goes to the
    // pool.
    for (void *block : blocks) {
        space.free(block, 64);
    }
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.pagesHeld, 1u);
        EXPECT_EQ(r.retainedEmpty, 1u);
        EXPECT_EQ(r.pagesReturned, 1u);
    }

    space.settleCurrentThread();
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.pagesHeld, 0u);
        EXPECT_EQ(r.retainedEmpty, 0u);
        EXPECT_EQ(r.pagesReturned, 2u);
        // A wholly empty segment is kept mapped while the pool is under its cap.
        EXPECT_EQ(r.pooledSegments, 1u);
        EXPECT_EQ(r.segments, 1u);
        EXPECT_EQ(r.mappedBytes, mm::GradedAllocator::kSegmentBytes);
    }

    space.releaseIdleAtExit();
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.segments, 0u);
        EXPECT_EQ(r.mappedBytes, 0u);
        EXPECT_EQ(r.pooledSegments, 0u);
        EXPECT_EQ(r.pagesHeld, 0u);
    }
}

TEST(ValueSpace, a_new_thread_takes_a_parked_cache_from_the_table_first) {
    mm::GradedAllocator space(spaceConfig({64}));
    std::vector<void *> blocks;
    std::thread first([&] {
        for (int i = 0; i < 4; ++i) {
            blocks.push_back(space.alloc(64, alignof(slot_t)));
        }
    });
    first.join();
    {
        // The thread left with its page still holding blocks: the cache is parked for the next
        // thread, not destroyed and not settled into the pool.
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.caches, 1u);
        EXPECT_EQ(r.parkedCaches, 1u);
        EXPECT_EQ(r.pagesHeld, 1u);
        EXPECT_EQ(r.pagesReturned, 0u);
    }

    void *fifth = nullptr;
    std::thread second([&] { fifth = space.alloc(64, alignof(slot_t)); });
    second.join();
    {
        // The second thread took the parked cache: one cache, one page, no second acquisition.
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.caches, 1u);
        EXPECT_EQ(r.parkedCaches, 1u);
        EXPECT_EQ(r.pagesAcquired, 1u);
        EXPECT_EQ(r.pagesHeld, 1u);
    }
    ASSERT_NE(fifth, nullptr);
    blocks.push_back(fifth);

    // This thread had no cache yet: its first release takes the parked cache off the table. The
    // page is then the cache's own, so the blocks go straight back into it and nothing is queued.
    for (void *block : blocks) {
        space.free(block, 64);
    }
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.caches, 1u);
        EXPECT_EQ(r.parkedCaches, 0u);
        EXPECT_EQ(r.handedOutBytes, 0u);
        EXPECT_EQ(r.deferredQueued, 0u);
        EXPECT_EQ(r.pagesHeld, 1u);
        EXPECT_EQ(r.retainedEmpty, 1u); // the page emptied into the class's empty-page slot
        EXPECT_EQ(r.pagesReturned, 0u);
    }

    space.releaseIdleAtExit();
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.heldBytes, 0u);
        EXPECT_EQ(r.pagesHeld, 0u);
        EXPECT_EQ(r.retainedEmpty, 0u);
        EXPECT_EQ(r.mappedBytes, 0u);
        EXPECT_EQ(r.segments, 0u);
        EXPECT_EQ(r.caches, 0u);
        EXPECT_EQ(r.parkedCaches, 0u);
        EXPECT_EQ(r.pagesReturned, 1u);
    }
}

TEST(ValueSpace, blocks_released_by_another_thread_wait_in_the_owners_queue) {
    mm::GradedAllocator space(spaceConfig({64}));
    // This thread's cache holds a page of its own (one block of it stays live): without a cache
    // the first release would take the parked cache over instead of queueing the blocks.
    void *anchor = space.alloc(64, alignof(slot_t));
    ASSERT_NE(anchor, nullptr);
    std::vector<void *> blocks;
    std::thread owner([&] {
        for (int i = 0; i < 8; ++i) {
            blocks.push_back(space.alloc(64, alignof(slot_t)));
        }
    });
    owner.join();
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.caches, 2u);
        EXPECT_EQ(r.parkedCaches, 1u);
        EXPECT_EQ(r.pagesHeld, 2u);
        EXPECT_EQ(r.pagesAcquired, 2u);
    }

    // The owner's thread is gone; its cache is parked. This thread's release must not touch the
    // page: the blocks go on the owner's queue.
    for (void *block : blocks) {
        space.free(block, 64);
    }
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.handedOutBytes, 64u); // only the anchor is still handed out
        EXPECT_EQ(r.deferredQueued, 8u);
        EXPECT_EQ(r.deferredDrained, 0u);
        EXPECT_EQ(r.pagesHeld, 2u);
        EXPECT_EQ(r.pagesReturned, 0u);
    }

    // Run exit settles the parked cache: the queue is drained into the owner's page, the page
    // goes back to the pool and the cache is destroyed. This thread's page stays, with its anchor.
    space.releaseIdleAtExit();
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.deferredDrained, 8u);
        EXPECT_EQ(r.deferredQueued, 8u);
        EXPECT_EQ(r.parkedCaches, 0u);
        EXPECT_EQ(r.caches, 1u);
        EXPECT_EQ(r.pagesHeld, 1u);
        EXPECT_EQ(r.pagesReturned, 1u);
        EXPECT_EQ(r.segments, 1u);
        EXPECT_EQ(r.mappedBytes, mm::GradedAllocator::kSegmentBytes);
    }

    space.free(anchor, 64);
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.handedOutBytes, 0u);
        EXPECT_EQ(r.retainedEmpty, 1u);
    }
    space.settleCurrentThread();
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.pagesHeld, 0u);
        EXPECT_EQ(r.retainedEmpty, 0u);
        EXPECT_EQ(r.pagesReturned, 2u);
        EXPECT_EQ(r.pooledSegments, 1u);
    }
    space.releaseIdleAtExit();
    {
        const mm::GradedReadings r = space.readings();
        EXPECT_EQ(r.segments, 0u);
        EXPECT_EQ(r.mappedBytes, 0u);
        EXPECT_EQ(r.pooledSegments, 0u);
        EXPECT_EQ(r.caches, 0u);
        EXPECT_EQ(r.parkedCaches, 0u);
    }
}

// ---------------------------------------------------------------------------------------------
// The data block space.
// ---------------------------------------------------------------------------------------------

TEST(ValueSpace, a_block_is_the_allocation_and_is_sixty_four_byte_aligned) {
    const uint64_t liveBefore = mm::blockLiveCount();
    const size_t sizes[]      = {1, 63, 64, 100, 256, 4096, 4097, 8192};
    std::vector<mm::Block *> blocks;
    for (const size_t bytes : sizes) {
        mm::Block *block = mm::Block::create(bytes);
        ASSERT_NE(block, nullptr);
        EXPECT_EQ(reinterpret_cast<uintptr_t>(block->data()) % 64, 0u) << "bytes=" << bytes;
        EXPECT_EQ(block->bytes(), bytes);
        EXPECT_EQ(block->capacity(), bytes);
        // No room is spent in front of the data to align it: the stated size is the block.
        EXPECT_EQ(block->blockBytes(), bytes);
        blocks.push_back(block);
    }
    EXPECT_EQ(mm::blockLiveCount(), liveBefore + std::size(sizes));
    EXPECT_EQ(mm::blockSpaceReadings().handedOutBytes > 0, true);
    for (mm::Block *block : blocks) {
        block->release();
    }
    EXPECT_EQ(mm::blockLiveCount(), liveBefore);
    EXPECT_EQ(mm::blockSpaceReadings().handedOutBytes, 0u);

    // Run exit settles the block space's graded pages and drops the large-object cache: nothing
    // of the block space stays mapped.
    mm::blockSpace().releaseIdleAtExit();
    const mm::GradedReadings r = mm::blockSpaceReadings();
    EXPECT_EQ(r.heldBytes, 0u);
    EXPECT_EQ(r.pagesHeld, 0u);
    EXPECT_EQ(r.mappedBytes, 0u);
    EXPECT_EQ(r.segments, 0u);
}

// ---------------------------------------------------------------------------------------------
// The count value space through the collector's allocator.
// ---------------------------------------------------------------------------------------------

TEST(ValueSpace, make_and_drop_takes_no_process_wide_lock) {
    ASSERT_EQ(mm::collectorMode(), mm::CollectorMode::Count);
    // Warm the thread's cache: the first make maps a segment and takes the pool, and the cache
    // table is asked once. Everything after that is this thread's own page, kept empty in the
    // class's one empty-page slot.
    for (int i = 0; i < 1000; ++i) {
        Probe::make()->drop();
    }
    ASSERT_GE(mm::countValueSpaceReadings().retainedEmpty, 1u);

    const mm::GradedReadings before = mm::countValueSpaceReadings();
    constexpr size_t kRounds         = 1'000'000;
    const Clock::time_point started  = Clock::now();
    for (size_t i = 0; i < kRounds; ++i) {
        Probe::make()->drop();
    }
    const Clock::time_point ended = Clock::now();
    const mm::GradedReadings after = mm::countValueSpaceReadings();

    const uint64_t lockEntries = after.lockEntries - before.lockEntries;
    std::printf(
        "VALUE_SPACE make_and_drop rounds=%zu lock_entries=%llu per_op_ns=%.1f\n",
        kRounds,
        static_cast<unsigned long long>(lockEntries),
        nanosPer(ended - started, kRounds));
    // One lock per round would be a million; the constant the space promises is zero here: the
    // page the thread keeps empty serves both the make and the drop.
    EXPECT_EQ(lockEntries, 0u);
    EXPECT_EQ(after.allocations - before.allocations, kRounds);
    EXPECT_EQ(after.frees - before.frees, kRounds);
    EXPECT_EQ(after.handedOutBytes, before.handedOutBytes);
    EXPECT_EQ(after.pagesHeld, before.pagesHeld);
}

TEST(ValueSpace, a_small_alloc_and_free_loop_takes_one_block_and_no_process_wide_lock) {
    // The direct allocator path the small-allocation cost case timed: a 64-byte block of the data
    // space made and released in the class's one empty page a thread keeps. A small allocation that
    // takes the pool's lock (as the mutex-guarded free list it replaced does), or takes or returns a
    // block or a page per pair, moves one of these counts off the constant the loop promises.
    mm::GradedAllocator space(spaceConfig({64}));
    const size_t capacity = space.classAt(0).capacity;
    ASSERT_GT(capacity, 2u);
    // Warm the thread's page: the first pair maps a segment and takes the pool, and every pair
    // after that is served by the empty page the thread keeps for the class.
    for (size_t i = 0; i < capacity; ++i) {
        void *block = space.alloc(64, alignof(slot_t));
        ASSERT_NE(block, nullptr);
        space.free(block, 64);
    }
    const mm::GradedReadings before = space.readings();
    ASSERT_EQ(before.retainedEmpty, 1u);
    ASSERT_EQ(before.pagesHeld, 1u);

    constexpr size_t kRounds         = 300'000;
    const Clock::time_point started  = Clock::now();
    for (size_t i = 0; i < kRounds; ++i) {
        void *block = space.alloc(64, alignof(slot_t));
        ASSERT_NE(block, nullptr);
        space.free(block, 64);
    }
    const Clock::time_point ended = Clock::now();
    const mm::GradedReadings after = space.readings();

    const uint64_t lockEntries = after.lockEntries - before.lockEntries;
    const uint64_t blocks      = after.allocations - before.allocations;
    const uint64_t pages       = after.pagesAcquired - before.pagesAcquired;
    std::printf(
        "VALUE_SPACE small_alloc_loop rounds=%zu blocks=%llu pages=%llu lock_entries=%llu "
        "per_op_ns=%.1f\n",
        kRounds,
        static_cast<unsigned long long>(blocks),
        static_cast<unsigned long long>(pages),
        static_cast<unsigned long long>(lockEntries),
        nanosPer(ended - started, kRounds));
    EXPECT_EQ(blocks, kRounds);
    EXPECT_EQ(pages, 0u);
    EXPECT_EQ(lockEntries, 0u);
    EXPECT_EQ(after.frees - before.frees, kRounds);
    EXPECT_EQ(after.handedOutBytes, before.handedOutBytes);
    EXPECT_EQ(after.pagesHeld, before.pagesHeld);
    EXPECT_EQ(after.retainedEmpty, before.retainedEmpty);

    space.settleCurrentThread();
    space.releaseIdleAtExit();
}

TEST(ValueSpace, one_make_takes_one_block_and_one_page_per_capacity_makes_at_any_live_count) {
    ASSERT_EQ(mm::collectorMode(), mm::CollectorMode::Count);
    // The work a make does is a count and not a duration: a block comes off the page at the head
    // of the class's list (the allocator walks no list to find it), a page is taken once per
    // pageful of makes, and the pool's lock is taken for that page and nowhere else. Those three
    // numbers are the same at a hundred thousand and at a million live values, and nothing else
    // of the space moves while makes are made from it.
    //
    // The capacity of the class Probe takes is not repeated here from the space's own
    // configuration: values made one at a time move pagesAcquired once per page, and the distance
    // between two moves is how many blocks one page holds. Only those first pages are walked this
    // way; the rest of the live set is made without a reading.
    std::vector<Probe *> live;
    live.reserve(1'000'000);
    size_t capacity   = 0;
    size_t made       = 0;
    size_t lastMove   = 0;
    uint64_t pagesNow = mm::countValueSpaceReadings().pagesAcquired;
    while (capacity == 0) {
        live.push_back(Probe::make());
        ++made;
        const uint64_t pagesAfter = mm::countValueSpaceReadings().pagesAcquired;
        if (pagesAfter != pagesNow) {
            if (lastMove != 0) {
                capacity = made - lastMove;
            }
            lastMove = made;
            pagesNow = pagesAfter;
        }
        ASSERT_LT(made, 100'000u) << "no page was taken while values were made";
    }

    // A window of whole pages: from whatever offset the live values end on, a window that fills
    // the page they end on and then takes whole pages more takes exactly the number of pages the
    // window is wide, so the two live sizes are held to the same integers and not to a ratio.
    constexpr size_t kPages = 32;
    const size_t window     = capacity * kPages;

    struct Work {
        uint64_t blocks   = 0; // blocks handed out: one per make
        uint64_t pages    = 0; // pages taken for the thread's cache
        uint64_t locks    = 0; // entries into the process-wide locks
        uint64_t frees    = 0;
        uint64_t deferred = 0; // blocks another thread queued for the page's owner
        uint64_t retained = 0; // empty pages a cache keeps for its next make
    };
    auto measure = [&](size_t level) {
        while (live.size() < level) {
            live.push_back(Probe::make());
        }
        const mm::GradedReadings before = mm::countValueSpaceReadings();
        std::vector<Probe *> batch;
        batch.reserve(window);
        for (size_t i = 0; i < window; ++i) {
            batch.push_back(Probe::make());
        }
        const mm::GradedReadings after = mm::countValueSpaceReadings();
        for (Probe *value : batch) {
            value->drop();
        }
        return Work{
            .blocks   = after.allocations - before.allocations,
            .pages    = after.pagesAcquired - before.pagesAcquired,
            .locks    = after.lockEntries - before.lockEntries,
            .frees    = after.frees - before.frees,
            .deferred = after.deferredQueued - before.deferredQueued,
            .retained = after.retainedEmpty - before.retainedEmpty};
    };
    const Work atLow  = measure(100'000);
    const Work atHigh = measure(1'000'000);
    std::printf(
        "VALUE_SPACE live_work live=100000 makes=%zu blocks=%llu pages=%llu locks=%llu\n",
        window,
        static_cast<unsigned long long>(atLow.blocks),
        static_cast<unsigned long long>(atLow.pages),
        static_cast<unsigned long long>(atLow.locks));
    std::printf(
        "VALUE_SPACE live_work live=1000000 makes=%zu blocks=%llu pages=%llu locks=%llu\n",
        window,
        static_cast<unsigned long long>(atHigh.blocks),
        static_cast<unsigned long long>(atHigh.pages),
        static_cast<unsigned long long>(atHigh.locks));
    // One block per make, one page and one lock per pageful of makes, at either live size: the
    // pages the live set fills are not walked, and no make takes the pool's lock for itself.
    EXPECT_EQ(atLow.blocks, window);
    EXPECT_EQ(atHigh.blocks, window);
    EXPECT_EQ(atLow.pages, kPages);
    EXPECT_EQ(atHigh.pages, kPages);
    EXPECT_EQ(atLow.locks, kPages);
    EXPECT_EQ(atHigh.locks, kPages);
    EXPECT_EQ(atLow.frees, 0u);
    EXPECT_EQ(atHigh.frees, 0u);
    EXPECT_EQ(atLow.deferred, 0u);
    EXPECT_EQ(atHigh.deferred, 0u);
    EXPECT_EQ(atLow.retained, 0u);
    EXPECT_EQ(atHigh.retained, 0u);
    const bool same = atLow.blocks == atHigh.blocks && atLow.pages == atHigh.pages &&
                      atLow.locks == atHigh.locks;
    std::printf("VALUE_SPACE live_work same=%d window=%zu\n", same ? 1 : 0, window);

    for (Probe *value : live) {
        value->drop();
    }
    live.clear();
    mm::autoSpace().settleCountedValues();
    EXPECT_EQ(mm::countValueSpaceReadings().handedOutBytes, 0u); // every live value was released
}

TEST(ValueSpace, a_value_released_by_another_thread_does_not_grow_the_space) {
    ASSERT_EQ(mm::collectorMode(), mm::CollectorMode::Count);
    mm::autoSpace().settleCountedValues();
    // What the space keeps mapped before the run (the segments the earlier cases left in the
    // pool): the run may take one more segment, not a segment per batch.
    const mm::GradedReadings baseline = mm::countValueSpaceReadings();

    constexpr size_t kBatchSize = 4'000;
    constexpr size_t kBatches   = 100;
    std::vector<Probe *> handoff;
    std::mutex mutex;
    std::condition_variable full;
    std::condition_variable empty;
    size_t dropped        = 0;
    size_t maxHeldPages   = 0;
    size_t maxMappedBytes = 0;

    std::thread producer([&] {
        for (size_t batch = 0; batch < kBatches; ++batch) {
            std::vector<Probe *> made;
            made.reserve(kBatchSize);
            for (size_t i = 0; i < kBatchSize; ++i) {
                made.push_back(Probe::make());
            }
            std::unique_lock<std::mutex> lock(mutex);
            empty.wait(lock, [&] { return handoff.empty(); });
            handoff.swap(made);
            lock.unlock();
            full.notify_one();
        }
    });
    for (size_t batch = 0; batch < kBatches; ++batch) {
        std::vector<Probe *> received;
        {
            std::unique_lock<std::mutex> lock(mutex);
            full.wait(lock, [&] { return !handoff.empty(); });
            received.swap(handoff);
            lock.unlock();
            empty.notify_one();
        }
        for (Probe *value : received) {
            value->drop(); // the page's owner is the producer's cache
        }
        dropped += received.size();
        const mm::GradedReadings r = mm::countValueSpaceReadings();
        maxHeldPages               = std::max(maxHeldPages, r.pagesHeld);
        maxMappedBytes             = std::max(maxMappedBytes, r.mappedBytes);
    }
    producer.join();
    ASSERT_EQ(dropped, kBatchSize * kBatches);

    // The last batch's blocks were released after the producer's thread had settled its own
    // cache, so they wait in the parked cache's queue; the space's exit pass is what settles a
    // parked cache, drains that queue and gives the pages back.
    mm::releaseSpacesAtExit();
    const mm::GradedReadings r = mm::countValueSpaceReadings();
    std::printf(
        "VALUE_SPACE cross_thread dropped=%zu deferred_queued=%llu deferred_drained=%llu "
        "max_held_pages=%zu max_mapped_bytes=%zu\n",
        dropped,
        static_cast<unsigned long long>(r.deferredQueued),
        static_cast<unsigned long long>(r.deferredDrained),
        maxHeldPages,
        maxMappedBytes);
    EXPECT_GT(r.deferredQueued, 0u);
    EXPECT_EQ(r.deferredDrained, r.deferredQueued);
    EXPECT_EQ(r.handedOutBytes, 0u);
    EXPECT_EQ(r.pagesHeld, 0u); // the exit pass drained the queue and gave the page back
    // A page's owner recycles the blocks the other thread handed to it; the space keeps the
    // pages it is using and its one empty page per class, not one per value.
    EXPECT_LE(maxHeldPages, 16u);
    // The segments the space already had mapped (the pool of the cases before) stay; the run may
    // take at most one more, never one per batch.
    EXPECT_LE(maxMappedBytes, baseline.mappedBytes + mm::GradedAllocator::kSegmentBytes);
}

TEST(ValueSpace, contains_answers_from_the_segment_table_without_the_pool_lock) {
    // A slot with no static type is classified by asking whether a space holds the word
    // (rtdata's contentOfSlot, which the return of a call whose result is dropped runs); in
    // Count mode that question goes to the count space on every such call, so its answer must
    // not take the pool's lock the way the page and segment operations do. The table it reads
    // is the mapped segments: an address in an unmapped segment is not in the space, and the
    // segments that stay mapped keep answering after the one over the pool's cap went.
    mm::GradedAllocator space(spaceConfig({64, 4096}));
    const size_t capacity = space.classAt(1).capacity;
    ASSERT_EQ(capacity, (mm::GradedAllocator::kPageBytes - 128) / 4096);

    // Six segments' worth of blocks: one segment keeps the cache's retained empty page, the
    // pool keeps four whole ones, and the last is unmapped.
    const size_t perSegment = capacity * mm::GradedAllocator::kPagesPerSegment;
    std::vector<void *> blocks;
    blocks.reserve(6 * perSegment);
    for (size_t i = 0; i < 6 * perSegment; ++i) {
        void *block = space.alloc(4096, alignof(slot_t));
        ASSERT_NE(block, nullptr);
        blocks.push_back(block);
    }
    ASSERT_EQ(space.readings().segments, 6u);

    const uint64_t locksBefore = space.readings().lockEntries;
    size_t inSpace             = 0;
    for (void *block : blocks) {
        inSpace += space.contains(block) ? 1 : 0;
    }
    int outside = 0;
    EXPECT_FALSE(space.contains(&outside));
    EXPECT_EQ(space.readings().lockEntries, locksBefore);
    EXPECT_EQ(inSpace, blocks.size());

    for (void *block : blocks) {
        space.free(block, 4096);
    }
    const mm::GradedReadings r = space.readings();
    ASSERT_EQ(r.segments, 5u); // the retained page's segment and the pool's four
    ASSERT_EQ(r.pooledSegments, 4u);
    size_t stillInSpace = 0;
    for (void *block : blocks) {
        stillInSpace += space.contains(block) ? 1 : 0;
    }
    EXPECT_EQ(stillInSpace, 5 * perSegment);
    EXPECT_EQ(space.readings().lockEntries, r.lockEntries);
}

TEST(ValueSpace, exit_gives_the_count_space_back) {
    ASSERT_EQ(mm::collectorMode(), mm::CollectorMode::Count);
    for (int i = 0; i < 5000; ++i) {
        Probe::make()->drop();
    }
    const mm::GradedReadings before = mm::countValueSpaceReadings();
    ASSERT_GT(before.mappedBytes, 0u);
    ASSERT_GT(before.pagesHeld, 0u);

    mm::releaseSpacesAtExit();
    const mm::GradedReadings after = mm::countValueSpaceReadings();
    EXPECT_EQ(after.heldBytes, 0u);
    EXPECT_EQ(after.pagesHeld, 0u);
    EXPECT_EQ(after.retainedEmpty, 0u);
    EXPECT_EQ(after.mappedBytes, 0u);
    EXPECT_EQ(after.segments, 0u);
    EXPECT_EQ(after.pooledSegments, 0u);
    EXPECT_EQ(after.caches, 0u);

    // A value made after the exit pass still works: a new cache and a new segment.
    Probe *reborn = Probe::make();
    ASSERT_NE(reborn, nullptr);
    EXPECT_GE(mm::countValueSpaceReadings().pagesHeld, 1u);
    reborn->drop();
    mm::autoSpace().settleCountedValues();
    mm::releaseSpacesAtExit();
    EXPECT_EQ(mm::countValueSpaceReadings().mappedBytes, 0u);
}

// ---------------------------------------------------------------------------------------------
// The benchmarks: the two readings of wall clock. They print and assert no duration -- a ratio of
// durations is a performance reading whose value moves with the host's load (docs/test-plans.md),
// and the plan that runs them is perf/mm/value_space.plan.toml; the shape they read is pinned by
// the counts in the cases above: the live-count cost by the window of
// one_make_takes_one_block_and_one_page_per_capacity_makes_at_any_live_count, the small allocation
// by a_small_alloc_and_free_loop_takes_one_block_and_no_process_wide_lock and the make-and-drop
// lock count in make_and_drop_takes_no_process_wide_lock.
// ---------------------------------------------------------------------------------------------

TEST(ValueSpaceBench, live_value_allocation_cost) {
    ASSERT_EQ(mm::collectorMode(), mm::CollectorMode::Count);
    // The four live counts are read in turn: every round walks the four of them once and drops
    // the live set between rounds. A burst of the host's load then lands on one round's samples
    // and not on the last count alone, which reading each count to the end in turn would do.
    const size_t levels[] = {100'000, 200'000, 400'000, 1'000'000};
    const size_t window   = 20'000;
    const int rounds      = 3;
    std::vector<Probe *> live;
    live.reserve(1'000'000);
    double fastest[std::size(levels)];
    for (double &one : fastest) {
        one = std::numeric_limits<double>::infinity();
    }
    for (int round = 0; round < rounds; ++round) {
        for (size_t level = 0; level < std::size(levels); ++level) {
            while (live.size() < levels[level]) {
                live.push_back(Probe::make());
            }
            std::vector<Probe *> batch;
            batch.reserve(window);
            const Clock::time_point started = Clock::now();
            for (size_t i = 0; i < window; ++i) {
                batch.push_back(Probe::make());
            }
            const Clock::time_point ended = Clock::now();
            const double perAlloc         = nanosPer(ended - started, window);
            for (Probe *value : batch) {
                value->drop();
            }
            fastest[level] = std::min(fastest[level], perAlloc);
            std::printf(
                "VALUE_SPACE_BENCH round=%d live=%zu per_alloc_ns=%.1f\n",
                round + 1,
                levels[level],
                perAlloc);
        }
        for (Probe *value : live) {
            value->drop();
        }
        live.clear();
    }
    for (size_t level = 0; level < std::size(levels); ++level) {
        std::printf(
            "VALUE_SPACE_BENCH best live=%zu per_alloc_ns=%.1f\n",
            levels[level],
            fastest[level]);
    }
    double low  = fastest[0];
    double high = fastest[0];
    for (const double value : fastest) {
        low  = std::min(low, value);
        high = std::max(high, value);
    }
    std::printf("VALUE_SPACE_BENCH live_flat ratio=%.2f\n", high / low);
}

TEST(ValueSpaceBench, small_allocation_cost) {
    mm::GradedAllocator graded(spaceConfig({64}));
    mm::GrowableFreeListAllocator oldSpace(mm::GrowableSpaceConfig{
        .name            = "test.old",
        .holds           = "graded blocks",
        .segmentBytes    = 32 * 1024 * 1024,
        .maxSegmentBytes = 256 * 1024 * 1024,
        .limitBytes      = static_cast<size_t>(1) << 46,
        .limitEnv        = "",
        .payloadIsValue  = false,
    });
    // The space the values came from was only ever called under the heap's one mutex, once for
    // every make and once for every drop; the graded space's own lock is not on that path. Both
    // sides are timed as the make-and-drop pair they were, in interleaved passes, and the fastest
    // pass of each side is printed: one busy pass says nothing about the code, and the floor is
    // what a shared host cannot drag.
    std::mutex oldMutex;
    constexpr size_t kRounds = 300'000;
    constexpr int kPasses    = 5;
    auto benchGraded = [&] {
        for (size_t i = 0; i < 4096; ++i) {
            graded.free(graded.alloc(64, alignof(slot_t)), 64);
        }
        const Clock::time_point started = Clock::now();
        for (size_t i = 0; i < kRounds; ++i) {
            graded.free(graded.alloc(64, alignof(slot_t)), 64);
        }
        return nanosPer(Clock::now() - started, kRounds);
    };
    auto benchOld = [&] {
        for (size_t i = 0; i < 4096; ++i) {
            void *block = nullptr;
            {
                std::lock_guard<std::mutex> lock(oldMutex);
                block = oldSpace.alloc(64, alignof(slot_t));
            }
            {
                std::lock_guard<std::mutex> lock(oldMutex);
                oldSpace.free(block, 64);
            }
        }
        const Clock::time_point started = Clock::now();
        for (size_t i = 0; i < kRounds; ++i) {
            void *block = nullptr;
            {
                std::lock_guard<std::mutex> lock(oldMutex);
                block = oldSpace.alloc(64, alignof(slot_t));
            }
            {
                std::lock_guard<std::mutex> lock(oldMutex);
                oldSpace.free(block, 64);
            }
        }
        return nanosPer(Clock::now() - started, kRounds);
    };
    double newNs = std::numeric_limits<double>::infinity();
    double oldNs = std::numeric_limits<double>::infinity();
    for (int pass = 0; pass < kPasses; ++pass) {
        newNs = std::min(newNs, benchGraded());
        oldNs = std::min(oldNs, benchOld());
    }
    std::printf(
        "VALUE_SPACE_BENCH small_alloc per_op_ns new=%.1f old=%.1f ratio=%.2f\n",
        newNs,
        oldNs,
        newNs / oldNs);
}
