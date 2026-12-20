// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Hand-written aggregate specializations of rt::heap::box/unbox: a tuple, a struct holding a
 * handle, an enum, T? and T!, and a struct whose field is another aggregate. These are the
 * forms the translator emits later; here they pin the layout, the field counts, the unique and
 * shared unbox rules, and a region box whose nested aggregate is a counted child.
 */

#include "camel/core/rtdata/handle.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace heap = camel::rt::heap;
namespace rtdata = camel::core::rtdata;
namespace type = camel::core::type;

using rtdata::MemorySource;
using rtdata::Object;
using rtdata::Variant;
using slot_t = ::slot_t;

namespace {

const type::TupleType *tupleType() {
    static const type::TupleType *value = type::TupleType::create(
        std::vector<type::Type *>{type::Type::Int64(), type::Type::Int64()});
    return value;
}

const type::StructType *pairType() {
    static const type::StructType *value = [] {
        type::StructTypeFactory factory;
        factory.add("x", type::Type::Int64());
        factory.add("s", type::Type::String());
        return factory.build();
    }();
    return value;
}

const type::StructType *outerType() {
    static const type::StructType *value = [] {
        type::StructTypeFactory factory;
        factory.add("inner", const_cast<type::StructType *>(pairType()));
        factory.add("n", type::Type::Int64());
        return factory.build();
    }();
    return value;
}

const type::EnumType *choiceType() {
    static const type::EnumType *value = [] {
        type::EnumDecl *decl = type::EnumDecl::create("BoxChoice", std::vector<std::string>{});
        type::EnumVariant none;
        none.name = "None";
        type::EnumVariant one;
        one.name     = "One";
        one.shape    = type::VariantShape::Tuple;
        one.fieldTypes.push_back(type::Type::Int64());
        decl->define(std::vector<type::EnumVariant>{none, one});
        return type::EnumType::get(decl, std::span<type::Type *const>{});
    }();
    return value;
}

const type::TupleType *maybeType() {
    static const type::TupleType *value = type::TupleType::nullable(type::Type::Int64());
    return value;
}

const type::TupleType *resultType() {
    static const type::TupleType *value = type::TupleType::fallible(type::Type::Int64());
    return value;
}

} // namespace

struct BoxTuple {
    int64_t a;
    int64_t b;
};

struct BoxPair {
    int64_t x;
    heap::Str s;
};

struct BoxOuter {
    BoxPair inner;
    int64_t n;
};

struct BoxChoice {
    int32_t tag;
    int64_t value;
};

struct BoxMaybe {
    bool has;
    int64_t value;
};

struct BoxResult {
    bool ok;
    int64_t value;
    heap::Str error;
};

