// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/handle.h"

#include "camel/core/graph_id.h"
#include "camel/core/mm.h"
#include "camel/core/mm/alloc/asan_region.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/base.h"
#include "camel/rt/core.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include "region_parent.h"
#include "test_table.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace heap = camel::rt::heap;
using heap::at;
using heap::Bytes;
using heap::Error;
using heap::Fn;
using heap::Foreign;
using heap::Map;
using heap::RefBox;
using heap::Region;
using heap::set;
using heap::Set;
using heap::Str;

struct CountedResource {
    int *released;
    int value;
};

void releaseCountedResource(void *resource) {
    auto *r = static_cast<CountedResource *>(resource);
    ++*r->released;
    delete r;
}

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

camel::core::rtdata::ForeignResourceDescriptor
resourceDescriptor(int *released, bool finalizable = true) {
    camel::core::rtdata::ForeignResourceDescriptor descriptor;
    descriptor.kind        = "region-test";
    descriptor.deleter     = releaseCountedResource;
    descriptor.finalizable = finalizable;
    return descriptor;
}

CountedResource *makeResource(int *released, int value = 7) {
    return new CountedResource{released, value};
}

camel::rt::Site testSite() {
    static const char text[] = "index out of range";
    static const char brief[] = "index out of range";
    static const char kind[] = "IndexOutOfRange";
    static const char message[] = "index out of range";
    static const char location[] = "region_test.cpp:1:1";
    return {text, brief, kind, message, location, nullptr};
}

TEST(Region, InlineAndOverflowBlocksAreAlignedAndReset) {
    Region region;
    EXPECT_TRUE(region.empty());
    EXPECT_EQ(region.usedBytes(), 0u);

    std::byte *inlineValue = static_cast<std::byte *>(region.alloc(128, 64));
    ASSERT_NE(inlineValue, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(inlineValue) % 64, 0u);
    EXPECT_TRUE(region.contains(inlineValue));
    EXPECT_EQ(region.heapBlockCount(), 0u);
    EXPECT_GT(region.inlineUsed(), 0u);

    std::byte *heapValue = static_cast<std::byte *>(region.alloc(8192, 128));
    ASSERT_NE(heapValue, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(heapValue) % 128, 0u);
    EXPECT_TRUE(region.contains(heapValue));
    EXPECT_GE(region.heapBlockCount(), 1u);
    EXPECT_FALSE(region.empty());
    EXPECT_GT(region.usedBytes(), 0u);

    region.reset();
    EXPECT_TRUE(region.empty());
    EXPECT_EQ(region.usedBytes(), 0u);
    EXPECT_EQ(region.inlineUsed(), 0u);
    EXPECT_EQ(region.heapBlockCount(), 0u);

#if !defined(NDEBUG) && !defined(CAMEL_MM_ASAN_REGIONS)
    EXPECT_EQ(static_cast<unsigned char>(inlineValue[0]), 0xDD);
#endif

    std::byte *again = static_cast<std::byte *>(region.alloc(128, 64));
    ASSERT_NE(again, nullptr);
    EXPECT_TRUE(region.contains(again));
    EXPECT_EQ(again, inlineValue);
    region.reset();
}

