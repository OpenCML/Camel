// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The size of a value, by its kind (design section 1.5): the sweep, the profiler and everything
 * else asks here, and the allocator's own header is no longer what they consult. That header
 * still records the size today -- it is what the walk steps by -- so a debug build compares the
 * two answers at every read taken from a space that holds values.
 */

#include "camel/core/mm/value_size.h"

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/complex.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace camel::core::mm {

namespace {

std::atomic<uint32_t> g_kindSize[kValueKindCount];

} // namespace

void stateKindSize(rtdata::ValueKind kind, uint32_t size) noexcept {
    const size_t index = static_cast<size_t>(kind);
    if (index >= kValueKindCount || size == 0) {
        return;
    }
    uint32_t stated = g_kindSize[index].load(std::memory_order_relaxed);
    if (stated == 0) {
        g_kindSize[index].store(size, std::memory_order_relaxed);
    }
}

uint32_t sizeForFree(rtdata::ValueKind kind, const rtdata::Object *object) {
    (void)kind;
    if (object == nullptr || object->allocatedBytes() == 0) {
        std::fprintf(
            stderr,
            "[camel] a value of kind %d states no allocated size: the release would ask for zero\n",
            static_cast<int>(kind));
        std::abort();
    }
    return object->allocatedBytes();
}

uint32_t sizeForKind(rtdata::ValueKind kind) {
    const size_t index = static_cast<size_t>(kind);
    if (index >= kValueKindCount || index == 0) {
        std::fprintf(
            stderr,
            "[camel] no size for a value of kind %zu: a value was made without naming its kind\n",
            index);
        std::abort();
    }
    const uint32_t size = g_kindSize[index].load(std::memory_order_relaxed);
    if (size == 0) {
        std::fprintf(
            stderr,
            "[camel] no size for a value of kind %zu: the class that makes it never stated one\n",
            index);
        std::abort();
    }
    return size;
}

void requireKernelKindsSized() {
    // The kernel states the kinds it defines here, once, before anything sweeps. A kind a module
    // defines is stated by the class that makes it, when it makes the first value of that kind, so
    // this checks the kinds that can exist with no module loaded: one listed here and missing is a
    // defect in this file, and the sweep would otherwise read a size of zero from it.
    static const bool stated = [] {
        stateKindSize(rtdata::ValueKind::String, static_cast<uint32_t>(sizeof(String)));
        stateKindSize(rtdata::ValueKind::Bytes, static_cast<uint32_t>(sizeof(rtdata::BytesObject)));
        stateKindSize(rtdata::ValueKind::ArrayData, static_cast<uint32_t>(sizeof(Array)));
        stateKindSize(rtdata::ValueKind::ArraySlots, static_cast<uint32_t>(sizeof(Array)));
        stateKindSize(rtdata::ValueKind::SlotStore, static_cast<uint32_t>(sizeof(FixedArray)));
        stateKindSize(rtdata::ValueKind::Tuple, static_cast<uint32_t>(sizeof(Tuple)));
        stateKindSize(rtdata::ValueKind::Struct, static_cast<uint32_t>(sizeof(Struct)));
        stateKindSize(rtdata::ValueKind::Enum, static_cast<uint32_t>(sizeof(rtdata::Variant)));
        stateKindSize(rtdata::ValueKind::Function, static_cast<uint32_t>(sizeof(Function)));
        stateKindSize(rtdata::ValueKind::Table, static_cast<uint32_t>(sizeof(rtdata::Table)));
        stateKindSize(rtdata::ValueKind::Complex, static_cast<uint32_t>(sizeof(rtdata::Complex)));
        stateKindSize(
            rtdata::ValueKind::Foreign,
            static_cast<uint32_t>(sizeof(rtdata::ForeignResourceObject)));
        stateKindSize(rtdata::ValueKind::Stream, static_cast<uint32_t>(sizeof(Stream)));
        return true;
    }();
    (void)stated;
    for (size_t index = 1; index <= static_cast<size_t>(rtdata::ValueKind::Stream); ++index) {
        if (index == static_cast<size_t>(rtdata::ValueKind::Ref)) {
            // No class takes `Ref`: the box that answers that kind is not in the tree, so no value
            // of it can be walked and there is nothing here for the check to require.
            continue;
        }
        if (g_kindSize[index].load(std::memory_order_relaxed) == 0) {
            std::fprintf(
                stderr,
                "[camel] value kind %zu has no size: the sweep would read zero for it\n",
                index);
            std::abort();
        }
    }
}

} // namespace camel::core::mm

namespace camel::core::rtdata {

void noteKindSize(ValueKind kind, uint32_t size) noexcept {
    camel::core::mm::stateKindSize(kind, size);
}

} // namespace camel::core::rtdata
