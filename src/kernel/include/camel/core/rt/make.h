// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/base.h"

#include <cstdint>
#include <cstdio>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace camel::rt {

namespace detail {

// Allocation readings. The counters are kept by the value heap and by value regions, and the
// runtime writes one line at exit when a program is compiled with CAMEL_RT_ALLOCATIONS. A
// program without the macro keeps no output; the counters are the same arithmetic either way.
void noteCountedValueAllocation(size_t bytes) noexcept;
void noteCountedValueRelease() noexcept;
void noteRegionBlockAllocation(size_t bytes) noexcept;
void noteRegionObjectAllocation(size_t bytes) noexcept;
void noteRegionObjectsReleased(size_t objects, size_t bytes) noexcept;
void printAllocationReadings(std::FILE *out) noexcept;

} // namespace detail

/// The storage source a value factory gives the values it makes with `allocator`: a value region
/// owns them and marks them, static storage owns them without a count, and any other allocator is
/// the counted value heap. One answer for every factory keeps the three sources from disagreeing.
inline camel::core::rtdata::MemorySource
memorySourceOf(const camel::core::mm::IAllocator &allocator) noexcept {
    if (allocator.isRegionAllocator()) {
        return camel::core::rtdata::MemorySource::Region;
    }
    if (allocator.isStaticValueStorage()) {
        return camel::core::rtdata::MemorySource::Static;
    }
    return camel::core::rtdata::MemorySource::Counted;
}

/// The allocation target a later value-region entry can name. Only the value heap exists now, so
/// a non-null target is refused rather than silently allocated there.
struct AllocationTarget;

/// One place in the source that makes a value. The identifier is what a value records in a debug
/// build; the report mode names the site by this record, and groups the sites by directory.
struct AllocationSite {
    uint32_t id = 0;
    std::string_view file;
    std::string_view function;
    std::string_view directory;
    uint32_t line = 0;
};

/// Registers a call site and returns its stable identifier. The same file, function and line
/// always get the same identifier. Zero is reserved for "no site recorded".
uint32_t registerAllocationSite(const std::source_location &site) noexcept;
AllocationSite allocationSite(uint32_t id) noexcept;
std::string_view allocationSiteFile(uint32_t id) noexcept;
std::string_view allocationSiteDirectory(uint32_t id) noexcept;
uint32_t allocationSiteLine(uint32_t id) noexcept;

/// The identifier of the thread reading this. It is assigned once per thread and never reused.
uint32_t currentThreadId() noexcept;

/// Records the site and the calling thread on a value in a debug build. The shipping build has no
/// fields for them and the call is compiled out at the factory below.
void recordAllocation(
    camel::core::rtdata::Object *object, const std::source_location &site) noexcept;

namespace detail {

/// The value heap the sized entry allocates from. This is the one allocator-free way a value
/// factory in the core layer reaches the heap without the module entry's layer direction.
camel::core::mm::IAllocator &valueAllocator();

} // namespace detail

/// Allocates one value of `size` bytes from `allocator` with `align`, constructs it with
/// `init(memory)`, and records `site` in a debug build. A value factory passes the allocator it
/// was given, so a caller that supplies a non-default allocator keeps every allocation and
/// registration on that allocator, exactly as the factory's unsized form did. `makeSizedAt`
/// without an allocator (below) is the value-heap form for module and fixed-size code.
///
/// `init` returns the constructed value or throws. A throw from `init` releases the raw
/// allocation before propagating, so a failed construction leaves no unfinalized value. A call
/// with a default (empty) source location records no site; explicit factories pass their
/// caller's site and the site comes from that caller, never from the factory's own definition
/// line.
///
/// `target` is reserved for a later allocation-target entry. `nullptr` is the allocator's heap;
/// any other target is refused in this version.
template <typename T, typename Init>
T *makeSizedAt(
    const std::source_location &site, size_t size, size_t align, Init &&init,
    camel::core::mm::IAllocator &allocator, AllocationTarget *target = nullptr) {
    static_assert(
        std::is_base_of_v<camel::core::rtdata::Object, T>,
        "rt::makeSizedAt allocates a runtime value, which derives from rtdata::Object");
    if (target != nullptr) {
        throw std::invalid_argument(
            "Allocation targets are not available yet: this entry allocates on the value heap");
    }
    if (size < sizeof(T)) {
        throw std::invalid_argument(
            "A value allocation cannot be smaller than the value's own fields");
    }
    const camel::core::rtdata::MemorySource source = memorySourceOf(allocator);
    const bool region = source == camel::core::rtdata::MemorySource::Region;
    void *memory = allocator.alloc(size, align);
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    T *value = nullptr;
    try {
        if constexpr (std::is_invocable_v<Init &, void *, camel::core::rtdata::MemorySource>) {
            value = std::forward<Init>(init)(memory, source);
        } else {
            value = std::forward<Init>(init)(memory);
        }
    } catch (...) {
        allocator.free(memory, size);
        throw;
    }
    if (value == nullptr) {
        allocator.free(memory, size);
        throw std::bad_alloc();
    }
#ifndef NDEBUG
    if (site.line() != 0) {
        recordAllocation(value, site);
    }
#else
    (void)site;
#endif
    if (region) {
        value->markRegionObject();
        allocator.noteRegionObject(value, size);
    } else if (!value->countIsZero()) {
        value->markCountedAllocation();
        detail::noteCountedValueAllocation(size);
    }
    return value;
}

/// The value-heap form: allocate `size` bytes from the value heap, construct, and record `site`.
/// The factory passes the size its storage shape requires (not sizeof(T)); `init` returns the
/// constructed value or throws. A module that has no allocator in hand uses this form, and a
/// factory with one passes it to the overload above.
template <typename T, typename Init>
T *makeSizedAt(
    const std::source_location &site, size_t size, size_t align, Init &&init,
    AllocationTarget *target = nullptr) {
    if (target != nullptr) {
        throw std::invalid_argument(
            "Allocation targets are not available yet: this entry allocates on the value heap");
    }
    return makeSizedAt<T>(site, size, align, std::forward<Init>(init), detail::valueAllocator());
}

} // namespace camel::rt
