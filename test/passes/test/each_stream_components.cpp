// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The passes of each_stream_components.h.
 */

#include "camel/passes/test/each_stream_components.h"

#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <cstdint>
#include <exception>
#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace {

using camel::core::type::ArrayType;
using camel::core::type::StreamType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::runtime::EachJoin;
using camel::runtime::GCRegionKind;
using camel::runtime::gc_node_ref_t;
using camel::runtime::kInvalidNodeRef;
using camel::runtime::RuntimeGraphDraftSession;

/// A stream over the integers written here, as the sequence recipe an array already is: the
/// elements exist and a pull moves the position (camel/core/rtdata/stream.h, `createSequence`).
slot_t sequenceStream(std::span<const int32_t> values, const Type *elementType) {
    auto *arrayType = ArrayType::create(const_cast<Type *>(elementType));
    ::Array *array  = ::Array::create(camel::core::mm::autoSpace(), arrayType, values.size());
    for (size_t at = 0; at < values.size(); ++at) {
        array->set<int32_t>(at, values[at], arrayType);
    }
    ::Stream *stream = ::Stream::createSequence(
        array, arrayType, elementType, values.size(), camel::core::mm::autoSpace());
    return camel::core::rtdata::toSlot(stream);
}

/// The space of a repetition written as several sequences: one tuple whose fields are the spaces,
/// in the order they are written.
slot_t componentSpace(slot_t first, slot_t second) {
    ::Tuple *space  = ::Tuple::create(2, camel::core::mm::autoSpace());
    space->data()[0] = first;
    space->data()[1] = second;
    return camel::core::rtdata::toSlot(space);
}

} // namespace

