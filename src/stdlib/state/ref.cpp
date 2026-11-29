// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "ref.h"

#include "camel/core/rtdata/equality.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/utils/assert.h"

namespace camel::statemod {

RefBox::RefBox(type::Type *contentType, slot_t value) : contentType_(contentType) {
    ASSERT(contentType_ != nullptr, "ref: the content has no type");
    setLocked(value);
}

RefBox::~RefBox() = default;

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
        // Unsigned arithmetic: an overflow wraps around as `+` does, and is not undefined.
        after = rtdata::toSlot<rtdata::Int32>(static_cast<rtdata::Int32>(
            static_cast<uint32_t>(rtdata::fromSlot<rtdata::Int32>(before)) +
            static_cast<uint32_t>(rtdata::fromSlot<rtdata::Int32>(n))));
        break;
    case type::TypeCode::Int64:
        after = rtdata::toSlot<rtdata::Int64>(static_cast<rtdata::Int64>(
            static_cast<uint64_t>(rtdata::fromSlot<rtdata::Int64>(before)) +
            static_cast<uint64_t>(rtdata::fromSlot<rtdata::Int64>(n))));
        break;
    case type::TypeCode::Float32:
        after = rtdata::toSlot<rtdata::Float32>(
            rtdata::fromSlot<rtdata::Float32>(before) + rtdata::fromSlot<rtdata::Float32>(n));
        break;
    case type::TypeCode::Float64:
        after = rtdata::toSlot<rtdata::Float64>(
            rtdata::fromSlot<rtdata::Float64>(before) + rtdata::fromSlot<rtdata::Float64>(n));
        break;
    default:
        GUARD(false, "fetch_add reached a box whose content is not a number the signature admits");
    }
    setLocked(after);
    return before;
}

bool RefBox::setIfNull(slot_t value) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!rtdata::isNullValue(getLocked())) {
        return false;
    }
    GUARD(
        contentType_->code() == type::TypeCode::Tuple,
        "set_if_null reached a box whose content is not a nullable type");
    setLocked(rtdata::makeSome(value, static_cast<const type::TupleType *>(contentType_)));
    return true;
}

bool RefBox::compareAndSet(slot_t expected, slot_t value) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!rtdata::valuesEqualByContent(getLocked(), expected, contentType_)) {
        return false;
    }
    setLocked(value);
    return true;
}

slot_t RefBox::getLocked() const {
    if (root_ != nullptr) {
        return rtdata::toSlot(root_->get());
    }
    return inline_;
}

void RefBox::setLocked(slot_t value) {
    if (!contentType_->isGCTraced()) {
        inline_ = value;
        return;
    }
    // The content is an object: the root is what keeps it alive and what the collector rewrites.
    // Creating or resetting one takes the allocator's lock once, which is the cost of a write to a
    // reference.
    auto *object = rtdata::fromSlot<rtdata::Object *>(value);
    if (object == nullptr) {
        root_.reset();
        inline_ = value;
        return;
    }
    if (root_ == nullptr) {
        root_ = std::make_unique<mm::RootHandle>(mm::autoSpace(), object, contentType_, "state::Ref");
        return;
    }
    root_->reset(object, contentType_);
}

} // namespace camel::statemod