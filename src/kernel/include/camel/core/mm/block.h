// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The data block: the core memory layer's general mechanism for pure data (design principles
 * 3.5; design: docs/design/values/memory.cn.md 2).
 *
 * A block is a leaf: it holds bytes that the type system has proved contain no reference to a
 * Camel object, so blocks cannot form cycles and can be handed to DLPack, Python or a native
 * kernel without a copy. "No reference" is the pure-data predicate of the type system
 * (type/pure.h): numbers, booleans, complex numbers, and structs and tuples made only of them.
 * Arrays of pure data are one user; Bytes is another. Long strings, table columns, memory-mapped
 * files and device memory use the same mechanism when their tasks land.
 *
 * Block data does not move and does not live in the collected heap. It is allocated from the
 * block space (mm::blockSpace(), size classes of 64 bytes over 64-KiB pages) and released when the
 * last user value that references it goes away; the block is the allocation, so its data is
 * 64-byte aligned without a rounded-off header in front of it. A block that wraps memory owned by
 * someone else (a
 * DLPack producer, a Python bytes object, a mapped file) runs the owner's release callback
 * instead; the owner and release callback are the extension point for those users.
 *
 * The atomic count is used by parallel execution too (std::prl workers). A block becomes
 * finalizable only through a value in the collected heap; the value's finalizer queues the
 * release, and the allocator runs the queue after the collection has unlocked (see
 * mm/deferred.h).
 *
 * The live byte count takes part in the collector's pacing: a program that keeps making large
 * values that turn into garbage would otherwise never fill the small collected heap, and the
 * blocks would never be released. See mm::blockBytesLive() and gen.cpp.
 */

#pragma once

#include "camel/core/array/dlpack_device.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace camel::core::mm {

/// The largest amount of pure data whose bytes stay inline in its collecting-heap owner (an
/// array's elements, a Bytes value). A block is allocated when the data is larger, or when a
/// stable address is needed (a view, an export). Kept in one place: the representations and the
/// baseline both read it.
inline constexpr size_t kInlineBlockBytes = 256;

/// Alignment of block data handed to kernels. The block space hands out blocks whose classes are
/// multiples of 64 bytes on 64-KiB pages, so a Camel-owned block's data is the block itself.
inline constexpr size_t kBlockAlignment = 64;

enum class BlockOwner : uint8_t { Camel, External };

/// How external memory is released (DLPack's deleter, a Python bytes reference, a mapped file,
/// ...).
struct BlockRelease {
    void (*release)(void *context) noexcept = nullptr;
    void *context                           = nullptr;
};

class Block final {
  public:
    Block(const Block &)            = delete;
    Block &operator=(const Block &) = delete;

    /// A Camel-owned block with room for `bytes` bytes of data (uninitialized). Zero bytes
    /// still returns a block, so that an empty value can be a view.
    static Block *create(size_t bytes);

    /// A block over memory someone else owns. `bytes` is the usable length, which is also
    /// counted as live bytes. The release callback runs when the last reference is dropped.
    /// Host memory uses kDLCPU. Other allocations name their DLPack device and ordinal.
    static Block *adoptExternal(
        void *data, size_t bytes, BlockRelease release = {},
        array::DLDevice device = {array::kDLCPU, 0});

    /// Adds a reference (atomic: parallel execution may share a block).
    void retain() noexcept;

    /// Drops a reference; frees the block (and its data, or runs the external release) when
    /// it was the last one. Safe on any thread.
    void release() noexcept;

    /// Releases the block from a GC finalizer, through the deferred queue: the finalizer runs
    /// with the allocator locked, and freeing a block takes the block space's lock.
    void releaseFromFinalizer() noexcept;

