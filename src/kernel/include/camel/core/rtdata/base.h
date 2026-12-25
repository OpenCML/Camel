// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/utils/number_text.h"
#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/slot.h"
#include "camel/core/type.h"
#include "camel/utils/brpred.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring> // for std::memcpy
#include <format>
#include <functional>
#include <limits>
#include <ostream>
#include <string>
#include <string_view>
#include <typeinfo>

namespace camel::core::mm {
class Block;
}

namespace camel::core::rtdata {

/// Where an object's storage comes from. A region owns the objects it holds, so their header
/// starts with the region flag and no count; static storage owns the values it holds without a
/// count and no region flag -- an arena for its whole life, or a program's static area, which its
/// graph traces and whose collector reclaims them. The constructor
/// receives the source explicitly from the entry that allocates the storage, so a child allocated
/// on the counted heap while another object is constructed remains counted. There is no ambient
/// construction state.
enum class MemorySource : uint8_t { Counted, Region, Static };

/// A new value's slots start empty. A setter reads the slot it replaces to release the reference
/// it held, and the allocator may hand back memory that held a dead object; filling the slots
/// before any setter runs keeps a fresh object from reading that memory
/// (rtdata/variant.cpp#Variant::set).
inline void initializeSlots(slot_t *slots, size_t count) noexcept {
    std::fill(slots, slots + count, NullSlot);
}

/// The kinds of value the design names (section 1.3), one byte in the object header: what a
/// release and a copy read instead of a virtual call, and what a size lookup goes by -- the kind
/// names the class, and the class's `sizeof` is the first half of every answer (mm/value_size.cpp).
enum class ValueKind : uint8_t {
    Unknown = 0,           ///< nothing set it yet
    String,                ///< immutable UTF-8, inline or pointing at a data block
    Bytes,                 ///< a byte string, inline under 256 bytes
    ArrayData,             ///< an array of pure-data elements: inline bytes or one block
    ArraySlots,            ///< an array whose elements are slots holding counted values
    SlotStore,             ///< the store a slot array's elements live in (today's FixedArray)
    Tuple,                 ///< type pointer, field count, slots
    Struct,                ///< the tuple layout with named fields
    Enum,                  ///< a tagged union (today's Variant)
    Function,              ///< a function value: target, capture types, captures inline
    Ref,                   ///< the box a `Ref<T>` handle points at
    Table,                 ///< a map or a set: a persistent B-tree of node objects
    Complex,               ///< a boxed complex number
    Foreign,               ///< an external object: a descriptor and a payload
    Stream,                ///< a stream value (the stream core's own)
    Json,                  ///< a module's own value: `JsonValue`
    OptimizerState,        ///< a module's own value: `OptimizerStateObject`
    Model,                 ///< a module's own value: `ModelValue`
    Rule,                  ///< a module's own value: `RuleObject`
    Proof,                 ///< a module's own value: `ProofObject`
    GraphHandle,           ///< a module's own value: the graph module's `Handle`
    StaticFunction,        ///< a compile-time function value over a draft graph
    StaticProgramFunction, ///< a function value naming a published program's graph
};

/// State the size a value of `kind` is allocated with (defined in mm/value_size.cpp together with
/// the table the sweep reads). Called from the constructor that makes a value.
void noteKindSize(ValueKind kind, uint32_t size) noexcept;

class Object;

/// One release's worklist: every child whose count drops to zero is queued, and the caller
/// releases each in turn without recursion, so a chain of any length takes no stack.
struct ReleaseQueue;

/// Drop one holder's count from `object`; when it reaches zero and `queue` is present, queue it
/// for release. A null queue is the collector's sweep and the check mode: the count is dropped,
/// the value is not released (its memory belongs to the collection that is sweeping it).
void dropCountedReference(Object *object, ReleaseQueue *queue) noexcept;

/// Marks `object` and every counted value its references reach as shared (the same walk a handoff
/// uses). Used when a reference is stored into a container that is already shared, so a shared
/// container's contents are always shared and a later handoff walk may stop at the container.
void markSharedTree(Object *object, const camel::core::type::Type *type) noexcept;

/// Whether a count that reaches zero releases the value on the spot (`CollectorMode::Count`).
/// While the collector owns lifetimes this is false.
bool releaseValuesAtZero() noexcept;

struct RefTraceInfo {
    static constexpr size_t npos = std::numeric_limits<size_t>::max();

