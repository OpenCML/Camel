// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm.h"
#include "camel/core/mm/block.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/array_handoff.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/rtdata/view.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/pure.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace rtdata = camel::core::rtdata;
namespace mm  = camel::core::mm;
namespace type = camel::core::type;

using camel::core::mm::IAllocator;
using camel::rt::AllocationTarget;

/// A graph whose parameters are `normTypes`, in order: the value a test makes names this graph.
camel::runtime::GCGraph *makeTestGraph(
    camel::runtime::GraphId id,
    std::initializer_list<const camel::core::type::Type *> normTypes = {}) {
    camel::core::type::FunctionTypeFactory signature;
    for (const auto *type : normTypes) {
        signature.addNormArg(std::string(), const_cast<camel::core::type::Type *>(type), false);
    }
    signature.setExitType(camel::core::type::Type::Int64());
    auto transaction = camel::runtime::GraphTransaction::open(id, signature.build());
    auto &draft      = transaction->edit();
    for (const auto *type : normTypes) {
        auto *portType  = const_cast<camel::core::type::Type *>(type);
        const auto port = draft.addPortNode(portType, draft.allocateRuntimeSlot(portType));
        draft.appendNormPort(port);
    }
    return draft.encode("test.function.graph", "test.function.graph");
}

/// A table for a test graph: a function value is made carrying the table of the graph that
/// holds it, and a test graph has no module of its own.
const camel::runtime::EnvTable *testTableForGraph(camel::runtime::GCGraph *graph) {
    camel::runtime::EnvTableSetBuilder builder;
    builder.addModule("test$function");
    camel::runtime::EnvEntryKey key;
    key.module        = "test$function";
    key.qualifiedName = "function";
    key.signature     = "i64";
    key.overload      = "0";
    builder.addEntry(key, graph);
    camel::runtime::EnvTableSet *set = builder.build();
    return set != nullptr && !set->all().empty() ? set->all().front() : nullptr;
}

/// Prints the recorded site and checks that it is the caller's, not a factory definition line. A
/// release build has no site field at all and reports zero.
void expectSite(const char *label, const rtdata::Object *object, const std::source_location &site) {
    ASSERT_NE(object, nullptr);
    std::cout << "SITE " << label << ": ";
#ifndef NDEBUG
    const uint32_t id = object->allocationSite();
    EXPECT_NE(id, 0u);
    EXPECT_EQ(camel::rt::allocationSiteLine(id), site.line());
    EXPECT_EQ(camel::rt::allocationSiteFile(id), std::string_view(site.file_name()));
    std::cout << "file=" << camel::rt::allocationSiteFile(id)
              << " line=" << camel::rt::allocationSiteLine(id) << " id=" << id;
#else
    (void)site;
    EXPECT_EQ(object->allocationSite(), 0u);
    std::cout << "no site field (release)";
#endif
    std::cout << "\n";
}

/// A default-site entry records the line of its call in this test file, not a factory's own
/// definition line. The call's own line is checked by the test that makes the value.
void expectCallerSite(const char *label, const rtdata::Object *object) {
    ASSERT_NE(object, nullptr);
#ifndef NDEBUG
    const uint32_t id = object->allocationSite();
    EXPECT_NE(id, 0u);
    EXPECT_EQ(
        camel::rt::allocationSiteFile(id),
        std::string_view(std::source_location::current().file_name()));
    EXPECT_NE(camel::rt::allocationSiteLine(id), 0u);
    std::cout << "SITE " << label << ": file=" << camel::rt::allocationSiteFile(id)
              << " line=" << camel::rt::allocationSiteLine(id) << " id=" << id << "\n";
#else
    EXPECT_EQ(object->allocationSite(), 0u);
    std::cout << "SITE " << label << ": no site field (release)\n";
#endif
}

/// The collector the test binary selected. The release checks are immediate in Count mode; the
/// mark-sweep count reading defers them to the collection at the end of the run.
bool countMode() { return mm::collectorMode() == mm::CollectorMode::Count; }

void expectBlocksBackTo(uint64_t before) { EXPECT_EQ(mm::blockLiveCount(), before); }

