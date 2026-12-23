// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/slot.h"
#include "camel/utils/assert.h"
#include "camel/utils/debug.h"

#include <functional>
#include <new>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <utility> // for std::forward
#include <vector>

namespace camel::core::rtdata {
class Object;
}

namespace camel::core::mm {

class Block;

/// The Debug fill of a frame slot that was never given a value, written where a checked build
/// reserves room for one.
static constexpr slot_t kDebugUninitializedSlot = 0xDEADBEEFDEADBEEFULL;

constexpr size_t KB = 1024;
constexpr size_t MB = 1024 * KB;
constexpr size_t GB = 1024 * MB;

/// One value handed back: its payload pointer, and the payload size the code releasing it states.
/// The block size is `totalFor(payloadSize)`; the size travels with the pointer so that no release
/// path has to read it out of the object it is releasing.
struct FreeRequest {
    void *payload      = nullptr;
    size_t payloadSize = 0;
};

class IAllocator {
  public:
    virtual ~IAllocator() = default;

    // Allocate memory with optional alignment.
    virtual void *alloc(size_t size, size_t align = alignof(slot_t)) = 0;

    // Free a single object (may be a no-op in a GC nursery). The releasing code states the size of
    // the payload it is handing back; the allocator does not read it out of the object.
    virtual void free(void *payload, size_t payloadSize) = 0;

    // Free a block whose length only this space knows: it recorded the length when it handed the
    // block out, and the releasing code has nothing to state (a raw block holds no value whose
    // kind would give one). A space that records nothing for a pointer does not answer this, and
    // a space that records it refuses the pointer it never handed out rather than guessing a
    // length -- a guess here is memory handed back with the wrong extent. Returns the length of
    // the block it gave back, which a space that counts its blocks subtracts from what it holds.
    virtual size_t freeRecorded(void *payload) {
        (void)payload;
        throw std::runtime_error("freeRecorded() not implemented for this allocator");
    }

    // Bulk clear (suitable for semispaces / bump-pointer allocators).
    virtual void reset() {
        throw std::runtime_error("reset() not implemented for this allocator");
    };

    // Query remaining available space.
    virtual size_t available() const {
        throw std::runtime_error("available() not implemented for this allocator");
        return 0;
    };

    // Check whether the pointer belongs to this allocator's managed region.
    virtual bool contains(void *ptr) const {
        throw std::runtime_error("contains() not implemented for this allocator");
        return false;
    };

    // Iterate the blocks this space has handed out, as the space records them (read-only; do not
    // free directly in the callback): the payload address and the length of the block it sits in.
    // The length is the space's own record -- there is no size written in front of a payload any
    // more -- so a visitor never invents one from the bytes at the address. A space whose payloads
    // are values offers `iterateObjects` instead: it hands the object itself, and the block's
    // length comes from the value's kind.
    virtual void
    iterateAllocated(const std::function<void(void *payload, size_t blockBytes)> &visitor) const {
        (void)visitor;
        throw std::runtime_error("iterateAllocated() not implemented for this allocator");
    };

    // Iterate the objects this space holds, when its payloads are values (read-only; do not free
    // directly in the callback). The space hands the object itself, so a visitor never turns a
    // block address into an object: the conversion happens in the one place that knows a space
    // holds values. A space that holds raw memory -- a data block, a compile-time block, a type --
    // has no kind to ask and no object to hand over, and does not answer this.
    virtual void
    iterateObjects(const std::function<void(camel::core::rtdata::Object *)> &visitor) const {
        throw std::runtime_error("iterateObjects() not implemented for this allocator");
    };

    // Whether this allocator is a value region: it owns the values it hands out and frees them
    // together, so a value factory records the object in it instead of counting it.
    virtual bool isRegionAllocator() const noexcept { return false; }

    // Whether this allocator is static value storage: the storage owns the values it hands out
    // without a count, either an arena for its whole life or a program's static area, whose graph
    // traces them and whose collector reclaims them. Static values are not region objects: a
    // counted container may hold one, and the storage frees it when it goes or finds it
    // unreachable.
    virtual bool isStaticValueStorage() const noexcept { return false; }