    const Object *owner                      = nullptr;
    const camel::core::type::Type *ownerType = nullptr;
    const camel::core::type::Type *slotType  = nullptr;
    std::string_view ownerKind               = {};
    std::string_view slotName                = {};
    size_t slotIndex                         = npos;

    bool hasSlotIndex() const { return slotIndex != npos; }

    std::string describe() const {
        std::string out;
        if (!ownerKind.empty()) {
            out += ownerKind;
        } else {
            out += "Object";
        }

        if (owner) {
            out += std::format("@{}", static_cast<const void *>(owner));
        }

        if (hasSlotIndex()) {
            out += std::format("[{}]", slotIndex);
        }
        if (!slotName.empty()) {
            out += ".";
            out += slotName;
        }
        if (slotType) {
            out += ":";
            out += slotType->toString();
        }
        return out;
    }
};

class Object {
  public:
    using RefRelocator =
        std::function<Object *(Object *, const camel::core::type::Type *, const RefTraceInfo &)>;

    virtual ~Object() = default;

    Object() noexcept = default;
    /// A value names its kind where it is made, and states the fixed size of that kind -- the
    /// `sizeof` of the class that answers it. A release derives the size from the kind and, for a
    /// kind whose payload varies, from that value's own fields (mm/value_size.cpp, `sizeForFree`);
    /// nothing is recorded per object. Stating the size from the constructor that makes the value
    /// keeps the table exact -- no registry that could lag behind a class or run in the wrong
    /// order, and no class that has to be remembered somewhere else. `source` says whether the
    /// storage is owned by a region; the constructor setting the header is the same one the
    /// allocation entry uses, so a region's inline children and a counted child allocated during
    /// construction don't share an ambient flag.
    explicit Object(
        ValueKind kind, uint32_t kindSize, MemorySource source = MemorySource::Counted) noexcept
        : kind_(static_cast<uint8_t>(kind)) {
        setMemorySource(source);
        noteKindSize(kind, kindSize);
    }

    /// The kind this value was made with.
    ValueKind kind() const noexcept { return static_cast<ValueKind>(kind_); }
    /// For a kind whose layout is decided after construction (an array that may hold slots or
    /// bytes), the one place that knows which sets it.
    void setKind(ValueKind kind) noexcept { kind_ = static_cast<uint8_t>(kind); }

    /// The value's count, in the three states of the object header (design: value representation,
    /// section 1.2, the encoding Lean 4 uses). A value is made with one holder, the thread that
    /// made it: `count_ > 0` is the holders it has before the shared mark, and `count_ < 0` means
    /// the value was marked shared, `|count_|` being the number of holders. `count_ == 0` means the
    /// value is not counted at all (a static value, a type, an object of the graph or the meta
    /// space), and the operations do nothing.
    /// Every change and every read is an atomic operation, including while the count is positive:
    /// a range frame or a late handoff mark can reach a value another thread is already giving
    /// back, so a plain positive add or sub would race with that give-back even before the sign
    /// flip. All three states therefore change by compare-and-exchange on this one header, and
    /// only the thread that reaches zero records it and returns true.
    int32_t loadCount() const noexcept {
        return std::atomic_ref<int32_t>(const_cast<int32_t &>(count_))
            .load(std::memory_order_relaxed);
    }
    int32_t count() const noexcept { return loadCount(); }
    bool countIsZero() const noexcept { return loadCount() == 0; }
    bool countIsShared() const noexcept { return loadCount() < 0; }

