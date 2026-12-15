// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The size of a value, by its kind (design section 1.5): the sweep, the profiler and everything
 * else asks here, and no value records its own size. The kind names the class, and the class's
 * `sizeof` is the fixed part of the answer; the rest is what that value's payload is made of,
 * read from the value's own fields (a string's length, an array's rank and the bytes it was born
 * with, a table's slot count). The allocator's own header still records the total today, so a
 * debug build compares the two answers at every read taken from a space that holds values, and
 * the release paths compare them in every build (mm/alloc/free_list.h).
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
    if (object == nullptr) {
        std::fprintf(
            stderr,
            "[camel] a value of kind %d was released with no object at the payload: the size it "
            "was allocated with cannot be derived\n",
            static_cast<int>(kind));
        std::abort();
    }
    // The kind's entry is the class's `sizeof`; what the class's payload adds is the value's own
    // fields. Each line below is the total the one allocation site for that kind asked for, so a
    // release takes back exactly the block it was given.
    const uint32_t fixed = sizeForKind(kind);
    switch (kind) {
    case rtdata::ValueKind::String:
        // String::create: sizeof(String) + length + the terminator.
        return static_cast<uint32_t>(fixed + static_cast<const String *>(object)->size() + 1);
    case rtdata::ValueKind::Bytes: {
        // BytesObject::from: bytes under kInlineBlockBytes live in the object, and the object is
        // the `sizeof` alone once a longer one was given a block (BytesObject::adopt). The block
        // pointer answers which, and the finalizer leaves it in place: it hands the block to the
        // deferred release, so the block is still there when this reads the pointer.
        const auto *bytes = static_cast<const rtdata::BytesObject *>(object);
        return bytes->heldBlock() != nullptr ? fixed : static_cast<uint32_t>(fixed + bytes->size());
    }
    case rtdata::ValueKind::ArrayData: {
        // Array::createCompact: sizeof(Array) + the extent and stride tables (two words a rank)
        // + the inline bytes the array was created with. Those bytes stay in the allocation after
        // the array grows into a block (`growCompact` keeps the object), so they stay in the
        // answer as well.
        const auto *array = static_cast<const Array *>(object);
        return static_cast<uint32_t>(
            fixed + array->rank() * 2 * sizeof(int64_t) + array->inlineBytes());
    }
    case rtdata::ValueKind::ArraySlots:
        // Array::createSlotsRank: sizeof(Array) + the extent and stride tables.
        return static_cast<uint32_t>(
            fixed + static_cast<const Array *>(object)->rank() * 2 * sizeof(int64_t));
    case rtdata::ValueKind::SlotStore:
        // FixedArray::create: sizeof(FixedArray) + one slot an element.
        return static_cast<uint32_t>(
            fixed + static_cast<const FixedArray *>(object)->size() * sizeof(slot_t));
    case rtdata::ValueKind::Tuple:
        // Tuple::create: sizeof(Tuple) + one slot a field.
        return static_cast<uint32_t>(
            fixed + static_cast<const Tuple *>(object)->size() * sizeof(slot_t));
    case rtdata::ValueKind::Struct:
        // Struct::create: sizeof(Struct) + one slot a field.
        return static_cast<uint32_t>(
            fixed + static_cast<const Struct *>(object)->size() * sizeof(slot_t));
    case rtdata::ValueKind::Enum:
        // Variant::create: sizeof(Variant) + one slot a field.
        return static_cast<uint32_t>(
            fixed + static_cast<const rtdata::Variant *>(object)->fieldCount() * sizeof(slot_t));
    case rtdata::ValueKind::Table:
        // Table::create and Table::createBranch: sizeof(Table) + the slots the node was allocated
        // with, which a padded leaf states with its shape rather than with its entry count.
        return static_cast<uint32_t>(
            fixed + static_cast<const rtdata::Table *>(object)->slotCount() * sizeof(slot_t));
    default:
        // A kind whose value is its class's `sizeof`: every other kind in the table, fixed by
        // construction and checked at the allocation site.
        return fixed;
    }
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