/// Drops the caller's count. Count mode releases at zero by itself; the mark-sweep run releases the
/// value explicitly after its count reaches zero, so the check reading sees no stale child count.
void releaseValue(rtdata::Object *object) {
    ASSERT_NE(object, nullptr);
    object->releaseCount();
    if (!countMode() && object->count() == 0) {
        object->release();
    }
}

/// A value with a finalizer, so Count mode's release-to-zero can be observed without a live-object
/// counter. Its kind is one the kernel does not make, and its size is the size it was made with.
class Probe final : public rtdata::Object {
  public:
    static int finalizedCount;

    Probe(const Probe &)            = delete;
    Probe &operator=(const Probe &) = delete;
    ~Probe() override               = default;

    static Probe *createAt(
        const std::source_location &site, size_t extra, IAllocator &allocator,
        AllocationTarget *target = nullptr) {
        return camel::rt::makeSizedAt<Probe>(
            site,
            sizeof(Probe) + extra,
            alignof(Probe),
            [](void *memory) -> Probe * { return new (memory) Probe(); },
            allocator,
            target);
    }

    static Probe *createWithSize(
        const std::source_location &site, size_t size, IAllocator &allocator) {
        return camel::rt::makeSizedAt<Probe>(
            site,
            size,
            alignof(Probe),
            [](void *memory) -> Probe * { return new (memory) Probe(); },
            allocator);
    }

    static Probe *createThrowing(
        const std::source_location &site, size_t extra, IAllocator &allocator) {
        return camel::rt::makeSizedAt<Probe>(
            site,
            sizeof(Probe) + extra,
            alignof(Probe),
            [](void *memory) -> Probe * {
                new (memory) Probe();
                throw std::runtime_error("probe construction failed");
            },
            allocator);
    }

    static Probe *createNull(
        const std::source_location &site, size_t extra, IAllocator &allocator) {
        return camel::rt::makeSizedAt<Probe>(
            site,
            sizeof(Probe) + extra,
            alignof(Probe),
            [](void *) -> Probe * { return nullptr; },
            allocator);
    }

    void finalize() noexcept override { ++finalizedCount; }

    bool equals(const rtdata::Object *other, const type::Type *, bool = false) const override {
        return other == this;
    }
    rtdata::Object *clone(IAllocator &, const type::Type *, bool = false) const override {
        return nullptr;
    }
    void print(std::ostream &os, const type::Type *) const override { os << "Probe"; }
    void updateRefs(const rtdata::Object::RefRelocator &, const type::Type *) override {}

  private:
    Probe() : rtdata::Object(rtdata::ValueKind::Json, static_cast<uint32_t>(sizeof(Probe))) {}
};

int Probe::finalizedCount = 0;

/// A plain allocator that records what is outstanding, for the cleanup cases that do not use the
/// value heap. It serves only the sizes the factory tests ask for, which need no more than malloc's
/// alignment.
class TrackAllocator final : public IAllocator {
  public:
    struct Allocation {
        void *ptr  = nullptr;
        size_t size = 0;
    };

    std::vector<Allocation> allocations;
    size_t allocCount = 0;
    size_t freeCount  = 0;

    void *alloc(size_t size, size_t align) override {
        ++allocCount;
        if (align > alignof(std::max_align_t)) {
            ADD_FAILURE() << "the recording allocator received an over-aligned request";
            return nullptr;
        }
        void *ptr = std::malloc(size);
        if (ptr != nullptr) {
            allocations.push_back({ptr, size});
        }
        return ptr;
    }

    void free(void *payload, size_t size) override {
        ++freeCount;
        for (auto it = allocations.begin(); it != allocations.end(); ++it) {
            if (it->ptr == payload) {
                EXPECT_EQ(it->size, size);
                allocations.erase(it);
                std::free(payload);
                return;
            }
        }
        ADD_FAILURE() << "the recording allocator was asked to free an unknown allocation";
    }

    size_t outstanding() const { return allocations.size(); }
};

/// Frees allocations made with TrackAllocator directly; only used for values whose storage holds
/// no owned block, finalizer, or separately released child.
void freeAllRaw(TrackAllocator &allocator) {
    const auto allocations = allocator.allocations;
    for (const auto &allocation : allocations) {
        allocator.free(allocation.ptr, allocation.size);
    }
}

