// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/stream_recipe.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tuple.h"

#include <utility>

namespace camel::execute {

std::vector<camel::runtime::gc_data_idx_t>
constructInputSlots(const camel::runtime::ExecLoop &construct) {
    std::vector<camel::runtime::gc_data_idx_t> slots;
    if (construct.join == camel::runtime::ExecLoop::Join::Loop) {
        for (size_t j = 0; j < construct.stateCount; ++j) {
            slots.push_back(construct.slots[j]);
        }
        return slots;
    }
    if (construct.iterableSlot != 0) {
        slots.push_back(construct.iterableSlot);
    }
    // An interval is two values, and a bound the graph holds as a constant is no slot at all: it
    // is read off the plan's record rather than out of a frame.
    if (construct.intervalIterates) {
        if (!construct.intervalFrom.isConstant) {
            slots.push_back(construct.intervalFrom.slot);
        }
        if (!construct.intervalTo.isConstant) {
            slots.push_back(construct.intervalTo.slot);
        }
    }
    return slots;
}

void writeRegionRecipe(
    camel::core::context::Frame &frame, const camel::runtime::ExecPlan &plan,
    const camel::runtime::ExecLoop &construct, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph) {
    if (program == nullptr || graph == nullptr) {
        return;
    }
    const camel::runtime::gc_node_ref_t loopRef = plan.topo[construct.position];
    const camel::runtime::gc_data_idx_t slot    = graph->node(loopRef)->dataIndex;
    if (slot == 0) {
        return;
    }
    // The values the construct reads from outside it go into the recipe: the run of the construct
    // starts at its first position in a frame of its own, so nothing it reads there was computed
    // in that frame, and the run that meets the construct is the one that has just computed them.
    const std::vector<camel::runtime::gc_data_idx_t> inputSlots = constructInputSlots(construct);
    ::Tuple *captures                                           = nullptr;
    const camel::core::type::TupleType *captureType             = nullptr;
    if (!inputSlots.empty()) {
        std::vector<camel::core::type::Type *> inputTypes;
        inputTypes.reserve(inputSlots.size());
        for (const auto inputSlot : inputSlots) {
            inputTypes.push_back(frame.typeAt<camel::core::type::Type>(inputSlot));
        }
        captureType = camel::core::type::TupleType::create(std::move(inputTypes));
        captures    = ::Tuple::create(inputSlots.size(), camel::core::mm::autoSpace());
        for (size_t j = 0; j < inputSlots.size(); ++j) {
            captures->set(j, frame.get<slot_t>(inputSlots[j]), captureType);
        }
    }
    frame.set(
        slot,
        camel::core::rtdata::toSlot(
            ::Stream::createRegion(
                program,
                graph->id(),
                static_cast<uint32_t>(&construct - plan.loops.data()),
                captures,
                captureType,
                camel::core::mm::autoSpace())));
}

} // namespace camel::execute