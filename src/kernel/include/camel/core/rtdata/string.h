// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "base.h"
#include "camel/core/mm/block.h"
#include "camel/core/rt/make.h"

#include <new>
#include <source_location>
#include <string_view>

namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

class String : public rtdata::Object {
  public:
    String(const String &)            = delete;
    String &operator=(const String &) = delete;

    /// The bytes a value of `length` characters takes when its text is inline: the class, the text
    /// and its terminator. A long string keeps its text in a data block and its object allocation
    /// is `allocSize(0)`; `allocatedSize` below answers which one this value was born with.
    static size_t allocSize(size_t length) noexcept { return sizeof(String) + (length + 1); }
    /// The bytes this value was allocated with: the release path asks this, not the one above.
    size_t allocatedSize() const noexcept {
        return heldBlock() != nullptr ? allocSize(0) : allocSize(size());
    }

    static String *create(
        size_t length, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current()) {
        return createAt(site, length, allocator);
    }

    /// The sized factory with the caller's site. The inline/block choice and the finalizer and
    /// block accounting stay in this factory; the site only labels the allocation in a debug build.
    static String *createAt(
        const std::source_location &site, size_t length, camel::core::mm::IAllocator &allocator) {
        const bool inBlock = length + 1 >= camel::core::mm::kInlineBlockBytes;
        const size_t totalSize = inBlock ? allocSize(0) : allocSize(length);
        return camel::rt::makeSizedAt<String>(
            site,
            totalSize,
            alignof(String),
            [&](void *memory, camel::core::rtdata::MemorySource source) -> String * {
                auto *str = new (memory) String(length, source);
                if (inBlock) {
                    camel::core::mm::Block *block = nullptr;
                    try {
                        block       = camel::core::mm::Block::create(length + 1);
                        str->block_ = block;
                        allocator.noteFinalizable(str);
                        allocator.noteBlockHeld(str, block);
                    } catch (...) {
                        allocator.forgetFinalizable(str);
                        str->block_ = nullptr;
                        if (block != nullptr) {
                            block->release();
                        }
                        str->~String();
                        throw;
                    }
                }
                str->mutableData()[length] = '\0';
                str->size_                 = static_cast<uint32_t>(length);
                return str;
            },
            allocator);
    }

    static String *from(
        const char *src, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current()) {
        size_t len = std::strlen(src);
        auto *str  = create(len, allocator, site);
        std::memcpy(str->mutableData(), src, len + 1);
        return str;
    }

    static String *from(
        const std::string &s, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current()) {
        auto *str = create(s.size(), allocator, site);
        std::memcpy(str->mutableData(), s.data(), s.size());
        str->mutableData()[s.size()] = '\0';
        return str;
    }

    /// The text-copying factory with the caller's site. The input is snapshotted first because it
    /// may point into a value the allocation can move.
    static String *fromAt(
        const std::source_location &site, std::string_view text,
        camel::core::mm::IAllocator &allocator) {
        const std::string copy(text);
        String *str = createAt(site, copy.size(), allocator);
        if (!copy.empty()) {
            std::memcpy(str->mutableData(), copy.data(), copy.size());
        }
        str->mutableData()[copy.size()] = '\0';
        return str;
    }

    std::string toString() const { return std::string(data(), size_); }

    static String *
    concat(const String *a, const String *b, camel::core::mm::IAllocator &allocator) {
        size_t lenA    = a->size();
        size_t lenB    = b->size();
        size_t newLen  = lenA + lenB;
        String *result = create(newLen, allocator);
        std::memcpy(result->mutableData(), a->data(), lenA);
        std::memcpy(result->mutableData() + lenA, b->data(), lenB);
        result->mutableData()[newLen] = '\0';
        return result;
    }

    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    const char *data() const {
        if (block_ != nullptr) {
            return reinterpret_cast<const char *>(block_->data()) + offset_;
        }
        return data_;
    }
    const char *c_str() const { return data(); }
    std::string_view view() const noexcept { return std::string_view(data(), size_); }

    char operator[](size_t i) const {
        GUARD(
            i < size_,
            std::format(
                "String index out of range: character {} of a string with {} characters",
                i,
                size_));
        return data()[i];
    }

    int compare(const String *other) const {
        int cmp = std::memcmp(data(), other->data(), std::min(size_, other->size_));
        if (cmp != 0)
            return cmp;
        return (size_ < other->size_) ? -1 : (size_ > other->size_);
    }

