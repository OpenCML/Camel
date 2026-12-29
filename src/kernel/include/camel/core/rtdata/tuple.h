// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "base.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/view.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/pure.h"
#include "camel/utils/brpred.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <new>
#include <source_location>
#include <unordered_set>

namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

namespace camel::core::rtdata {
/// Defined in rtdata/tagged.cpp.
void printTaggedSlots(
    std::ostream &os, const slot_t *slots, const camel::core::type::TupleType *type);

namespace detail {
/// What a tuple value and its type disagreeing about the member count means, in one sentence.
///
/// The two counts are the same number stated twice -- the value's `size_` and the type's `size_` --
/// and nothing compared them, so a value and a type that disagree were traced by a loop that read
/// `codes[i]` past the end of the type's array: a garbage code that happens to be a traced kind
/// crashed at `typeAt(i)`, and one that is not a traced kind was skipped in silence and its
/// reference was never relocated (the stale pointer is
/// about). The trace stops here rather than reading on: a disagreeing
/// value is a memory-safety bug, and a guard that reports one and then reads anyway is worse than
/// no guard, because it turns "I know this is wrong" into a read that may be taken as data.
inline std::string membersBeyondTypeReading(
    const void *value, const type::TupleType *tupleType, size_t members) {
    return std::format(
        "Tuple trace: a tuple value ({}) has {} member(s) but its type declares {}; the collector "
        "trusts a value's static type, so this is a memory-safety bug and not a diagnostic "
        "question",
        value,
        members,
        tupleType->size());
}

/// Says, once per type, that a tuple value is described by a type that is not a tuple at all.
///
/// The same disagreement as above, produced the other way: a closure tuple described by the function
/// signature it belongs to has no member count to compare against, so `updateRefs` returns before
/// the walk and *every* member is left untraced. The poison check then reports a raw pointer kept
/// across a safepoint somewhere else, in a frame that never saw this tuple. Reported here because a
/// branch that cannot happen for a correct program is exactly where a wrong one goes quiet.
inline void
reportTupleHasNoTupleType(const void *value, const type::Type *type, size_t members) {
    static std::mutex mutex;
    static std::unordered_set<const type::Type *> said;
    std::lock_guard<std::mutex> lock(mutex);
    if (!said.insert(type).second) {
        return;
    }
    std::fprintf(
        stderr,
        "[camel] tuple trace: a tuple value (%p) has %zu member(s) but its type is not a tuple "
        "(type code %d); no member is traced or relocated\n",
        value,
        members,
        static_cast<int>(type->code()));
}
} // namespace detail
} // namespace camel::core::rtdata

class Tuple : public rtdata::Object {
  public:
    Tuple(const Tuple &)            = delete;
    Tuple &operator=(const Tuple &) = delete;

    /// What a compact element view carries; see Struct::ViewData.
    struct ViewData {
        const std::byte *bytes         = nullptr;
        const type::DataLayout *layout = nullptr;
        const type::Type *type         = nullptr;
        size_t stride                  = 0;
    };

    static constexpr uint32_t kViewFlag = 0x80000000u;

    /// The bytes a value of `slotCount` fields takes: the class and one slot a field.
    static size_t allocSize(size_t slotCount) noexcept {
        return sizeof(Tuple) + slotCount * sizeof(slot_t);
    }
    /// The bytes this value was allocated with.
    size_t allocatedSize() const noexcept { return allocSize(size()); }

    /// Create a Tuple instance.
    static Tuple *create(
        size_t slotCount, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current()) {
        return createAt(site, slotCount, allocator);
    }

    /// The sized factory with the caller's site; the slot area and its null fill stay here.
    static Tuple *createAt(
        const std::source_location &site, size_t slotCount,
        camel::core::mm::IAllocator &allocator) {
        return camel::rt::makeSizedAt<Tuple>(
            site,
            allocSize(slotCount),
            alignof(Tuple),
            [&](void *memory, camel::core::rtdata::MemorySource source) -> Tuple * {
                Tuple *t = new (memory) Tuple(slotCount, 0, source);
                rtdata::initializeSlots(t->data_, slotCount);
                return t;
            },
            allocator);
    }

    /// A tuple placed inside another value's allocation: the function value keeps its captures
    /// inline, after its own fields, and still hands callers the tuple view they know. The memory
    /// must be large enough for `allocSize(slotCount)` and aligned for this class.
    static Tuple *initInPlace(
        void *memory, size_t slotCount,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted) {
        Tuple *t = new (memory) Tuple(slotCount, 0, source);
        rtdata::initializeSlots(t->data_, slotCount);
        return t;
    }

