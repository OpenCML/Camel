// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/frame_activities.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "camel/core/context/frame.h"

namespace camel::core::context {

namespace {

/// The table of one frame: dense, subscripts are the places the plan gave the stream loops, and a
/// loop that reads nothing leaves a hole rather than shifting its neighbours.
using Table = std::vector<std::unique_ptr<camel::core::exec::StreamActivity>>;

/// Clears the table while it is still alive, on an ordinary exit as on the failure path.
///
/// The table owns the activities of loops that never closed; taking one out destroys the activity,
/// and its `ActiveFrameStore` gives its frame back through `releaseAll`, which erases from this
/// table. At the table's own destruction that erase reaches a table already being destroyed.
struct ClearActivitiesAtExit {
    ~ClearActivitiesAtExit() { FrameActivities::clear(); }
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
    // Constructed after the tables and destroyed before them, so `clear()` runs while they are
    // still alive on every ordinary exit, not only when a pass reports a failure.
    static ClearActivitiesAtExit clearAtExit_;
    (void)clearAtExit_;
    return tables_;
}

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
    // The thread's cache holds weak references, so the entry for this frame expires with the
    // table. It is not erased here: this runs from an activity's destructor at exit, after the
    // thread's own storage can already be gone.
    //
    // The table, and with it the activities, is destroyed outside the bucket's lock: an activity
    // can free a frame whose ActiveFrameStore drops that frame's activities through here again.
    table.reset();
}

void FrameActivities::clear() {
    // Each bucket is taken out of the way before any of it is destroyed: an activity holds the
    // frame its walk stopped in, and freeing that frame drops the frame's entry
    // (`ActiveFrameStore`'s destructor and `release`). Erasing into a table that is being
    // destroyed is what the failure path did at exit, so the entries are moved out first and the
    // erases that follow reach buckets that are still here.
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
    // The caches hold weak references and their entries expire with the tables here. They are not
    // cleared from this path: at exit this runs after the thread's own storage can already be gone.
}

} // namespace camel::core::context