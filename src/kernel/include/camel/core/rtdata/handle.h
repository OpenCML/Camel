// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/array.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

class String;
class Function;
class Struct;
struct NativeFunctionTarget;

namespace camel::core::rtdata {

class BytesObject;
class RefBox;
class Table;
class ForeignResourceObject;
struct ForeignResourceDescriptor;

} // namespace camel::core::rtdata

namespace camel::runtime {
class GCGraph;
class Program;
enum class GraphId : uint32_t;
} // namespace camel::runtime

namespace camel::core::mm {
class RootHandle;
}

namespace camel::rt {

struct Site;

} // namespace camel::rt

namespace camel::rt::heap {

/// A value region: a stack-aligned inline buffer plus heap overflow blocks. Values made with a
/// region as their allocator belong to it: their header carries the region flag and no count, and
/// the region releases their children and external resources before it frees the memory.
///
/// A region is not copyable or movable. `reset` releases everything it holds and makes the region
/// reusable; the destructor does the same. Objects made in the region are valid only until then.
class Region final : public camel::core::mm::IAllocator {
  public:
    static constexpr size_t kInlineBytes = 4096;

    Region() noexcept;
    ~Region() override;
    Region(const Region &)            = delete;
    Region &operator=(const Region &) = delete;
    Region(Region &&)                 = delete;
    Region &operator=(Region &&)      = delete;

    void *alloc(size_t size, size_t align = alignof(slot_t)) override;
    void free(void *payload, size_t payloadSize) override;
    void reset() override;
    bool contains(void *ptr) const override;
    size_t available() const noexcept override;

    bool isRegionAllocator() const noexcept override { return true; }
    void noteRegionObject(camel::core::rtdata::Object *object, size_t bytes) override;

    /// The part of the inline buffer already handed out.
    size_t inlineUsed() const noexcept { return inlineUsed_; }
    /// The heap overflow blocks made so far and the bytes they hold.
    size_t heapBlockCount() const noexcept { return blocks_.size(); }
    size_t heapUsedBytes() const noexcept;
    /// The values the region holds, and the bytes their allocations requested.
    size_t objectCount() const noexcept { return objects_.size(); }
    size_t objectBytes() const noexcept { return objectBytes_; }
    /// All bytes handed out from the inline buffer and the overflow blocks.
    size_t usedBytes() const noexcept { return inlineUsed_ + heapUsedBytes(); }
    bool empty() const noexcept { return objects_.empty() && usedBytes() == 0; }

  private:
    struct HeapBlock {
        std::byte *data  = nullptr;
        size_t capacity  = 0;
        size_t alignment = 0;
        size_t used      = 0;
    };
    static constexpr size_t kNoBlock            = static_cast<size_t>(-1);
    static constexpr size_t kOverflowBlockBytes = 64 * 1024;

    alignas(64) std::byte inline_[kInlineBytes];
    std::byte *cursor_   = inline_;
    std::byte *end_      = inline_ + kInlineBytes;
    size_t currentBlock_ = kNoBlock;
    size_t inlineUsed_   = 0;
    size_t objectBytes_  = 0;
    bool inlinePoisoned_ = false;
    std::vector<HeapBlock> blocks_;
    std::vector<camel::core::rtdata::Object *> objects_;
};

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

    /// Give up this handle's count and return the object. The caller becomes its owner; the
    /// handle is empty afterwards and releases nothing for it.
    Object *take() noexcept {
        Object *object = object_;
        object_        = nullptr;
        return object;
    }

  private:
    friend class ::camel::core::mm::RootHandle;

    /// Follows a root that traces and relocates the object; the count stays this handle's own.
    void relocate(Object *object) noexcept { object_ = object; }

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

/// A counted value one C++ owner holds: the one rule every typed handle below follows. A handle
/// the runtime hands out with one reference is adopted by constructing this from its object; a
/// borrowed value is not a handle until one count is added for it. The value a function call
/// answers is the caller's, and this is what holds it.
using ValueHandle = detail::ValueHandle;

class Str : public detail::ValueHandle {
  public:
    using Underlying                    = ::String;
    static constexpr bool kIsHeapHandle = true;