    bool isView() const { return (size_ & kViewFlag) != 0; }
    const ViewData *viewData() const {
        return reinterpret_cast<const ViewData *>(
            reinterpret_cast<const std::byte *>(this) - sizeof(ViewData));
    }

    size_t size() const { return size_ & ~kViewFlag; }

    /// One field as the raw slot it is stored as, without the initialized check: a printer
    /// renders a value that may still be under construction (a collection a higher-order
    /// operator is filling) and shows its unwritten elements instead of aborting.
    slot_t slotAt(size_t index) const {
        if (CAMEL_UNLIKELY(index >= size())) {
            failField(index);
        }
        // A stored tuple is the common case and is one load; a view of compact bytes is read
        // out of line, so the read of a field is small enough to be inlined where it is made.
        if (!CAMEL_UNLIKELY(isView())) {
            return data_[index];
        }
        return slotAtView(index);
    }

  private:
    [[noreturn]] __attribute__((noinline, cold)) void failField(size_t index) const {
        GUARD(
            false,
            std::format(
                "Tuple field out of range: field {} of a tuple with {} fields",
                index,
                size()));
        __builtin_unreachable();
    }
    __attribute__((noinline)) slot_t slotAtView(size_t index) const {
        {
            const ViewData *view = viewData();
            if (view->layout->slotShaped) {
                // Every field is an 8-byte leaf: the bytes are slot data, so this is one load.
                return reinterpret_cast<const slot_t *>(view->bytes)[index];
            }
            const auto *tupleType = static_cast<const type::TupleType *>(view->type);
            GUARD(
                index < tupleType->size(),
                std::format(
                    "Tuple field out of range: field {} of the {} fields this view stores",
                    index,
                    tupleType->size()));
            const type::Type *fieldType = tupleType->typeAt(index);
            const std::byte *at = view->bytes + view->layout->fieldOffsets[index];
            if (fieldType->code() == type::TypeCode::Struct ||
                fieldType->code() == type::TypeCode::Tuple) {
                const type::DataLayout *layout = type::pureDataLayout(fieldType);
                GUARD(
                    layout != nullptr,
                    std::format(
                        "A compact field of type '{}' has a layout, and this one has none: the "
                        "field is stored by its bytes and cannot be read without them",
                        fieldType->toString()));
                return rtdata::pureViewOf(at, fieldType, layout, layout->size);
            }
            return rtdata::readPureScalar(at, fieldType->code());
        }
    }

  public:
    template <typename T> T get(size_t index) const {
        return rtdata::fromSlot<T>(slotAt(index));
    }

    template <typename T> void set(size_t index, T value) {
        GUARD(
            index < size(),
            std::format(
                "Tuple field out of range: a write at field {} of a tuple with {} fields",
                index,
                size()));
        const slot_t slot = rtdata::toSlot(value);
        if (type_ != nullptr && index < type_->size() &&
            type::isGCTraced(type_->typeAt(index)->code())) {
            rtdata::Object *old = rtdata::fromSlot<rtdata::Object *>(data_[index]);
            rtdata::Object *now = rtdata::fromSlot<rtdata::Object *>(slot);
            if (old != now) {
                if (now != nullptr) {
                    retainChild(now, type_->typeAt(index));
                }
                if (old != nullptr) {
                    old->releaseCount();
                }
            }
        }
        data_[index] = slot;
    }

    template <typename T> void set(size_t index, T value, const type::TupleType *tupleType) {
        GUARD(
            index < size(),
            std::format(
                "Tuple field out of range: a write at field {} of a tuple with {} fields",
                index,
                size()));
        GUARD(
            tupleType != nullptr && index < tupleType->size(),
            std::format(
                "TupleType is invalid for this write: the field is {} and the type passed "
                "describes {}",
                index,
                tupleType == nullptr ? std::string("no fields")
                                     : std::to_string(tupleType->size()) + " fields"));
        // A view is not a value: materialise it at the store boundary (see Struct::set). Only
        // an aggregate field can hold one, so the common scalar write pays no call.
        const type::Type *fieldType = tupleType->typeAt(index);
        slot_t slot                 = rtdata::toSlot(value);
        if (fieldType->code() == type::TypeCode::Struct ||
            fieldType->code() == type::TypeCode::Tuple) {
            slot = rtdata::materializeIfViewAt(std::source_location::current(), slot, fieldType);
        }
        // Debug builds: after materialisation, a view reaching the slot is an escape.
        CAMEL_ASSERT_NOT_VIEW(slot, fieldType, "tuple field");
        if (tupleType != nullptr) {
            type_ = tupleType;
        }
        if (fieldType != nullptr && type::isGCTraced(fieldType->code())) {
            rtdata::Object *old = rtdata::fromSlot<rtdata::Object *>(data_[index]);
            rtdata::Object *now = rtdata::fromSlot<rtdata::Object *>(slot);
            if (old != now) {
                if (now != nullptr) {
                    retainChild(now, fieldType);
                }
                if (old != nullptr) {
                    old->releaseCount();
                }
            }
        }
        data_[index] = slot;
    }