TEST(ValueAllocation, MakeSizedAtRecordsSiteAndReleasesAtZero) {
    Probe::finalizedCount = 0;
    const auto site       = std::source_location::current();
    Probe *probe          = Probe::createAt(site, 0, mm::autoSpace());
    ASSERT_NE(probe, nullptr);
    EXPECT_EQ(probe->count(), 1);
    expectSite("makeSizedAt", probe, site);
    releaseValue(probe);
    EXPECT_EQ(Probe::finalizedCount, 1);
}

TEST(ValueAllocation, MakeSizedAtUsesSizeAlignAndAllocator) {
    const auto site = std::source_location::current();
    TrackAllocator allocator;
    constexpr size_t kExtra = 16;
    Probe *probe = Probe::createAt(site, kExtra, allocator);
    ASSERT_NE(probe, nullptr);
    ASSERT_EQ(allocator.allocations.size(), 1u);
    EXPECT_EQ(allocator.allocations[0].size, sizeof(Probe) + kExtra);
    EXPECT_EQ(probe->count(), 1);
    expectSite("makeSizedAt allocator form", probe, site);
    // This probe never enters the value heap; free its raw storage directly.
    probe->~Probe();
    allocator.free(probe, sizeof(Probe) + kExtra);
    EXPECT_EQ(allocator.outstanding(), 0u);
    EXPECT_EQ(allocator.allocCount, 1u);
    EXPECT_EQ(allocator.freeCount, 1u);

    // A value heap entry records the same site and frees the exact size the kind states.
    Probe::finalizedCount = 0;
    Probe *heapProbe      = Probe::createAt(site, 0, mm::autoSpace());
    ASSERT_NE(heapProbe, nullptr);
    expectSite("makeSizedAt value heap", heapProbe, site);
    releaseValue(heapProbe);
    EXPECT_EQ(Probe::finalizedCount, 1);
}

TEST(ValueAllocation, MakeSizedAtRejectsBadSizeAndTarget) {
    const auto site = std::source_location::current();
    TrackAllocator allocator;
    EXPECT_THROW(
        Probe::createWithSize(site, sizeof(Probe) - 1, allocator), std::invalid_argument);
    EXPECT_EQ(allocator.allocCount, 0u);

    auto *target = reinterpret_cast<AllocationTarget *>(static_cast<uintptr_t>(1));
    EXPECT_THROW(
        Probe::createAt(site, 0, allocator, target), std::invalid_argument);
    EXPECT_EQ(allocator.allocCount, 0u);
}

TEST(ValueAllocation, MakeSizedAtFreesRawMemoryWhenInitThrowsOrReturnsNull) {
    const auto site = std::source_location::current();
    {
        TrackAllocator allocator;
        EXPECT_THROW(Probe::createThrowing(site, 8, allocator), std::runtime_error);
        EXPECT_EQ(allocator.outstanding(), 0u);
        EXPECT_EQ(allocator.allocCount, 1u);
        EXPECT_EQ(allocator.freeCount, 1u);
    }
    {
        TrackAllocator allocator;
        EXPECT_THROW(Probe::createNull(site, 8, allocator), std::bad_alloc);
        EXPECT_EQ(allocator.outstanding(), 0u);
        EXPECT_EQ(allocator.allocCount, 1u);
        EXPECT_EQ(allocator.freeCount, 1u);
    }
}

TEST(ValueAllocation, StringShortAndLongCarrySiteAndReleaseBlock) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();

    String *shortText = String::createAt(site, 5, mm::autoSpace());
    ASSERT_NE(shortText, nullptr);
    expectSite("String short", shortText, site);
    EXPECT_EQ(shortText->count(), 1);
    releaseValue(shortText);

    String *longText = String::createAt(site, 600, mm::autoSpace());
    ASSERT_NE(longText, nullptr);
    expectSite("String long", longText, site);
    EXPECT_EQ(longText->count(), 1);
    releaseValue(longText);

    expectBlocksBackTo(blocks);
}