    /// Whether this object is a frame whose slots hold the producer reference the plan's count
    /// gives back at a value's last use (design: value representation, section 1.4). The bit lives
    /// in the object header's spare flag and changes no size; a frame without it keeps the count
    /// behaviour it had before holding counts (fvm and JIT, and prl outside count mode).
    bool holdsCountsInFrame() const noexcept { return (flags_ & kFlagFrameHoldsCounts) != 0; }
    void markHoldsCountsInFrame() noexcept {
        flags_ = static_cast<uint8_t>(flags_ | kFlagFrameHoldsCounts);
    }

    /// Whether this frame took the references its closure capture slots hold. An indirect tail
    /// call releases the caller's function value before the target frame runs; the target frame
    /// takes the counted captures from that function's tuple and gives them back when it ends.
    bool ownsClosureCapturesInFrame() const noexcept {
        return (flags_ & kFlagFrameOwnsClosureCaptures) != 0;
    }
    void markClosureCapturesOwnedInFrame() noexcept {
        flags_ = static_cast<uint8_t>(flags_ | kFlagFrameOwnsClosureCaptures);
    }
    void clearClosureCapturesOwnedInFrame() noexcept {
        flags_ = static_cast<uint8_t>(flags_ & ~kFlagFrameOwnsClosureCaptures);
    }

    /// Whether this object belongs to a value region. A region owns the objects it holds: they
    /// have no holder count, and the region releases their children when it is reset or destroyed.
    bool isRegionObject() const noexcept { return (flags_ & kFlagRegion) != 0; }
    void markRegionObject() noexcept {
        count_ = 0;
        flags_ = static_cast<uint8_t>(flags_ | kFlagRegion);
    }

    /// Whether this object's allocation is tracked by the allocation readings (a counted value the
    /// value heap made). The flag is read by the release path and does not change the count.
    bool isCountedAllocation() const noexcept { return (flags_ & kFlagCountedAllocation) != 0; }
    void markCountedAllocation() noexcept {
        flags_ = static_cast<uint8_t>(flags_ | kFlagCountedAllocation);
    }

    /// Holds one child from a container this object owns. A counted container may not hold a
    /// region object: the counted container would keep a holder of an object whose region owns
    /// its lifetime. Region containers hold their region children without a count (the region
    /// releases them); children outside the region still take a count.
    void retainChild(Object *child, const camel::core::type::Type *childType = nullptr) noexcept {
        if (child == nullptr) {
            return;
        }
        if (child->isRegionObject()) {
            ASSERT(
                isRegionObject(),
                "A region object cannot be retained by a counted container: the object belongs to "
                "its region, not to a count the container can drop");
            return;
        }
        if (countIsShared()) {
            // A shared container must contain only shared values: a value put into it after the
            // handoff that made it shared is still private, and a later handoff walk stops at the
            // container and would never mark it. Mark the stored value and everything below it
            // here, before another task can obtain the container.
            if (childType != nullptr) {
                markSharedTree(child, childType);
            } else {
                child->markSharedCount();
            }
        }
        child->retainCount();
    }

    /// One holder more.
    void retainCount() noexcept {
        auto shared = std::atomic_ref<int32_t>(count_);
        int32_t now = shared.load(std::memory_order_relaxed);
        while (true) {
            if (now > 0) {
                if (shared.compare_exchange_weak(now, now + 1, std::memory_order_relaxed)) {
                    return;
                }
                continue;
            }
            if (now < 0) {
                if (shared.compare_exchange_weak(now, now - 1, std::memory_order_relaxed)) {
                    return;
                }
                continue;
            }
            return;
        }
    }

