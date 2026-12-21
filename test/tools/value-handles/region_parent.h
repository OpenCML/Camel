// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A region value whose own constructor allocates a child on the counted heap. It is the case the
 * memory-source marking has to get right: the child is counted even though its parent's
 * construction is inside a region, and the parent drops it when the region resets.
 */

#pragma once

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/handle.h"
#include "camel/core/rtdata/string.h"

#include <new>
#include <source_location>

class RegionParent : public camel::core::rtdata::Object {
  public:
    explicit RegionParent(camel::core::rtdata::MemorySource source)
        : Object(
              camel::core::rtdata::ValueKind::Json, static_cast<uint32_t>(sizeof(RegionParent)),
              source) {
        child_ = ::String::fromAt(
            std::source_location::current(), "counted child", camel::core::mm::autoSpace());
    }

    static RegionParent *make(camel::rt::heap::Region &region) {
        return camel::rt::makeSizedAt<RegionParent>(
            std::source_location::current(),
            sizeof(RegionParent),
            alignof(RegionParent),
            [](void *memory, camel::core::rtdata::MemorySource source) -> RegionParent * {
                return new (memory) RegionParent(source);
            },
            region);
    }

    ::String *child() const noexcept { return child_; }

    bool equals(
        const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
        bool deep = false) const override {
        (void)type;
        (void)deep;
        return this == other;
    }

    camel::core::rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const override {
        (void)allocator;
        (void)type;
        (void)deep;
        return nullptr;
    }

    void print(std::ostream &os, const camel::core::type::Type *type) const override {
        (void)os;
        (void)type;
    }

    void updateRefs(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type) override {
        (void)relocate;
        (void)type;
    }

    void releaseReferences(camel::core::rtdata::ReleaseQueue *queue) noexcept override {
        camel::core::rtdata::dropCountedReference(child_, queue);
    }

  private:
    ::String *child_ = nullptr;
};