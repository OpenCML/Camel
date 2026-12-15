// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/slot.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#ifndef NDEBUG
#include <array>
#endif

namespace camel::core::mm {

using slot_t                                    = ::slot_t;
static constexpr slot_t kDebugUninitializedSlot = 0xDEADBEEFDEADBEEFULL;

/// The header the allocator installs before a payload: the block's total size, and nothing else. A
/// Debug build writes an eight-byte marker in front of it, so that a header read back can be told
/// from bytes the allocator never wrote.
struct ObjectHeader {
#ifndef NDEBUG
    std::array<char, 8> leadingBytes_{'=', 'H', 'E', 'A', 'D', 'E', 'R', '='};
#endif
    union {
        size_t raw_;
        struct {
            size_t total_ : 48 = 0; // The block's total size: this header and the payload after it.
            size_t reserved_ : 16 = 0; // Reserved bits
        };
    };

    ObjectHeader() : raw_(0) {}
    ObjectHeader(size_t size) : raw_(0) { total_ = size & 0x0000FFFFFFFFFFFFULL; }

    ObjectHeader &operator=(const ObjectHeader &other) {
        raw_ = other.raw_;
        return *this;
    }

    size_t size() const { return total_; }

    size_t objSize() const { return static_cast<size_t>(total_ - sizeof(ObjectHeader)); }

    /// Whether the block at this address states a size at least as large as the header itself: a
    /// block whose word was never installed or was overwritten states a smaller one.
    bool isValid() const { return total_ >= sizeof(ObjectHeader); }
};

// Static assertions to ensure the expected size.
#ifndef NDEBUG
static_assert(sizeof(ObjectHeader) == 16, "ObjectHeader must be 16 bytes");
#else
static_assert(sizeof(ObjectHeader) == 8, "ObjectHeader must be 8 bytes");
#endif

inline void installHeader(std::byte *addr, size_t total_alloc_size) {
    auto *header = reinterpret_cast<ObjectHeader *>(addr);
    new (header) ObjectHeader(total_alloc_size);
}

template <typename T = void> inline T *payloadOf(ObjectHeader *header) {
    return reinterpret_cast<T *>(reinterpret_cast<std::byte *>(header) + sizeof(ObjectHeader));
}

template <typename T = void> inline ObjectHeader *headerOf(T *payload) {
    return reinterpret_cast<ObjectHeader *>(
        reinterpret_cast<std::byte *>(payload) - sizeof(ObjectHeader));
}

} // namespace camel::core::mm
