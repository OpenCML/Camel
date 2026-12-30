// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "prl_sched.h"

#include "camel/core/context/frame_activities.h"
#include "camel/core/rtdata/base.h"
#include "camel/utils/assert.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <format>

namespace camel::core::context {

namespace {

// The pools that exist, by id. A thread's cache can outlive a pool (the main thread runs one
// pass after another); frames of a pool that is gone are dropped, not given back. Never
// destroyed: thread caches are flushed when their thread ends, which can be after the statics.
struct LivePools {
    std::mutex mutex;
    std::unordered_set<uint64_t> ids;
};
LivePools &livePools() {
    static LivePools *pools = new LivePools();
    return *pools;
}

// The frame arenas that exist, by id, across every pool: a thread's list of a graph can outlive
// the graph, and frames of an arena that was dropped are dropped rather than given back. Never
// destroyed, for the reason the pools above are not.
struct LiveArenas {
    std::mutex mutex;
    std::unordered_set<uint64_t> ids;
};
LiveArenas &liveArenas() {
    static LiveArenas *arenas = new LiveArenas();
    return *arenas;
}

uint64_t nextArenaId() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

// How many frames a thread takes from the shared list of a graph at once, and how many it
// keeps before it gives half of them back.
constexpr size_t kLocalRefill = 16;
constexpr size_t kLocalMax    = 64;

} // namespace

// The frames of one graph that the calling thread can take and give back without a lock.
// A call takes a frame and gives it back on the same thread (the callee runs on the caller's
// native stack), so in steady state a thread only touches its own list. With one list per
// graph behind a mutex, the workers that ran the same function (every element of a `map`)
// queued for that mutex twice per call.
struct EachFramePool::LocalArena {
    uint64_t poolId     = 0;
    uint64_t arenaId    = 0;
    uint64_t generation = 0;
    uintptr_t key       = 0;
    GraphArena *arena   = nullptr;
    std::vector<Frame *> free;
};

struct EachFramePool::ThreadCache {
    std::array<LocalArena, 128> entries{};
    ~ThreadCache() {
        for (LocalArena &local : entries) {
            giveBack(local);
        }
    }
};

EachFramePool::ThreadCache &EachFramePool::threadCache() {
    thread_local ThreadCache cache;
    return cache;
}

EachFramePool::EachFramePool(size_t chunkBytes, size_t minChunkFrames)
    : chunkBytes_(chunkBytes), minChunkFrames_(std::max<size_t>(1, minChunkFrames)),
      poolId_(nextPoolId()) {
    {
        std::scoped_lock lock(livePools().mutex);
        livePools().ids.insert(poolId_);
    }
    camel::core::mm::autoSpace().registerExternalRootTracer(
        this,
        "EachFramePool.activeFrames",
        [this](const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
            traceActiveFrames(relocate);
        });
}

EachFramePool::~EachFramePool() {
    camel::core::mm::autoSpace().unregisterExternalRootTracer(this);
    {
        // From here on no thread gives a cached frame back to this pool.
        std::scoped_lock lock(livePools().mutex);
        livePools().ids.erase(poolId_);
    }
    // The invariant both lists rest on is read once more at the end, in the build that ships: no
    // frame of the pool is still active, and no frame of a dropped arena was marked after the
    // drop's scan. Every mark is made without the arena's lock, so a mark landing after a scan is
    // only visible in a read like this one. It is a `GUARD` and not an `ASSERT`: this read is what
    // says the ordering held, so it is alive in the build that ships too. It walks the frames once,
    // here, and no path that takes or gives a frame lies behind it.
    for (auto &[_, arena] : arenas_) {
        checkNoActiveFrames(*arena);
    }
    for (auto &arena : retiredArenas_) {
        checkNoActiveFrames(*arena);
    }
    // What the check leaves behind: the number of arenas of each list it walked. Info level, so a
    // run at the default threshold prints nothing new and a run at `-vv` shows the check ran.
    CAMEL_LOG_INFO_S(
        "EachFramePool",
        "pool {}: read {} live and {} dropped arena(s) for frames left active",
        poolId_,
        arenas_.size(),
        retiredArenas_.size());
    for (auto &[_, arena] : arenas_) {
        freeChunks(*arena);
    }
    for (auto &arena : retiredArenas_) {
        freeChunks(*arena);
    }
}

void EachFramePool::checkNoActiveFrames(const GraphArena &arena) {
    // The invariant the pool rests on: nothing of the arena is in use. Every mark is made without
    // the arena's lock, so this is what reads the arena once more, at the end, when no thread of
    // the pass is left to take a frame -- a frame active here was marked after the arena's drop
    // could have scanned it, which is exactly the ordering the drop's flag exists to refuse. A
    // `GUARD` rather than an `ASSERT` because the build that ships runs it: the branch is never
    // taken, and its report says which frame of which chunk crossed the bound.
    for (const GraphArena::Chunk &chunk : arena.chunks) {
        for (size_t i = 0; i < chunk.frames; ++i) {
            auto *frame = reinterpret_cast<Frame *>(chunk.base + i * arena.frameSize);
            GUARD(
                !isActive(frame),
                std::format(
                    "A dropped frame arena holds an active frame (frame {} of a chunk of {}): the "
                    "frame was marked active after the drop's scan.",
                    i,
                    chunk.frames));
        }
    }
}

void EachFramePool::freeChunks(GraphArena &arena) {
    for (const GraphArena::Chunk &chunk : arena.chunks) {
        std::free(chunk.base);
    }
    arena.chunks.clear();
}

uint64_t EachFramePool::nextPoolId() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

uintptr_t EachFramePool::arenaKey(camel::runtime::GCGraph *graph) {
    return reinterpret_cast<uintptr_t>(graph);
}

// A frame is active between acquire and release. The mark is the frame's own `next_` field
// (the link of the linear FramePool, which this pool has no use for): the frame itself when
// active, null when free. The collector reads it for every frame of every chunk
// (traceActiveFrames). A set of the active frames of each graph cost a hash insert and an
// erase per call, under the graph's mutex.
bool EachFramePool::isActive(Frame *frame) {
    return std::atomic_ref<Frame *>(frame->next_).load(std::memory_order_seq_cst) != nullptr;
}

void EachFramePool::setActive(Frame *frame, bool active) {
    // The mark and the arena's drop flag are the two locations of one handshake: a thread marks a
    // frame here and then reads the flag, and the drop raises the flag and then reads the frames.
    // Both pairs are seq_cst so that the two sides cannot each miss the other -- a mark the scan
    // did not see while its thread also did not see the flag would leave a frame marked active in
    // a dropped arena, and a relaxed pair permits exactly that interleaving. Clearing the mark is
    // not part of the handshake and stays relaxed.
    std::atomic_ref<Frame *>(frame->next_)
        .store(
            active ? frame : nullptr,
            active ? std::memory_order_seq_cst : std::memory_order_relaxed);
}

void EachFramePool::giveBack(LocalArena &local) {
    if (local.arena == nullptr || local.free.empty()) {
        return;
    }
    // The pool may be gone (its memory with it), and so may the arena: its graph was freed and the
    // arena was dropped. Then there is nothing to give back to.
    std::scoped_lock live(livePools().mutex);
    bool alive = livePools().ids.contains(local.poolId);
    if (alive) {
        std::scoped_lock arenas(liveArenas().mutex);
        alive = liveArenas().ids.contains(local.arenaId);
        if (alive) {
            std::scoped_lock lock(local.arena->mutex);
            local.arena->freeFrames.insert(
                local.arena->freeFrames.end(),
                local.free.begin(),
                local.free.end());
        }
    }
    local.free.clear();
}

EachFramePool::LocalArena &EachFramePool::localArena(
    camel::runtime::GCGraph *graph, const camel::runtime::FrameLayout *layout) {
    GUARD(graph != nullptr, "Runtime graph is null.");
    // An arena lives as long as its graph; the graph is told apart from one that took its address
    // later by the pool's generation, which moves when an arena is dropped. Only the first use of
    // a graph on a thread (or the first after another graph took its place in the thread's table,
    // or after a drop) takes locks.
    const uintptr_t key       = arenaKey(graph);
    const uint64_t generation = arenaGeneration_.load(std::memory_order_acquire);
    auto &entries             = threadCache().entries;
    LocalArena &local         = entries[(key >> 4 ^ key >> 11 ^ key >> 18) % entries.size()];
    if (local.poolId == poolId_ && local.key == key && local.generation == generation) [[likely]] {
        return local;
    }
    giveBack(local);
    local.poolId      = poolId_;
    local.generation  = generation;
    local.key         = key;
    GraphArena &arena = getOrCreateArena(graph, layout);
    local.arena       = &arena;
    local.arenaId     = arena.arenaId;
    return local;
}

EachFramePool::GraphArena &EachFramePool::getOrCreateArena(
    camel::runtime::GCGraph *graph, const camel::runtime::FrameLayout *layout) {
    GUARD(graph != nullptr, "Runtime graph is null.");
    const uintptr_t key = arenaKey(graph);
    std::scoped_lock lock(arenasMutex_);
    auto it = arenas_.find(key);
    if (it == arenas_.end()) {
        auto arena          = std::make_unique<GraphArena>();
        arena->arenaId      = nextArenaId();
        arena->runtimeGraph = graph;
        {
            std::scoped_lock alive(liveArenas().mutex);
            liveArenas().ids.insert(arena->arenaId);
        }
        it = arenas_.emplace(key, std::move(arena)).first;
        return *it->second;
    }
    GraphArena &arena = *it->second;
    // The key is the graph's address, and an address is used again once the graph is freed. An
    // arena is made for one graph's layout record and keeps the frame size that record gave it,
    // and is never re-made for another one: a hit under a different record is a defect in whoever
    // kept the arena alive, so it is reported with the two sizes instead of being rebuilt (a
    // rebuild would leave the address just as reusable for the graph after this one).
    //
    // The layout record and the frame size are filled when the arena's first chunk is made, under
    // the arena's own lock, and the answer here has to be the one those chunks were made with: the
    // two reads are taken under the same lock as the write, in the order the pool takes its two
    // locks elsewhere.
    {
        std::scoped_lock frames(arena.mutex);
        const bool sameRecord =
            arena.runtimeLayout == nullptr || layout == nullptr || arena.runtimeLayout == layout;
        GUARD(
            sameRecord,
            std::format(
                "The frame arena kept for the graph at {} was made for another graph: frame size "
                "{}, layout record {}; this graph's frame size {}, record {}.",
                static_cast<const void *>(graph),
                arena.frameSize,
                static_cast<const void *>(arena.runtimeLayout),
                layout->frameSize,
                static_cast<const void *>(layout)));
    }
    return arena;
}

bool EachFramePool::retireArena(camel::runtime::GCGraph *graph) {
    if (graph == nullptr) {
        return true;
    }
    const uintptr_t key = arenaKey(graph);
    uint64_t arenaId    = 0;
    bool dropped        = false;
    {
        std::scoped_lock lock(arenasMutex_);
        auto it = arenas_.find(key);
        if (it == arenas_.end()) {
            return true;
        }
        GraphArena &arena = *it->second;
        {
            std::scoped_lock frames(arena.mutex);
            // Raised before the scan, and put down again when the scan finds a frame in use: a
            // thread marks a frame active without this lock, so a mark that lands after the scan
            // below would be invisible to it, and the arena would be dropped with that frame --
            // and with the graph the frame names -- still in use. `acquire` reads this after every
            // mark and takes the mark back when it is up (see there); the flag and the frames are
            // read and written in the same order on the two sides (`isActive`/`setActive`) so that
            // neither side can miss the other.
            arena.retiring.store(true, std::memory_order_seq_cst);
            bool inUse = false;
            for (const GraphArena::Chunk &chunk : arena.chunks) {
                for (size_t i = 0; i < chunk.frames; ++i) {
                    auto *frame = reinterpret_cast<Frame *>(chunk.base + i * arena.frameSize);
                    if (isActive(frame)) {
                        inUse = true;
                        break;
                    }
                }
                if (inUse) {
                    break;
                }
            }
            if (inUse) {
                // A task is still inside a frame of this arena: nothing is dropped now.
                arena.retiring.store(false, std::memory_order_seq_cst);
                return false;
            }
        }
        arenaId = arena.arenaId;
        retiredArenas_.push_back(std::move(it->second));
        arenas_.erase(it);
        dropped = true;
    }
    if (dropped) {
        {
            std::scoped_lock alive(liveArenas().mutex);
            liveArenas().ids.erase(arenaId);
        }
        // A thread's entry for this key is now stale: the next use looks the graph up again and
        // gets an arena of its own, rather than the one made for the graph that held the address.
        arenaGeneration_.fetch_add(1, std::memory_order_release);
    }
    return true;
}

void EachFramePool::allocateChunk(GraphArena &arena, size_t minFrameCount) {
    // The record below is filled once, and `frameSize` is what says it was: it is written with
    // the other three fields and checked positive right after them, so a zero there is "no chunk
    // of this arena has been made yet" and nothing else. `staticArea` is not part of that
    // question: a graph with no static data -- a leaf that calls nothing but builtins -- is built
    // with an empty slot list, which `buildStaticAreaInArena` turns into a null static area, so
    // its static area stays null for its whole life; asking whether it was null as well made
    // every further chunk of such an arena write the four fields again. That write is under the
    // arena's lock and the frames of the arena are taken without it, so `acquire`'s debug fill
    // reads `runtimeDataType` on the frame it just took while another chunk of the same arena
    // rewrites it.
    if (arena.frameSize == 0) {
        GUARD(arena.runtimeGraph != nullptr, "EachFramePool runtime arena has null graph.");
        GUARD(
            arena.runtimeGraph->hasFrameLayout(),
            std::format(
                "Runtime graph '{}' has no finalized frame layout.",
                arena.runtimeGraph->name()));
        arena.frameSize       = arena.runtimeGraph->frameSize();
        arena.runtimeDataType = arena.runtimeGraph->runtimeDataType();
        arena.staticArea      = arena.runtimeGraph->staticArea();
        arena.runtimeLayout   = arena.runtimeGraph->frameLayout();
        GUARD(arena.frameSize > 0, "Frame size must be positive.");
        arena.chunkFrames = std::max(minChunkFrames_, chunkBytes_ / arena.frameSize);
        if (arena.chunkFrames == 0)
            arena.chunkFrames = 1;
        arena.nextChunkFrames = std::min(minChunkFrames_, arena.chunkFrames);
    }

    // A graph starts with a few frames and each further chunk doubles, up to a full chunk.
    // Every graph the scheduler prepares gets a chunk (warmup), and most are never active in
    // more than a handful of frames at once: a full chunk for each (1 MB, constructed frame by
    // frame) made a program of 2000 functions take 2.4 GB and most of its start-up time.
    size_t frameCount     = std::max(arena.nextChunkFrames, minFrameCount);
    arena.nextChunkFrames = std::min(arena.chunkFrames, arena.nextChunkFrames * 2);
    size_t chunkSize      = arena.frameSize * frameCount;
    std::byte *chunk      = reinterpret_cast<std::byte *>(std::malloc(chunkSize));
    if (chunk == nullptr)
        throw std::bad_alloc{};

    arena.freeFrames.reserve(arena.freeFrames.size() + frameCount);
    for (size_t i = 0; i < frameCount; ++i) {
        std::byte *slot = chunk + i * arena.frameSize;
        auto *frame =
            new (slot) Frame(arena.runtimeLayout, arena.staticArea, arena.runtimeDataType);
#ifndef NDEBUG
        frame->fillUninitializedSlotsForDebug();
#endif
        clearGcSlots(frame);
        arena.freeFrames.push_back(frame);
    }
    // Listed last: the collector walks the frames of every chunk listed.
    arena.chunks.push_back({chunk, frameCount});
}

Frame *EachFramePool::acquire(const camel::runtime::FrameLayout *layout) {
    GUARD(layout != nullptr && layout->graph != nullptr, "EachFramePool runtime graph is null.");
    // The frame's graph record names the table its loop activities belong to. The pool's context
    // wrote that table here; a graph belongs to one context, so every pool of that context writes
    // the same pointer. The store is atomic because the scheduler's workers acquire frames of one
    // graph at once.
    layout->activityTable.store(activities_, std::memory_order_release);
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().frameTake;
    }
    for (;;) {
        LocalArena &local = localArena(layout->graph, layout);
        if (local.free.empty()) {
            if constexpr (camel::profile::kProfile) {
                ++camel::profile::counters::thread().frameListEmpty;
            }
            GraphArena &arena = *local.arena;
            std::scoped_lock lock(arena.mutex);
            if (arena.freeFrames.empty())
                allocateChunk(arena, 1);
            const size_t take = std::min(arena.freeFrames.size(), kLocalRefill);
            local.free.assign(
                arena.freeFrames.end() - static_cast<std::ptrdiff_t>(take),
                arena.freeFrames.end());
            arena.freeFrames.resize(arena.freeFrames.size() - take);
        }
        Frame *frame = local.free.back();
        local.free.pop_back();
        // The frame's header is the pool's: the layout it was made with, at the offset every frame
        // of this chunk has (`Frame::layoutOffset`). A frame whose header names another layout was
        // written past its tail by the frame before it on the chunk -- `dynamicArea_` is the
        // frame's flexible tail, so one slot too many lands in the header of the next frame, and
        // every read after that resolves the frame's slots through a layout of another graph. The
        // take is where it is caught: the store that did it is the defect, and this says which
        // frame took the damage.
        GUARD(
            frame->frameLayout() == layout,
            std::format(
                "EachFramePool frame taken for graph '{}' carries another layout (frame {}, "
                "carried {}, "
                "asked {}): a frame of this chunk was written past its last slot",
                layout->graph->name(),
                static_cast<const void *>(frame),
                static_cast<const void *>(frame->frameLayout()),
                static_cast<const void *>(layout)));
#ifndef NDEBUG
        frame->fillUninitializedSlotsForDebug();
#endif
        clearGcSlots(frame);
        // A range frame comes back with the ownership marks of the round it ran. The range that
        // takes it next starts its own account: no slot is borrowed yet, no loop owns a base, and
        // no closure capture is held.
        frame->clearFrameOwnership();
        // Where a count reaching zero releases the value, the frame owns the references its slots
        // carry: the plan's rows give back copies and the frame returns what is left at its end.
        // In the other collector modes the slots are not counted owners, and the plan's rows are
        // the whole account.
        if (camel::core::rtdata::releaseValuesAtZero() && layout->hasCountedSlots) {
            frame->markHoldsCounts();
            frame->clearUnreturnedCopies();
        }
        frame->initializeLoopRounds();
        setActive(frame, true);
        // The mark above is not under the arena's lock, and the drop's scan is: a mark that lands
        // after that scan would leave the arena dropped with this frame -- and the graph the frame
        // names -- in use. The arena raises its flag before that scan, so the mark is ordered
        // against it here: put the frame back as free and look the graph up again. That is the same
        // arena when the scan found a frame in use and dropped nothing (and then the frame is taken
        // again with the flag down), the arena made for whatever holds the graph's address when the
        // drop went through. This read and the mark above are seq_cst, as the scan and the flag
        // are, so neither side can miss the other (see `setActive`).
        if (local.arena->retiring.load(std::memory_order_seq_cst)) [[unlikely]] {
            setActive(frame, false);
            local.free.push_back(frame);
            continue;
        }
        return frame;
    }
}