    /// One holder less. Returns true when this drop is the one that reached zero (and records it
    /// in the header for the check mode, design section 2.5). Release code queues the value; the
    /// collector and the check mode drop the count without releasing the value.
    bool dropCount() noexcept {
        auto shared = std::atomic_ref<int32_t>(count_);
        int32_t now = shared.load(std::memory_order_relaxed);
        while (true) {
            if (now > 1) {
                if (shared.compare_exchange_weak(now, now - 1, std::memory_order_relaxed)) {
                    return false;
                }
                continue;
            }
            if (now == 1) {
                if (shared.compare_exchange_weak(now, 0, std::memory_order_acq_rel)) {
                    flags_ = static_cast<uint8_t>(flags_ | kFlagCountZero);
                    return true;
                }
                continue;
            }
            if (now < 0) {
                if (shared.compare_exchange_weak(now, now + 1, std::memory_order_acq_rel)) {
                    if (now == -1) {
                        flags_ = static_cast<uint8_t>(flags_ | kFlagCountZero);
                        return true;
                    }
                    return false;
                }
                continue;
            }
            return false;
        }
    }

    /// One holder less. While the collector still traces values it owns their lifetime
    /// (design section 5, V2); only `CollectorMode::Count` releases on the spot, through
    /// `release` and the worklist it starts.
    void releaseCount() noexcept {
        if (dropCount() && releaseValuesAtZero()) {
            release();
        }
    }

    /// Release this value and everything whose last count it held. Called when the value is
    /// already at zero; the worklist in rtdata/release.cpp does the rest of the chain.
    void release() noexcept;

    /// Drop this value's child counts once. The collector's sweep and an explicit release both
    /// call this; the flag makes the drop idempotent, so an object already dropped by a
    /// container that replaced its storage is not dropped again when the sweep reaches it.
    void dropReferences(ReleaseQueue *queue) noexcept {
        if ((flags_ & kFlagRefsReleased) != 0) {
            return;
        }
        flags_ = static_cast<uint8_t>(flags_ | kFlagRefsReleased);
        releaseReferences(queue);
    }

    /// Marks the count shared. Which of the values this one holds travel with it is the kind's
    /// answer (design section 2.3, `markShared` beside the kind).
    /// The sign flip is itself a compare-and-exchange on the header: a fork can mark a value while
    /// another holder is already changing a shared count, and a load followed by a plain write
    /// would both lose that change and race with it. A count already negative is left alone.
    void markSharedCount() noexcept {
        auto shared = std::atomic_ref<int32_t>(count_);
        int32_t now = shared.load(std::memory_order_relaxed);
        while (now > 0) {
            if (shared.compare_exchange_weak(now, -now, std::memory_order_relaxed)) {
                return;
            }
        }
    }

    /// The count reached zero at some point: the check mode's "released too early" side.
    bool countZeroRecorded() const noexcept { return (flags_ & kFlagCountZero) != 0; }

    /// Whether the collector marked this object in the cycle under way. Every object a collection
    /// marks answers here -- a value, a `Program`, a `GCGraph` -- so one bit in the object covers
    /// all of them.
    bool marked() const noexcept { return (flags_ & kFlagMarked) != 0; }
    void mark() noexcept { flags_ = static_cast<uint8_t>(flags_ | kFlagMarked); }
    void unmark() noexcept { flags_ = static_cast<uint8_t>(flags_ & ~kFlagMarked); }

    virtual bool
    equals(const Object *other, const camel::core::type::Type *type, bool deep = false) const = 0;
    virtual Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const                                                    = 0;
    virtual void print(std::ostream &os, const camel::core::type::Type *type) const = 0;