    /// The static type the fields were written through. A tuple written without a type carries
    /// none, and its reference fields are not counted: the runtime has no description to read.
    const type::TupleType *type() const noexcept { return type_; }
    void setType(const type::TupleType *type) noexcept { type_ = type; }

    slot_t *data() {
        GUARD(
            !isView(),
            "A compact element view has no slot array: its bytes belong to another value, so "
            "there are no slots here to hand out");
        return data_;
    }
    const slot_t *data() const {
        GUARD(
            !isView(),
            "A compact element view has no slot array: its bytes belong to another value, so "
            "there are no slots here to hand out");
        return data_;
    }

    /// Where the slot data of a real tuple begins: the end of this header (aggregate.h).
    static constexpr size_t slotDataOffset() noexcept { return sizeof(Tuple); }

    virtual bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override {
        GUARD(
            type != nullptr && type->code() == type::TypeCode::Tuple,
            std::format(
                "Type must be TupleType, and this call passed {}: the fields are read and "
                "written through the tuple type's field types",
                type == nullptr
                    ? std::string("none")
                    : "code " + std::to_string(static_cast<int>(type->code()))));
        if (!isOfSameCls(this, other))
            return false;

        const type::TupleType *tupleType = static_cast<const type::TupleType *>(type);
        const Tuple *otherTuple          = reinterpret_cast<const Tuple *>(other);
        if (size() != otherTuple->size() || size() != tupleType->size())
            return false;

        if (isView() || otherTuple->isView()) {
            rtdata::Object *left =
                isView() ? rtdata::materializeAggregate(
                               viewData()->bytes, type, camel::core::mm::autoSpace())
                         : const_cast<Tuple *>(this);
            rtdata::Object *right =
                otherTuple->isView()
                    ? rtdata::materializeAggregate(
                          otherTuple->viewData()->bytes, type, camel::core::mm::autoSpace())
                    : const_cast<Tuple *>(otherTuple);
            return left->equals(right, type, true);
        }

        auto codes          = tupleType->codes();
        const slot_t *dataA = data_;
        const slot_t *dataB = otherTuple->data_;

        if (deep) {
            // Deep compare: recurse for reference types; compare values directly for plain types.
            for (size_t i = 0; i < size(); ++i) {
                if (type::isGCTraced(codes[i])) {
                    const rtdata::Object *refA =
                        reinterpret_cast<const rtdata::Object *const *>(dataA)[i];
                    const rtdata::Object *refB =
                        reinterpret_cast<const rtdata::Object *const *>(dataB)[i];
                    if (refA == refB)
                        continue;
                    // A reference slot may be null (the error slot of a `T!`).
                    if (!refA || !refB)
                        return false;
                    if (!refA->equals(refB, tupleType->typeAt(i), true))
                        return false;
                } else {
                    if (dataA[i] != dataB[i])
                        return false;
                }
            }
            return true;
        } else {
            // Shallow compare: compare slots as-is (for references, compare pointer addresses
            // only).
            return std::memcmp(dataA, dataB, size() * sizeof(slot_t)) == 0;
        }
    }

