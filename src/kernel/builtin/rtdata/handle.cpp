// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/handle.h"

#include "camel/rt/core.h"

#include "camel/core/mm.h"
#include "camel/core/mm/alloc/asan_region.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program_fwd.h"
#include "camel/runtime/reachable.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace camel::rt::heap {

namespace {

constexpr unsigned char kRegionPoisonByte = 0xDD;

inline void fillReleased(std::byte *data, size_t bytes) noexcept {
#ifndef NDEBUG
    if (data != nullptr && bytes != 0) {
        std::memset(data, kRegionPoisonByte, bytes);
    }
#else
    (void)data;
    (void)bytes;
#endif
}

} // namespace

Region::Region() noexcept = default;

Region::~Region() {
    reset();
    if (inlinePoisoned_) {
        camel::core::mm::asan_region::unpoison(inline_, kInlineBytes);
        inlinePoisoned_ = false;
    }
}

void *Region::alloc(size_t size, size_t align) {
    if (align == 0) {
        align = 1;
    }
    if ((align & (align - 1)) != 0) {
        throw std::invalid_argument("A region allocation's alignment must be a power of two");
    }
    if (size == 0) {
        size = 1;
    }
    if (inlinePoisoned_) {
        camel::core::mm::asan_region::unpoison(inline_, kInlineBytes);
        inlinePoisoned_ = false;
    }
    if (currentBlock_ == kNoBlock) {
        const uintptr_t begin   = reinterpret_cast<uintptr_t>(cursor_);
        const uintptr_t aligned = (begin + align - 1) & ~(align - 1);
        const uintptr_t finish  = aligned + size;
        if (finish >= aligned && finish <= reinterpret_cast<uintptr_t>(end_)) {
            cursor_     = reinterpret_cast<std::byte *>(finish);
            inlineUsed_ = static_cast<size_t>(finish - reinterpret_cast<uintptr_t>(inline_));
            return reinterpret_cast<void *>(aligned);
        }
    } else {
        HeapBlock &block        = blocks_[currentBlock_];
        const uintptr_t begin   = reinterpret_cast<uintptr_t>(cursor_);
        const uintptr_t aligned = (begin + align - 1) & ~(align - 1);
        const uintptr_t finish  = aligned + size;
        if (finish >= aligned && finish <= reinterpret_cast<uintptr_t>(end_)) {
            cursor_    = reinterpret_cast<std::byte *>(finish);
            block.used = static_cast<size_t>(finish - reinterpret_cast<uintptr_t>(block.data));
            return reinterpret_cast<void *>(aligned);
        }
    }

    const size_t alignment = std::max(align, alignof(std::max_align_t));
    const size_t capacity  = std::max(kOverflowBlockBytes, size);
    void *memory           = ::operator new(capacity, std::align_val_t(alignment));
    HeapBlock block{
        .data      = static_cast<std::byte *>(memory),
        .capacity  = capacity,
        .alignment = alignment,
        .used      = size};
    try {
        blocks_.push_back(block);
    } catch (...) {
        ::operator delete(memory, std::align_val_t(alignment));
        throw;
    }
    camel::rt::detail::noteRegionBlockAllocation(capacity);
    currentBlock_ = blocks_.size() - 1;
    cursor_       = block.data + size;
    end_          = block.data + capacity;
    return memory;
}

void Region::free(void *payload, size_t payloadSize) {
    (void)payload;
    (void)payloadSize;
}

void Region::reset() {
    if (!objects_.empty()) {
        camel::core::rtdata::releaseRegionObjects(objects_.data(), objects_.size());
        camel::rt::detail::noteRegionObjectsReleased(objects_.size(), objectBytes_);
        objects_.clear();
        objectBytes_ = 0;
    }
    const size_t usedInline = inlineUsed_;
    fillReleased(inline_, usedInline);
    camel::core::mm::asan_region::poison(inline_, usedInline);
    if (usedInline != 0) {
        inlinePoisoned_ = true;
    }
    for (HeapBlock &block : blocks_) {
        fillReleased(block.data, block.used);
        camel::core::mm::asan_region::poison(block.data, block.used);
        ::operator delete(block.data, std::align_val_t(block.alignment));
    }
    blocks_.clear();
    cursor_       = inline_;
    end_          = inline_ + kInlineBytes;
    currentBlock_ = kNoBlock;
    inlineUsed_   = 0;
}

bool Region::contains(void *ptr) const {
    const uintptr_t address = reinterpret_cast<uintptr_t>(ptr);
    const uintptr_t begin   = reinterpret_cast<uintptr_t>(inline_);
    if (address >= begin && address < begin + kInlineBytes) {
        return true;
    }
    for (const HeapBlock &block : blocks_) {
        const uintptr_t blockBegin = reinterpret_cast<uintptr_t>(block.data);
        if (address >= blockBegin && address < blockBegin + block.capacity) {
            return true;
        }
    }
    return false;
}

size_t Region::available() const noexcept {
    if (currentBlock_ == kNoBlock) {
        return static_cast<size_t>(end_ - cursor_);
    }
    const HeapBlock &block = blocks_[currentBlock_];
    return block.capacity - block.used;
}

