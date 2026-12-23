// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "base.h"
#include "camel/core/rt/make.h"

#include <mutex>
#include <source_location>

namespace camel::core::rtdata {

/// `T&`: one box, one value. The handle the program holds is a pointer to this object; a
/// copy of the handle is one more count of the same box, and the box's content is one count it
/// holds for the value inside. The content may be anything but a type that holds a reference.
class RefBox final : public Object {
  public:
    RefBox(const RefBox &)            = delete;
    RefBox &operator=(const RefBox &) = delete;

    static RefBox *createAt(
        const std::source_location &site, camel::core::mm::IAllocator &allocator,
        const camel::core::type::Type *contentType, slot_t value);
    static RefBox *create(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *contentType,
        slot_t value, const std::source_location &site = std::source_location::current());

    const camel::core::type::Type *contentType() const noexcept { return contentType_; }
    slot_t get() const;
    void set(slot_t value);
    slot_t fetchAdd(slot_t n);
    bool setIfNull(slot_t value);
    bool compareAndSet(slot_t expected, slot_t value);

    bool equals(
        const Object *other, const camel::core::type::Type *type, bool deep = false) const override;
    Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const override;
    void print(std::ostream &os, const camel::core::type::Type *type) const override;

    void updateRefs(const RefRelocator &relocate, const camel::core::type::Type *type) override;
    void releaseReferences(ReleaseQueue *queue) noexcept override;
    void finalize() noexcept override;
    void releaseExternal() noexcept override;
    /// The exit sweep finishes the boxes the run still held; no handle is live after the program.
    void releaseForExit() noexcept;

  private:
    RefBox(
        const camel::core::type::Type *contentType, slot_t value,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted);

    slot_t getLocked() const;
    void setLocked(slot_t value);
    void adoptLocked(slot_t value);
    void noteFinished() noexcept;

    mutable std::mutex mutex_;
    const camel::core::type::Type *contentType_ = nullptr;
    slot_t content_                             = NullSlot;
    bool finished_                              = false;
};

} // namespace camel::core::rtdata