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

constexpr std::size_t kActivityBuckets = 256;
static_assert((kActivityBuckets & (kActivityBuckets - 1)) == 0);

std::size_t bucketOf(const Frame *frame) {
    std::uint64_t bits = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(frame));
    bits ^= bits >> 33;
    bits *= 0xff51afd7ed558ccdull;
    bits ^= bits >> 33;
    return static_cast<std::size_t>(bits) & (kActivityBuckets - 1);
}

} // namespace

/// Everything the table of one context holds: the frames whose activities are open, the bucket
/// locks, the per-frame tables, and how many pass executions are open on this table.
///
/// The state is behind the context-owned `FrameActivities`, so the table's storage dies with the
/// context. A frame reaches its table through the graph's record (`FrameLayout::activityTable`),
/// which the pool or active-frame store that acquires the frame fills from the context that owns
/// the pass. No table or depth is shared between contexts.
struct FrameActivities::State {
    /// The table of one frame: dense, subscripts are the places the plan gave the stream loops, and
    /// a loop that reads nothing leaves a hole rather than shifting its neighbours.
    using Table = std::vector<std::unique_ptr<camel::core::exec::StreamActivity>>;

    struct Residual {
        std::size_t entries    = 0;
        std::size_t activities = 0;
    };

    struct ActivityBucket {
        std::mutex mutex;
        std::unordered_map<const Frame *, std::shared_ptr<Table>> tables;
        std::atomic<std::size_t> frames{0};
    };

    /// A worker's cache entry: the table that owns the frame's activities and a weak reference to
    /// it. The owner is part of the key so a frame address the allocator hands to another context
    /// later cannot be answered from this context's cache; an expired weak reference is dropped.
    struct CachedTable {
        const State *owner = nullptr;
        std::weak_ptr<Table> table;
    };

    State() = default;
    ~State();
    State(const State &)            = delete;
    State &operator=(const State &) = delete;

    static std::unordered_map<const Frame *, CachedTable> &cachedTables() {
        thread_local std::unordered_map<const Frame *, CachedTable> cache;
        return cache;
    }

    std::shared_ptr<Table> tableFor(const Frame *frame) {
        auto &cache = cachedTables();
        auto cached = cache.find(frame);
        if (cached != cache.end()) {
            if (cached->second.owner == this) {
                if (std::shared_ptr<Table> table = cached->second.table.lock()) {
                    return table;
                }
            }
            cache.erase(cached);
        }
        std::shared_ptr<Table> table;
        {
            auto &bucket = buckets[bucketOf(frame)];
            std::scoped_lock lock(bucket.mutex);
            auto it = bucket.tables.find(frame);
            if (it == bucket.tables.end()) {
                return nullptr;
            }
            table = it->second;
        }
        cache[frame] = CachedTable{this, table};
        return table;
    }

    void open(
        const Frame *frame, std::size_t place,
        std::unique_ptr<camel::core::exec::StreamActivity> activity) {
        auto &cache  = cachedTables();
        auto &bucket = buckets[bucketOf(frame)];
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
        cache[frame] = CachedTable{this, owner};
        displaced.reset();
    }

    camel::core::exec::StreamActivity *at(const Frame *frame, std::size_t place) {
        std::shared_ptr<Table> table = tableFor(frame);
        if (!table || place >= table->size()) {
            return nullptr;
        }
        return (*table)[place].get();
    }

    void close(const Frame *frame, std::size_t place) {
        std::shared_ptr<Table> table = tableFor(frame);
        if (!table || place >= table->size()) {
            return;
        }
        std::unique_ptr<camel::core::exec::StreamActivity> gone = std::move((*table)[place]);
    }

    void releaseAll(const Frame *frame) {
        auto &bucket = buckets[bucketOf(frame)];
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
        // A worker's cache holds weak references, so its entry for this frame expires with the
        // table. It is not erased here: this can run from an activity's destructor while the frame
        // is being taken back, on a worker that need not be the one that opened the activity.
        //
        // The table, and with it the activities, is destroyed outside the bucket's lock: an
        // activity can free a frame whose ActiveFrameStore drops that frame's activities through
        // here again.
        table.reset();
    }