    bool equals(const String *other) const {
        return this == other ||
               (other->size_ == size_ && std::memcmp(data(), other->data(), size_) == 0);
    }

    bool equals(const char *cstr) const { return std::strcmp(data(), cstr) == 0; }

    bool operator==(const String &other) const { return equals(&other); }
    bool operator!=(const String &other) const { return !equals(&other); }
    bool operator<(const String &other) const { return compare(&other) < 0; }

    size_t find(char ch, size_t start = 0) const {
        for (size_t i = start; i < size_; ++i)
            if (data()[i] == ch)
                return i;
        return npos;
    }

    size_t find(const String *substr, size_t start = 0) const {
        if (substr->size_ == 0 || substr->size_ > size_)
            return npos;
        for (size_t i = start; i <= size_ - substr->size_; ++i)
            if (std::memcmp(data() + i, substr->data(), substr->size_) == 0)
                return i;
        return npos;
    }

    bool startsWith(const String *prefix) const {
        return prefix->size_ <= size_ && std::memcmp(data(), prefix->data(), prefix->size_) == 0;
    }

    bool endsWith(const String *suffix) const {
        return suffix->size_ <= size_ &&
               std::memcmp(data() + size_ - suffix->size_, suffix->data(), suffix->size_) == 0;
    }

    bool contains(const String *substr) const { return find(substr) != npos; }

    String *substr(camel::core::mm::IAllocator &allocator, size_t pos, size_t len = npos) const {
        if (pos >= size_)
            return from("", allocator);
        if (len > size_ - pos)
            len = size_ - pos;
        String *result = create(len, allocator);
        std::memcpy(result->mutableData(), data() + pos, len);
        result->mutableData()[len] = '\0';
        return result;
    }

    uint32_t hash() const {
        if (!cachedHash_)
            cachedHash_ = computeHash(data(), size_);
        return cachedHash_;
    }

    virtual bool equals(
        const rtdata::Object *other, const type::Type * /*type*/,
        bool /*deep*/ = false) const override {
        if (this == other)
            return true;

        if (!isOfSameCls(this, other))
            return false;

        const String *rhs = reinterpret_cast<const String *>(other);

        // Different lengths mean inequality.
        if (size_ != rhs->size_)
            return false;

        // Compare contents.
        return std::memcmp(data(), rhs->data(), size_) == 0;
    }

    virtual rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const type::Type * /*type*/,
        bool /*deep*/ = false) const override {
        String *copy = String::create(size_, allocator);
        std::memcpy(copy->mutableData(), data(), size_ + 1);
        copy->cachedHash_ = cachedHash_;
        return copy;
    }

    virtual void print(std::ostream &os, const type::Type * /*type*/) const override {
        os << data();
    }

    virtual void
    updateRefs(const rtdata::Object::RefRelocator &, const type::Type * /*type*/) override {}

    /// The block the text lives in, or null when it is inline. The collector reads it when it
    /// measures the live base; a long string's block is released with the string.
    camel::core::mm::Block *heldBlock() const noexcept override { return block_; }

    void finalize() noexcept override {
        if (block_ != nullptr) {
            block_->releaseFromFinalizer();
        }
    }

    void releaseExternal() noexcept override {
        if (block_ != nullptr) {
            camel::core::mm::Block *block = block_;
            block_                        = nullptr;
            block->release();
        }
    }

    static constexpr size_t npos = static_cast<size_t>(-1);

  private:
    explicit String(
        size_t length,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted)
        : Object(
              camel::core::rtdata::ValueKind::String, static_cast<uint32_t>(sizeof(String)),
              source),
          size_(static_cast<uint32_t>(length)), cachedHash_(0) {}

    char *mutableData() {
        if (block_ != nullptr) {
            return reinterpret_cast<char *>(block_->data()) + offset_;
        }
        return data_;
    }

    static uint32_t computeHash(const char *s, size_t len) {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < len; ++i) {
            h ^= static_cast<uint8_t>(s[i]);
            h *= 16777619u;
        }
        return h;
    }

    uint32_t size_;
    mutable uint32_t cachedHash_;
    camel::core::mm::Block *block_ = nullptr;
    size_t offset_                 = 0;
    char data_[];
};