void Region::noteRegionObject(camel::core::rtdata::Object *object, size_t bytes) {
    if (object == nullptr) {
        return;
    }
    objects_.push_back(object);
    objectBytes_ += bytes;
    camel::rt::detail::noteRegionObjectAllocation(bytes);
}

size_t Region::heapUsedBytes() const noexcept {
    size_t bytes = 0;
    for (const HeapBlock &block : blocks_) {
        bytes += block.used;
    }
    return bytes;
}

Str Str::make(Region &region, std::string_view text) {
    return Str(::String::fromAt(std::source_location::current(), text, region));
}

Str Str::concat(Region &region, const Str &a, const Str &b) {
    return Str(::String::concat(a.get(), b.get(), region));
}

Bytes Bytes::make(Region &region, std::string_view bytes) {
    return Bytes(
        camel::core::rtdata::BytesObject::fromAt(std::source_location::current(), bytes, region));
}

Error Error::make(
    Region &region, std::string_view kind, std::string_view message, std::string_view location) {
    const auto *errorType = camel::core::type::errorType();
    ::Struct *info = ::Struct::createAt(std::source_location::current(), errorType->size(), region);
    const auto put = [&](std::string_view field, std::string_view text) {
        ::String *str = ::String::fromAt(std::source_location::current(), text, region);
        info->set<::String *>(camel::core::type::errorFieldIndex(field), str, errorType);
    };
    put("kind", kind);
    put("message", message);
    put("location", location);
    return Error(info);
}

Foreign Foreign::make(
    Region &region, camel::core::rtdata::ForeignResourceDescriptor descriptor, void *resource) {
    return Foreign(
        camel::core::rtdata::ForeignResourceObject::createAt(
            std::source_location::current(),
            region,
            std::move(descriptor),
            resource));
}

} // namespace camel::rt::heap

namespace camel::rt::heap::detail {

template <typename T> T *Access<T>::from(Object *object) noexcept {
    return static_cast<T *>(object);
}

template <typename T> Object *Access<T>::to(T *value) noexcept {
    return static_cast<Object *>(value);
}

template struct Access<::String>;
template struct Access<::camel::core::rtdata::BytesObject>;
template struct Access<::Array>;
template struct Access<::Function>;
template struct Access<::camel::core::rtdata::RefBox>;
template struct Access<::camel::core::rtdata::Table>;
template struct Access<::Struct>;
template struct Access<::camel::core::rtdata::ForeignResourceObject>;

::Function *makeNativeFunctionInRegion(
    Region &region, const NativeFunctionTarget &target,
    const camel::core::type::Type *closureType) {
    return ::Function::createNative(target, closureType, region);
}

::Function *makeFunctionInRegion(
    Region &region, const camel::runtime::Program &program, camel::runtime::GCGraph *graph,
    const camel::core::type::Type *closureType) {
    return ::Function::createAt(
        std::source_location::current(),
        graph,
        closureType,
        region,
        camel::runtime::holderTableOf(program, graph));
}

::camel::core::rtdata::RefBox *
makeRefBoxInRegion(Region &region, const camel::core::type::Type *contentType, slot_t value) {
    return ::camel::core::rtdata::RefBox::createAt(
        std::source_location::current(),
        region,
        contentType,
        value);
}

::camel::core::rtdata::Table *makeTableInRegion(Region &region, size_t size, size_t slotCount) {
    return ::camel::core::rtdata::Table::create(size, slotCount, region, nullptr);
}

[[noreturn]] void indexOutOfRange(const Site &site, int64_t index, size_t length) {
    camel::rt::fault(site, {std::to_string(index), "an array", std::to_string(length)});
}

namespace {

std::vector<int64_t> extentsOf(const ::Array *array) { return array->shapeVector(); }

const camel::core::type::ArrayType *arrayTypeOf(const ::Array *array) {
    const camel::core::type::Type *elementType = array->elemType();
    if (elementType == nullptr) {
        return nullptr;
    }
    const std::vector<int64_t> extents = extentsOf(array);
    return camel::core::type::ArrayType::create(
        const_cast<camel::core::type::Type *>(elementType),
        std::span<const int64_t>(extents));
}

::Array *copyUntyped(const ::Array *array) {
    const std::vector<int64_t> extents = extentsOf(array);
    ::Array *copy                      = ::Array::create(
        camel::core::mm::autoSpace(),
        static_cast<const camel::core::type::ArrayType *>(nullptr),
        std::span<const int64_t>(extents));
    const uint64_t count = array->numel();
    for (uint64_t i = 0; i < count; ++i) {
        copy->setSlot(i, array->getSlot(i), nullptr);
    }
    return copy;
}

} // namespace

::Array *setElement(::Array *array, size_t index, slot_t value) {
    const camel::core::type::ArrayType *arrayType = arrayTypeOf(array);
    if (array->count() == 1 && array->writableInPlace()) {
        array->setSlot(index, value, arrayType);
        return array;
    }

    ::Array *copy =
        arrayType != nullptr
            ? static_cast<::Array *>(array->clone(camel::core::mm::autoSpace(), arrayType, false))
            : copyUntyped(array);
    copy->setSlot(index, value, arrayType);
    return copy;
}

} // namespace camel::rt::heap::detail