void EachFramePool::release(Frame *frame) {
    GUARD(frame != nullptr, "Frame is null.");
    GUARD(
        frame->runtimeGraph() != nullptr,
        "EachFramePool can only release frames bound to a runtime graph.");
    // A loop's activity belongs to the frame, not to the pool that took it back: it goes before
    // the frame can be handed to another activation. A worker releasing a frame it did not take
    // reaches the frame's activities from here too.
    FrameActivities::releaseAll(frame);
    LocalArena &local = localArena(frame->runtimeGraph(), frame->frameLayout());
    setActive(frame, false);
    local.free.push_back(frame);
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().frameGive;
    }
    if (local.free.size() > kLocalMax) [[unlikely]] {
        // A deep recursion unwinding, or frames released on a thread that did not take them.
        if constexpr (camel::profile::kProfile) {
            ++camel::profile::counters::thread().frameListOver;
        }
        std::scoped_lock lock(local.arena->mutex);
        local.arena->freeFrames.insert(
            local.arena->freeFrames.end(),
            local.free.begin() + static_cast<std::ptrdiff_t>(kLocalMax / 2),
            local.free.end());
        local.free.resize(kLocalMax / 2);
    }
}

void EachFramePool::warmup(camel::runtime::GCGraph *graph, size_t count) {
    if (count == 0)
        return;
    GraphArena &arena = getOrCreateArena(graph, graph->frameLayout());
    std::scoped_lock lock(arena.mutex);
    if (arena.freeFrames.size() >= count)
        return;
    allocateChunk(arena, count - arena.freeFrames.size());
}

