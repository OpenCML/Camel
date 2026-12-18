// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/frame_activities.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <format>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "camel/core/context/frame.h"
#include "camel/utils/assert.h"

namespace camel::core::context {

namespace {

/// The table of one frame: dense, subscripts are the places the plan gave the stream loops, and a
/// loop that reads nothing leaves a hole rather than shifting its neighbours.
using Table = std::vector<std::unique_ptr<camel::core::exec::StreamActivity>>;

struct ResidualActivities {
    std::size_t entries    = 0;
    std::size_t activities = 0;
};

ResidualActivities residualActivities();
#ifdef NDEBUG
void abandonResidualActivities();
#endif

/// Checks the table on ordinary (static) exit, after the context and its graph are gone.
///
/// A pass execution scope drops the activities its run left while the table and the context that
/// owns the frames are alive. An entry still here is a holder that outlived that scope; its
/// `ActiveFrameStore` would read the graph layout the context has already finalized, so a debug
/// build asserts on what was left and a release build abandons those entries without running any
/// activity or active-frame-store destructor.
struct FrameActivitiesAtExit {
    ~FrameActivitiesAtExit() {
        const ResidualActivities residual = residualActivities();
        if (residual.entries == 0) {
            return;
        }
#ifndef NDEBUG
        ASSERT(
            false,
            std::format(
                "FrameActivities still holds {} frame entry(ies) and {} unfinished loop "
                "activity(ies) at exit: a holder outlived the pass execution that opened them",
                residual.entries,
                residual.activities));
#else
        abandonResidualActivities();
#endif
    }
};

constexpr std::size_t kActivityBuckets = 256;
static_assert((kActivityBuckets & (kActivityBuckets - 1)) == 0);

struct ActivityBucket {
    std::mutex mutex;
    std::unordered_map<const Frame *, std::shared_ptr<Table>> tables;
    std::atomic<std::size_t> frames{0};
};

std::size_t bucketOf(const Frame *frame) {
    std::uint64_t bits = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(frame));
    bits ^= bits >> 33;
    bits *= 0xff51afd7ed558ccdull;
    bits ^= bits >> 33;
    return static_cast<std::size_t>(bits) & (kActivityBuckets - 1);
}

struct Tables {
    std::array<ActivityBucket, kActivityBuckets> buckets;
};

Tables &tables() {
    static Tables tables_;
    // Constructed after the tables and destroyed before them, so the exit check reads them while
    // they are still alive. Cleaning them is the pass execution scope's job, not the exit's.
    static FrameActivitiesAtExit checkAtExit_;
    (void)checkAtExit_;
    return tables_;
}

ResidualActivities residualActivities() {
    ResidualActivities residual;
    for (auto &bucket : tables().buckets) {
        std::scoped_lock lock(bucket.mutex);
        for (const auto &entry : bucket.tables) {
            ++residual.entries;
            if (!entry.second) {
                continue;
            }
            for (const auto &activity : *entry.second) {
                if (activity) {
                    ++residual.activities;
                }
            }
        }
    }
    return residual;
}

#ifdef NDEBUG
void abandonResidualActivities() {
    for (auto &bucket : tables().buckets) {
        std::scoped_lock lock(bucket.mutex);
        if (bucket.tables.empty()) {
            continue;
        }
        // Take the map out of the table and never let it go: a table's activities own the frames
        // their walks stopped in, and their active-frame stores would read the graph layouts the
        // context has already finalized. Leaking the map leaves every activity and frame untouched.
        auto *abandoned =
            new std::unordered_map<const Frame *, std::shared_ptr<Table>>(std::move(bucket.tables));
        (void)abandoned;
        bucket.frames.store(0, std::memory_order_release);
    }
}
#endif

/// The table of each frame this worker has looked at. It is held weakly so a table released or
/// cleared expires here instead of being kept alive, or dangling, by the cache.
std::unordered_map<const Frame *, std::weak_ptr<Table>> &cachedTables() {
    thread_local std::unordered_map<const Frame *, std::weak_ptr<Table>> cache;
    return cache;
}

/// The frame's table, or null when it has none. A worker that opened or read the frame before
/// finds it in the thread's cache without taking a lock; a worker that has not looked at it yet,
/// or whose cached table has since been released, looks in the frame's bucket.
std::shared_ptr<Table> tableFor(const Frame *frame) {
    auto &cache = cachedTables();
    auto cached = cache.find(frame);
    if (cached != cache.end()) {
        if (std::shared_ptr<Table> table = cached->second.lock()) {
            return table;
        }
        cache.erase(cached);
    }
    std::shared_ptr<Table> table;
    {
        auto &bucket = tables().buckets[bucketOf(frame)];
        std::scoped_lock lock(bucket.mutex);
        auto it = bucket.tables.find(frame);
        if (it == bucket.tables.end()) {
            return nullptr;
        }
        table = it->second;
    }
    cache[frame] = table;
    return table;
}

} // namespace