    virtual void finalize() noexcept {}
    /// Finalizes this value once. A value can be finalized by the collector that sweeps it or by a
    /// release that reaches its last holder; the flag makes the two paths agree on one
    /// finalization.
    void finalizeOnce() noexcept {
        if ((flags_ & kFlagFinalized) != 0) {
            return;
        }
        flags_ = static_cast<uint8_t>(flags_ | kFlagFinalized);
        finalize();
    }
    /// Drops the counts this value holds for its children. Implemented by each value kind next to
    /// the fields that say what the children are; it never frees a child (`release` does that
    /// through the queue).
    virtual void releaseReferences(ReleaseQueue *queue) noexcept { (void)queue; }
    /// Releases what is outside the value (data blocks, foreign resources) at the end of its
    /// life. The collector's finalizer defers these while it holds the allocator lock; an
    /// explicit release calls this directly.
    virtual void releaseExternal() noexcept {}
    /// The data block this value holds (core/mm/block.h), or null when its data is inline or in
    /// the collected heap. The collector reads it when it measures the live base: a block held by
    /// a value can be released only by a collection, and a block reached through several views is
    /// counted once, by its identity (gen.cpp, sweepOldGen; mm/alloc/allocator.h, noteBlockHeld).
    virtual camel::core::mm::Block *heldBlock() const noexcept { return nullptr; }
    virtual void updateRefs(const RefRelocator &relocate, const camel::core::type::Type *type) = 0;

    /// Read-only walk of the references `updateRefs` enumerates. The collector's relocator may move
    /// a child, so `updateRefs` writes every reference back; a walk that only marks what it reaches
    /// must not write a table another thread reads. The default reuses `updateRefs` with an
    /// identity relocator, and `updateRefs` writes only a reference the relocator changed, so no
    /// store happens; a kind that must stop at a graph-space child overrides this.
    using RefVisitor =
        std::function<void(Object *, const camel::core::type::Type *, const RefTraceInfo &)>;
    virtual void visitRefs(const RefVisitor &visit, const camel::core::type::Type *type) {
        updateRefs(
            [&visit](
                Object *object,
                const camel::core::type::Type *slotType,
                const RefTraceInfo &info) {
                if (object != nullptr) {
                    visit(object, slotType, info);
                }
                return object;
            },
            type);
    }

    template <typename T>
    static T *clone(
        const T *obj, camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) {
        if (!obj) {
            return nullptr;
        }
        return static_cast<T *>(obj->clone(allocator, type, deep));
    }

    /// The debug build's allocation site and owning thread (design section 1.2); zero until the
    /// value factory sets them. The shipping build has no fields to hold them and reports zero.
    void recordAllocationSite(uint32_t site, uint32_t thread) noexcept {
#ifndef NDEBUG
        debugSite_   = site;
        debugThread_ = thread;
#else
        (void)site;
        (void)thread;
#endif
    }
    uint32_t allocationSite() const noexcept {
#ifndef NDEBUG
        return debugSite_;
#else
        return 0;
#endif
    }
    uint32_t owningThread() const noexcept {
#ifndef NDEBUG
        return debugThread_;
#else
        return 0;
#endif
    }

  private:
    void setMemorySource(MemorySource source) noexcept {
        if (source == MemorySource::Region) {
            count_ = 0;
            flags_ = static_cast<uint8_t>(flags_ | kFlagRegion);
        } else if (source == MemorySource::Static) {
            count_ = 0;
        }
    }

    enum : uint8_t {
        /// The count reached zero (design section 2.5: the check mode reports a value the tracer
        /// still
        /// reached after its count had gone to zero).
        kFlagCountZero = 0x01,
        /// The collector's mark (see `marked()`).
        kFlagMarked = 0x02,
        /// dropReferences has run: the child counts are no longer this value's to drop.
        kFlagRefsReleased = 0x04,
        /// finalize has run for this value (see `finalizeOnce`).
        kFlagFinalized = 0x08,
        /// The object is a frame whose slots hold the plan's producer reference until that row
        /// returns it (`holdsCountsInFrame`).
        kFlagFrameHoldsCounts = 0x10,
        /// The object belongs to a value region: its count is zero and the region owns it.
        kFlagRegion = 0x20,
        /// The allocation readings count this object's allocation; its release drops the live
        /// reading once.
        kFlagCountedAllocation = 0x40,
        /// The frame holds a reference for each counted capture in its closure ports that it took
        /// when an indirect tail call replaced its caller (`ownsClosureCapturesInFrame`).
        kFlagFrameOwnsClosureCaptures = 0x80,
    };