void EachFramePool::clearGcSlots(Frame *frame) const {
    GUARD(frame != nullptr, "Cannot clear a null EachFramePool frame.");
    const auto *layout = frame->dynamicAreaType_;
    if (!layout || layout->refCount() == 0) {
        return;
    }
    const size_t *refs = layout->refs();
    for (size_t i = 0; i < layout->refCount(); ++i) {
        frame->dynamicArea_[refs[i]] = NullSlot;
    }
}

void EachFramePool::traceActiveFrames(
    const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
    std::scoped_lock arenasLock(arenasMutex_);
    for (auto &[_, arena] : arenas_) {
        std::scoped_lock arenaLock(arena->mutex);
        for (const GraphArena::Chunk &chunk : arena->chunks) {
            for (size_t i = 0; i < chunk.frames; ++i) {
                Frame *frame = reinterpret_cast<Frame *>(chunk.base + i * arena->frameSize);
                if (!isActive(frame)) {
                    continue;
                }
                if (frame->staticArea_ && frame->staticDataLayout()) {
                    frame->staticArea_->updateRefs(relocate, frame->staticDataLayout());
                }
                if (frame->dynamicAreaType_) {
                    frame->updateRefs(relocate, nullptr);
                }
            }
        }
    }
}

} // namespace camel::core::context