TEST(Region, ConstructsAllNineTypesWithZeroCount) {
    int released = 0;
    Region region;
    camel::runtime::Program program;
    {
        Str text = Str::make(region, "hello");
        Bytes bytes = Bytes::make(region, "bytes");
        heap::Array<int64_t> array = heap::Array<int64_t>::make(region, 2);
        camel::core::type::TupleType *emptyClosure =
            camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
        camel::runtime::GCGraph *graph = makeTestGraph(camel::runtime::GraphId{1});
        camel::runtime::EnvTableSetBuilder tables;
        tables.addModule("region$test");
        camel::runtime::EnvEntryKey key;
        key.module        = "region$test";
        key.qualifiedName = "f";
        key.signature     = "i64";
        key.overload      = "0";
        tables.addEntry(std::move(key), graph);
        camel::runtime::EnvTableSet *tableSet = tables.build();
        ASSERT_NE(tableSet, nullptr);
        program.setEnvTables(tableSet);
        program.recordGraphTable(graph, tableSet->all().front());
        Fn<int64_t(int64_t)> function = Fn<int64_t(int64_t)>::make(
            region, program, graph, emptyClosure);
        RefBox<int64_t> box = RefBox<int64_t>::make(
            region, camel::core::type::Type::Int64(),
            camel::core::rtdata::toSlot(int64_t{3}));
        Map<int64_t, int64_t> map = Map<int64_t, int64_t>::make(region);
        Set<int64_t> set = Set<int64_t>::make(region);
        Error error = Error::make(region, "kind", "message", "file.cml:1:1");
        Foreign foreign = Foreign::make(region, resourceDescriptor(&released), makeResource(&released));

        for (camel::core::rtdata::Object *object :
             {static_cast<camel::core::rtdata::Object *>(text.get()),
              static_cast<camel::core::rtdata::Object *>(bytes.get()),
              static_cast<camel::core::rtdata::Object *>(array.get()),
              static_cast<camel::core::rtdata::Object *>(function.get()),
              static_cast<camel::core::rtdata::Object *>(box.get()),
              static_cast<camel::core::rtdata::Object *>(map.get()),
              static_cast<camel::core::rtdata::Object *>(set.get()),
              static_cast<camel::core::rtdata::Object *>(error.get()),
              static_cast<camel::core::rtdata::Object *>(foreign.get())}) {
            ASSERT_NE(object, nullptr);
            EXPECT_TRUE(object->isRegionObject());
            EXPECT_FALSE(object->isCountedAllocation());
            EXPECT_EQ(object->count(), 0u);
            EXPECT_TRUE(region.contains(object));
        }

        EXPECT_GT(region.objectCount(), 9u);
        EXPECT_GT(region.objectBytes(), 0u);
        EXPECT_GT(region.usedBytes(), 0u);
        EXPECT_EQ(released, 0);
    }

    region.reset();
    EXPECT_EQ(released, 1);
    EXPECT_EQ(region.objectCount(), 0u);
    EXPECT_EQ(region.objectBytes(), 0u);
    EXPECT_TRUE(region.empty());
}

TEST(Region, ResetReleasesCountedChildren) {
    int released = 0;
    Region region;
    {
        camel::core::rtdata::ForeignResourceObject *raw =
            camel::core::rtdata::ForeignResourceObject::create(
                camel::core::mm::autoSpace(), resourceDescriptor(&released), makeResource(&released));
        Foreign counted(raw);
        ASSERT_EQ(counted.get()->count(), 1u);

        RefBox<Foreign> holder = RefBox<Foreign>::make(
            region, camel::core::type::Type::String(),
            camel::core::rtdata::toSlot(counted.get()));
        EXPECT_EQ(holder.get()->count(), 0u);
        EXPECT_EQ(counted.get()->count(), 2u);
    }

    EXPECT_EQ(released, 0);
    region.reset();
    EXPECT_EQ(released, 1);
    EXPECT_TRUE(region.empty());
}

TEST(Region, ConstructorChildIsCounted) {
    Region region;
    RegionParent *parent = RegionParent::make(region);
    ASSERT_NE(parent, nullptr);
    EXPECT_TRUE(parent->isRegionObject());
    EXPECT_EQ(parent->count(), 0);

    ::String *child = parent->child();
    ASSERT_NE(child, nullptr);
    EXPECT_FALSE(child->isRegionObject());
    EXPECT_EQ(child->count(), 1);
    EXPECT_TRUE(child->isCountedAllocation());

    region.reset();
    EXPECT_TRUE(region.empty());
}

TEST(Region, DestructorReleasesCountedChildren) {
    int released = 0;
    {
        Region region;
        {
            camel::core::rtdata::ForeignResourceObject *raw =
                camel::core::rtdata::ForeignResourceObject::create(
                    camel::core::mm::autoSpace(), resourceDescriptor(&released),
                    makeResource(&released));
            Foreign counted(raw);
            RefBox<Foreign> holder = RefBox<Foreign>::make(
                region, camel::core::type::Type::String(),
                camel::core::rtdata::toSlot(counted.get()));
            ASSERT_EQ(counted.get()->count(), 2u);
        }
        EXPECT_EQ(released, 0);
    }
    EXPECT_EQ(released, 1);
}

