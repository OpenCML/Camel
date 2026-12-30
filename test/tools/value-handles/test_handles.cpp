// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/handle.h"

#include "camel/core/graph_id.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/runtime.h"
#include "camel/execute/function_call.h"
#include "camel/rt/core.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/install.h"
#include "camel/runtime/program_fwd.h"

#include "test_table.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <sstream>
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
using heap::set;
using heap::Set;
using heap::Str;

static_assert(sizeof(Str) == sizeof(void *), "Str is one pointer");
static_assert(sizeof(Bytes) == sizeof(void *), "Bytes is one pointer");
static_assert(sizeof(heap::Array<int64_t>) == sizeof(void *), "Array is one pointer");
static_assert(sizeof(Fn<int64_t(int64_t)>) == sizeof(void *), "Fn is one pointer");
static_assert(sizeof(RefBox<int64_t>) == sizeof(void *), "RefBox is one pointer");
static_assert(sizeof(Map<int64_t, int64_t>) == sizeof(void *), "Map is one pointer");
static_assert(sizeof(Set<int64_t>) == sizeof(void *), "Set is one pointer");
static_assert(sizeof(Error) == sizeof(void *), "Error is one pointer");
static_assert(sizeof(Foreign) == sizeof(void *), "Foreign is one pointer");

camel::rt::Site indexSite() {
    static const char message[] =
        "Index \x1f"
        "0 is out of range for \x1f"
        "1 of length \x1f"
        "2.";
    static const char text[] =
        "  --> test.cml:1:1\n"
        "Error: IndexOutOfRange: Index \x1f"
        "0 is out of range for \x1f"
        "1 of length \x1f"
        "2.";
    static const char brief[] =
        "test.cml:1:1: Error: IndexOutOfRange: Index \x1f"
        "0 is out of range for \x1f"
        "1 of length \x1f"
        "2.";
    return camel::rt::Site{
        text, brief, "IndexOutOfRange", message, "test.cml:1:1", nullptr};
}