TEST(ValueAllocation, BytesInlineAndBlockCarrySiteAndReleaseBlock) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    const std::string longBytes(600, 'x');

    rtdata::BytesObject *inlineBytes = rtdata::BytesObject::fromAt(site, "abc", mm::autoSpace());
    ASSERT_NE(inlineBytes, nullptr);
    expectSite("Bytes inline", inlineBytes, site);
    EXPECT_EQ(inlineBytes->count(), 1);
    releaseValue(inlineBytes);

    rtdata::BytesObject *blockBytes = rtdata::BytesObject::fromAt(site, longBytes, mm::autoSpace());
    ASSERT_NE(blockBytes, nullptr);
    expectSite("Bytes block", blockBytes, site);
    EXPECT_EQ(blockBytes->count(), 1);
    releaseValue(blockBytes);

    expectBlocksBackTo(blocks);
}

TEST(ValueAllocation, TupleStructVariantFactoriesCarrySite) {
    const auto site = std::source_location::current();

    Tuple *tuple = Tuple::createAt(site, 2, mm::autoSpace());
    ASSERT_NE(tuple, nullptr);
    expectSite("Tuple", tuple, site);
    EXPECT_EQ(tuple->count(), 1);
    releaseValue(tuple);

    Struct *structure = Struct::createAt(site, 2, mm::autoSpace());
    ASSERT_NE(structure, nullptr);
    expectSite("Struct", structure, site);
    EXPECT_EQ(structure->count(), 1);
    releaseValue(structure);

    rtdata::Variant *variant = rtdata::Variant::createAt(site, 0, 2, mm::autoSpace());
    ASSERT_NE(variant, nullptr);
    expectSite("Variant", variant, site);
    EXPECT_EQ(variant->count(), 1);
    releaseValue(variant);
}

TEST(ValueAllocation, ArrayShapesCarrySiteAndRelease) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    type::ArrayType *intArrayType = type::ArrayType::create(type::Type::Int64());

    Array *slots = Array::createAt(site, mm::autoSpace(), 4);
    ASSERT_NE(slots, nullptr);
    expectSite("Array slots", slots, site);
    EXPECT_EQ(slots->count(), 1);
    releaseValue(slots);

    Array *compact =
        Array::createAt(site, mm::autoSpace(), intArrayType, std::size_t{32});
    ASSERT_NE(compact, nullptr);
    expectSite("Array compact inline", compact, site);
    EXPECT_EQ(compact->count(), 1);
    releaseValue(compact);

    Array *blocked =
        Array::createAt(site, mm::autoSpace(), intArrayType, std::size_t{100});
    ASSERT_NE(blocked, nullptr);
    expectSite("Array compact block", blocked, site);
    EXPECT_EQ(blocked->count(), 1);
    releaseValue(blocked);

    Array *rankZero = Array::createRankZeroAt(site, mm::autoSpace(), intArrayType, 0);
    ASSERT_NE(rankZero, nullptr);
    expectSite("Array rank-zero", rankZero, site);
    EXPECT_EQ(rankZero->count(), 1);
    releaseValue(rankZero);

    expectBlocksBackTo(blocks);
}

TEST(ValueAllocation, ArraySlotFixedArrayGetsTheSameSite) {
    const auto site = std::source_location::current();
    TrackAllocator allocator;
    Array *array = Array::createAt(site, allocator, 32);
    ASSERT_NE(array, nullptr);
    ASSERT_EQ(allocator.allocations.size(), 2u);

    bool sawArray = false;
    bool sawStore = false;
    for (const auto &allocation : allocator.allocations) {
        auto *object = static_cast<rtdata::Object *>(allocation.ptr);
        if (object->kind() == rtdata::ValueKind::ArraySlots) {
            sawArray = true;
            expectSite("Array slots outer", object, site);
        } else if (object->kind() == rtdata::ValueKind::SlotStore) {
            sawStore = true;
            expectSite("Array FixedArray", object, site);
        }
    }
    EXPECT_TRUE(sawArray);
    EXPECT_TRUE(sawStore);
    freeAllRaw(allocator);
    EXPECT_EQ(allocator.outstanding(), 0u);
}