    // Tells a region about an object it holds, after the object is constructed. A region keeps the
    // list so that a reset or a destruction can release the children and external resources of
    // its objects before it frees their memory. Other allocators ignore it.
    virtual void noteRegionObject(camel::core::rtdata::Object *object, size_t bytes) {
        (void)object;
        (void)bytes;
    }

    // Tells the allocator that the object at `payload`, which it has just handed out, has a
    // finalizer (rtdata::Object::finalize) that must run when the object dies or when the process
    // ends while it is still live. A collector that keeps such a list needs to know; the others do
    // not. `forgetFinalizable` takes a value off the list again when a release or a sweep has
    // already finalized it.
    virtual void noteFinalizable(void *payload) { (void)payload; }
    virtual void forgetFinalizable(void *payload) { (void)payload; }

    // Tells the allocator that `owner` now holds `block`: the array layer calls this when an
    // array takes a block over (a view of an inline array, a growth, an in-place operation).
    // A collector that paces the block bytes held by elder values counts the block here, so an
    // array that is already in the elder space when it gets a block counts like any other.
    // Other allocators ignore it.
    virtual void noteBlockHeld(camel::core::rtdata::Object *owner, Block *block) {
        (void)owner;
        (void)block;
    }

    // Bulk-free the given objects. Each carries the payload size its releasing code states, so a
    // collector that reclaims a whole generation in one pass states the same fact a single release
    // does, rather than leaving one path that reads the size out of the object.
    virtual void freeBulk(const std::vector<FreeRequest> &requests) {
        for (const FreeRequest &request : requests) {
            free(request.payload, request.payloadSize);
        }
    };
};

inline constexpr size_t alignUp(size_t n, size_t align) { return (n + align - 1) & ~(align - 1); }

/// The one formula for a block's length: the payload rounded up to the slot alignment, and never
/// shorter than one slot. The allocation paths (the bump pointer, the free list, the large-object
/// space, the growing spaces) call this, and a second copy of the arithmetic is the defect this
/// function exists to prevent: two copies of a rounding rule drift silently, and every caller
/// that reads a length back has to agree with the one that wrote it. Nothing stands in front of
/// the payload, so this is the payload itself and no header term appears in it.
inline constexpr size_t totalFor(size_t payloadSize) {
    return alignUp(payloadSize == 0 ? 1 : payloadSize, alignof(slot_t));
}

// Self-proof, so a copy of the arithmetic elsewhere fails to build rather than drifting, and so a
// header coming back the front of a payload fails too:
//   - a block is at least one slot even for an empty payload: a zero-length block would share its
//     address with the next one, and a walk or a free list stepping by the block length would
//     never advance;
//   - a payload that fills whole slots pays exactly those slots, so no term for a header can be
//     hiding in the formula;
//   - one byte past a slot boundary pays one whole extra slot, so the rounding goes up and never
//     truncates.
static_assert(totalFor(0) == sizeof(slot_t), "an empty payload still takes one slot");
static_assert(
    totalFor(sizeof(slot_t)) == sizeof(slot_t),
    "a payload of whole slots pays exactly those slots");
static_assert(
    totalFor(sizeof(slot_t) + 1) == 2 * sizeof(slot_t), "one byte more pays one whole slot");

template <typename T> inline std::string formatAddress(T *ptr, bool half = false) {
    std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(ptr);

    std::stringstream ss;
    ss << std::hex << std::uppercase << addr;
    std::string hexStr = ss.str();

    if (half) {
        if (hexStr.length() < 8) {
            hexStr = std::string(8 - hexStr.length(), '0') + hexStr;
        } else {
            hexStr = hexStr.substr(hexStr.length() - 8);
        }
    } else {
        if (hexStr.length() < 16) {
            hexStr = std::string(16 - hexStr.length(), '0') + hexStr;
        }
    }

    std::string formatted;
    for (size_t i = 0; i < hexStr.length(); ++i) {
        formatted += hexStr[i];
        if ((i + 1) % 4 == 0 && i + 1 != hexStr.length())
            formatted += '\'';
    }

    return "0x" + formatted;
}

} // namespace camel::core::mm