    std::byte *data() noexcept { return data_; }
    const std::byte *data() const noexcept { return data_; }
    /// Logical length in bytes.
    size_t bytes() const noexcept { return bytes_; }
    /// Allocated room in bytes (equal to bytes() for an adopted block).
    size_t capacity() const noexcept { return capacity_; }
    /// What this block's own storage was allocated with: its room, and at least one byte so
    /// data() stays a valid pointer. The release states this as the block space's payload size;
    /// the block is the allocation, so no room is added for alignment.
    size_t blockBytes() const noexcept { return capacity_ == 0 ? 1 : capacity_; }
    /// `refCount_` carries the three states of the object header (design: value representation,
    /// section 1.2): `> 0` this thread's holders, `< 0` shared with `|refCount_|` holders and every
    /// change atomic, `0` freed. A block is made with one holder, so a block is never "not counted"
    /// while it lives; only the sign says how the changes travel.
    bool unique() const noexcept {
        // A block that travelled to another task is never alone, whatever the count says: the
        // hand-out copies the slot and does not retain, so the count cannot show the other holder.
        if (sharedAcrossTasks()) {
            return false;
        }
        const int32_t count = refCount_.load(std::memory_order_acquire);
        return (count < 0 ? -count : count) == 1;
    }
    bool camelOwned() const noexcept { return owner_ == BlockOwner::Camel; }
    size_t refCount() const noexcept {
        const int32_t count = refCount_.load(std::memory_order_acquire);
        return static_cast<size_t>(count < 0 ? -count : count);
    }

    /// A view over this block says so, so that the block can tell the two kinds of sharing apart:
    /// another value that may write (an array with a name of its own) against a value that only
    /// reads. A view reads the bytes that were there when it was made -- a view of an array is
    /// always within the array's range, and an array only ever appends past its own end -- so a
    /// write that adds to the end of the array is invisible to every view of it.
    void retainView() noexcept { viewCount_.fetch_add(1, std::memory_order_acq_rel); }
    void releaseView() noexcept { viewCount_.fetch_sub(1, std::memory_order_acq_rel); }
    size_t viewCount() const noexcept { return viewCount_.load(std::memory_order_acquire); }

    /// True when the only references to this block are the array that grows it and the views of
    /// it: every other holder reads, and reads only bytes an append does not write. That is the
    /// question an append asks -- not `unique`, because a view of a growing array is exactly what
    /// a collected sequence keeps.
    bool appendOnlyShared() const noexcept {
        if (sharedAcrossTasks()) {
            return false;
        }
        const size_t refs = refCount();
        return refs > 0 && refs == viewCount() + 1;
    }

    /// The block travelled to another task. prl hands a value over by copying the slot it sits in,
    /// and a copy does not retain: the block under the value would still say one holder while two
    /// tasks hold it, and both would read `unique` (or `appendOnlyShared`) as yes and write in
    /// place over the other's data. The mark is one store at the hand-out and is never cleared --
    /// a block that went to another task is not this thread's private storage again.
    ///
    /// The count moves to its shared state with the mark: a positive count is one thread's holders
    /// and is added to and dropped by a read and a separate store, which two tasks doing at once
    /// lose one of; the shared state's drop is one read-modify-write, so both holders' drops count.
    /// The shared state is written by the mark alone, before any other task holds the block, so the
    /// read and store here cannot race with a holder.
    void markSharedAcrossTasks() noexcept {
        sharedAcrossTasks_.store(true, std::memory_order_release);
        const int32_t now = refCount_.load(std::memory_order_acquire);
        if (now > 0) {
            refCount_.store(-now, std::memory_order_release);
        }
    }
    bool sharedAcrossTasks() const noexcept {
        return sharedAcrossTasks_.load(std::memory_order_acquire);
    }
    /// Device the data lives on. A view shares the block and its device identity.
    array::DLDevice device() const noexcept { return device_; }

    /// Grows the logical length to `newBytes` (at least the current one). Only a Camel-owned
    /// block can grow, and only when no other value can write what it holds: alone, or shared
    /// with the views of the array that grows it (`appendOnlyShared`). A block another array
    /// holds must be replaced, because that other value sees the old length. Contents are
    /// preserved. The data may move; callers re-read data(), and a view re-resolves its pointer
    /// on every read for the same reason.
    void grow(size_t newBytes);

    /// Claims this block's bytes for the collector's promoted-block budget and returns the
    /// bytes not claimed before (zero when the block was already counted). The collector calls
    /// it when a value holding the block is promoted, and when an elder value takes the block
    /// over (mm/alloc/allocator.h, noteBlockHeld); a block reached through several views is
    /// therefore counted once, by identity, not once per view. Called under the allocator's
    /// lock.
    size_t claimPacingBytes() noexcept;