TEST(ValueAllocation, ArrayViewAndWrapCarrySite) {
    const uint64_t blocks = mm::blockLiveCount();
    type::ArrayType *intArrayType = type::ArrayType::create(type::Type::Int64());
    const auto sourceSite = std::source_location::current();
    Array *source =
        Array::createAt(sourceSite, mm::autoSpace(), intArrayType, std::size_t{4});
    ASSERT_NE(source, nullptr);

    const int64_t viewExtent = 2;
    const auto viewSite      = std::source_location::current();
    Array *view =
        Array::viewAt(viewSite, source, std::span<const int64_t>(&viewExtent, 1), 0);
    ASSERT_NE(view, nullptr);
    expectSite("Array view", view, viewSite);
    EXPECT_EQ(view->count(), 1);
    releaseValue(view);
    releaseValue(source);

    mm::Block *block = mm::Block::create(64);
    ASSERT_NE(block, nullptr);
    const int64_t wrapExtent = 4;
    const auto wrapSite      = std::source_location::current();
    Array *wrapped = Array::wrapAt(
        wrapSite,
        mm::autoSpace(),
        intArrayType,
        std::span<const int64_t>(&wrapExtent, 1),
        block,
        0,
        false);
    ASSERT_NE(wrapped, nullptr);
    expectSite("Array wrap", wrapped, wrapSite);
    EXPECT_EQ(wrapped->count(), 1);
    releaseValue(wrapped);
    block->release();

    expectBlocksBackTo(blocks);
}

TEST(ValueAllocation, FunctionAndInlineClosureCarrySite) {
    const auto site = std::source_location::current();
    type::TupleType *emptyClosure = type::TupleType::create(std::vector<type::Type *>{});
    auto *graph                = makeTestGraph(camel::runtime::GraphId{1});
    Function *function         = Function::createAt(
        site,
        graph,
        emptyClosure,
        mm::autoSpace(),
        testTableForGraph(graph));
    ASSERT_NE(function, nullptr);
    expectSite("Function", function, site);
    EXPECT_EQ(function->count(), 1);
    releaseValue(function);
}

TEST(ValueAllocation, TaggedSeamsForwardTheCallerSite) {
    const auto site = std::source_location::current();
    const type::TupleType *nullable = type::TupleType::nullable(type::Type::Int64());
    const type::TupleType *fallible = type::TupleType::fallible(type::Type::Int64());
    ASSERT_NE(nullable, nullptr);
    ASSERT_NE(fallible, nullptr);

    Tuple *some = rtdata::fromSlot<Tuple *>(rtdata::makeSomeAt(site, slot_t{7}, nullable));
    ASSERT_NE(some, nullptr);
    expectSite("tagged makeSome tuple", some, site);
    EXPECT_EQ(some->get<slot_t>(0), slot_t{7});
    EXPECT_EQ(some->count(), 1);
    releaseValue(some);

    Tuple *ok = rtdata::fromSlot<Tuple *>(rtdata::makeOkAt(site, slot_t{7}, fallible));
    ASSERT_NE(ok, nullptr);
    expectSite("makeOk tagged tuple", ok, site);
    EXPECT_EQ(ok->get<slot_t>(0), slot_t{7});
    EXPECT_EQ(ok->count(), 1);
    releaseValue(ok);

    // A default-site entry records the line of this call rather than a factory's own line.
    Tuple *oldSome = rtdata::fromSlot<Tuple *>(rtdata::makeSome(slot_t{8}, nullable));
    ASSERT_NE(oldSome, nullptr);
    expectCallerSite("makeSome default site", oldSome);
    releaseValue(oldSome);

    // makeErrorInfoAt creates the Error struct and its strings with the caller's site. The maker
    // gives its count back after each write, so the caller holds the struct alone and the struct
    // holds its strings: releasing the struct releases them too.
    Struct *info =
        rtdata::fromSlot<Struct *>(rtdata::makeErrorInfoAt(site, "kind", "message", "location"));
    ASSERT_NE(info, nullptr);
    expectSite("tagged error info struct", info, site);
    EXPECT_EQ(info->count(), 1);
    for (std::string_view field : {"kind", "message", "location"}) {
        String *text = info->get<String *>(type::errorFieldIndex(field));
        ASSERT_NE(text, nullptr);
        expectSite("tagged error info string", text, site);
        EXPECT_EQ(text->count(), 1);
    }
    releaseValue(info);

    // makeErrorAt's fallible box holds the error struct and the struct holds its strings, so the
    // caller holds the box alone and releasing it releases the error with it.
    Tuple *failed =
        rtdata::fromSlot<Tuple *>(rtdata::makeErrorAt(site, "kind", "message", "location"));
    ASSERT_NE(failed, nullptr);
    expectSite("tagged error tuple", failed, site);
    EXPECT_EQ(failed->count(), 1);
    Struct *errorInfo = failed->get<Struct *>(1);
    ASSERT_NE(errorInfo, nullptr);
    expectSite("tagged error struct", errorInfo, site);
    EXPECT_EQ(errorInfo->count(), 1);
    for (std::string_view field : {"kind", "message", "location"}) {
        String *text = errorInfo->get<String *>(type::errorFieldIndex(field));
        ASSERT_NE(text, nullptr);
        expectSite("tagged error string", text, site);
        EXPECT_EQ(text->count(), 1);
    }
    releaseValue(failed);
}

