// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The contract between a slot's word and the type it is stored under, at the two stores that take
 * a slot whose static type is all they know about it: `GraphDraft::materializeStaticValue` (a
 * value given to a draft under a type) and `Frame::set` (a dynamic slot of a running frame). A
 * word that is not a value of the type it is stored under is refused at the store, with the
 * caller's position, instead of being read as an object later: int 7 materialized under `Draft`
 * reached a count that dereferenced it, and a Function stored where a Tuple was declared made
 * `Frame::set` read the Function's header as `Tuple::size_`.
 *
 * `materializeStaticValue` is on the cold graph-building path and is checked in both builds. A
 * dynamic store is hot: `Frame::set` checks only in Debug, and the shipped build keeps the store
 * at its view test. A scalar type takes any word in either build: a word carries no tag, so a
 * scalar equal to a live object's address cannot be told from the object and is accepted.
 *
 * The printed lines are the readings: a Debug build prints the assertion's suggestion, a Release
 * build the fault's message, and both name the slot's content, the declared type and the call's
 * own file(line). Only the materialize refusal is printed in Release; the frame refusals are
 * Debug-only and the frame tests there pin the accepted stores instead.
 */

#include "camel/core/context/frame.h"
#include "camel/core/error/runtime.h"
#include "camel/core/frame_layout.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/view.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/pure.h"
#include "camel/runtime/draft.h"
#include "camel/utils/assert.h"
#include "stdlib/graph/handle.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

namespace rtdata   = camel::core::rtdata;
namespace mm       = camel::core::mm;
namespace type     = camel::core::type;
namespace graphmod = camel::graphmod;

/// Runs a store that must refuse its value and answers the text it was refused with: the
/// assertion's suggestion in Debug, the fault's message in Release. A store that accepts the
/// value answers nothing, and every caller fails on the empty text.
std::string refusalOf(const std::function<void()> &store) {
#ifdef NDEBUG
    try {
        store();
    } catch (const camel::core::error::RuntimeFault &fault) {
        return fault.what();
    }
    return {};
#else
    struct Throws {
        static void onAssertion(
            const std::string &expression, const std::string &suggestion,
            const std::source_location &location) {
            throw cml::AssertionFailure(expression, suggestion, location);
        }
    };
    cml::set_assert_handler(&Throws::onAssertion);
    std::string text;
    try {
        store();
    } catch (const cml::AssertionFailure &failure) {
        text = failure.what();
    } catch (...) {
        cml::set_assert_handler(nullptr);
        throw;
    }
    cml::set_assert_handler(nullptr);
    return text;
#endif
}

/// The pair `(int, int)`: a slot whose declared type takes a Tuple object.
type::TupleType *pairType() {
    return type::TupleType::create(
        std::vector<type::Type *>{type::Type::Int64(), type::Type::Int64()});
}

/// A Tuple object of `pair`'s shape holding `first` and `second`.
Tuple *makePair(type::TupleType *pair, int64_t first, int64_t second) {
    Tuple *value = Tuple::create(2, mm::autoSpace());
    value->set<slot_t>(0, rtdata::toSlot<int64_t>(first), pair);
    value->set<slot_t>(1, rtdata::toSlot<int64_t>(second), pair);
    return value;
}

/// Makes the value a dynamic slot holds visible in the reading: the reading names the kind, the
/// type and the call's file(line).
void printReading(const char *label, const std::string &text) {
    std::cout << "SLOT_CONTRACT " << label << ": " << text << "\n";
    EXPECT_FALSE(text.empty()) << "the store accepted the value (" << label << ")";
}

TEST(SlotContract, MaterializeStaticValueRefusesAScalarUnderADraftType) {
    // The shape of the misuse: an int 7 given under the graph module's `Draft` type, whose
    // values are GC-managed handles. The reading names the caller's own position; the call is
    // the next line, so its line is `callLine`.
    camel::runtime::GraphDraft draft;
    type::Type *draftType = graphmod::HandleType::ofDraft(nullptr);
    const int callLine     = __LINE__ + 2;
    const std::string text = refusalOf(
        [&] { draft.materializeStaticValue(rtdata::toSlot<int64_t>(7), draftType); });
    printReading("materialize", text);
    EXPECT_NE(text.find("holds a scalar (0x7)"), std::string::npos);
    EXPECT_NE(text.find("the type 'Draft' takes (a GC-managed object)"), std::string::npos);
    EXPECT_NE(text.find(std::format("{}({})", __FILE__, callLine)), std::string::npos);
}

