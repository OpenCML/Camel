// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Binary values preserve embedded NULs; text decoding rejects malformed Unicode.

#include "camel/core/rtdata/bytes.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/string.h"
#include "camel/utils/utf8.h"
#include <cstring>
#include <limits>
#include <ostream>
#include <source_location>
#include <stdexcept>
#include <string>
namespace camel::core::rtdata {
BytesObject::BytesObject(size_t length, mm::Block *block, MemorySource source)
    : Object(
          camel::core::rtdata::ValueKind::Bytes, static_cast<uint32_t>(sizeof(BytesObject)),
          source),
      length_(length), block_(block) {}
BytesObject *BytesObject::from(
    std::string_view bytes, mm::IAllocator &allocator, const std::source_location &site) {
    return fromAt(site, bytes, allocator);
}
BytesObject *BytesObject::fromAt(
    const std::source_location &site, std::string_view bytes, mm::IAllocator &allocator) {
    // Snapshot first: the source may be a GC value, and both the allocation below and the
    // block creation can move it at a safepoint.
    const std::string copy(bytes);
    if (copy.size() < mm::kInlineBlockBytes) {
        if (copy.size() > std::numeric_limits<size_t>::max() - sizeof(BytesObject))
            throw std::length_error("Bytes allocation size overflow");
        return camel::rt::makeSizedAt<BytesObject>(
            site,
            BytesObject::allocSize(copy.size()),
            alignof(BytesObject),
            [&](void *memory, MemorySource source) -> BytesObject * {
                auto *out = new (memory) BytesObject(copy.size(), nullptr, source);
                if (!copy.empty())
                    std::memcpy(out->data_, copy.data(), copy.size());
                return out;
            },
            allocator);
    }

    mm::Block *block = mm::Block::create(copy.size());
    if (!copy.empty())
        std::memcpy(block->data(), copy.data(), copy.size());
    return adoptAt(site, block, copy.size(), allocator);
}
BytesObject *BytesObject::adopt(
    mm::Block *block, size_t length, mm::IAllocator &allocator, const std::source_location &site) {
    return adoptAt(site, block, length, allocator);
}
BytesObject *BytesObject::adoptAt(
    const std::source_location &site, mm::Block *block, size_t length, mm::IAllocator &allocator) {
    if (block == nullptr) {
        throw std::invalid_argument(
            "A Bytes value cannot adopt a block, and this call passed none");
    }
    try {
        return camel::rt::makeSizedAt<BytesObject>(
            site,
            sizeof(BytesObject),
            alignof(BytesObject),
            [&](void *memory, MemorySource source) -> BytesObject * {
                auto *out = new (memory) BytesObject(length, block, source);
                try {
                    allocator.noteFinalizable(out);
                    allocator.noteBlockHeld(out, block);
                } catch (...) {
                    allocator.forgetFinalizable(out);
                    out->~BytesObject();
                    throw;
                }
                return out;
            },
            allocator);
    } catch (...) {
        block->release();
        throw;
    }
}
std::string_view BytesObject::view() const {
    return {block_ != nullptr ? reinterpret_cast<const char *>(block_->data()) : data_, size()};
}
size_t BytesObject::size() const { return length_; }
bool BytesObject::equals(const Object *other, const type::Type *, bool) const {
    return isOfSameCls(this, other) && view() == static_cast<const BytesObject *>(other)->view();
}
Object *BytesObject::clone(mm::IAllocator &allocator, const type::Type *, bool) const {
    // Snapshot before allocating: the source may move at an allocation safepoint.
    const std::string copy(view());
    return from(copy, allocator);
}
void BytesObject::print(std::ostream &os, const type::Type *) const {
    constexpr char hex[] = "0123456789abcdef";
    const std::string_view bytes = view();
    os << "Bytes[";
    for (size_t i = 0; i < size(); ++i) {
        if (i)
            os << ' ';
        const auto byte = static_cast<unsigned char>(bytes[i]);
        os << hex[byte >> 4] << hex[byte & 15];
    }
    os << ']';
}
void BytesObject::updateRefs(const RefRelocator &, const type::Type *) {}
void BytesObject::finalize() noexcept {
    // The block is handed to the deferred release queue, which runs after the collection: the sweep
    // that derives this value's payload size from `heldBlock()` reads the pointer after the
    // finalizer has run, and the value itself is released in that same sweep.
    if (block_ != nullptr) {
        block_->releaseFromFinalizer();
    }
}
void BytesObject::releaseExternal() noexcept {
    if (block_ != nullptr) {
        mm::Block *block = block_;
        block_           = nullptr;
        block->release();
    }
}
mm::Block *BytesObject::heldBlock() const noexcept { return block_; }
std::optional<size_t> invalidUtf8Offset(std::string_view bytes) {
    const size_t at = camel::utf8::invalidOffset(bytes);
    if (at == camel::utf8::npos)
        return std::nullopt;
    return at;
}
String *checkedString(std::string_view text, mm::IAllocator &allocator, std::string_view source) {
    if (const size_t at = camel::utf8::invalidOffset(text); at != camel::utf8::npos) {
        throwRuntimeFault(
            camel::core::error::RuntimeDiag::InvalidArgument,
            std::string(source),
            "a string must be valid UTF-8, but byte " + std::to_string(at) +
                " is not (use Bytes for binary data)");
    }
    return String::from(std::string(text), allocator);
}
} // namespace camel::core::rtdata