namespace camel::rt::heap {

template <>
Object *box<BoxTuple>(const BoxTuple &value, camel::core::mm::IAllocator &allocator) {
    Tuple *tuple = Tuple::createAt(std::source_location::current(), 2, allocator);
    tuple->setType(tupleType());
    tuple->data()[0] = rtdata::toSlot(value.a);
    tuple->data()[1] = rtdata::toSlot(value.b);
    return tuple;
}

template <>
Object *box<BoxPair>(const BoxPair &value, camel::core::mm::IAllocator &allocator) {
    Struct *record = Struct::createAt(std::source_location::current(), 2, allocator);
    record->setType(pairType());
    record->data()[0] = rtdata::toSlot(value.x);
    ::String *text   = value.s.get();
    if (text != nullptr) {
        text->retainCount();
    }
    record->data()[1] = rtdata::toSlot(text);
    return record;
}

template <>
Object *box<BoxOuter>(const BoxOuter &value, camel::core::mm::IAllocator &allocator) {
    Struct *record = Struct::createAt(std::source_location::current(), 2, allocator);
    record->setType(outerType());
    record->data()[0] = rtdata::toSlot(box<BoxPair>(value.inner));
    record->data()[1] = rtdata::toSlot(value.n);
    return record;
}

template <>
Object *box<BoxChoice>(const BoxChoice &value, camel::core::mm::IAllocator &allocator) {
    const size_t fields = value.tag == 0 ? 0 : 1;
    Variant *variant = Variant::createAt(
        std::source_location::current(), static_cast<uint32_t>(value.tag), fields, allocator);
    variant->setType(choiceType());
    if (fields != 0) {
        variant->data()[0] = rtdata::toSlot(value.value);
    }
    return variant;
}

template <>
Object *box<BoxMaybe>(const BoxMaybe &value, camel::core::mm::IAllocator &allocator) {
    if (!value.has) {
        return nullptr;
    }
    Tuple *tuple = Tuple::createAt(std::source_location::current(), 1, allocator);
    tuple->setType(maybeType());
    tuple->data()[0] = rtdata::toSlot(value.value);
    return tuple;
}

template <>
Object *box<BoxResult>(const BoxResult &value, camel::core::mm::IAllocator &allocator) {
    Tuple *tuple = Tuple::createAt(std::source_location::current(), 2, allocator);
    tuple->setType(resultType());
    tuple->data()[0] = value.ok ? rtdata::toSlot(value.value) : NullSlot;
    ::String *error  = value.error.get();
    if (error != nullptr) {
        error->retainCount();
    }
    tuple->data()[1] = rtdata::toSlot(error);
    return tuple;
}

template <> BoxTuple unbox<BoxTuple>(Object *boxed) {
    auto *tuple      = static_cast<Tuple *>(boxed);
    const bool direct = detail::boxOwnsFieldsDirectly(tuple);
    slot_t *slots    = tuple->data();
    BoxTuple out{rtdata::fromSlot<int64_t>(slots[0]), rtdata::fromSlot<int64_t>(slots[1])};
    if (direct) {
        slots[0] = NullSlot;
        slots[1] = NullSlot;
    }
    detail::releaseTakenBox(tuple);
    return out;
}

template <> BoxPair unbox<BoxPair>(Object *boxed) {
    auto *record     = static_cast<Struct *>(boxed);
    const bool direct = detail::boxOwnsFieldsDirectly(record);
    slot_t *slots    = record->data();
    Object *text     = rtdata::fromSlot<Object *>(slots[1]);
    if (!direct && text != nullptr) {
        text->retainCount();
    }
    BoxPair out{rtdata::fromSlot<int64_t>(slots[0]), heap::Str(static_cast<::String *>(text))};
    if (direct) {
        slots[0] = NullSlot;
        slots[1] = NullSlot;
    }
    detail::releaseTakenBox(record);
    return out;
}

template <> BoxOuter unbox<BoxOuter>(Object *boxed) {
    auto *record     = static_cast<Struct *>(boxed);
    const bool direct = detail::boxOwnsFieldsDirectly(record);
    slot_t *slots    = record->data();
    Object *child    = rtdata::fromSlot<Object *>(slots[0]);
    if (!direct && child != nullptr) {
        child->retainCount();
    }
    BoxOuter out{unbox<BoxPair>(child), rtdata::fromSlot<int64_t>(slots[1])};
    if (direct) {
        slots[0] = NullSlot;
        slots[1] = NullSlot;
    }
    detail::releaseTakenBox(record);
    return out;
}

template <> BoxChoice unbox<BoxChoice>(Object *boxed) {
    auto *variant = static_cast<Variant *>(boxed);
    const uint32_t tag = variant->tag();
    BoxChoice out{static_cast<int32_t>(tag), 0};
    if (tag != 0) {
        out.value = rtdata::fromSlot<int64_t>(variant->data()[0]);
    }
    detail::releaseTakenBox(variant);
    return out;
}

template <> BoxMaybe unbox<BoxMaybe>(Object *boxed) {
    if (boxed == nullptr) {
        return {false, 0};
    }
    auto *tuple      = static_cast<Tuple *>(boxed);
    const bool direct = detail::boxOwnsFieldsDirectly(tuple);
    slot_t *slots    = tuple->data();
    BoxMaybe out{true, rtdata::fromSlot<int64_t>(slots[0])};
    if (direct) {
        slots[0] = NullSlot;
    }
    detail::releaseTakenBox(tuple);
    return out;
}

template <> BoxResult unbox<BoxResult>(Object *boxed) {
    auto *tuple      = static_cast<Tuple *>(boxed);
    const bool direct = detail::boxOwnsFieldsDirectly(tuple);
    slot_t *slots    = tuple->data();
    Object *error    = rtdata::fromSlot<Object *>(slots[1]);
    if (!direct && error != nullptr) {
        error->retainCount();
    }
    BoxResult out{
        slots[0] != NullSlot, 0, heap::Str(static_cast<::String *>(error))};
    if (out.ok) {
        out.value = rtdata::fromSlot<int64_t>(slots[0]);
    }
    if (direct) {
        slots[0] = NullSlot;
        slots[1] = NullSlot;
    }
    detail::releaseTakenBox(tuple);
    return out;
}

} // namespace camel::rt::heap