TEST(SlotContract, MaterializeStaticValueTakesWhatTheTypeTakes) {
    camel::runtime::GraphDraft draft;
    type::TupleType *pair = pairType();
    // A scalar under a scalar type, the empty slot under any type, and a Tuple under a type that
    // takes a Tuple object: all of them fit, and the draft does not refuse them.
    draft.materializeStaticValue(rtdata::toSlot<int64_t>(7), type::Type::Int64());
    draft.materializeStaticValue(NullSlot, pair);
    draft.materializeStaticValue(rtdata::toSlot(makePair(pair, 1, 2)), pair);
    SUCCEED();
}

#ifndef NDEBUG
TEST(SlotContract, FrameSetRefusesAScalarForATupleSlot) {
    type::TupleType *pair = pairType();
    camel::runtime::FrameLayout layout;
    layout.name            = "slot_contract";
    layout.runtimeDataType = type::TupleType::create(
        std::vector<type::Type *>{type::Type::Void(), pair, type::Type::Int64()});
    layout.finalized = true;
    layout.frameSize = camel::core::context::ActiveFrameStore::frameBytesOf(&layout);
    camel::core::context::FramePool pool(2 * layout.frameSize + sizeof(camel::core::context::Frame) + 64);
    camel::core::context::Frame *frame = pool.acquire(&layout);
    ASSERT_NE(frame, nullptr);

    const int callLine     = __LINE__ + 2;
    const std::string text = refusalOf(
        [&] { frame->set<slot_t>(1, rtdata::toSlot<int64_t>(7)); });
    printReading("frame.scalar", text);
    EXPECT_NE(text.find("a dynamic slot of frame 'slot_contract' (slot 1)"), std::string::npos);
    EXPECT_NE(text.find("holds a scalar (0x7)"), std::string::npos);
    EXPECT_NE(
        text.find(std::format("the type '{}' takes (a Tuple object)", pair->toString())),
        std::string::npos);
    EXPECT_NE(text.find(std::format("{}({})", __FILE__, callLine)), std::string::npos);
}

TEST(SlotContract, FrameSetRefusesAFunctionForATupleSlot) {
    // A Function in a slot whose type takes a Tuple: its header is not a Tuple's, and a read through
    // the declared type would take the Function's bytes as a Tuple's field count.
    type::TupleType *pair = pairType();
    camel::runtime::FrameLayout layout;
    layout.name            = "slot_contract";
    layout.runtimeDataType = type::TupleType::create(
        std::vector<type::Type *>{type::Type::Void(), pair, type::Type::Int64()});
    layout.finalized = true;
    layout.frameSize = camel::core::context::ActiveFrameStore::frameBytesOf(&layout);
    camel::core::context::FramePool pool(2 * layout.frameSize + sizeof(camel::core::context::Frame) + 64);
    camel::core::context::Frame *frame = pool.acquire(&layout);
    ASSERT_NE(frame, nullptr);

    NativeFunctionTarget target;
    target.entry = [](const Function *, std::span<const slot_t>, std::span<const slot_t>,
                      uint32_t, camel::core::context::Context &) -> slot_t { return NullSlot; };
    Function *function = Function::createNative(target, type::TupleType::create(), mm::autoSpace());
    ASSERT_NE(function, nullptr);

    const std::string text = refusalOf([&] { frame->set<slot_t>(1, rtdata::toSlot(function)); });
    printReading("frame.function", text);
    EXPECT_NE(text.find("holds a Function object"), std::string::npos);
    EXPECT_NE(
        text.find(std::format("the type '{}' takes (a Tuple object)", pair->toString())),
        std::string::npos);
    EXPECT_NE(text.find("a dynamic slot of frame 'slot_contract' (slot 1)"), std::string::npos);
}
#endif