    /// Marks the block as counted by the live-base measurement identified by `generation` and
    /// returns true the first time. A sweep therefore sums each block once even when several
    /// surviving views hold it. Called under the allocator's lock.
    bool claimSweepGeneration(uint64_t generation) noexcept;

    /// Sets the logical length without changing the allocation (used by append after grow).
    void setBytes(size_t bytes) noexcept;

  private:
    Block(BlockOwner owner, std::byte *data, size_t capacity, size_t bytes, BlockRelease ext);
    ~Block() = default;

    void releaseNow() noexcept;
    static void releaseFromFinalizerThunk(void *context) noexcept;

    std::atomic<int32_t> refCount_{1};
    /// Set when a hand-out carried this block to another task (`markSharedAcrossTasks`): the count
    /// above cannot show a holder a slot copy did not add. One byte in the padding the two atomics
    /// already leave, so the object header stays the size it was.
    std::atomic<bool> sharedAcrossTasks_{false};
    /// References that are views (array.h, `Array::view`): they read the bytes and never write
    /// them, so a block shared only with them can still grow (`appendOnlyShared`).
    std::atomic<size_t> viewCount_{0};
    BlockOwner owner_ = BlockOwner::Camel;
    std::byte *data_  = nullptr;
    /// For a Camel-owned block, the block as returned by the space: the data is the block, so
    /// this is data_; null for an adopted block.
    void *block_ = nullptr;
    size_t capacity_ = 0;
    size_t bytes_    = 0;
    /// Bytes already added to the promoted-block budget, and the sweep that last counted the
    /// block in the elder live base. Identity is the Block object itself (blocks never move and
    /// are not reused), so a block shared by views is counted once.
    size_t pacedBytes_             = 0;
    uint64_t sweepGeneration_      = 0;
    BlockRelease external_{};
    array::DLDevice device_{array::kDLCPU, 0};
};

/// Bytes of live block data (the memory pressure blocks put on the process).
size_t blockBytesLive() noexcept;
/// The high-water mark of blockBytesLive().
size_t blockBytesPeak() noexcept;
uint64_t blockLiveCount() noexcept;
/// Number of blocks ever created (a block made and released is one creation). The allocation
/// counter tests read this to prove that an operation copies or does not.
uint64_t blockCreations() noexcept;
/// Number of blocks whose last reference has been dropped (a block that is released is one
/// free). `blockCreations() - blockFrees() == blockLiveCount()`, except after the test hook
/// `resetBlockStatsForTests` (which zeroes the creation count, not the live one).
uint64_t blockFrees() noexcept;
void resetBlockStatsForTests() noexcept;

/// One size class of the blocks that were alive when the high-water mark was reached.
///
/// A class is a half-open range, not a size: classes are 256 KB wide, the last one is "and larger"
/// (`sizeHiBytes == 0`). The first class starts at zero, so its lower bound is 0 while the blocks
/// in it hold real bytes -- which is why the bounds are reported and the per-block figure is the
/// class's mean (`bytes / blocks`), not a bound that can be zero.
struct BlockTraceEntry {
    size_t sizeLoBytes; ///< the class's lowest block size (0 for the first class)
    size_t sizeHiBytes; ///< one past the class's highest block size; 0 means "and larger"
    uint64_t blocks;    ///< how many of that class were alive at the high-water mark
    uint64_t bytes;     ///< what those blocks held together
};

/// The size classes that held the block space's high-water mark, largest first. Only meaningful
/// while the trace is on (`std::profile block_trace=true`; mm.h, enableBlockTrace), which is what
/// counts them; returns how many entries were written, at most `capacity`.
size_t blockTraceAtPeak(BlockTraceEntry *out, size_t capacity) noexcept;

/// How many blocks of every size were alive when the high-water mark was reached (the sum over
/// the classes `blockTraceAtPeak` reports). With the trace on (`std::profile block_trace=true`),
/// else 0.
uint64_t blockTraceLiveAtPeak() noexcept;

} // namespace camel::core::mm