TEST(ValueAllocation, MaterializeIfViewAtKeepsSiteOnStructAndTuple) {
    const auto site = std::source_location::current();
    alignas(8) std::byte bytes[64] = {};
    const int64_t value            = 9;
    std::memcpy(bytes, &value, sizeof(value));

    type::StructTypeFactory factory;
    ASSERT_TRUE(factory.add("x", type::Type::Int64()));
    type::StructType *structType = factory.build();
    ASSERT_NE(structType, nullptr);
    const type::DataLayout *structLayout = type::pureDataLayout(structType);
    ASSERT_NE(structLayout, nullptr);
    ASSERT_TRUE(structLayout->aggregate);
    ASSERT_EQ(structLayout->fieldOffsets[0], 0u);
    slot_t structView = rtdata::pureViewOf(bytes, structType, structLayout, structLayout->size);
    ASSERT_TRUE(rtdata::fromSlot<Struct *>(structView)->isView());
    Struct *materializedStruct =
        rtdata::fromSlot<Struct *>(rtdata::materializeIfViewAt(site, structView, structType));
    ASSERT_NE(materializedStruct, nullptr);
    expectSite("view materialized struct", materializedStruct, site);
    EXPECT_EQ(materializedStruct->get<slot_t>(0), slot_t{value});
    EXPECT_FALSE(materializedStruct->isView());
    releaseValue(materializedStruct);

    type::TupleType *tupleType = type::TupleType::create(std::vector<type::Type *>{
        type::Type::Int64(),
    });
    ASSERT_NE(tupleType, nullptr);
    const type::DataLayout *tupleLayout = type::pureDataLayout(tupleType);
    ASSERT_NE(tupleLayout, nullptr);
    ASSERT_TRUE(tupleLayout->aggregate);
    ASSERT_EQ(tupleLayout->fieldOffsets[0], 0u);
    slot_t tupleView = rtdata::pureViewOf(bytes, tupleType, tupleLayout, tupleLayout->size);
    ASSERT_TRUE(rtdata::fromSlot<Tuple *>(tupleView)->isView());
    Tuple *materializedTuple =
        rtdata::fromSlot<Tuple *>(rtdata::materializeIfViewAt(site, tupleView, tupleType));
    ASSERT_NE(materializedTuple, nullptr);
    expectSite("view materialized tuple", materializedTuple, site);
    EXPECT_EQ(materializedTuple->get<slot_t>(0), slot_t{value});
    EXPECT_FALSE(materializedTuple->isView());
    releaseValue(materializedTuple);
}