namespace {

TEST(Box, TupleAndStructFieldsAndCounts) {
    BoxTuple tupleValue{3, 4};
    Object *tupleBox = heap::box<BoxTuple>(tupleValue);
    ASSERT_TRUE(tupleBox != nullptr);
    EXPECT_EQ(tupleBox->count(), 1);
    EXPECT_EQ(static_cast<Tuple *>(tupleBox)->size(), 2u);
    EXPECT_EQ(static_cast<Tuple *>(tupleBox)->type(), tupleType());
    const BoxTuple tupleOut = heap::unbox<BoxTuple>(tupleBox);
    EXPECT_EQ(tupleOut.a, 3);
    EXPECT_EQ(tupleOut.b, 4);

    BoxPair pairValue{7, heap::Str(::String::from("boxed", camel::core::mm::autoSpace()))};
    ASSERT_EQ(pairValue.s.get()->count(), 1u);
    Object *pairBox = heap::box<BoxPair>(pairValue);
    ASSERT_TRUE(pairBox != nullptr);
    EXPECT_EQ(pairBox->count(), 1);
    EXPECT_EQ(static_cast<Struct *>(pairBox)->size(), 2u);
    EXPECT_EQ(static_cast<Struct *>(pairBox)->type(), pairType());
    EXPECT_EQ(pairValue.s.get()->count(), 2u);

    BoxPair out = heap::unbox<BoxPair>(pairBox);
    EXPECT_EQ(out.x, 7);
    EXPECT_STREQ(out.s.get()->data(), "boxed");
    // The sole box's slot moved to the aggregate; no handle was copied.
    EXPECT_EQ(pairValue.s.get()->count(), 2u);

    Object *shared = heap::box<BoxPair>(pairValue);
    shared->retainCount();
    EXPECT_EQ(shared->count(), 2);
    EXPECT_EQ(pairValue.s.get()->count(), 3u);
    BoxPair copied = heap::unbox<BoxPair>(shared);
    EXPECT_EQ(copied.x, 7);
    // The shared box kept its slot; the copy took one more count.
    EXPECT_EQ(pairValue.s.get()->count(), 4u);
    shared->releaseCount();
    EXPECT_EQ(pairValue.s.get()->count(), 3u);
}

TEST(Box, EnumAndTaggedForms) {
    BoxChoice none{0, 0};
    Object *unitBox = heap::box<BoxChoice>(none);
    ASSERT_TRUE(unitBox != nullptr);
    EXPECT_EQ(static_cast<Variant *>(unitBox)->tag(), 0u);
    EXPECT_EQ(static_cast<Variant *>(unitBox)->fieldCount(), 0u);
    EXPECT_EQ(static_cast<Variant *>(unitBox)->type(), choiceType());
    EXPECT_EQ(heap::unbox<BoxChoice>(unitBox).tag, 0);

    BoxChoice one{1, 42};
    Object *oneBox = heap::box<BoxChoice>(one);
    ASSERT_TRUE(oneBox != nullptr);
    EXPECT_EQ(static_cast<Variant *>(oneBox)->tag(), 1u);
    EXPECT_EQ(static_cast<Variant *>(oneBox)->fieldCount(), 1u);
    const BoxChoice oneOut = heap::unbox<BoxChoice>(oneBox);
    EXPECT_EQ(oneOut.tag, 1);
    EXPECT_EQ(oneOut.value, 42);

    BoxMaybe absent{false, 0};
    EXPECT_EQ(heap::box<BoxMaybe>(absent), nullptr);
    const BoxMaybe absentOut = heap::unbox<BoxMaybe>(nullptr);
    EXPECT_FALSE(absentOut.has);

    BoxMaybe present{true, 9};
    Object *maybeBox = heap::box<BoxMaybe>(present);
    ASSERT_TRUE(maybeBox != nullptr);
    EXPECT_EQ(static_cast<Tuple *>(maybeBox)->type(), maybeType());
    const BoxMaybe presentOut = heap::unbox<BoxMaybe>(maybeBox);
    EXPECT_TRUE(presentOut.has);
    EXPECT_EQ(presentOut.value, 9);

    BoxResult ok{true, 11, heap::Str{}};
    Object *okBox = heap::box<BoxResult>(ok);
    ASSERT_TRUE(okBox != nullptr);
    EXPECT_EQ(static_cast<Tuple *>(okBox)->type(), resultType());
    EXPECT_EQ(static_cast<Tuple *>(okBox)->size(), 2u);
    EXPECT_EQ(static_cast<Tuple *>(okBox)->data()[1], NullSlot);
    const BoxResult okOut = heap::unbox<BoxResult>(okBox);
    EXPECT_TRUE(okOut.ok);
    EXPECT_EQ(okOut.value, 11);
    EXPECT_EQ(okOut.error.get(), nullptr);

    BoxResult failed{
        false, 0, heap::Str(::String::from("result error", camel::core::mm::autoSpace()))};
    Object *failedBox = heap::box<BoxResult>(failed);
    ASSERT_TRUE(failedBox != nullptr);
    EXPECT_EQ(static_cast<Tuple *>(failedBox)->size(), 2u);
    EXPECT_EQ(static_cast<Tuple *>(failedBox)->data()[0], NullSlot);
    EXPECT_NE(static_cast<Tuple *>(failedBox)->data()[1], NullSlot);
    EXPECT_EQ(failed.error.get()->count(), 2u);
    const BoxResult failedOut = heap::unbox<BoxResult>(failedBox);
    EXPECT_FALSE(failedOut.ok);
    EXPECT_STREQ(failedOut.error.get()->data(), "result error");
    EXPECT_EQ(failed.error.get()->count(), 2u);
}

TEST(Box, TaggedFormsSharedUnboxCopies) {
    BoxMaybe present{true, 13};
    Object *maybeBox = heap::box<BoxMaybe>(present);
    ASSERT_TRUE(maybeBox != nullptr);
    maybeBox->retainCount();
    const BoxMaybe maybeOut = heap::unbox<BoxMaybe>(maybeBox);
    EXPECT_TRUE(maybeOut.has);
    EXPECT_EQ(maybeOut.value, 13);
    maybeBox->releaseCount();

    BoxResult ok{true, 17, heap::Str{}};
    Object *okBox = heap::box<BoxResult>(ok);
    ASSERT_TRUE(okBox != nullptr);
    okBox->retainCount();
    const BoxResult okOut = heap::unbox<BoxResult>(okBox);
    EXPECT_TRUE(okOut.ok);
    EXPECT_EQ(okOut.value, 17);
    okBox->releaseCount();

    BoxResult failed{
        false, 0, heap::Str(::String::from("shared error", camel::core::mm::autoSpace()))};
    Object *failedBox = heap::box<BoxResult>(failed);
    ASSERT_TRUE(failedBox != nullptr);
    failedBox->retainCount();
    EXPECT_EQ(failed.error.get()->count(), 2u);
    const BoxResult failedOut = heap::unbox<BoxResult>(failedBox);
    EXPECT_FALSE(failedOut.ok);
    EXPECT_STREQ(failedOut.error.get()->data(), "shared error");
    EXPECT_EQ(failed.error.get()->count(), 3u);
    failedBox->releaseCount();
    EXPECT_EQ(failed.error.get()->count(), 2u);
}

TEST(Box, NestedAggregateUnboxTransfersCounts) {
    BoxPair inner{5, heap::Str(::String::from("inner", camel::core::mm::autoSpace()))};
    BoxOuter outerValue{inner, 2};
    Object *outerBox = heap::box<BoxOuter>(outerValue);
    ASSERT_TRUE(outerBox != nullptr);
    EXPECT_EQ(static_cast<Struct *>(outerBox)->type(), outerType());
    // inner's field, outerValue's field and the box's nested pair each hold the string.
    EXPECT_EQ(inner.s.get()->count(), 3u);

    BoxOuter out = heap::unbox<BoxOuter>(outerBox);
    EXPECT_EQ(out.n, 2);
    EXPECT_EQ(out.inner.x, 5);
    EXPECT_STREQ(out.inner.s.get()->data(), "inner");
    // The unique unbox transfers the fields: out now holds the third count and the released
    // boxes drop none, so the total stays 3.
    EXPECT_EQ(inner.s.get()->count(), 3u);
}

TEST(Box, RegionChildIsCountedAndReleased) {
    BoxPair inner{8, heap::Str(::String::from("region-child", camel::core::mm::autoSpace()))};
    BoxOuter outerValue{inner, 4};
    heap::Region region;
    Object *outerBox = heap::box<BoxOuter>(region, outerValue);
    ASSERT_TRUE(outerBox != nullptr);
    ASSERT_TRUE(outerBox->isRegionObject());
    EXPECT_EQ(outerBox->count(), 0);
    // The region box holds its nested pair, which holds the string; inner and outerValue also do.
    EXPECT_EQ(inner.s.get()->count(), 3u);

    Object *child = rtdata::fromSlot<Object *>(static_cast<Struct *>(outerBox)->data()[0]);
    ASSERT_TRUE(child != nullptr);
    EXPECT_EQ(child->count(), 1u);
    EXPECT_FALSE(child->isRegionObject());

    region.reset();
    EXPECT_TRUE(region.empty());
    // The reset releases the box and its pair; outerValue still holds the string and so does inner.
    EXPECT_EQ(inner.s.get()->count(), 2u);
}

} // namespace