/// Every handle has the same one-pointer rule: copy adds one count, move transfers the pointer,
/// assignment replaces one holder for another, and the destructor drops what the handle owns.
template <typename Handle>
void checkHandleCounts(camel::core::rtdata::Object *object) {
    using Underlying = typename Handle::Underlying;
    ASSERT_EQ(object->count(), 1);
    {
        Handle a(static_cast<Underlying *>(object));
        a.retain();
        ASSERT_EQ(object->count(), 2);

        Handle b(a);
        ASSERT_EQ(object->count(), 3);
        ASSERT_EQ(b.get(), object);

        Handle c(std::move(b));
        EXPECT_EQ(b.get(), nullptr);
        ASSERT_EQ(object->count(), 3);

        c = c;
        ASSERT_EQ(object->count(), 3);

        Handle d(std::move(c));
        EXPECT_EQ(c.get(), nullptr);
        ASSERT_EQ(object->count(), 3);

        a = std::move(d);
        EXPECT_EQ(d.get(), nullptr);
        EXPECT_EQ(a.get(), object);
        ASSERT_EQ(object->count(), 2);

        a = a;
        ASSERT_EQ(object->count(), 2);

        a = std::move(a);
        ASSERT_EQ(object->count(), 2);
    }
    ASSERT_EQ(object->count(), 1);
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

TEST(Handles, EmptyHandlesAreNullAndCopyable) {
    Str text;
    Bytes bytes;
    heap::Array<int64_t> array;
    Fn<int64_t(int64_t)> function;
    RefBox<int64_t> box;
    Map<int64_t, int64_t> map;
    Set<int64_t> set;
    Error error;
    Foreign foreign;

    EXPECT_FALSE(static_cast<bool>(text));
    EXPECT_FALSE(static_cast<bool>(bytes));
    EXPECT_FALSE(static_cast<bool>(array));
    EXPECT_FALSE(static_cast<bool>(function));
    EXPECT_FALSE(static_cast<bool>(box));
    EXPECT_FALSE(static_cast<bool>(map));
    EXPECT_FALSE(static_cast<bool>(set));
    EXPECT_FALSE(static_cast<bool>(error));
    EXPECT_FALSE(static_cast<bool>(foreign));

    EXPECT_EQ(text.get(), nullptr);
    EXPECT_EQ(bytes.get(), nullptr);
    EXPECT_EQ(array.get(), nullptr);
    EXPECT_EQ(function.get(), nullptr);
    EXPECT_EQ(box.get(), nullptr);
    EXPECT_EQ(map.get(), nullptr);
    EXPECT_EQ(set.get(), nullptr);
    EXPECT_EQ(error.get(), nullptr);
    EXPECT_EQ(foreign.get(), nullptr);

    Str copied(text);
    Str moved(std::move(copied));
    copied = moved;
    copied = std::move(moved);
    EXPECT_FALSE(static_cast<bool>(copied));
    EXPECT_FALSE(static_cast<bool>(moved));
}

TEST(Handles, CopyMoveAndDestructionFollowTheCount) {
    using camel::core::mm::autoSpace;

    String *one = String::from("one", autoSpace());
    String *two = String::from("two", autoSpace());
    ASSERT_EQ(one->count(), 1);
    ASSERT_EQ(two->count(), 1);

    {
        Str a(one);
        ASSERT_EQ(one->count(), 1);

        Str b(a);
        ASSERT_EQ(one->count(), 2);
        ASSERT_EQ(b.get(), one);

        Str c(std::move(b));
        EXPECT_EQ(b.get(), nullptr);
        ASSERT_EQ(one->count(), 2);

        Str d(two);
        ASSERT_EQ(two->count(), 1);

        c = d;
        EXPECT_EQ(one->count(), 1);
        EXPECT_EQ(two->count(), 2);
        EXPECT_EQ(c.get(), two);

        Str e(std::move(c));
        EXPECT_EQ(c.get(), nullptr);
        EXPECT_EQ(two->count(), 2);

        c = std::move(e);
        EXPECT_EQ(e.get(), nullptr);
        EXPECT_EQ(two->count(), 2);

        c = c;
        EXPECT_EQ(two->count(), 2);

        c = std::move(c);
        EXPECT_EQ(two->count(), 2);
    }
}

TEST(Handles, AllNineTypesAdoptTheirObject) {
    using camel::core::mm::autoSpace;
    using camel::core::type::ArrayType;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    String *text = String::from("handle text", autoSpace());
    checkHandleCounts<Str>(text);
    {
        Str handle(text);
        EXPECT_EQ(handle.get(), text);
        EXPECT_EQ(text->count(), 1);
    }

    camel::core::rtdata::BytesObject *bytes =
        camel::core::rtdata::BytesObject::from("abc", autoSpace());
    checkHandleCounts<Bytes>(bytes);
    {
        Bytes handle(bytes);
        EXPECT_EQ(handle.get(), bytes);
        EXPECT_EQ(bytes->count(), 1);
        EXPECT_EQ(std::string(handle.get()->view()), "abc");
    }

    ArrayType *intArrayType = ArrayType::create(Type::Int64());
    ::Array *array = ::Array::create(autoSpace(), intArrayType, std::size_t{2});
    checkHandleCounts<heap::Array<int64_t>>(array);
    {
        heap::Array<int64_t> handle(array);
        EXPECT_EQ(handle.get(), array);
        EXPECT_EQ(array->count(), 1);
    }

    TupleType *emptyClosure = TupleType::create(std::vector<Type *>{});
    camel::runtime::GCGraph *functionGraph = makeTestGraph(camel::runtime::GraphId{1});
    Function *function      = Function::create(
        functionGraph, emptyClosure, autoSpace(), test_support::envTableOfGraph(functionGraph));
    checkHandleCounts<Fn<int64_t(int64_t)>>(function);
    {
        Fn<int64_t(int64_t)> handle(function);
        EXPECT_EQ(handle.get(), function);
        EXPECT_EQ(function->count(), 1);
    }

    camel::core::rtdata::RefBox *box =
        camel::core::rtdata::RefBox::create(autoSpace(), Type::Int64(), NullSlot);
    checkHandleCounts<RefBox<int64_t>>(box);
    {
        RefBox<int64_t> handle(box);
        EXPECT_EQ(handle.get(), box);
        EXPECT_EQ(box->count(), 1);
    }

    camel::core::rtdata::Table *mapTable = camel::core::rtdata::Table::create(0, 0, autoSpace());
    checkHandleCounts<Map<int64_t, int64_t>>(mapTable);
    {
        Map<int64_t, int64_t> handle(mapTable);
        EXPECT_EQ(handle.get(), mapTable);
        EXPECT_EQ(static_cast<camel::core::rtdata::Object *>(mapTable)->count(), 1);
    }

    camel::core::rtdata::Table *setTable = camel::core::rtdata::Table::create(0, 0, autoSpace());
    checkHandleCounts<Set<int64_t>>(setTable);
    {
        Set<int64_t> handle(setTable);
        EXPECT_EQ(handle.get(), setTable);
        EXPECT_EQ(static_cast<camel::core::rtdata::Object *>(setTable)->count(), 1);
    }

    Struct *error = camel::core::rtdata::fromSlot<Struct *>(
        camel::core::rtdata::makeErrorInfo("SampleError", "message", "test.cml:1:1"));
    checkHandleCounts<Error>(error);
    {
        Error handle(error);
        EXPECT_EQ(handle.get(), error);
        EXPECT_EQ(error->count(), 1);
    }

    camel::core::rtdata::ForeignResourceDescriptor descriptor;
    descriptor.kind     = "value-handles-test";
    descriptor.deleter  = [](void *resource) { delete static_cast<int *>(resource); };
    camel::core::rtdata::ForeignResourceObject *foreign =
        camel::core::rtdata::ForeignResourceObject::create(
            autoSpace(), std::move(descriptor), new int(7));
    checkHandleCounts<Foreign>(foreign);
    {
        Foreign handle(foreign);
        EXPECT_EQ(handle.get(), foreign);
        EXPECT_EQ(foreign->count(), 1);
        EXPECT_EQ(*handle.get()->resourceAs<int>(), 7);
    }
}

TEST(Handles, AtReadsAndSetMutatesOnlyWhenTheArrayHasOneHandle) {
    using camel::core::mm::autoSpace;
    using camel::core::type::ArrayType;
    using camel::core::type::Type;

    const camel::rt::Site site = indexSite();
    ArrayType *intArrayType    = ArrayType::create(Type::Int64());
    ::Array *raw                 = ::Array::create(autoSpace(), intArrayType, std::size_t{3});
    raw->set<int64_t>(0, 10);
    raw->set<int64_t>(1, 20);
    raw->set<int64_t>(2, 30);

    heap::Array<int64_t> handle(raw);
    EXPECT_EQ(at(handle, 0, site), 10);
    EXPECT_EQ(at(handle, 1, site), 20);
    EXPECT_EQ(at(handle, 2, site), 30);

    heap::Array<int64_t> moved = set(std::move(handle), 1, int64_t{99}, site);
    EXPECT_EQ(handle.get(), nullptr);
    EXPECT_EQ(moved.get(), raw);
    EXPECT_EQ(raw->count(), 1);
    EXPECT_EQ(at(moved, 1, site), 99);
    EXPECT_EQ(raw->get<int64_t>(1), 99);

    heap::Array<int64_t> copied = set(moved, 0, int64_t{55}, site);
    EXPECT_EQ(moved.get(), raw);
    EXPECT_NE(copied.get(), raw);
    EXPECT_EQ(raw->count(), 1);
    EXPECT_EQ(at(moved, 0, site), 10);
    EXPECT_EQ(at(copied, 0, site), 55);
    EXPECT_EQ(at(moved, 1, site), 99);

    heap::Array<int64_t> shared(moved);
    ASSERT_EQ(raw->count(), 2);
    heap::Array<int64_t> sharedUpdate = set(std::move(shared), 2, int64_t{77}, site);
    EXPECT_EQ(shared.get(), nullptr);
    EXPECT_NE(sharedUpdate.get(), raw);
    EXPECT_EQ(raw->count(), 1);
    EXPECT_EQ(at(moved, 2, site), 30);
    EXPECT_EQ(at(sharedUpdate, 2, site), 77);
}

TEST(Handles, AtAndSetReportTheInterpreterIndexFault) {
    using camel::core::mm::autoSpace;
    using camel::core::type::ArrayType;
    using camel::core::type::Type;

    const camel::rt::Site site = indexSite();
    ArrayType *intArrayType    = ArrayType::create(Type::Int64());
    ::Array *raw                 = ::Array::create(autoSpace(), intArrayType, std::size_t{3});
    raw->set<int64_t>(0, 1);
    raw->set<int64_t>(1, 2);
    raw->set<int64_t>(2, 3);
    heap::Array<int64_t> handle(raw);

    const auto expectFault = [&](auto &&call, int64_t index) {
        const std::string expected =
            "Index " + std::to_string(index) + " is out of range for an array of length 3.";
        try {
            call();
            ADD_FAILURE() << "index " << index << " was accepted but is out of range";
        } catch (const camel::rt::Fault &fault) {
            EXPECT_EQ(fault.kind(), "IndexOutOfRange");
            EXPECT_EQ(fault.message(), expected);
            EXPECT_EQ(fault.location(), "test.cml:1:1");
        }
    };

    expectFault([&] { (void)at(handle, 3, site); }, 3);
    expectFault([&] { (void)at(handle, -1, site); }, -1);
    expectFault([&] { (void)set(handle, 3, int64_t{7}, site); }, 3);
    expectFault([&] { (void)set(handle, -1, int64_t{7}, site); }, -1);

    EXPECT_EQ(raw->get<int64_t>(0), 1);
    EXPECT_EQ(raw->get<int64_t>(1), 2);
    EXPECT_EQ(raw->get<int64_t>(2), 3);
}

TEST(Handles, ArraysOfHandlesReadAndWriteCounts) {
    using camel::core::mm::autoSpace;
    using camel::core::type::ArrayType;
    using camel::core::type::Type;

    const camel::rt::Site site = indexSite();
    ArrayType *stringArrayType = ArrayType::create(Type::String());
    ::Array *raw                 = ::Array::create(autoSpace(), stringArrayType, std::size_t{2});
    String *first              = String::from("first", autoSpace());
    ASSERT_EQ(first->count(), 1);

    {
        heap::Array<Str> array(raw);
        heap::Array<Str> updated = set(std::move(array), 0, Str(first), site);
        EXPECT_EQ(updated.get(), raw);
        EXPECT_EQ(first->count(), 1);

        Str element = at(updated, 0, site);
        EXPECT_EQ(element.get(), first);
        EXPECT_EQ(first->count(), 2);
        EXPECT_EQ(std::string(element.get()->view()), "first");
    }
}

slot_t nativeSum(
    const Function *self, std::span<const slot_t> normal, std::span<const slot_t> with,
    uint32_t depth, camel::core::context::Context &context) {
    (void)context;
    int64_t value = static_cast<int64_t>(depth);
    value += camel::core::rtdata::fromSlot<int64_t>(normal[0]);
    value += camel::core::rtdata::fromSlot<int64_t>(with[0]);
    value += camel::core::rtdata::fromSlot<int64_t>(self->tuple()->slotAt(0));
    value += camel::core::rtdata::fromSlot<int64_t>(self->tuple()->slotAt(1));
    return camel::core::rtdata::toSlot(value);
}

slot_t nativeZero(
    const Function *, std::span<const slot_t>, std::span<const slot_t>, uint32_t,
    camel::core::context::Context &) {
    return NullSlot;
}

void writeCaptures(Function *function, int64_t first, int64_t second) {
    function->tuple()->data()[0] = camel::core::rtdata::toSlot(first);
    function->tuple()->data()[1] = camel::core::rtdata::toSlot(second);
}

std::string firstFaultText(const std::function<void()> &call) {
    try {
        call();
    } catch (const camel::core::error::RuntimeFault &fault) {
        if (!fault.formatArgs().empty()) {
            return fault.formatArgs()[0];
        }
        return fault.what();
    }
    return {};
}

std::shared_ptr<camel::core::context::Context> invokeContext() {
    static std::once_flag installed;
    std::call_once(installed, [] {
        camel_install_kernel();
        camel_install_builtin();
    });
    camel::core::context::EntryConfig config;
    config.staticModulesOnly = true;
    config.requireEntry     = false;
    return camel::core::context::Context::create(
        config, camel::core::error::DiagsConfig{});
}



TEST(NativeTarget, DispatchesWithoutGraphScopeAndReadsClosure) {
    using camel::core::mm::autoSpace;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    auto context = invokeContext();
    TupleType *closureType = TupleType::create(std::vector<Type *>{Type::Int64(), Type::Int64()});
    NativeFunctionTarget target;
    target.entry       = &nativeSum;
    target.normalCount = 1;
    target.withCount   = 1;
    Function *raw      = Function::createNative(target, closureType, autoSpace());
    Fn<int64_t(int64_t)> function(raw);
    writeCaptures(raw, 100, 200);

    const std::array<slot_t, 1> normal{camel::core::rtdata::toSlot(int64_t{20})};
    const std::array<slot_t, 1> with{camel::core::rtdata::toSlot(int64_t{3})};
    ASSERT_FALSE(camel::execute::hasCallScope());
    const slot_t result =
        camel::execute::invokeFunction(*context, raw, with, normal);
    EXPECT_EQ(camel::core::rtdata::fromSlot<int64_t>(result), 323);
}

TEST(NativeTarget, WithScopeStillCallsEntryAndNotTheInvoker) {
    using camel::core::mm::autoSpace;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    auto context = invokeContext();
    TupleType *closureType = TupleType::create(std::vector<Type *>{Type::Int64(), Type::Int64()});
    NativeFunctionTarget target;
    target.entry       = &nativeSum;
    target.normalCount = 1;
    target.withCount   = 1;
    Function *raw      = Function::createNative(target, closureType, autoSpace());
    Fn<int64_t(int64_t)> function(raw);
    writeCaptures(raw, 100, 200);

    int invokerCalls = 0;
    const std::array<slot_t, 1> normal{camel::core::rtdata::toSlot(int64_t{20})};
    const std::array<slot_t, 1> with{camel::core::rtdata::toSlot(int64_t{3})};
    slot_t result = NullSlot;
    {
        camel::execute::FunctionCallScope scope(
            *context,
            [&](Function *, const camel::runtime::Program *,
                std::span<const slot_t>, std::span<const slot_t>) -> slot_t {
                ++invokerCalls;
                return camel::core::rtdata::toSlot(int64_t{-999});
            });
        result = camel::execute::invokeFunction(*context, raw, with, normal);
    }
    EXPECT_EQ(camel::core::rtdata::fromSlot<int64_t>(result), 323);
    EXPECT_EQ(invokerCalls, 0);
}

TEST(NativeTarget, ArityMismatchUsesNativeDiagnosticBeforeScope) {
    using camel::core::mm::autoSpace;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    auto context = invokeContext();
    TupleType *closureType = TupleType::create(std::vector<Type *>{Type::Int64(), Type::Int64()});
    NativeFunctionTarget target;
    target.entry       = &nativeSum;
    target.normalCount = 1;
    target.withCount   = 1;
    Function *raw      = Function::createNative(target, closureType, autoSpace());
    Fn<int64_t(int64_t)> function(raw);
    writeCaptures(raw, 100, 200);

    const std::array<slot_t, 1> normal{camel::core::rtdata::toSlot(int64_t{20})};
    const std::array<slot_t, 1> with{camel::core::rtdata::toSlot(int64_t{3})};

    const std::string shortNormal = firstFaultText([&] {
        camel::execute::invokeFunction(
            *context, raw, with, std::span<const slot_t>{});
    });
    EXPECT_NE(
        shortNormal.find("native function invocation has an invalid target or argument count"),
        std::string::npos)
        << shortNormal;
    EXPECT_NE(shortNormal.find("target expects 1 normal and 1 with arguments"), std::string::npos)
        << shortNormal;

    const std::string shortWith = firstFaultText([&] {
        camel::execute::invokeFunction(
            *context, raw, std::span<const slot_t>{}, normal);
    });
    EXPECT_NE(
        shortWith.find("native function invocation has an invalid target or argument count"),
        std::string::npos)
        << shortWith;

    ASSERT_FALSE(camel::execute::hasCallScope());
}

TEST(NativeTarget, GraphPathStillRequiresItsScopeAndKeepsOriginalErrors) {
    using camel::core::mm::autoSpace;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    auto context = invokeContext();
    TupleType *emptyClosure = TupleType::create(std::vector<Type *>{});
    Type *valueType         = Type::Int64();
    camel::runtime::GCGraph *graphNode =
        makeTestGraph(camel::runtime::GraphId{1}, {valueType});
    Function *graph = Function::create(
        graphNode, emptyClosure, autoSpace(), test_support::envTableOfGraph(graphNode));
    Fn<int64_t(int64_t)> function(graph);
    const std::span<const slot_t> empty;

    const std::string noScope = firstFaultText([&] {
        camel::execute::invokeFunction(*context, graph, empty, empty);
    });
    EXPECT_NE(
        noScope.find("native subgraph invocation requires a callsGraphs execution scope"),
        std::string::npos)
        << noScope;

    int invokerCalls = 0;
    std::string withScope;
    {
        camel::execute::FunctionCallScope scope(
            *context,
            [&](Function *, const camel::runtime::Program *,
                std::span<const slot_t>, std::span<const slot_t>) -> slot_t {
                ++invokerCalls;
                return NullSlot;
            });
        withScope = firstFaultText([&] {
            camel::execute::invokeFunction(*context, graph, empty, empty);
        });
    }
    EXPECT_EQ(invokerCalls, 0);
    EXPECT_NE(
        withScope.find("native subgraph invocation has an invalid function or argument count"),
        std::string::npos)
        << withScope;

    const std::string nullFunction = firstFaultText([&] {
        camel::execute::invokeFunction(*context, nullptr, empty, empty);
    });
    EXPECT_NE(
        nullFunction.find("native subgraph invocation requires a callsGraphs execution scope"),
        std::string::npos)
        << nullFunction;
    {
        camel::execute::FunctionCallScope scope(
            *context,
            [&](Function *, const camel::runtime::Program *,
                std::span<const slot_t>, std::span<const slot_t>) -> slot_t {
                ++invokerCalls;
                return NullSlot;
            });
        const std::string nullWithScope = firstFaultText([&] {
            camel::execute::invokeFunction(*context, nullptr, empty, empty);
        });
        EXPECT_NE(
            nullWithScope.find(
                "native subgraph invocation has an invalid function or argument count"),
            std::string::npos)
            << nullWithScope;
    }
    EXPECT_EQ(invokerCalls, 0);
}

TEST(NativeTarget, MetadataCloneEqualsPrintAndRegionMaking) {
    using camel::core::mm::autoSpace;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    auto context = invokeContext();
    TupleType *closureType = TupleType::create(std::vector<Type *>{Type::Int64(), Type::Int64()});
    NativeFunctionTarget target;
    target.entry       = &nativeSum;
    target.normalCount = 1;
    target.withCount   = 1;
    Function *raw      = Function::createNative(target, closureType, autoSpace());
    Fn<int64_t(int64_t)> function(raw);
    writeCaptures(raw, 100, 200);

    EXPECT_EQ(raw->targetKind(), FunctionTargetKind::Native);
    EXPECT_EQ(raw->target().kind, FunctionTargetKind::Native);
    EXPECT_EQ(raw->target().native.entry, &nativeSum);
    EXPECT_EQ(raw->target().native.normalCount, 1u);
    EXPECT_EQ(raw->target().native.withCount, 1u);
    EXPECT_EQ(raw->graph(), nullptr);
    EXPECT_EQ(raw->target().graph.graph, nullptr);
    EXPECT_EQ(raw->tupleType(), closureType);
    EXPECT_EQ(raw->closureType(), closureType);

    std::ostringstream printed;
    raw->print(printed, nullptr);
    EXPECT_NE(printed.str().find("Function(native"), std::string::npos) << printed.str();

    const std::array<slot_t, 1> normal{camel::core::rtdata::toSlot(int64_t{20})};
    const std::array<slot_t, 1> with{camel::core::rtdata::toSlot(int64_t{3})};
    camel::core::rtdata::Object *clonedObject = raw->clone(autoSpace(), nullptr);
    auto *cloned                              = static_cast<Function *>(clonedObject);
    ASSERT_NE(cloned, nullptr);
    EXPECT_EQ(cloned->targetKind(), FunctionTargetKind::Native);
    EXPECT_EQ(cloned->target().native.entry, &nativeSum);
    EXPECT_EQ(cloned->tupleType(), closureType);
    const slot_t clonedResult =
        camel::execute::invokeFunction(*context, cloned, with, normal);
    EXPECT_EQ(camel::core::rtdata::fromSlot<int64_t>(clonedResult), 323);
    cloned->releaseCount();

    Function *a = Function::createNative(target, closureType, autoSpace());
    Fn<int64_t(int64_t)> handleA(a);
    Function *b = Function::createNative(target, closureType, autoSpace());
    Fn<int64_t(int64_t)> handleB(b);
    EXPECT_TRUE(a->equals(b, nullptr));

    NativeFunctionTarget other = target;
    other.normalCount          = 2;
    Function *c = Function::createNative(other, closureType, autoSpace());
    Fn<int64_t(int64_t)> handleC(c);
    EXPECT_FALSE(a->equals(c, nullptr));

    TupleType *emptyClosure = TupleType::create(std::vector<Type *>{});
    camel::runtime::GCGraph *firstGraph = makeTestGraph(camel::runtime::GraphId{1});
    Function *graph = Function::create(
        firstGraph, emptyClosure, autoSpace(), test_support::envTableOfGraph(firstGraph));
    Fn<int64_t(int64_t)> handleGraph(graph);
    EXPECT_FALSE(a->equals(graph, nullptr));

    camel::runtime::GCGraph *secondGraph = makeTestGraph(camel::runtime::GraphId{2});
    Function *otherGraphInSameProgram = Function::create(
        secondGraph, emptyClosure, autoSpace(), test_support::envTableOfGraph(secondGraph));
    Fn<int64_t(int64_t)> handleOtherGraphInSameProgram(otherGraphInSameProgram);
    EXPECT_FALSE(graph->equals(otherGraphInSameProgram, nullptr));

    camel::runtime::GCGraph *thirdGraph = makeTestGraph(camel::runtime::GraphId{1});
    Function *otherGraph = Function::create(
        thirdGraph, emptyClosure, autoSpace(), test_support::envTableOfGraph(thirdGraph));
    Fn<int64_t(int64_t)> handleOtherGraph(otherGraph);
    EXPECT_FALSE(graph->equals(otherGraph, nullptr));

    heap::Region region;
    Fn<int64_t()> regionFunction =
        Fn<int64_t()>::makeNative(region, NativeFunctionTarget{&nativeZero, 0, 0, nullptr}, emptyClosure);
    ASSERT_NE(regionFunction.get(), nullptr);
    EXPECT_EQ(regionFunction.get()->targetKind(), FunctionTargetKind::Native);
    EXPECT_EQ(regionFunction.get()->graph(), nullptr);
    EXPECT_TRUE(regionFunction.get()->isRegionObject());
    EXPECT_GT(region.objectCount(), 0u);
    region.reset();
    EXPECT_EQ(region.objectCount(), 0u);
    EXPECT_EQ(region.objectBytes(), 0u);
}

TEST(NativeTarget, CreateOverRejectsNativeTarget) {
    using camel::core::mm::autoSpace;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    TupleType *emptyClosure = TupleType::create(std::vector<Type *>{});
    NativeFunctionTarget target;
    target.entry = &nativeZero;
    Function *raw = Function::createNative(target, emptyClosure, autoSpace());
    Fn<int64_t()> function(raw);
    camel::runtime::GCGraph *graph = makeTestGraph(camel::runtime::GraphId{1});
    EXPECT_DEATH(
        (void)Function::createOver(*raw, graph, autoSpace(), test_support::envTableOfGraph(graph)),
        "native target");
}

} // namespace