    /// Drops every activity a pass execution leaves unfinished. A run that gave up never reached
    /// the ends of its loops, so the frames it abandoned are gone while their activities are still
    /// here, and each of them owns the frame a suspended walk stopped in. The pass execution scope
    /// asks this when the outermost execution of this table leaves, while the context and the
    /// frames are alive.
    void clear() {
        // Each bucket is taken out of the way before any of it is destroyed: an activity holds the
        // frame its walk stopped in, and freeing that frame drops the frame's entry
        // (`ActiveFrameStore`'s destructor and `release`). Erasing into a table that is being
        // destroyed would reach a bucket on its way out, so entries are moved out first and the
        // erases that follow reach buckets that are still here. The pass execution scope asks this
        // while the table and the context that owns the frames are alive.
        for (auto &bucket : buckets) {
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
        // A worker's cache holds weak references, so its entries expire with the tables here. They
        // are not cleared from this path: the cache is another thread's storage and its weak
        // references are safe to leave.
    }

    Residual residual() {
        Residual residual;
        for (auto &bucket : buckets) {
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
    void abandonResidual() {
        for (auto &bucket : buckets) {
            std::scoped_lock lock(bucket.mutex);
            if (bucket.tables.empty()) {
                continue;
            }
            // Take the map out of the table and never let it go: a table's activities own the
            // frames their walks stopped in, and their active-frame stores would read the graph
            // layouts the context has already finalized. Leaking the map leaves every activity and
            // frame untouched.
            auto *abandoned = new std::unordered_map<const Frame *, std::shared_ptr<Table>>(
                std::move(bucket.tables));
            (void)abandoned;
            bucket.frames.store(0, std::memory_order_release);
        }
    }
#endif

    void enterPass() { passDepth.fetch_add(1, std::memory_order_acq_rel); }

    void leavePass() {
        const int open = passDepth.fetch_sub(1, std::memory_order_acq_rel);
        ASSERT(open > 0, "A pass execution left a FrameActivities table it did not enter.");
        if (open == 1) {
            clear();
        }
    }

    std::array<ActivityBucket, kActivityBuckets> buckets;
    // The executions open on this table, not on the process. A pass execution in another context
    // has its own count, so leaving it cannot drop this table's activities.
    std::atomic<int> passDepth{0};
};

FrameActivities::State::~State() {
    const Residual residual = this->residual();
    const int open          = passDepth.load(std::memory_order_acquire);
    if (residual.entries == 0 && residual.activities == 0 && open == 0) {
        return;
    }
#ifndef NDEBUG
    ASSERT(
        false,
        std::format(
            "FrameActivities still holds {} frame entry(ies) and {} unfinished loop activity(ies) "
            "with {} open pass execution(s) at context destruction: a holder outlived the pass "
            "execution that opened them",
            residual.entries,
            residual.activities,
            open));
#else
    abandonResidual();
#endif
}

FrameActivities::FrameActivities() : state_(std::make_unique<State>()) {}

FrameActivities::~FrameActivities() = default;

FrameActivities::State *FrameActivities::stateFor(const Frame *frame) {
    if (frame == nullptr) {
        return nullptr;
    }
    const camel::runtime::FrameLayout *layout = frame->frameLayout();
    if (layout == nullptr) {
        return nullptr;
    }
    FrameActivities *owner = layout->activityTable.load(std::memory_order_acquire);
    return owner != nullptr ? owner->state_.get() : nullptr;
}

void FrameActivities::open(
    const Frame *frame, std::size_t place,
    std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    State *state = stateFor(frame);
    GUARD(state != nullptr, "A frame that opens a stream loop does not belong to a Context.");
    state->open(frame, place, std::move(activity));
}

camel::core::exec::StreamActivity *FrameActivities::at(const Frame *frame, std::size_t place) {
    State *state = stateFor(frame);
    return state != nullptr ? state->at(frame, place) : nullptr;
}

void FrameActivities::close(const Frame *frame, std::size_t place) {
    State *state = stateFor(frame);
    if (state != nullptr) {
        state->close(frame, place);
    }
}

void FrameActivities::replace(
    const Frame *frame, std::size_t place,
    std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    // Replacing a place an existing activity held has the table and its owner already; a frame of
    // no context cannot be replacing one, and `open` reports that invariant.
    open(frame, place, std::move(activity));
}

void FrameActivities::releaseAll(const Frame *frame) {
    State *state = stateFor(frame);
    if (state != nullptr) {
        state->releaseAll(frame);
    }
}

void FrameActivities::enterPass() { state_->enterPass(); }

void FrameActivities::leavePass() { state_->leavePass(); }

} // namespace camel::core::context