    Str() noexcept = default;
    explicit Str(::String *value) noexcept : ValueHandle(detail::Access<::String>::to(value)) {}

    ::String *get() const noexcept { return detail::Access<::String>::from(object()); }

    /// A string made in `region`; the region owns it and releases its storage with the region.
    static Str make(Region &region, std::string_view text);
    /// The concatenation of two strings, made in `region`.
    static Str concat(Region &region, const Str &a, const Str &b);
};

class Bytes : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::BytesObject;
    static constexpr bool kIsHeapHandle = true;

    Bytes() noexcept = default;
    explicit Bytes(::camel::core::rtdata::BytesObject *value) noexcept
        : ValueHandle(detail::Access<::camel::core::rtdata::BytesObject>::to(value)) {}

    ::camel::core::rtdata::BytesObject *get() const noexcept {
        return detail::Access<::camel::core::rtdata::BytesObject>::from(object());
    }

    /// A bytes value made in `region`.
    static Bytes make(Region &region, std::string_view bytes);
};

class Error : public detail::ValueHandle {
  public:
    using Underlying                    = ::Struct;
    static constexpr bool kIsHeapHandle = true;

    Error() noexcept = default;
    explicit Error(::Struct *value) noexcept : ValueHandle(detail::Access<::Struct>::to(value)) {}

    ::Struct *get() const noexcept { return detail::Access<::Struct>::from(object()); }

    /// An error structure with kind, message and location, made in `region`.
    static Error make(
        Region &region, std::string_view kind, std::string_view message, std::string_view location);
};

class Foreign : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::ForeignResourceObject;
    static constexpr bool kIsHeapHandle = true;

    Foreign() noexcept = default;
    explicit Foreign(::camel::core::rtdata::ForeignResourceObject *value) noexcept
        : ValueHandle(detail::Access<::camel::core::rtdata::ForeignResourceObject>::to(value)) {}

    ::camel::core::rtdata::ForeignResourceObject *get() const noexcept {
        return detail::Access<::camel::core::rtdata::ForeignResourceObject>::from(object());
    }

    /// A foreign resource made in `region`; the region releases it when it resets.
    static Foreign
    make(Region &region, camel::core::rtdata::ForeignResourceDescriptor descriptor, void *resource);
};

namespace detail {

/// The element type the handle names for the typed form of a region array. A handle with no
/// mapping gets an untyped slot array; the typed overload accepts the ArrayType directly.
template <typename T> struct RegionElementType {
    static ::camel::core::type::Type *get() noexcept { return nullptr; }
};
template <> struct RegionElementType<int8_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::Int8(); }
};
template <> struct RegionElementType<int16_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::Int16(); }
};
template <> struct RegionElementType<int32_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::Int32(); }
};
template <> struct RegionElementType<int64_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::Int64(); }
};
template <> struct RegionElementType<uint8_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::UInt8(); }
};
template <> struct RegionElementType<uint16_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::UInt16(); }
};
template <> struct RegionElementType<uint32_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::UInt32(); }
};
template <> struct RegionElementType<uint64_t> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::UInt64(); }
};
template <> struct RegionElementType<float> {
    static ::camel::core::type::Type *get() noexcept {
        return ::camel::core::type::Type::Float32();
    }
};
template <> struct RegionElementType<double> {
    static ::camel::core::type::Type *get() noexcept {
        return ::camel::core::type::Type::Float64();
    }
};
template <> struct RegionElementType<bool> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::Bool(); }
};
template <> struct RegionElementType<Str> {
    static ::camel::core::type::Type *get() noexcept { return ::camel::core::type::Type::String(); }
};

} // namespace detail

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

    /// An array made in `region`, of `n` elements. The element type follows the handle's element;
    /// an unmapped element gets an untyped slot array.
    static Array make(Region &region, size_t n);
    /// An array made in `region` with an explicit ArrayType.
    static Array make(
        Region &region, const ::camel::core::type::ArrayType *arrayType, size_t n,
        bool zeroInit = false);
};

