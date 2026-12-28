// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The value of an enum: a tag and the fields of the variant it names, stored in the order
 * written (design principles 7.3). A unit variant has no field. The object does not store its
 * static type: every method is given it, which is how the collector traces the fields with the
 * types of the variant the value happens to name.
 *
 * The fields are stored inline, as a tuple's are, so constructing and matching a recursive
 * `Tree` allocates one object per node and none per field taken out of it: the extraction
 * operator reads a slot and copies nothing.
 */

#pragma once

#include "base.h"
#include "camel/core/rt/make.h"

#include "camel/utils/assert.h"

#include <cstdint>
#include <new>
#include <source_location>
#include <string>

namespace camel::core::type {
class EnumType;
}

namespace camel::core::rtdata {

class Variant : public Object {
  public:
    Variant(const Variant &)            = delete;
    Variant &operator=(const Variant &) = delete;

    /// The bytes a value of `fieldCount` fields takes: the class and one slot a field.
    static size_t allocSize(size_t fieldCount) noexcept {
        return sizeof(Variant) + fieldCount * sizeof(slot_t);
    }
    /// The bytes this value was allocated with.
    size_t allocatedSize() const noexcept { return allocSize(fieldCount()); }

    static Variant *create(
        uint32_t tag, size_t fieldCount, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current()) {
        return createAt(site, tag, fieldCount, allocator);
    }

    /// The sized factory with the caller's site; the tag and field count stay here.
    static Variant *createAt(
        const std::source_location &site, uint32_t tag, size_t fieldCount,
        camel::core::mm::IAllocator &allocator) {
        return camel::rt::makeSizedAt<Variant>(
            site,
            allocSize(fieldCount),
            alignof(Variant),
            [&](void *memory, camel::core::rtdata::MemorySource source) -> Variant * {
                Variant *variant = new (memory) Variant(tag, fieldCount, source);
                initializeSlots(variant->data_, fieldCount);
                return variant;
            },
            allocator);
    }

    /// The position of the variant in its declaration.
    uint32_t tag() const { return tag_; }
    size_t fieldCount() const { return fieldCount_; }

    slot_t get(size_t index) const {
        GUARD(
            index < fieldCount_,
            std::string("reading field ") + std::to_string(index) + " of a Variant whose tag " +
                std::to_string(tag_) + " declares " + std::to_string(fieldCount_) +
                " field(s), so the read is past its last one");
        return data_[index];
    }
    void set(size_t index, slot_t value);
    /// The enum type the value was made as. A `Variant` made without one still reads and prints
    /// through the type its caller carries, but its reference fields are not counted.
    void setType(const camel::core::type::EnumType *type) noexcept { type_ = type; }
    const camel::core::type::EnumType *type() const noexcept { return type_; }
    slot_t *data() { return data_; }
    const slot_t *data() const { return data_; }

    bool equals(const Object *other, const type::Type *type, bool deep = false) const override;

    Object *clone(camel::core::mm::IAllocator &allocator, const type::Type *type, bool deep = false)
        const override;

    void print(std::ostream &os, const type::Type *type) const override;

    void updateRefs(const RefRelocator &relocate, const type::Type *type) override;
    void releaseReferences(ReleaseQueue *queue) noexcept override;

  private:
    Variant(
        uint32_t tag, size_t fieldCount,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted)
        : Object(
              camel::core::rtdata::ValueKind::Enum, static_cast<uint32_t>(sizeof(Variant)), source),
          tag_(tag), fieldCount_(static_cast<uint32_t>(fieldCount)) {}

    uint32_t tag_;
    uint32_t fieldCount_;
    const camel::core::type::EnumType *type_ = nullptr;
    slot_t data_[];
};

// The header before the tag, the field count and the enum type is the value's own: the vtable
// pointer and the object header (docs/internals/values-memory.cn.md 4). The type pointer is the one
// the header did not have before value representation V2 (docs/internals/values-memory.cn.md 4), so
// the store can tell which fields of this tag hold references.
static_assert(
    sizeof(Variant) == sizeof(Object) + 2 * sizeof(uint32_t) + sizeof(const void *),
    "Variant header grew.");

} // namespace camel::core::rtdata