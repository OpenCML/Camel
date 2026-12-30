// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm.h"
#include "camel/core/mm/block.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/complex.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/view.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/pure.h"
#include "camel/runtime/program_fwd.h"
#include "stdlib/graph/handle.h"
#include "stdlib/json/value.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <new>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

namespace rtdata = camel::core::rtdata;
namespace mm     = camel::core::mm;
namespace type   = camel::core::type;
namespace graphmod = camel::graphmod;
namespace json     = camel::json;

using camel::core::mm::IAllocator;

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

bool countMode() { return mm::collectorMode() == mm::CollectorMode::Count; }

void expectBlocksBackTo(uint64_t before) { EXPECT_EQ(mm::blockLiveCount(), before); }

/// Drops the caller's count. Count mode releases at zero by itself; the mark-sweep run releases the
/// value explicitly after its count reaches zero.
void releaseValue(rtdata::Object *object) {
    ASSERT_NE(object, nullptr);
    object->releaseCount();
    if (!countMode() && object->count() == 0) {
        object->release();
    }
}

/// An allocator that refuses every request, for the allocation-failure cleanup path.
class RejectAllocator final : public IAllocator {
  public:
    size_t allocCount = 0;

    void *alloc(size_t, size_t) override {
        ++allocCount;
        return nullptr;
    }

    void free(void *, size_t) override {
        ADD_FAILURE() << "a rejected allocation was freed";
    }
};

TEST(ValueAllocationModules, ComplexAndViewReadCarrySite) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    rtdata::Complex *boxed =
        rtdata::Complex::createAt(site, 1.5, -2.25, type::TypeCode::Complex128, mm::autoSpace());
    ASSERT_NE(boxed, nullptr);
    expectSite("complex c128", boxed, site);
    EXPECT_EQ(boxed->typeCode(), type::TypeCode::Complex128);
    EXPECT_DOUBLE_EQ(boxed->real(), 1.5);
    EXPECT_DOUBLE_EQ(boxed->imaginary(), -2.25);
    releaseValue(boxed);

    alignas(8) std::byte bytes[16] = {};
    const double real = 3.25, imaginary = -4.5;
    std::memcpy(bytes, &real, sizeof(real));
    std::memcpy(bytes + sizeof(real), &imaginary, sizeof(imaginary));
    rtdata::Complex *read = rtdata::fromSlot<rtdata::Complex *>(
        rtdata::readPureComplexAt(site, bytes, type::TypeCode::Complex128, mm::autoSpace()));
    ASSERT_NE(read, nullptr);
    expectSite("view read complex", read, site);
    EXPECT_DOUBLE_EQ(read->real(), real);
    EXPECT_DOUBLE_EQ(read->imaginary(), imaginary);
    releaseValue(read);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, RefBoxCarriesSiteAndKeepsReleaseProtocol) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    String *content = String::fromAt(site, "boxed", mm::autoSpace());
    ASSERT_NE(content, nullptr);
    expectSite("ref content", content, site);
    rtdata::RefBox *box = rtdata::RefBox::createAt(
        site, mm::autoSpace(), type::Type::String(), rtdata::toSlot(content));
    ASSERT_NE(box, nullptr);
    expectSite("RefBox", box, site);
    EXPECT_EQ(box->get(), rtdata::toSlot(content));
    EXPECT_EQ(box->count(), 1);
    EXPECT_EQ(content->count(), 2);
    box->set(NullSlot);
    EXPECT_EQ(box->get(), NullSlot);
    EXPECT_EQ(content->count(), 1);
    releaseValue(box);
    releaseValue(content);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, ForeignCarriesSiteAndDisposesAtRelease) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    int disposed          = 0;
    rtdata::ForeignResourceDescriptor descriptor;
    descriptor.kind = "test-resource";
    descriptor.deleter = [&disposed](void *) { ++disposed; };
    int resource = 42;
    rtdata::ForeignResourceObject *foreign =
        rtdata::ForeignResourceObject::createAt(site, mm::autoSpace(), descriptor, &resource);
    ASSERT_NE(foreign, nullptr);
    expectSite("Foreign", foreign, site);
    EXPECT_EQ(foreign->count(), 1);
    EXPECT_FALSE(foreign->disposed());
    EXPECT_EQ(foreign->resource(), &resource);
    releaseValue(foreign);
    EXPECT_EQ(disposed, 1);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, ForeignAllocationFailureDisposesResource) {
    const auto site = std::source_location::current();
    RejectAllocator allocator;
    int disposed = 0;
    rtdata::ForeignResourceDescriptor descriptor;
    descriptor.kind = "test-resource";
    descriptor.deleter = [&disposed](void *) { ++disposed; };
    int resource = 7;
    EXPECT_THROW(
        rtdata::ForeignResourceObject::createAt(site, allocator, descriptor, &resource),
        std::bad_alloc);
    EXPECT_EQ(disposed, 1);
    EXPECT_EQ(allocator.allocCount, 1u);
}