    virtual rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const type::Type *type,
        bool deep = false) const override {
        GUARD(
            type != nullptr && type->code() == type::TypeCode::Tuple,
            std::format(
                "Type must be TupleType, and this call passed {}: the fields are read and "
                "written through the tuple type's field types",
                type == nullptr
                    ? std::string("none")
                    : "code " + std::to_string(static_cast<int>(type->code()))));
        if (isView()) {
            return rtdata::materializeAggregate(viewData()->bytes, type, allocator);
        }
        const type::TupleType *tupleType = static_cast<const type::TupleType *>(type);
        auto codes                       = tupleType->codes();

        Tuple *newTuple   = Tuple::create(size(), allocator);
        newTuple->type_   = tupleType;
        const slot_t *src = data_;
        slot_t *dst       = newTuple->data_;

        for (size_t i = 0; i < size(); ++i) {
            if (type::isGCTraced(codes[i])) {
                const rtdata::Object *oriRef =
                    reinterpret_cast<const rtdata::Object *const *>(src)[i];
                rtdata::Object *newRef = rtdata::NullRef;

                if (oriRef) {
                    if (deep) {
                        // Deep copy: recursively clone referenced objects.
                        newRef = oriRef->clone(allocator, tupleType->typeAt(i), true);
                    } else {
                        // Shallow copy: the new tuple holds one more count of the same value.
                        newRef = const_cast<rtdata::Object *>(oriRef);
                        newTuple->retainChild(newRef, tupleType->typeAt(i));
                    }
                }
                reinterpret_cast<rtdata::Object **>(dst)[i] = newRef;
            } else {
                // Non-reference types: copy the slot data directly.
                dst[i] = src[i];
            }
        }

        return reinterpret_cast<rtdata::Object *>(newTuple);
    }

    virtual void print(std::ostream &os, const type::Type *type) const override {
        GUARD(
            type != nullptr && type->code() == type::TypeCode::Tuple,
            std::format(
                "Type must be TupleType, and this call passed {}: the fields are read and "
                "written through the tuple type's field types",
                type == nullptr
                    ? std::string("none")
                    : "code " + std::to_string(static_cast<int>(type->code()))));
        const type::TupleType *tupleType = static_cast<const type::TupleType *>(type);
        if (tupleType->isTagged()) {
            // `T?` / `T!`: the value or the error, not the box (rtdata/tagged.h).
            GUARD(
                !isView(),
                "A tagged tuple is not compact pure data: a view has no tag bits of its own, so "
                "printing it would read the wrong field");
            rtdata::printTaggedSlots(os, data_, tupleType);
            return;
        }

        os << "(";

        for (size_t i = 0; i < size(); ++i) {
            if (i > 0)
                os << ", ";
            rtdata::printSlot(os, get<slot_t>(i), tupleType->typeAt(i));
        }

        os << ")";
    }

    virtual void
    updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override {
        if (isView()) {
            return; // pure data has no references
        }
        // A dead value is no longer on the mark walk and is reached without the slot's type; it
        // still owns the layout its writes recorded, and the count check follows that layout.
        if (type == nullptr) {
            type = type_;
        }
        if (!type || type->code() != type::TypeCode::Tuple) {
            if (type != nullptr && size() > 0) {
                camel::core::rtdata::detail::reportTupleHasNoTupleType(this, type, size());
            }
            return;
        }
        const type::TupleType *tupleType = static_cast<const type::TupleType *>(type);
        auto codes                       = tupleType->codes();
        rtdata::Object **refArr          = reinterpret_cast<rtdata::Object **>(data_);

        // What this check exists for: the collector trusts a value's
        // static type -- `codes` is the type's array and `refArr` is the value's slots -- so a type and
        // a value that disagree about how many members there are is a memory-safety bug, not a
        // diagnostic question. The check below is in the shipped build, not only in a debug one: a
        // release that trusts the same static type has the same bug.
        //
        // The walk is bounded by the value's own count, not by `codes`: residuals are not a
        // tuple, so a type and a value cannot disagree here.
        const size_t members = size();
        GUARD(
            members <= tupleType->size(),
            camel::core::rtdata::detail::membersBeyondTypeReading(this, tupleType, members));

        for (size_t i = 0; i < members; ++i) {
            if (type::isGCTraced(codes[i])) {
                if (rtdata::Object *&ref = refArr[i]) {
                    const type::Type *slotType = tupleType->typeAt(i);
                    rtdata::Object *moved      = relocate(
                        ref,
                        slotType,
                        rtdata::RefTraceInfo{
                            .owner     = this,
                            .ownerType = type,
                            .slotType  = slotType,
                            .ownerKind = "Tuple",
                            .slotName  = {},
                            .slotIndex = i,
                        });
                    if (moved != ref) {
                        ref = moved;
                    }
                }
            }
        }
    }

    void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override {
        if (isView() || type_ == nullptr) {
            return;
        }
        const size_t members = size();
        for (size_t i = 0; i < members && i < type_->size(); ++i) {
            if (type::isGCTraced(type_->typeAt(i)->code())) {
                rtdata::dropCountedReference(rtdata::fromSlot<rtdata::Object *>(data_[i]), queue);
            }
        }
    }

    /// Only the view ring (rtdata/view.cpp) passes flags; ordinary code uses create().
    explicit Tuple(
        size_t slotCount, uint32_t flags = 0,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted)
        : Object(
              camel::core::rtdata::ValueKind::Tuple, static_cast<uint32_t>(sizeof(Tuple)), source),
          size_(static_cast<uint32_t>(slotCount) | flags) {}

  private:
    uint32_t size_;
    const type::TupleType *type_ = nullptr;
    slot_t data_[];
};

static_assert(
    sizeof(Tuple) == Tuple::slotDataOffset(), "Tuple slot data starts after its header.");
static_assert(
    alignof(Tuple) == alignof(slot_t),
    "Tuple alignment must be a slot's: aggregateSlots reads slots at the data offset.");
