// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/ref.h"

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/equality.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/utils/assert.h"

#include <new>

namespace camel::core::rtdata {

namespace {
namespace type = camel::core::type;
}

RefBox *RefBox::createAt(
    const std::source_location &site, camel::core::mm::IAllocator &allocator,
    const camel::core::type::Type *contentType, slot_t value) {
    auto *box = camel::rt::makeSizedAt<RefBox>(
        site,
        sizeof(RefBox),
        alignof(RefBox),
        [contentType, value](void *memory, camel::core::rtdata::MemorySource source) -> RefBox * {
            return new (memory) RefBox(contentType, value, source);
        },
        allocator);
    noteRefBoxCreated(box);
    return box;
}

RefBox *RefBox::create(
    camel::core::mm::IAllocator &allocator, const camel::core::type::Type *contentType,
    slot_t value, const std::source_location &site) {
    return createAt(site, allocator, contentType, value);
}

RefBox::RefBox(
    const camel::core::type::Type *contentType, slot_t value,
    camel::core::rtdata::MemorySource source)
    : Object(camel::core::rtdata::ValueKind::Ref, static_cast<uint32_t>(sizeof(RefBox)), source),
      contentType_(contentType), content_(NullSlot) {
    ASSERT(contentType_ != nullptr, "ref: the content has no type");
    setLocked(value);
}

slot_t RefBox::get() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return getLocked();
}

void RefBox::set(slot_t value) {
    std::lock_guard<std::mutex> lock(mutex_);
    setLocked(value);
}

slot_t RefBox::fetchAdd(slot_t n) {
    std::lock_guard<std::mutex> lock(mutex_);
    const slot_t before = getLocked();
    slot_t after        = before;
    switch (contentType_->code()) {
    case type::TypeCode::Int32:
        after = toSlot<Int32>(static_cast<Int32>(
            static_cast<uint32_t>(fromSlot<Int32>(before)) +
            static_cast<uint32_t>(fromSlot<Int32>(n))));
        break;
    case type::TypeCode::Int64:
        after = toSlot<Int64>(static_cast<Int64>(
            static_cast<uint64_t>(fromSlot<Int64>(before)) +
            static_cast<uint64_t>(fromSlot<Int64>(n))));
        break;
    case type::TypeCode::Float32:
        after = toSlot<Float32>(fromSlot<Float32>(before) + fromSlot<Float32>(n));
        break;
    case type::TypeCode::Float64:
        after = toSlot<Float64>(fromSlot<Float64>(before) + fromSlot<Float64>(n));
        break;
    default:
        GUARD(false, "fetch_add reached a box whose content is not a number the signature admits");
    }
    setLocked(after);
    return before;
}

bool RefBox::setIfNull(slot_t value) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!isNullWord(getLocked())) {
        return false;
    }
    GUARD(
        contentType_->code() == type::TypeCode::Tuple,
        "set_if_null reached a box whose content is not a nullable type");
    slot_t wrapped = makeSomeAt(
        std::source_location::current(),
        value,
        static_cast<const type::TupleType *>(contentType_));
    adoptLocked(wrapped);
    return true;
}

bool RefBox::compareAndSet(slot_t expected, slot_t value) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!valuesEqualByContent(getLocked(), expected, contentType_)) {
        return false;
    }
    setLocked(value);
    return true;
}

slot_t RefBox::getLocked() const { return content_; }

void RefBox::setLocked(slot_t value) {
    if (!contentType_->isGCTraced()) {
        content_ = value;
        return;
    }
    Object *oldContent = fromSlot<Object *>(content_);
    Object *newContent = fromSlot<Object *>(value);
    if (oldContent != newContent) {
        if (newContent != nullptr) {
            retainChild(newContent, contentType_);
        }
        if (oldContent != nullptr) {
            oldContent->releaseCount();
        }
    }
    content_ = value;
}

void RefBox::adoptLocked(slot_t value) {
    Object *oldContent = fromSlot<Object *>(content_);
    if (!contentType_->isGCTraced()) {
        content_ = value;
        return;
    }
    Object *newContent = fromSlot<Object *>(value);
    if (oldContent != newContent) {
        if (newContent != nullptr && countIsShared()) {
            // This box is already shared, so the value it holds must be shareable too, even though
            // this path adopts the caller's count instead of retaining one.
            markSharedTree(newContent, contentType_);
        }
        if (oldContent != nullptr) {
            oldContent->releaseCount();
        }
    }
    content_ = value;
}

bool RefBox::equals(const Object *other, const camel::core::type::Type *, bool) const {
    return this == other;
}

Object *RefBox::clone(camel::core::mm::IAllocator &, const camel::core::type::Type *, bool) const {
    // A copy of the handle is another count of the same box, not another box.
    auto *self = const_cast<RefBox *>(this);
    self->retainCount();
    return self;
}

void RefBox::print(std::ostream &os, const camel::core::type::Type *) const {
    os << "<ref " << (contentType_ != nullptr ? contentType_->toString() : std::string("?")) << ">";
}

void RefBox::updateRefs(const RefRelocator &relocate, const camel::core::type::Type *type) {
    if (contentType_ == nullptr || !contentType_->isGCTraced()) {
        return;
    }
    Object *content = fromSlot<Object *>(content_);
    if (content == nullptr) {
        return;
    }
    Object *moved = relocate(
        content,
        contentType_,
        RefTraceInfo{
            .owner     = this,
            .ownerType = type,
            .slotType  = contentType_,
            .ownerKind = "Ref",
            .slotName  = "content",
            .slotIndex = 0,
        });
    if (moved != content) {
        content_ = toSlot(moved);
    }
}

void RefBox::releaseReferences(ReleaseQueue *queue) noexcept {
    if (contentType_ != nullptr && contentType_->isGCTraced()) {
        dropCountedReference(fromSlot<Object *>(content_), queue);
    }
}

void RefBox::noteFinished() noexcept {
    if (!finished_) {
        finished_ = true;
        noteRefBoxFinished(this);
    }
}

void RefBox::finalize() noexcept { noteFinished(); }

void RefBox::releaseExternal() noexcept { noteFinished(); }

void RefBox::releaseForExit() noexcept {
    // The program has stopped; no handle is read again. Drop the content count and finish the box
    // as the exit sweep does for a foreign resource.
    dropReferences(nullptr);
    releaseExternal();
    camel::core::mm::autoSpace().free(this, sizeof(RefBox));
}

} // namespace camel::core::rtdata