const Function *EachStreamComponentsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        os << "EACH_STREAM skip=no-program\n";
        return passResultFunction(program);
    }

    auto *const elementType = camel::core::type::Type::Int32();
    auto *const indexType   = camel::core::type::Type::Int64();
    // The space is written as two sequences, so the node's normal input is a tuple of two streams
    // and a round pulls one element of each (`for (x, y) in (a, b)`). The elements already exist and
    // a pull only moves the position: the sequences reach no resource, so their types say `pure`
    // rather than leaving the resource open.
    camel::core::sem::ResourceSignature pureStream;
    pureStream.mode = camel::core::sem::ResourceSignature::Mode::Concrete;
    auto *const spaceType = TupleType::create(
        {StreamType::create(elementType, pureStream), StreamType::create(elementType, pureStream)});

    struct Case {
        const char *name;
        std::vector<int32_t> first;
        std::vector<int32_t> second;
    };
    // The shorter side ends the repetition, and the longer one is not read past it: every pair
    // collects the shorter side's count of tuples, whichever side that is, and an empty side
    // collects none. The three pairs use different integers, so a value printed by one case cannot
    // be mistaken for another's.
    const Case cases[] = {
        {"stream3_stream2", {1, 2, 3}, {10, 20}},
        {"stream2_stream3", {4, 5}, {40, 50, 60}},
        {"stream2_empty", {7, 8}, {}},
    };

    const camel::runtime::Program *published = program;
    {
        RuntimeGraphDraftSession session(context_, program);
        auto &draft = session.edit(program->root()).edit();

        const uint32_t around = 0;
        draft.setInsertRegion(around);

        std::vector<gc_node_ref_t> shown;
        for (const Case &one : cases) {
            const gc_node_ref_t space = draft.materializeStaticValue(
                componentSpace(
                    sequenceStream(one.first, elementType),
                    sequenceStream(one.second, elementType)),
                spaceType);
            auto *const valueType = ArrayType::create(elementType);
            const gc_node_ref_t each =
                draft.addEachNode(camel::runtime::GCEachBody{.join = EachJoin::Collect}, valueType);
            draft.setNormInputs(each, std::span<const gc_node_ref_t>(&space, 1));
            const uint32_t body = draft.addRegion(GCRegionKind::EachBody, 0, each);
            draft.setInsertRegion(body);
            // The round's ports, in the plan's order (`loop_frame.h`, `pullEveryComponent`): the
            // round's number, the round's index, then one per stream component of the space, which
            // the run pulls into them. A counted component has no port of its own -- the round's
            // region reads its element at the round's number, which the first port carries.
            const gc_node_ref_t roundNumberPort =
                draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
            const gc_node_ref_t indexPort =
                draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
            const gc_node_ref_t firstPort =
                draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
            const gc_node_ref_t secondPort =
                draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
            draft.setNodeRegion(roundNumberPort, body);
            draft.setNodeRegion(indexPort, body);
            draft.setNodeRegion(firstPort, body);
            draft.setNodeRegion(secondPort, body);
            const gc_node_ref_t ports[] = {roundNumberPort, indexPort, firstPort, secondPort};
            draft.setRegionPorts(body, std::span<const gc_node_ref_t>(ports, 4));
            // What the round computes from the components' elements: `x + y`, read out of the two
            // ports the run pulled them into. The value is an integer, so the reading the plan
            // asserts is the array of the rounds' sums -- the pairing by position and the number of
            // rounds at once.
            const gc_node_ref_t round = draft.addOperNode(elementType, nullptr, camel::core::uri::AddInt32);
            draft.setNodeRegion(round, body);
            const gc_node_ref_t operands[] = {firstPort, secondPort};
            draft.setNormInputs(round, std::span<const gc_node_ref_t>(operands, 2));
            draft.setRegionResult(body, round);
            draft.setInsertRegion(around);
            const gc_node_ref_t roundPort =
                draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
            const gc_node_ref_t with[] = {round, roundPort};
            draft.setWithInputs(each, std::span<const gc_node_ref_t>(with, 2));
            os << "EACH_STREAM_CASE " << one.name << " a=" << one.first.size()
               << " b=" << one.second.size() << "\n";
            // What the repetition collected -- the sums, which say how many rounds ran and how the
            // components were paired -- and then how many elements the value has, in an integer the
            // plan can state exactly: a short side that ended the repetition early leaves a shorter
            // array, and an empty side leaves none.
            const gc_node_ref_t printed =
                draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
            draft.setNodeRegion(printed, 0);
            draft.setNormInputs(printed, std::span<const gc_node_ref_t>(&each, 1));
            shown.push_back(printed);
            const gc_node_ref_t count =
                draft.addOperNode(indexType, nullptr, camel::core::uri::StructLenArr);
            draft.setNodeRegion(count, 0);
            draft.setNormInputs(count, std::span<const gc_node_ref_t>(&each, 1));
            const gc_node_ref_t counted =
                draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
            draft.setNodeRegion(counted, 0);
            draft.setNormInputs(counted, std::span<const gc_node_ref_t>(&count, 1));
            shown.push_back(counted);
        }
        // The statements are one chain, and the graph's exit waits for the last of them: a
        // statement nothing waits for is a statement that does not run.
        for (size_t i = 1; i < shown.size(); ++i) {
            draft.setChainInputs(shown[i], std::span<const gc_node_ref_t>(&shown[i - 1], 1));
        }
        const gc_node_ref_t last = draft.exitNode();
        const gc_node_ref_t exit = camel::passes::test::exitGateOf(session.edit(program->root()));
        if (exit != kInvalidNodeRef && !shown.empty()) {
            (void)draft.appendWait(exit, shown.back());
            if (last != exit) {
                (void)draft.appendOrderDependency(last, shown.back());
            }
        }

        try {
            published = session.commit();
            os << "EACH_STREAM_COMMIT accepted\n";
        } catch (const std::exception &error) {
            os << "EACH_STREAM_COMMIT refused: " << error.what() << "\n";
            return passResultFunction(program);
        }
    }
    return passResultFunction(published);
}

CAMEL_PASS_KERNEL(
    eachStreamComponentsKernel, kEachStreamComponentsTestPass,
    camel::execute::makePass<EachStreamComponentsTestPass>());