TEST(ValueAllocationModules, StreamFormsCarrySiteAndRelease) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    Array *source = Array::createAt(site, mm::autoSpace(), 0);
    ASSERT_NE(source, nullptr);
    expectSite("stream source", source, site);
    Stream *sequence = Stream::createSequenceAt(
        site, source, type::Type::Int64(), type::Type::Int64(), 0, mm::autoSpace());
    ASSERT_NE(sequence, nullptr);
    expectSite("Stream sequence", sequence, site);
    EXPECT_TRUE(sequence->isSequence());
    releaseValue(sequence);
    releaseValue(source);

    Tuple *captures = Tuple::createAt(site, 0, mm::autoSpace());
    ASSERT_NE(captures, nullptr);
    expectSite("stream captures", captures, site);
    const auto graph = camel::runtime::GraphId{1};
    Stream *region = Stream::createRegionAt(
        site, nullptr, graph, 0, captures, nullptr, mm::autoSpace());
    ASSERT_NE(region, nullptr);
    expectSite("Stream region", region, site);
    EXPECT_TRUE(region->isRegion());
    EXPECT_EQ(region->captures(), captures);
    Stream *join = Stream::createJoinAt(
        site, nullptr, graph, 0, captures, nullptr, mm::autoSpace());
    ASSERT_NE(join, nullptr);
    expectSite("Stream join", join, site);
    EXPECT_TRUE(join->isJoin());
    EXPECT_EQ(join->captures(), captures);
    releaseValue(region);
    releaseValue(join);
    releaseValue(captures);

    Stream *child = Stream::createFailedAt(
        site, rtdata::toSlot<int64_t>(9), type::Type::Int64(), mm::autoSpace());
    ASSERT_NE(child, nullptr);
    expectSite("Stream failed", child, site);
    EXPECT_TRUE(child->isFailed());
    EXPECT_EQ(rtdata::fromSlot<int64_t>(child->failedElement()), 9);
    Stream *tryStream = Stream::createTryAt(
        site, child, type::Type::Int64(), false, mm::autoSpace());
    ASSERT_NE(tryStream, nullptr);
    expectSite("Stream try", tryStream, site);
    EXPECT_TRUE(tryStream->isTry());
    releaseValue(tryStream);
    releaseValue(child);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, GraphHandleCarriesSiteAndReleases) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    const auto graph      = camel::runtime::GraphId{1};
    graphmod::Handle *handle = graphmod::Handle::createAt(
        site, graphmod::HandleKind::Graph, nullptr, nullptr, graph, 0, nullptr,
        mm::autoSpace());
    ASSERT_NE(handle, nullptr);
    expectSite("graph Handle", handle, site);
    EXPECT_EQ(handle->kind(), graphmod::HandleKind::Graph);
    EXPECT_EQ(camel::runtime::toValue(handle->graph()), camel::runtime::toValue(graph));
    EXPECT_EQ(handle->index(), 0u);
    releaseValue(handle);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, JsonValueCarriesSiteAndReleases) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    json::JsonValue *value = json::JsonValue::createAt(
        site, json::JsonValue::Kind::Int, rtdata::toSlot<int64_t>(7), mm::autoSpace());
    ASSERT_NE(value, nullptr);
    expectSite("JsonValue", value, site);
    EXPECT_EQ(value->kind(), json::JsonValue::Kind::Int);
    EXPECT_EQ(rtdata::fromSlot<int64_t>(value->payload()), 7);
    releaseValue(value);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, DefaultEntriesRecordCallerSite) {
    const uint64_t blocks = mm::blockLiveCount();
    rtdata::Complex *oldComplex =
        rtdata::Complex::create(1.0, 2.0, type::TypeCode::Complex64, mm::autoSpace());
    ASSERT_NE(oldComplex, nullptr);
    expectCallerSite("old complex", oldComplex);
    releaseValue(oldComplex);

    alignas(8) std::byte bytes[16] = {};
    const double real = 3.0, imaginary = 4.0;
    std::memcpy(bytes, &real, sizeof(real));
    std::memcpy(bytes + sizeof(real), &imaginary, sizeof(imaginary));
    rtdata::Complex *oldRead = rtdata::fromSlot<rtdata::Complex *>(
        rtdata::readPureComplex(bytes, type::TypeCode::Complex128));
    ASSERT_NE(oldRead, nullptr);
    expectCallerSite("old view read complex", oldRead);
    releaseValue(oldRead);

    rtdata::RefBox *oldRef = rtdata::RefBox::create(
        mm::autoSpace(), type::Type::Int64(), rtdata::toSlot<int64_t>(5));
    ASSERT_NE(oldRef, nullptr);
    expectCallerSite("old RefBox", oldRef);
    releaseValue(oldRef);

    int disposed = 0;
    rtdata::ForeignResourceDescriptor descriptor;
    descriptor.kind = "old-resource";
    descriptor.deleter = [&disposed](void *) { ++disposed; };
    int resource = 11;
    rtdata::ForeignResourceObject *oldForeign =
        rtdata::ForeignResourceObject::create(mm::autoSpace(), descriptor, &resource);
    ASSERT_NE(oldForeign, nullptr);
    expectCallerSite("old Foreign", oldForeign);
    releaseValue(oldForeign);
    EXPECT_EQ(disposed, 1);

    Stream *oldStream =
        Stream::createFailed(NullSlot, type::Type::Int64(), mm::autoSpace());
    ASSERT_NE(oldStream, nullptr);
    expectCallerSite("old Stream", oldStream);
    releaseValue(oldStream);

    graphmod::Handle *oldHandle = graphmod::Handle::create(
        graphmod::HandleKind::Graph, nullptr, nullptr, camel::runtime::GraphId{1}, 0, nullptr,
        mm::autoSpace());
    ASSERT_NE(oldHandle, nullptr);
    expectCallerSite("old graph Handle", oldHandle);
    releaseValue(oldHandle);

    json::JsonValue *oldJson = json::JsonValue::create(
        json::JsonValue::Kind::Int, rtdata::toSlot<int64_t>(3), mm::autoSpace());
    ASSERT_NE(oldJson, nullptr);
    expectCallerSite("old JsonValue", oldJson);
    releaseValue(oldJson);

    json::JsonValue *parsed = json::JsonValue::fromJson(nlohmann::json(7));
    ASSERT_NE(parsed, nullptr);
#ifndef NDEBUG
    // fromJson is a site-aware producer: an Int document is made at the source_location::current()
    // passed to the Kind::Int createAt call inside src/stdlib/json/value.cpp, not by an old
    // empty-site entry.
    const uint32_t jsonSite = parsed->allocationSite();
    EXPECT_NE(jsonSite, 0u);
    EXPECT_EQ(camel::rt::allocationSiteFile(jsonSite),
              std::string_view("../src/stdlib/json/value.cpp"));
    EXPECT_EQ(camel::rt::allocationSiteLine(jsonSite), 125u);
    std::cout << "SITE json fromJson: file=" << camel::rt::allocationSiteFile(jsonSite)
              << " line=" << camel::rt::allocationSiteLine(jsonSite) << " id=" << jsonSite << "\n";
#else
    expectCallerSite("json fromJson", parsed);
#endif
    EXPECT_EQ(parsed->kind(), json::JsonValue::Kind::Int);
    releaseValue(parsed);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, ViewComplexCarriesSiteAndOwnsChildren) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    alignas(16) std::byte structBytes[16] = {};
    const float real = 1.25f, imaginary = -2.5f;
    std::memcpy(structBytes, &real, sizeof(real));
    std::memcpy(structBytes + sizeof(real), &imaginary, sizeof(imaginary));

    type::StructTypeFactory factory;
    ASSERT_TRUE(factory.add("z", type::Type::Complex64()));
    type::StructType *structType = factory.build();
    ASSERT_NE(structType, nullptr);
    const type::DataLayout *structLayout = type::pureDataLayout(structType);
    ASSERT_NE(structLayout, nullptr);
    ASSERT_TRUE(structLayout->aggregate);
    ASSERT_EQ(structLayout->fieldCount, 1u);
    ASSERT_EQ(structLayout->fieldOffsets[0], 0u);
    slot_t structView = rtdata::pureViewOf(
        structBytes, structType, structLayout, structLayout->size);
    ASSERT_TRUE(rtdata::fromSlot<Struct *>(structView)->isView());
    Struct *materializedStruct = rtdata::fromSlot<Struct *>(
        rtdata::materializeIfViewAt(site, structView, structType));
    ASSERT_NE(materializedStruct, nullptr);
    expectSite("view complex struct", materializedStruct, site);
    rtdata::Complex *structComplex = materializedStruct->get<rtdata::Complex *>(0);
    ASSERT_NE(structComplex, nullptr);
    expectSite("view complex struct child", structComplex, site);
    EXPECT_EQ(structComplex->typeCode(), type::TypeCode::Complex64);
    EXPECT_FLOAT_EQ(structComplex->realF(), real);
    EXPECT_FLOAT_EQ(structComplex->imaginaryF(), imaginary);
    EXPECT_EQ(structComplex->count(), 1);
    EXPECT_FALSE(materializedStruct->isView());
    releaseValue(materializedStruct);

    alignas(16) std::byte tupleBytes[16] = {};
    const double realD = 3.5, imaginaryD = -4.75;
    std::memcpy(tupleBytes, &realD, sizeof(realD));
    std::memcpy(tupleBytes + sizeof(realD), &imaginaryD, sizeof(imaginaryD));
    type::TupleType *tupleType = type::TupleType::create(
        std::vector<type::Type *>{type::Type::Complex128()});
    ASSERT_NE(tupleType, nullptr);
    const type::DataLayout *tupleLayout = type::pureDataLayout(tupleType);
    ASSERT_NE(tupleLayout, nullptr);
    ASSERT_TRUE(tupleLayout->aggregate);
    ASSERT_EQ(tupleLayout->fieldCount, 1u);
    ASSERT_EQ(tupleLayout->fieldOffsets[0], 0u);
    slot_t tupleView = rtdata::pureViewOf(
        tupleBytes, tupleType, tupleLayout, tupleLayout->size);
    ASSERT_TRUE(rtdata::fromSlot<Tuple *>(tupleView)->isView());
    Tuple *materializedTuple = rtdata::fromSlot<Tuple *>(
        rtdata::materializeIfViewAt(site, tupleView, tupleType));
    ASSERT_NE(materializedTuple, nullptr);
    expectSite("view complex tuple", materializedTuple, site);
    rtdata::Complex *tupleComplex = materializedTuple->get<rtdata::Complex *>(0);
    ASSERT_NE(tupleComplex, nullptr);
    expectSite("view complex tuple child", tupleComplex, site);
    EXPECT_EQ(tupleComplex->typeCode(), type::TypeCode::Complex128);
    EXPECT_DOUBLE_EQ(tupleComplex->real(), realD);
    EXPECT_DOUBLE_EQ(tupleComplex->imaginary(), imaginaryD);
    EXPECT_EQ(tupleComplex->count(), 1);
    releaseValue(materializedTuple);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, NestedViewCarriesSiteAndOwnsChildren) {
    const uint64_t blocks = mm::blockLiveCount();
    const auto site       = std::source_location::current();
    alignas(16) std::byte bytes[16] = {};
    const float real = 2.5f, imaginary = 3.25f;
    std::memcpy(bytes, &real, sizeof(real));
    std::memcpy(bytes + sizeof(real), &imaginary, sizeof(imaginary));

    type::TupleType *innerType = type::TupleType::create(
        std::vector<type::Type *>{type::Type::Complex64()});
    ASSERT_NE(innerType, nullptr);
    type::StructTypeFactory factory;
    ASSERT_TRUE(factory.add("pair", innerType));
    type::StructType *outerType = factory.build();
    ASSERT_NE(outerType, nullptr);
    const type::DataLayout *outerLayout = type::pureDataLayout(outerType);
    ASSERT_NE(outerLayout, nullptr);
    ASSERT_TRUE(outerLayout->aggregate);
    ASSERT_EQ(outerLayout->fieldCount, 1u);
    ASSERT_EQ(outerLayout->fieldOffsets[0], 0u);
    slot_t outerView = rtdata::pureViewOf(bytes, outerType, outerLayout, outerLayout->size);
    ASSERT_TRUE(rtdata::fromSlot<Struct *>(outerView)->isView());
    Struct *outer = rtdata::fromSlot<Struct *>(
        rtdata::materializeIfViewAt(site, outerView, outerType));
    ASSERT_NE(outer, nullptr);
    expectSite("view nested outer", outer, site);
    Tuple *inner = outer->get<Tuple *>(0);
    ASSERT_NE(inner, nullptr);
    expectSite("view nested inner", inner, site);
    rtdata::Complex *child = inner->get<rtdata::Complex *>(0);
    ASSERT_NE(child, nullptr);
    expectSite("view nested child", child, site);
    EXPECT_EQ(child->typeCode(), type::TypeCode::Complex64);
    EXPECT_FLOAT_EQ(child->realF(), real);
    EXPECT_FLOAT_EQ(child->imaginaryF(), imaginary);
    EXPECT_EQ(child->count(), 1);
    releaseValue(outer);
    expectBlocksBackTo(blocks);
}

TEST(ValueAllocationModules, FixedValueFactoriesKeepConstructionPrivate) {
    static_assert(
        !std::is_constructible_v<rtdata::Complex, double, double, type::TypeCode>,
        "Complex must be made through createAt/create");
    static_assert(
        !std::is_constructible_v<rtdata::RefBox, const type::Type *, slot_t>,
        "RefBox must be made through createAt/create");
    static_assert(
        !std::is_constructible_v<
            rtdata::ForeignResourceObject, rtdata::ForeignResourceDescriptor, void *>,
        "ForeignResourceObject must be made through createAt/create");
    static_assert(
        !std::is_constructible_v<Stream, Stream::Form>,
        "Stream must be made through its factories");
    static_assert(
        !std::is_constructible_v<
            graphmod::Handle, graphmod::HandleKind, const camel::runtime::Program *,
            const camel::runtime::GraphTransaction *, rtdata::Object *, camel::runtime::GraphId,
            uint32_t, type::Type *>,
        "Handle must be made through its factories");
    static_assert(
        !std::is_constructible_v<json::JsonValue, json::JsonValue::Kind, slot_t>,
        "JsonValue must be made through createAt/create");
    SUCCEED();
}

} // namespace