/// A handle to a heap tensor, whose element type the tensor itself states.
class Tensor : public detail::ValueHandle {
  public:
    using Underlying                    = ::Array;
    static constexpr bool kIsHeapHandle = true;

    Tensor() noexcept = default;

    /// Adopts an array the caller already owns a count of: the handle becomes its owner. This is
    /// the one construction form of the handle family; a borrowed input is shared through the
    /// named factory below, never guessed from the pointer's constness.
    explicit Tensor(Underlying *value) noexcept
        : ValueHandle(detail::Access<Underlying>::to(value)) {}

    /// Retains an array the caller only borrows, so the handle keeps its own count. Used when a
    /// kernel answers its input unchanged.
    static Tensor share(const Underlying *value) noexcept {
        Tensor handle(const_cast<Underlying *>(value));
        handle.retain();
        return handle;
    }

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }

    /// Gives up this handle's count and returns the array; the caller becomes its owner.
    Underlying *take() noexcept { return static_cast<Underlying *>(ValueHandle::take()); }
};

template <typename R, typename... A> class Fn : public detail::ValueHandle {
  public:
    using Underlying                    = ::Function;
    static constexpr bool kIsHeapHandle = true;

    Fn() noexcept = default;

    explicit Fn(Underlying *value) noexcept : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }

    /// A function value with an empty closure, made in `region`.
    static Fn make(
        Region &region, const camel::runtime::Program &program, camel::runtime::GCGraph *graph,
        const ::camel::core::type::Type *closureType);

    /// A native function value with an empty closure, made in `region`. Its target is the
    /// slot-interface entry, with the argument counts and optional environment it carries.
    static Fn makeNative(
        Region &region, const NativeFunctionTarget &target,
        const ::camel::core::type::Type *closureType);
};

template <typename T> class RefBox : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::RefBox;
    static constexpr bool kIsHeapHandle = true;

    RefBox() noexcept = default;

    explicit RefBox(Underlying *value) noexcept
        : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }

    /// A reference box made in `region`, holding `value`.
    static RefBox make(Region &region, const ::camel::core::type::Type *contentType, slot_t value);
};

template <typename K, typename V> class Map : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::Table;
    static constexpr bool kIsHeapHandle = true;

    Map() noexcept = default;

    explicit Map(Underlying *value) noexcept : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }

    /// An empty map table node made in `region`.
    static Map make(Region &region, size_t size = 0, size_t slotCount = 0);
};

template <typename K> class Set : public detail::ValueHandle {
  public:
    using Underlying                    = ::camel::core::rtdata::Table;
    static constexpr bool kIsHeapHandle = true;

    Set() noexcept = default;

    explicit Set(Underlying *value) noexcept : ValueHandle(detail::Access<Underlying>::to(value)) {}

    Underlying *get() const noexcept { return detail::Access<Underlying>::from(object()); }

    /// An empty set table node made in `region`.
    static Set make(Region &region, size_t size = 0, size_t slotCount = 0);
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

/// The region-making entry points for the values whose classes are only forward-declared here.
::Function *makeFunctionInRegion(
    Region &region, const camel::runtime::Program &program, camel::runtime::GCGraph *graph,
    const camel::core::type::Type *closureType);
::Function *makeNativeFunctionInRegion(
    Region &region, const NativeFunctionTarget &target, const camel::core::type::Type *closureType);
::camel::core::rtdata::RefBox *
makeRefBoxInRegion(Region &region, const camel::core::type::Type *contentType, slot_t value);
::camel::core::rtdata::Table *makeTableInRegion(Region &region, size_t size, size_t slotCount);

} // namespace detail

template <typename T>
Array<T> Array<T>::make(
    Region &region, const ::camel::core::type::ArrayType *arrayType, size_t n, bool zeroInit) {
    ::Array *raw =
        ::Array::createAt(std::source_location::current(), region, arrayType, n, zeroInit);
    return Array<T>(raw);
}