    // The object's own header (design section 1.2), after the vtable pointer: 8 bytes. `kind` is
    // how a release, a copy and a comparison can find what the value holds without a virtual call
    // (design section 1.5), and it is also what a size lookup goes by; `aux` is each kind's own
    // small field (a rank, a tag). No size is recorded here: a release derives it from the kind.
    int32_t count_ = 1;
    uint8_t kind_  = 0;
    uint8_t flags_ = 0;
    uint16_t aux_  = 0;
#ifndef NDEBUG
    // The allocation site (a number the check mode names a report by) and the thread that made the
    // value (a count changed from another thread is a defect the prl tests assert against: design
    // section 2.3). Filled by the value factory; zero until something sets them.
    uint32_t debugSite_   = 0;
    uint32_t debugThread_ = 0;
#endif
};

/// Releases the counted children and the external resources of the region objects named by
/// `objects`, without freeing the objects themselves; the region frees their memory after this.
/// A counted child that reaches zero is released through the ordinary release worklist.
void releaseRegionObjects(Object *const *objects, size_t count) noexcept;

// The value's public header is the 16 bytes of the design: the vtable pointer and the 8-byte word
// above. A size recorded per object is not part of it -- the release derives the size from the kind
// and the value's own fields (mm/value_size.cpp) -- so this is the assertion any growth of the
// header has to get past, and a fix for a class that wants more turns to a field of that class.
#ifndef NDEBUG
// The check mode adds the allocation site and the thread that made the value.
static_assert(sizeof(Object) == 24, "the value header is 16 bytes plus the check mode's 8");
#else
static_assert(sizeof(Object) == 16, "the value header is 16 bytes");
#endif

template <typename T, typename U> inline bool isOfSameCls(const T *a, const U *b) noexcept {
    if (!a || !b)
        return false;
    // Fast path: the same vtable means the same class.
    auto vptrA = *reinterpret_cast<void *const *>(a);
    auto vptrB = *reinterpret_cast<void *const *>(b);
    if (vptrA == vptrB) {
        return true;
    }
    // Modules are loaded with RTLD_LOCAL, and a class whose virtual functions are all inline
    // (no key function, e.g. String) gets a private vtable copy in each module that constructs
    // it. Different vtables therefore do not prove different classes; compare dynamic types.
    return typeid(*a) == typeid(*b);
}

constexpr Object *NullRef = nullptr;

} // namespace camel::core::rtdata

namespace camel::core::mm {


} // namespace camel::core::mm

