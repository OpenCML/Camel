// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/slot.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <sstream>

#ifndef NDEBUG
#include <array>
#endif

namespace camel::core::mm {

using slot_t                                    = ::slot_t;
static constexpr slot_t kDebugUninitializedSlot = 0xDEADBEEFDEADBEEFULL;

struct ObjectHeader {
#ifndef NDEBUG
    std::array<char, 8> leadingBytes_{'=', 'H', 'E', 'A', 'D', 'E', 'R', '='};
#endif
    union {
        size_t raw_;
        struct {
            size_t total_ : 48 = 0; // Normal mode stores total size (header + payload); GC mode stores
                                // the forwarded address.
            size_t age_ : 4 = 0;    // Age (0-15)
            size_t marked_ : 1 = 0; // GC mark flag
            size_t state_ : 1 = 0;  // 0=Normal, 1=Forwarded
            size_t region_ : 4 = 0; // Region ID
            size_t reserved_ : 6 = 0; // Reserved bits
        };
    };

    ObjectHeader() : raw_(0) {}
    ObjectHeader(size_t size, size_t age = 0, size_t region = 0) : raw_(0) {
        total_  = size & 0x0000FFFFFFFFFFFFULL;
        age_    = age;
        region_ = region;
    }

    ObjectHeader &operator=(const ObjectHeader &other) {
        raw_ = other.raw_;
        return *this;
    }

    size_t size() const {
        GUARD(state_ == 0, "Cannot get size from forwarded object");
        return total_;
    }
    size_t age() const { return age_; }
    bool marked() const { return marked_ == 1; }
    bool forwarded() const { return state_ == 1; }
    size_t region() const { return region_; }

    size_t objSize() const {
        GUARD(state_ == 0, "Cannot get object size from forwarded object");
        return static_cast<size_t>(total_ - sizeof(ObjectHeader));
    }

    void mark() { marked_ = 1; }
    void unmark() { marked_ = 0; }

    void forward(void *addr) {
        GUARD(addr != nullptr, "Cannot forward to null");

        size_t addrValue = reinterpret_cast<size_t>(addr);

        // Ensure the address is a canonical 48-bit x86-64 address.
        GUARD(
            (addrValue & 0xFFFF000000000000ULL) == 0 ||
                (addrValue & 0xFFFF000000000000ULL) == 0xFFFF000000000000ULL,
            "Address must be canonical 48-bit");

        total_ = addrValue & 0x0000FFFFFFFFFFFFULL;
        state_ = 1;
    }

    void setRegion(size_t rid) {
        GUARD(rid <= 15, "Region ID out of range");
        region_ = rid & 0x0F;
    }

    bool isValid() const {
        if (state_ > 1)
            return false;
        if (state_ == 1 && total_ == 0)
            return false;
        if (state_ == 0 && total_ < sizeof(ObjectHeader))
            return false;
        if (region_ > 15)
            return false;
        return true;
    }

    std::string toString() const {
        std::ostringstream oss;
        oss << "ObjectHeader{"
            << "state=" << (state_ ? "Forwarded" : "Normal") << ", payload=0x" << std::hex << total_
            << std::dec << ", age=" << static_cast<int>(age_)
            << ", marked=" << static_cast<int>(marked_) << ", region=" << static_cast<int>(region_)
            << "}";
        return oss.str();
    }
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