TEST(Region, FunctionCloneMarksAndNotesItsCompleteAllocation) {
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    Region region;
    TupleType *closureType = TupleType::create(std::vector<Type *>{Type::Int64()});
    camel::runtime::GCGraph *sourceGraph = makeTestGraph(camel::runtime::GraphId{1});
    Function *source =
        Function::create(sourceGraph, closureType, region, test_support::tableForGraph(sourceGraph));
    source->tuple()->data()[0] = camel::core::rtdata::toSlot(int64_t{7});
    ASSERT_EQ(region.objectCount(), 1u);

    const size_t beforeCount = region.objectCount();
    const size_t beforeBytes = region.objectBytes();
    auto *cloned = static_cast<Function *>(source->clone(region, nullptr));
    ASSERT_NE(cloned, nullptr);
    EXPECT_TRUE(cloned->isRegionObject());
    EXPECT_FALSE(cloned->isCountedAllocation());
    EXPECT_EQ(cloned->count(), 0u);
    EXPECT_EQ(cloned->targetKind(), FunctionTargetKind::Graph);
    EXPECT_EQ(cloned->tuple()->slotAt(0), camel::core::rtdata::toSlot(int64_t{7}));
    EXPECT_EQ(region.objectCount(), beforeCount + 1);
    EXPECT_EQ(region.objectBytes(), beforeBytes + cloned->allocatedSize());

    TupleType *emptyClosure = TupleType::create(std::vector<Type *>{});
    camel::runtime::GCGraph *emptySourceGraph = makeTestGraph(camel::runtime::GraphId{1});
    Function *emptySource = Function::create(
        emptySourceGraph, emptyClosure, region, test_support::tableForGraph(emptySourceGraph));
    ASSERT_EQ(region.objectCount(), beforeCount + 2);
    const size_t emptyBeforeCount = region.objectCount();
    const size_t emptyBeforeBytes = region.objectBytes();
    auto *emptyClone = static_cast<Function *>(emptySource->clone(region, nullptr));
    ASSERT_NE(emptyClone, nullptr);
    EXPECT_TRUE(emptyClone->isRegionObject());
    ASSERT_NE(emptyClone->tuple(), nullptr);
    EXPECT_EQ(emptyClone->tuple()->size(), 0u);
    EXPECT_EQ(region.objectCount(), emptyBeforeCount + 1);
    EXPECT_EQ(region.objectBytes(), emptyBeforeBytes + emptyClone->allocatedSize());

    region.reset();
    EXPECT_EQ(region.objectCount(), 0u);
    EXPECT_EQ(region.objectBytes(), 0u);
    EXPECT_TRUE(region.empty());
}

TEST(Region, StreamCloneMarksAndNotesItsObject) {
    Region region;
    const camel::core::type::Type *elementType = camel::core::type::Type::Int64();
    Stream *source = Stream::createFailed(NullSlot, elementType, region);
    ASSERT_EQ(region.objectCount(), 1u);
    const size_t beforeCount = region.objectCount();
    const size_t beforeBytes = region.objectBytes();
    auto *cloned = static_cast<Stream *>(source->clone(region, nullptr));
    ASSERT_NE(cloned, nullptr);
    EXPECT_TRUE(cloned->isRegionObject());
    EXPECT_FALSE(cloned->isCountedAllocation());
    EXPECT_EQ(cloned->count(), 0u);
    EXPECT_EQ(cloned->form(), Stream::Form::Failed);
    EXPECT_EQ(region.objectCount(), beforeCount + 1);
    EXPECT_EQ(region.objectBytes(), beforeBytes + sizeof(Stream));

    region.reset();
    EXPECT_EQ(region.objectCount(), 0u);
    EXPECT_EQ(region.objectBytes(), 0u);
    EXPECT_TRUE(region.empty());
}

#ifndef NDEBUG
TEST(Region, CountedContainerRefusesARegionObject) {
    Region region;
    Str child = Str::make(region, "child");
    const camel::core::type::ArrayType *arrayType =
        camel::core::type::ArrayType::create(camel::core::type::Type::String());
    heap::Array<Str> counted(
        ::Array::create(camel::core::mm::autoSpace(), arrayType, 1));

    EXPECT_DEATH({ (void)heap::set(counted, 0, child, testSite()); }, "region object");
}
#endif

} // namespace