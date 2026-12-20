// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/array.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

class String;
class Function;
class Struct;

namespace camel::core::rtdata {

class BytesObject;
class RefBox;
class Table;
class ForeignResourceObject;

} // namespace camel::core::rtdata

namespace camel::rt {

struct Site;

} // namespace camel::rt

namespace camel::rt::heap {

namespace detail {

using Object = ::camel::core::rtdata::Object;

/// The one ownership rule every runtime handle has: one pointer, a copy adds one count, a
/// destructor drops one, and a move transfers the pointer without touching the count. The
/// object a handle points at keeps its own lifetime through the count; a null handle owns
/// nothing.
class ValueHandle {
  public:
    ValueHandle() noexcept = default;

    explicit ValueHandle(Object *object) noexcept : object_(object) {}

    ValueHandle(const ValueHandle &other) noexcept : object_(other.object_) {
        if (object_ != nullptr) {
            object_->retainCount();
        }
    }

    ValueHandle(ValueHandle &&other) noexcept : object_(other.object_) { other.object_ = nullptr; }

    ValueHandle &operator=(const ValueHandle &other) noexcept {
        if (this != &other) {
            Object *replacement = other.object_;
            if (replacement != nullptr) {
                replacement->retainCount();
            }
            Object *previous = object_;
            object_          = replacement;
            if (previous != nullptr) {
                previous->releaseCount();
            }
        }
        return *this;
    }

    ValueHandle &operator=(ValueHandle &&other) noexcept {
        if (this != &other) {
            Object *previous = object_;
            object_          = other.object_;
            other.object_    = nullptr;
            if (previous != nullptr) {
                previous->releaseCount();
            }
        }
        return *this;
    }

    ~ValueHandle() {
        if (object_ != nullptr) {
            object_->releaseCount();
        }
    }

    /// The object this handle holds, or null. The handle owns one count of it while non-null.
    Object *object() const noexcept { return object_; }

    explicit operator bool() const noexcept { return object_ != nullptr; }

    /// Add one count for a second owner of the same object. This is what reading a handle out
    /// of a counted slot needs: the slot keeps its count and the returned handle takes its own.
    void retain() const noexcept {
        if (object_ != nullptr) {
            object_->retainCount();
        }
    }

  private:
    Object *object_ = nullptr;
};

static_assert(sizeof(ValueHandle) == sizeof(void *), "A runtime handle is one pointer");

/// Bridges a handle's underlying kernel value to the object its handle holds. The nine
/// underlying classes are forward-declared here; their casts are instantiated in handle.cpp,
/// so this header does not pull in every value class.
template <typename T> struct Access {
    static T *from(Object *object) noexcept;
    static Object *to(T *value) noexcept;
};

} // namespace detail

#define CAMEL_RT_HEAP_HANDLE(NAME, UNDERLYING)                                                     \
    class NAME : public detail::ValueHandle {                                                      \
      public:                                                                                      \
        using Underlying                    = UNDERLYING;                                          \
        static constexpr bool kIsHeapHandle = true;                                                \
        NAME() noexcept                     = default;                                             \
        explicit NAME(Underlying *value) noexcept                                                  \
            : ValueHandle(detail::Access<Underlying>::to(value)) {}                                \
        Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }    \
    }

CAMEL_RT_HEAP_HANDLE(Str, ::String);
CAMEL_RT_HEAP_HANDLE(Bytes, ::camel::core::rtdata::BytesObject);
CAMEL_RT_HEAP_HANDLE(Error, ::Struct);
CAMEL_RT_HEAP_HANDLE(Foreign, ::camel::core::rtdata::ForeignResourceObject);

#undef CAMEL_RT_HEAP_HANDLE

/// A handle to a heap array. The element type is the one at/ set read and write; the handle
/// itself holds the array object, which keeps its own count.
template <typename T> class Array : public detail::ValueHandle {
  public:
    using Underlying                    = ::Array;
    static constexpr bool kIsHeapHandle = true;

    Array() noexcept = default;

    explicit Array(Underlying *value) noexcept
        : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }
};

template <typename R, typename... A> class Fn : public detail::ValueHandle {
  public:
    using Underlying                    = ::Function;
    static constexpr bool kIsHeapHandle = true;

    Fn() noexcept = default;

    explicit Fn(Underlying *value) noexcept : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }
};

template <typename T> class RefBox : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::RefBox;
    static constexpr bool kIsHeapHandle = true;

    RefBox() noexcept = default;

    explicit RefBox(Underlying *value) noexcept
        : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }
};

template <typename K, typename V> class Map : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::Table;
    static constexpr bool kIsHeapHandle = true;

    Map() noexcept = default;

    explicit Map(Underlying *value) noexcept : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }
};

template <typename K> class Set : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::Table;
    static constexpr bool kIsHeapHandle = true;

    Set() noexcept = default;

    explicit Set(Underlying *value) noexcept : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }
};

namespace detail {

/// How a scalar or handle element crosses the slot boundary. A scalar is stored in its slot
/// representation; a handle is stored as its raw object pointer and reading it back adds the
/// count the returned handle holds.
template <typename T, typename = void> struct SlotAccess {
    static_assert(
        std::is_trivially_copyable_v<T>,
        "An array element is a scalar or a runtime handle; another aggregate is boxed first");

    static T read(slot_t slot) { return ::camel::core::rtdata::fromSlot<T>(slot); }

    static slot_t write(const T &value) { return ::camel::core::rtdata::toSlot(value); }
};

template <typename T> struct SlotAccess<T, std::enable_if_t<T::kIsHeapHandle>> {
    using Underlying = typename T::Underlying;

    static T read(slot_t slot) {
        Underlying *raw = ::camel::core::rtdata::fromSlot<Underlying *>(slot);
        T handle(raw);
        handle.retain();
        return handle;
    }

    static slot_t write(const T &handle) {
        if (!handle) {
            return ::NullSlot;
        }
        return ::camel::core::rtdata::toSlot(handle.get());
    }
};

[[noreturn]] void indexOutOfRange(const Site &site, int64_t index, size_t length);

/// The single place an update decides whether it may write the array it was given or has to
/// give the caller a copy. The caller has already checked the index.
::Array *setElement(::Array *array, size_t index, slot_t value);

} // namespace detail

/// Read one element of a rank-one array, with the index check at the call site and the fault
/// entry out of line. `site` is the program's location for the access; an out-of-range index
/// reports the same three values the interpreter's index check reports.
template <typename T> T at(const Array<T> &array, int64_t index, const Site &site) {
    ::Array *value      = array.get();
    const size_t length = value != nullptr ? value->size() : 0;
    if (index < 0 || static_cast<size_t>(index) >= length) {
        detail::indexOutOfRange(site, index, length);
    }
    return detail::SlotAccess<T>::read(value->getSlot(static_cast<uint64_t>(index)));
}

/// Update one element of a rank-one array. The array is passed by value, so an lvalue call
/// raises its count and makes the update copy; a moved-in array whose count is one is written
/// in place. The returned handle is the value the caller must keep.
template <typename T> Array<T> set(Array<T> array, int64_t index, T value, const Site &site) {
    ::Array *raw        = array.get();
    const size_t length = raw != nullptr ? raw->size() : 0;
    if (index < 0 || static_cast<size_t>(index) >= length) {
        detail::indexOutOfRange(site, index, length);
    }
    const slot_t slot = detail::SlotAccess<T>::write(value);
    ::Array *result   = detail::setElement(raw, static_cast<size_t>(index), slot);
    if (result == raw) {
        return array;
    }
    return Array<T>(result);
}

} // namespace camel::rt::heap