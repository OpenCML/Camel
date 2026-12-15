// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/utils/assert.h"
#include "camel/utils/debug.h"
#include "header.h"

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
    // free directly in the callback). A space whose payloads are values offers `iterateObjects`
    // instead: a block is an address and a length, which is all a space that holds raw memory can
    // say, and a caller that needs the object at the payload must get it from the entry that
    // promises one.
    virtual void iterateAllocated(const std::function<void(ObjectHeader *)> &visitor) const {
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

    // Tells the allocator that the object at `payload`, which it has just handed out, has a
    // finalizer (rtdata::Object::finalize) that must run when the object dies. A collector
    // that reclaims dead objects without visiting them needs to know; the others do not.
    virtual void noteFinalizable(void *payload) { (void)payload; }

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

/// The one formula for a block's total size: the value's header plus its payload, rounded up to the
/// slot alignment the allocators hand out at. The allocation paths (the bump pointer, the free
/// list, the large-object space, the growing spaces) call this, and a second copy of the arithmetic
/// is the defect this function exists to prevent: two copies of a rounding rule drift silently, and
/// every caller that reads a size back has to agree with the one that wrote it.
inline constexpr size_t totalFor(size_t payloadSize) {
    return alignUp(sizeof(ObjectHeader) + payloadSize, alignof(slot_t));
}

// Self-proof, so a copy of the arithmetic elsewhere fails to build rather than drifting:
//   - a zero payload costs exactly one header, which is what makes an empty value's block no larger
//     than its header;
//   - one byte more costs one whole extra slot, so the rounding goes up and never truncates;
//   - a header already fills whole slots (the header is 8 bytes, or 16 with the Debug sentinel), so
//     the first two hold in both configurations and no payload size can land inside a header.
static_assert(totalFor(0) == sizeof(ObjectHeader), "a zero payload is exactly one header");
static_assert(
    totalFor(1) == sizeof(ObjectHeader) + alignof(slot_t), "one byte more pays one whole slot");
static_assert(sizeof(ObjectHeader) % alignof(slot_t) == 0, "a header already fills whole slots");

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