void FrameActivities::open(
    const Frame *frame, std::size_t place,
    std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    auto &cache  = cachedTables();
    auto &bucket = tables().buckets[bucketOf(frame)];
    std::shared_ptr<Table> owner;
    std::unique_ptr<camel::core::exec::StreamActivity> displaced;
    {
        std::scoped_lock lock(bucket.mutex);
        auto [it, inserted] = bucket.tables.try_emplace(frame);
        if (!it->second) {
            it->second = std::make_shared<Table>();
        }
        if (inserted) {
            bucket.frames.fetch_add(1, std::memory_order_release);
        }
        owner        = it->second;
        Table &table = *owner;
        if (table.size() <= place) {
            table.resize(place + 1);
        }
        displaced    = std::move(table[place]);
        table[place] = std::move(activity);
    }
    cache[frame] = owner;
    displaced.reset();
}

camel::core::exec::StreamActivity *FrameActivities::at(const Frame *frame, std::size_t place) {
    std::shared_ptr<Table> table = tableFor(frame);
    if (!table || place >= table->size()) {
        return nullptr;
    }
    return (*table)[place].get();
}

void FrameActivities::replace(
    const Frame *frame, std::size_t place,
    std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    open(frame, place, std::move(activity));
}

void FrameActivities::close(const Frame *frame, std::size_t place) {
    std::shared_ptr<Table> table = tableFor(frame);
    if (!table || place >= table->size()) {
        return;
    }
    std::unique_ptr<camel::core::exec::StreamActivity> gone = std::move((*table)[place]);
}

void FrameActivities::releaseAll(const Frame *frame) {
    auto &bucket = tables().buckets[bucketOf(frame)];
    // The pools call this for every frame they take back. A frame whose bucket has no activity
    // at all leaves here with one atomic read; only a bucket that has one is looked into.
    if (bucket.frames.load(std::memory_order_acquire) == 0) {
        return;
    }
    std::shared_ptr<Table> table;
    {
        std::scoped_lock lock(bucket.mutex);
        auto it = bucket.tables.find(frame);
        if (it != bucket.tables.end()) {
            table = std::move(it->second);
            bucket.tables.erase(it);
            bucket.frames.fetch_sub(1, std::memory_order_release);
        }
    }
    // A worker's cache holds weak references, so its entry for this frame expires with the table.
    // It is not erased here: this can run from an activity's destructor while the frame is being
    // taken back, on a worker that need not be the one that opened the activity.
    //
    // The table, and with it the activities, is destroyed outside the bucket's lock: an activity
    // can free a frame whose ActiveFrameStore drops that frame's activities through here again.
    table.reset();
}

void FrameActivities::clear() {
    // Each bucket is taken out of the way before any of it is destroyed: an activity holds the
    // frame its walk stopped in, and freeing that frame drops the frame's entry
    // (`ActiveFrameStore`'s destructor and `release`). Erasing into a table that is being
    // destroyed would reach a bucket on its way out, so entries are moved out first and the
    // erases that follow reach buckets that are still here. The pass execution scope asks this
    // while the table and the context that owns the frames are alive.
    for (auto &bucket : tables().buckets) {
        std::unordered_map<const Frame *, std::shared_ptr<Table>> taken;
        {
            std::scoped_lock lock(bucket.mutex);
            taken = std::move(bucket.tables);
            bucket.frames.store(0, std::memory_order_release);
        }
        for (auto &entry : taken) {
            entry.second.reset();
        }
    }
    // A worker's cache holds weak references, so its entries expire with the tables here. They are
    // not cleared from this path: the cache is another thread's storage and its weak references
    // are safe to leave.
}

} // namespace camel::core::context