TEST(ValueAllocation, RetainArrayForSecondNameKeepsTheValue) {
    const auto site = std::source_location::current();
    type::ArrayType *intArrayType = type::ArrayType::create(type::Type::Int64());
    Array *inlineArray =
        Array::createAt(site, mm::autoSpace(), intArrayType, std::size_t{2});
    ASSERT_NE(inlineArray, nullptr);
    expectSite("Array inline source", inlineArray, site);
    ASSERT_EQ(inlineArray->count(), 1);
    EXPECT_TRUE(inlineArray->writableInPlace());
    const slot_t inlineRetained =
        rtdata::retainArrayForSecondName(type::TypeCode::Array, rtdata::toSlot(inlineArray));
    // The second name is another holder of the same value, never a copy.
    EXPECT_EQ(inlineRetained, rtdata::toSlot(inlineArray));
    EXPECT_EQ(inlineArray->count(), 2);
    EXPECT_FALSE(inlineArray->writableInPlace());
    releaseValue(inlineArray);
    EXPECT_EQ(inlineArray->count(), 1);
    EXPECT_TRUE(inlineArray->writableInPlace());
    releaseValue(inlineArray);

    type::ArrayType *stringArrayType = type::ArrayType::create(type::Type::String());
    Array *slotsArray =
        Array::createAt(site, mm::autoSpace(), stringArrayType, std::size_t{2});
    ASSERT_NE(slotsArray, nullptr);
    expectSite("Array slots source", slotsArray, site);
    ASSERT_EQ(slotsArray->count(), 1);
    EXPECT_TRUE(slotsArray->writableInPlace());
    const slot_t slotsRetained =
        rtdata::retainArrayForSecondName(type::TypeCode::Array, rtdata::toSlot(slotsArray));
    EXPECT_EQ(slotsRetained, rtdata::toSlot(slotsArray));
    EXPECT_EQ(slotsArray->count(), 2);
    EXPECT_FALSE(slotsArray->writableInPlace());
    releaseValue(slotsArray);
    EXPECT_EQ(slotsArray->count(), 1);
    EXPECT_TRUE(slotsArray->writableInPlace());
    releaseValue(slotsArray);

    // A declaration that is not an array keeps its word, and an empty value takes no holder.
    Array *other = Array::createAt(site, mm::autoSpace(), intArrayType, std::size_t{2});
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(
        rtdata::retainArrayForSecondName(type::TypeCode::Int64, rtdata::toSlot(other)),
        rtdata::toSlot(other));
    EXPECT_EQ(other->count(), 1);
    EXPECT_EQ(rtdata::retainArrayForSecondName(type::TypeCode::Array, NullSlot), NullSlot);
    releaseValue(other);
}

// The controls for the `--gc-check counts` leak criterion. Each leaves an unreachable value whose
// count is positive, so the count reading at the end of the run must still name it. They are
// DISABLED_ so the ordinary count run keeps its fourteen balanced cases; a plan that reads a
// control runs it with --gtest_also_run_disabled_tests and --gtest_filter.
TEST(ValueAllocation, DISABLED_CountCriterionMultiHold) {
    // One value held twice and reachable from nothing: no dead holder's count can clear it.
    const auto site = std::source_location::current();
    String *text   = String::createAt(site, 5, mm::autoSpace());
    ASSERT_NE(text, nullptr);
    ASSERT_EQ(text->count(), 1);
    text->retainCount();
    ASSERT_EQ(text->count(), 2);
}

TEST(ValueAllocation, DISABLED_CountCriterionHeldChild) {
    // A leaked tuple and the String it holds: the tuple's own holder is a positive count, so the
    // side table has no zero-count owner to release the String through, and both stay counted.
    type::TupleType *oneString =
        type::TupleType::create(std::vector<type::Type *>{type::Type::String()});
    ASSERT_NE(oneString, nullptr);
    String *text = String::from("count criterion child", mm::autoSpace());
    ASSERT_NE(text, nullptr);
    Tuple *tuple = Tuple::create(1, mm::autoSpace());
    ASSERT_NE(tuple, nullptr);
    tuple->set(0, text, oneString);
    ASSERT_EQ(text->count(), 2);
    // Give up the creator's holder, keeping only the tuple's hold on the String and the tuple's own.
    text->releaseCount();
    ASSERT_EQ(text->count(), 1);
    ASSERT_EQ(tuple->count(), 1);
}

TEST(ValueAllocation, DISABLED_CountCriterionMutualCycle) {
    // Two Ref boxes holding each other: each count is one, held by the other, and neither is
    // reachable from a root. There is no zero-count value to start the release chain.
    rtdata::RefBox *first = rtdata::RefBox::create(mm::autoSpace(), type::Type::String(), NullSlot);
    rtdata::RefBox *second = rtdata::RefBox::create(mm::autoSpace(), type::Type::String(), NullSlot);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    first->set(rtdata::toSlot(second));
    second->set(rtdata::toSlot(first));
    first->releaseCount();
    second->releaseCount();
    ASSERT_EQ(first->count(), 1);
    ASSERT_EQ(second->count(), 1);
}

} // namespace
