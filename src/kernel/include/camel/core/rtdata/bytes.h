// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Bytes: binary data (design principles 11.1; data block design 10.5).
 *
 * Small values (under mm::kInlineBlockBytes) keep their bytes inline in the GC object and move
 * with it. Larger values live in a data block, which does not move, so a file read can fill it
 * directly and Python or a native kernel can read it without another copy. An adopted block
 * (Python bytes, a mapped file later) runs its owner's release callback when the value dies.
 */

#pragma once
#include "camel/core/mm/block.h"
#include "camel/core/rtdata/base.h"
#include <optional>
#include <source_location>
#include <string_view>
class String;
namespace camel::core::rtdata {
class BytesObject final : public Object {
  public:
    /// An inline value of `length` bytes takes the class and the bytes it carries.
    static size_t allocSize(size_t length) noexcept { return sizeof(BytesObject) + length; }
    /// The bytes this value was allocated with. A value adopted from a block holds its bytes
    /// there, so its allocation is the class alone: two answers, and this is where they part.
    size_t allocatedSize() const noexcept {
        return heldBlock() != nullptr ? sizeof(BytesObject) : allocSize(size());
    }

    static BytesObject *from(
        std::string_view bytes, mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());
    /// The size-aware factory with the caller's site. Inline bytes stay inline; a long value
    /// becomes a block as before, and the block is released if construction fails.
    static BytesObject *
    fromAt(const std::source_location &site, std::string_view bytes, mm::IAllocator &allocator);
    /// A Bytes value over `block`'s bytes. Ownership of the caller's reference transfers to
    /// the value; the block is released from the GC finalizer. `length` may be shorter than
    /// the block (a prefix read).
    static BytesObject *adopt(
        mm::Block *block, size_t length, mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());
    /// The adopting factory with the caller's site; ownership rules are unchanged.
    static BytesObject *adoptAt(
        const std::source_location &site, mm::Block *block, size_t length,
        mm::IAllocator &allocator);
    std::string_view view() const;
    size_t size() const;
    bool equals(const Object *other, const type::Type *type, bool deep = false) const override;
    Object *
    clone(mm::IAllocator &allocator, const type::Type *type, bool deep = false) const override;
    void print(std::ostream &os, const type::Type *type) const override;

    void updateRefs(const RefRelocator &, const type::Type *) override;
    void finalize() noexcept override;
    void releaseExternal() noexcept override;
    mm::Block *heldBlock() const noexcept override;

  private:
    explicit BytesObject(
        size_t length, mm::Block *block, MemorySource source = MemorySource::Counted);
    size_t length_;
    /// Null when the bytes are inline (`data_`); otherwise the data block. The pointer answers
    /// which of the two the value was born from for as long as the value exists: the finalizer
    /// hands the block to the deferred release queue rather than freeing it, so the sweep that
    /// derives the payload size after the finalizer has run still reads this pointer, and the value
    /// is released in that same sweep.
    mm::Block *block_ = nullptr;
    char data_[];
};
// Returns the first malformed byte; a missing value means valid UTF-8.
std::optional<size_t> invalidUtf8Offset(std::string_view bytes);
// A string from text that came from outside (a stream, the environment, a command line): a
// `string` is always valid UTF-8 (design principles 11.1), so malformed text is a fault here,
// named after `source`.
String *checkedString(std::string_view text, mm::IAllocator &allocator, std::string_view source);
} // namespace camel::core::rtdata