template <typename T> Array<T> Array<T>::make(Region &region, size_t n) {
    const ::camel::core::type::Type *element = detail::RegionElementType<T>::get();
    const ::camel::core::type::ArrayType *arrayType =
        element != nullptr ? ::camel::core::type::ArrayType::create(
                                 const_cast<::camel::core::type::Type *>(element))
                           : nullptr;
    return make(region, arrayType, n, true);
}

template <typename R, typename... A>
Fn<R, A...> Fn<R, A...>::make(
    Region &region, const camel::runtime::Program &program, camel::runtime::GCGraph *graph,
    const ::camel::core::type::Type *closureType) {
    return Fn<R, A...>(detail::makeFunctionInRegion(region, program, graph, closureType));
}

template <typename R, typename... A>
Fn<R, A...> Fn<R, A...>::makeNative(
    Region &region, const NativeFunctionTarget &target,
    const ::camel::core::type::Type *closureType) {
    return Fn<R, A...>(detail::makeNativeFunctionInRegion(region, target, closureType));
}

template <typename T>
RefBox<T>
RefBox<T>::make(Region &region, const ::camel::core::type::Type *contentType, slot_t value) {
    return RefBox<T>(detail::makeRefBoxInRegion(region, contentType, value));
}

template <typename K, typename V>
Map<K, V> Map<K, V>::make(Region &region, size_t size, size_t slotCount) {
    return Map<K, V>(detail::makeTableInRegion(region, size, slotCount));
}

template <typename K> Set<K> Set<K>::make(Region &region, size_t size, size_t slotCount) {
    return Set<K>(detail::makeTableInRegion(region, size, slotCount));
}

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

namespace detail {

/// Whether an unbox may take the box's fields without retaining them first: the sole holder's
/// box, or a region's box (the region owns it and will not free it here).
inline bool boxOwnsFieldsDirectly(const camel::core::rtdata::Object *boxed) noexcept {
    return boxed != nullptr && (boxed->count() == 1 || boxed->isRegionObject());
}

/// Releases a box whose fields an unbox took. A region object stays owned by its region.
inline void releaseTakenBox(camel::core::rtdata::Object *boxed) noexcept {
    if (boxed != nullptr && !boxed->isRegionObject()) {
        boxed->releaseCount();
    }
}

} // namespace detail

/// Boxes one aggregate value into a runtime object. The value's aggregate form decides the
/// object: a tuple or struct becomes a `Tuple` or `Struct` with one slot per field, an enum a
/// `Variant` with its variant's field slots, and `T?` / `T!` a nullable or fallible `Tuple` (a
/// null optional is the null pointer). Handle fields store their object pointer and take one
/// count; nested aggregates are boxed recursively. The translator emits one specialization per
/// generated aggregate type; ordinary callers use the one-argument or `Region` form below.
///
/// `allocator` is the source of the box object itself. Nested aggregates are boxed on the
/// counted heap, not the outer allocator, so a region object's construction may allocate
/// counted children that the region later drops.
template <typename T>
camel::core::rtdata::Object *box(const T &value, camel::core::mm::IAllocator &allocator);

/// Boxes `value` on the counted value heap. One sized allocation; the matching `unbox` takes
/// the fields directly when the box has one holder and copies them (retaining each handle) when
/// it is shared.
template <typename T> camel::core::rtdata::Object *box(const T &value) {
    return box<T>(value, camel::rt::detail::valueAllocator());
}

/// Boxes `value` into `region`; the box object belongs to the region, while its nested aggregate
/// fields are counted children of it.
template <typename T> camel::core::rtdata::Object *box(Region &region, const T &value) {
    return box<T>(value, region);
}

/// The inverse of `box`. The translator emits one specialization per generated aggregate type.
/// A null box is the null optional. No box or field is allocated by this operation.
template <typename T> T unbox(camel::core::rtdata::Object *boxed);

/// The box a recursive enum's field holds (a shared pointer), kept apart from the aggregate
/// `box` so that the generator can switch its recursive fields to this name before the heap
/// handles become `rt` at S6.
template <typename T, typename V> std::shared_ptr<T> boxShared(V &&value) {
    return std::make_shared<T>(std::forward<V>(value));
}

} // namespace camel::rt::heap