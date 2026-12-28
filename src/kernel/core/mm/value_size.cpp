// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The size of a value, by its kind (docs/internals/values-memory.cn.md 4): the sweep, the profiler
 * and everything else asks here, and no value records its own size. The kind names the class, and
 * the class's `sizeof` is the fixed part of the answer; the rest is what that value's payload is
 * made of, read from the value's own fields (a string's length, an array's rank and the bytes it
 * was born with, a table's slot count). The allocator's own header still records the total today,
 * so a debug build compares the two answers at every read taken from a space that holds values, and
 * the release paths compare them in every build (mm/alloc/free_list.h).
 */

#include "camel/core/mm/value_size.h"

#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/complex.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/ref.h"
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
    if (object == nullptr) {
        std::fprintf(
            stderr,
            "[camel] a value of kind %d was released with no object at the payload: the size it "
            "was allocated with cannot be derived\n",
            static_cast<int>(kind));
        std::abort();
    }
    // Each class states the bytes it was allocated with, and this asks the class: the same answer
    // the allocation site asked for, so no formula is written twice. What the allocation site
    // reserves is the slot-aligned block the allocator hands out (`totalFor`), and that is the
    // length a release states and the sweep measures; a variable kind's own bytes may end in the
    // tail of the last slot (an inline array of bytes is the ordinary case), so the one rounding
    // rule is applied here, where the answer leaves the value layer.
    size_t payloadBytes = 0;
    switch (kind) {
    case rtdata::ValueKind::String:
        payloadBytes = static_cast<const String *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::Bytes:
        payloadBytes = static_cast<const rtdata::BytesObject *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::ArrayData:
    case rtdata::ValueKind::ArraySlots:
        payloadBytes = static_cast<const Array *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::SlotStore:
        payloadBytes = static_cast<const FixedArray *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::Tuple:
        payloadBytes = static_cast<const Tuple *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::Struct:
        payloadBytes = static_cast<const Struct *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::Enum:
        payloadBytes = static_cast<const rtdata::Variant *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::Ref:
        payloadBytes = sizeof(rtdata::RefBox);
        break;
    case rtdata::ValueKind::Table:
        payloadBytes = static_cast<const rtdata::Table *>(object)->allocatedSize();
        break;
    case rtdata::ValueKind::Function:
        payloadBytes = static_cast<const Function *>(object)->allocatedSize();
        break;
    default:
        // A kind whose value is its class's `sizeof`: every other kind in the table.
        payloadBytes = sizeForKind(kind);
        break;
    }
    return static_cast<uint32_t>(totalFor(payloadBytes));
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
        stateKindSize(rtdata::ValueKind::Ref, static_cast<uint32_t>(sizeof(rtdata::RefBox)));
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