TEST(SlotContract, FrameSetTakesWhatTheTypeTakes) {
    type::TupleType *pair = pairType();
    camel::runtime::FrameLayout layout;
    layout.name            = "slot_contract";
    layout.runtimeDataType = type::TupleType::create(
        std::vector<type::Type *>{type::Type::Void(), pair, type::Type::Int64()});
    layout.finalized = true;
    layout.frameSize = camel::core::context::ActiveFrameStore::frameBytesOf(&layout);
    camel::core::context::FramePool pool(2 * layout.frameSize + sizeof(camel::core::context::Frame) + 64);
    camel::core::context::Frame *frame = pool.acquire(&layout);
    ASSERT_NE(frame, nullptr);

    // A scalar in a scalar slot, the empty slot, and a Tuple in a Tuple slot: all of them fit.
    frame->set<int64_t>(2, int64_t{42});
    EXPECT_EQ(frame->get<int64_t>(2), int64_t{42});
    frame->set<slot_t>(1, NullSlot);
    EXPECT_EQ(frame->get<slot_t>(1), NullSlot);
    Tuple *value = makePair(pair, 3, 4);
    frame->set<slot_t>(1, rtdata::toSlot(value));
    EXPECT_EQ(frame->get<slot_t>(1), rtdata::toSlot(value));

    // A compact Tuple view fits the slot too and is materialised by the store: a view of a Tuple is
    // a Tuple object.
    alignas(16) std::byte bytes[16] = {};
    const int64_t first = 5, second = 6;
    std::memcpy(bytes, &first, sizeof(first));
    std::memcpy(bytes + sizeof(first), &second, sizeof(second));
    const type::DataLayout *dataLayout = type::pureDataLayout(pair);
    ASSERT_NE(dataLayout, nullptr);
    ASSERT_TRUE(dataLayout->aggregate);
    const slot_t view = rtdata::pureViewOf(bytes, pair, dataLayout, dataLayout->size);
    ASSERT_TRUE(rtdata::isViewValue(view, type::TypeCode::Tuple));
    frame->set<slot_t>(1, view);
    const slot_t stored = frame->get<slot_t>(1);
    EXPECT_FALSE(rtdata::isViewValue(stored, type::TypeCode::Tuple));
    const auto *materialized = rtdata::fromSlot<const Tuple *>(stored);
    ASSERT_NE(materialized, nullptr);
    EXPECT_EQ(materialized->get<int64_t>(0), first);
    EXPECT_EQ(materialized->get<int64_t>(1), second);

#ifndef NDEBUG
    // The checked build also refuses a Struct object in a Tuple slot: kinds are what the type
    // takes. The shipped build has no check at this hot store and stores the word it was given.
    type::StructTypeFactory factory;
    ASSERT_TRUE(factory.add("x", type::Type::Int64()));
    type::StructType *named = factory.build();
    ASSERT_NE(named, nullptr);
    Struct *instance = Struct::create(named->size(), mm::autoSpace());
    ASSERT_NE(instance, nullptr);
    const std::string text = refusalOf([&] { frame->set<slot_t>(1, rtdata::toSlot(instance)); });
    printReading("frame.struct", text);
    EXPECT_NE(text.find("holds a Struct object"), std::string::npos);
    EXPECT_NE(text.find("takes (a Tuple object)"), std::string::npos);
#endif
}

TEST(SlotContract, FrameSetTakesAScalarEqualToALiveObjectsAddress) {
    // A word carries no tag: the integer equal to a live Tuple's address is a scalar value under
    // an Int64 type, not the Tuple. Both builds must accept it, and the checked build must not
    // ask the managed spaces whether the word names an object: that question cannot be answered
    // from the word (a scalar can equal any address the process can reach).
    type::TupleType *pair = pairType();
    Tuple *live           = makePair(pair, 7, 8);
    ASSERT_NE(live, nullptr);
    const int64_t word = static_cast<int64_t>(reinterpret_cast<intptr_t>(live));
    ASSERT_NE(word, 0);

    EXPECT_TRUE(rtdata::slotFitsType(rtdata::toSlot<int64_t>(word), type::Type::Int64()));

    camel::runtime::FrameLayout layout;
    layout.name            = "slot_contract";
    layout.runtimeDataType = type::TupleType::create(
        std::vector<type::Type *>{type::Type::Void(), pair, type::Type::Int64()});
    layout.finalized = true;
    layout.frameSize = camel::core::context::ActiveFrameStore::frameBytesOf(&layout);
    camel::core::context::FramePool pool(2 * layout.frameSize + sizeof(camel::core::context::Frame) + 64);
    camel::core::context::Frame *frame = pool.acquire(&layout);
    ASSERT_NE(frame, nullptr);

    frame->set<int64_t>(2, word);
    EXPECT_EQ(frame->get<int64_t>(2), word);
}

} // namespace