namespace camel::core::rtdata {

template <typename T> constexpr slot_t toSlot(const T &value) noexcept {
    static_assert(sizeof(T) <= sizeof(slot_t), "T too large for slot");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");

    if constexpr (std::is_same_v<T, slot_t>) {
        return value;
    } else if constexpr (std::is_pointer_v<T>) {
        // Convert pointer -> integer before storing into slot_t.
        return static_cast<slot_t>(reinterpret_cast<std::uintptr_t>(value));
    } else {
        if constexpr (sizeof(T) == sizeof(slot_t)) {
            return std::bit_cast<slot_t>(value);
        } else {
            // For values smaller than slot_t: keep the low bytes and zero the rest.
            slot_t tmp{};
            std::memcpy(&tmp, &value, sizeof(T));
            return tmp;
        }
    }
}

// A slot_t that came from a wider value keeps its sign in the high half (0xfffffffffffffffd), while
// an i32 that `i32` arithmetic produced is written low-bytes-only by toSlot (0x00000000fffffffd):
// one -3 with two encodings. The specialization key hashes the whole word, so it counts them as two
// keys, and any reader that compares the whole slot word reads an encoding instead of a number.
// Narrowing at the write keeps one value one encoding; every other type keeps its bytes, because a
// type that fills its slot (i64, f64) already has as many bits as the word holds.
inline slot_t narrowSlotByType(camel::core::type::TypeCode code, slot_t raw) noexcept {
    switch (code) {
    case camel::core::type::TypeCode::Int8:
        return toSlot<int8_t>(static_cast<int8_t>(static_cast<uint8_t>(raw)));
    case camel::core::type::TypeCode::Int16:
        return toSlot<int16_t>(static_cast<int16_t>(static_cast<uint16_t>(raw)));
    case camel::core::type::TypeCode::Int32:
        return toSlot<int32_t>(static_cast<int32_t>(static_cast<uint32_t>(raw)));
    case camel::core::type::TypeCode::UInt8:
        return toSlot<uint8_t>(static_cast<uint8_t>(raw));
    case camel::core::type::TypeCode::UInt16:
        return toSlot<uint16_t>(static_cast<uint16_t>(raw));
    case camel::core::type::TypeCode::UInt32:
        return toSlot<uint32_t>(static_cast<uint32_t>(raw));
    case camel::core::type::TypeCode::Bool:
        // A Bool is its low bit; upper bits (a setcc result before they are cleared, a value
        // captured wide) are not part of the value. Narrowing at the write keeps one encoding
        // so a reader that takes the byte and one that takes the whole word agree.
        return raw & 1;
    default:
        return raw;
    }
}

template <typename T> constexpr T fromSlot(slot_t slot_value) noexcept {
    static_assert(sizeof(T) <= sizeof(slot_t), "T too large for slot");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially_copyable");

    GUARD(
        slot_value != DeadSlot,
        std::format(
            "Accessing uninitialized slot: the slot was never written, and reading it as a "
            "{}-byte value would take the fill pattern for data",
            sizeof(T)));

    if constexpr (std::is_same_v<T, slot_t>) {
        return slot_value;
    } else if constexpr (std::is_pointer_v<T>) {
        return reinterpret_cast<T>(static_cast<std::uintptr_t>(slot_value));
    } else {
        if constexpr (sizeof(T) == sizeof(slot_t)) {
            return std::bit_cast<T>(slot_value);
        } else {
            T tmp{};
            std::memcpy(&tmp, &slot_value, sizeof(T));
            return tmp;
        }
    }
}

using Int8    = int8_t;
using Int16   = int16_t;
using Int32   = int32_t;
using Int64   = int64_t;
using UInt8   = uint8_t;
using UInt16  = uint16_t;
using UInt32  = uint32_t;
using UInt64  = uint64_t;
using Int     = Int64;
using Float32 = float;
using Float64 = double;
using Float   = Float64;
using Bool    = bool;

/// The text of a bf16 or an f16 slot, by the one float text rule (camel/core/rtdata/half.h,
/// `halfText`): the shortest text that reads back as the same element of the type. The slot holds
/// the type's 16-bit pattern in the low half; `code` says which of the two types it is. A path
/// that has a slot and its type calls this rather than widening to f32 first, or the value would
/// print by f32's rule (`0.100097656` for bf16 `0.1`).
inline std::string halfValueText(slot_t data, camel::core::type::TypeCode code) {
    const uint16_t bits = camel::core::rtdata::halfBitsOfSlot(data);
    return code == camel::core::type::TypeCode::BFloat16
               ? camel::core::rtdata::halfText(camel::core::rtdata::BFloat16::fromBits(bits))
               : camel::core::rtdata::halfText(camel::core::rtdata::Float16::fromBits(bits));
}

/// The f32 a bf16 or an f16 slot widens to, exactly. A path that formats the value through a
/// library (`format` hands floats to fmt) widens here and keeps `code` to say whose text a plain
/// placeholder writes (src/kernel/builtin/operators/float_format.h).
inline float halfValueFloat(slot_t data, camel::core::type::TypeCode code) {
    return code == camel::core::type::TypeCode::Float16
               ? camel::core::rtdata::halfToFloat<camel::core::rtdata::Float16>(data)
               : camel::core::rtdata::halfToFloat<camel::core::rtdata::BFloat16>(data);
}

/** Safe slot printing without dereferencing Object*; used by debug_trace and similar paths that
 * may
 * observe uninitialized values. */
inline void printSlotSafe(std::ostream &os, const slot_t data, camel::core::type::Type *t) {
    if (t->isGCTraced()) {
        if (data == NullSlot) {
            os << "null";
            return;
        }
        os << "<" << t->toString() << " at 0x" << std::hex << data << std::dec << ">";
        return;
    }
    // Non-reference types follow printSlot.
    switch (t->code()) {
    case camel::core::type::TypeCode::Int8:
        os << static_cast<int>(fromSlot<Int8>(data));
        break;
    case camel::core::type::TypeCode::Int16:
        os << static_cast<int>(fromSlot<Int16>(data));
        break;
    case camel::core::type::TypeCode::Int32:
        os << fromSlot<Int32>(data);
        break;
    case camel::core::type::TypeCode::Int64:
        os << fromSlot<Int64>(data);
        break;
    case camel::core::type::TypeCode::UInt8:
        os << static_cast<unsigned>(fromSlot<UInt8>(data));
        break;
    case camel::core::type::TypeCode::UInt16:
        os << static_cast<unsigned>(fromSlot<UInt16>(data));
        break;
    case camel::core::type::TypeCode::UInt32:
        os << fromSlot<UInt32>(data);
        break;
    case camel::core::type::TypeCode::UInt64:
        os << fromSlot<UInt64>(data);
        break;
    case camel::core::type::TypeCode::Float32:
        os << camel::utils::floatText(fromSlot<Float32>(data));
        break;
    case camel::core::type::TypeCode::Float64:
        os << camel::utils::floatText(fromSlot<Float64>(data));
        break;
    case camel::core::type::TypeCode::BFloat16:
    case camel::core::type::TypeCode::Float16:
        // The same text `printSlot` writes for the element (camel/core/rtdata/half.h): this path
        // must agree with it, or a frame log would print a value two ways.
        os << halfValueText(data, t->code());
        break;
    case camel::core::type::TypeCode::Bool:
        os << (fromSlot<Bool>(data) ? "true" : "false");
        break;
    case camel::core::type::TypeCode::Void:
        os << "null";
        break;
    case camel::core::type::TypeCode::Ref:
        os << "ref";
        break;
    default:
        os << std::format("<{}>", t->toString());
        break;
    }
}

/// Prints one value (rtdata/print.cpp). The composites (array, tuple, struct, enum, map and set)
/// are walked with an explicit stack there, so the depth of the data does not consume the native
/// stack; scalars and the remaining object-backed types are printed directly.
void printValue(std::ostream &os, slot_t data, camel::core::type::Type *t);

/// The identity text of a function value: which graph it stands for and how many captured slots it
/// carries (`Function(graph=…, tupleSlots=…)`). This is the graph view's text -- a DOT or JSON
/// label names the node, and which graph a constant stands for is part of naming it -- and it is
/// not the value's text: a program cannot observe which graph a function value came from, so
/// `printValue` writes the function's signature (design principles 5.2). Two questions, two entry
/// points, and neither borrows the other's text.
void printFunctionIdentity(std::ostream &os, slot_t data, const camel::core::type::Type *t);

/// The text of a value with a bound on arrays: an array with more than `arrayLimit` elements
/// prints as its type, address and length instead of its elements, at every depth of the value.
/// The frame log uses it so that enabling the Frame category on a program that builds a large
/// collection does not print that collection element by element on every read.
void printSlotCapped(
    std::ostream &os, slot_t data, camel::core::type::Type *t, size_t arrayLimit);

/// The text of a value as `println`, `string(x)` and a `{}` of `format` write it. A float has one
/// text, the shortest that reads back as the same number (camel::utils::floatText; design
/// principles 7.7), also as an element of an array, a tuple, a struct, a map or a set; for a bf16
/// or an f16 "the same number" is an element of that type (`halfValueText`, half.h).
inline void printSlot(std::ostream &os, const slot_t data, camel::core::type::Type *t) {
    printValue(os, data, t);
}

} // namespace camel::core::rtdata
