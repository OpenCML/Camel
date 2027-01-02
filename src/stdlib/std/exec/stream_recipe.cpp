// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/stream_recipe.h"

#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/execute/fault_propagation.h"
#include "camel/execute/loop_frame.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/loop.h"

#include <algorithm>
#include <format>
#include <span>
#include <unordered_set>
#include <utility>

namespace camel::execute {

std::vector<camel::runtime::gc_data_idx_t>
constructInputSlots(const camel::runtime::ExecLoop &construct) {
    std::vector<camel::runtime::gc_data_idx_t> slots;
    // A pulled tuple space with counted components ends its rounds at the shortest one: the run
    // reads that upper bound before it pulls a round (`pullTupleRound`), so a construct run in a
    // frame of its own needs the value there as much as its space. A bound the graph holds as a
    // constant is read off the plan's record and is no slot.
    const auto addSpaceCap = [&slots, &construct] {
        if (construct.hasSpaceCap && !construct.spaceCap.isConstant) {
            slots.push_back(construct.spaceCap.slot);
        }
    };
    if (construct.keyed) {
        for (const camel::runtime::ExecEachKeyedSource &source : construct.keyedSources) {
            if (std::find(slots.begin(), slots.end(), source.slot) == slots.end()) {
                slots.push_back(source.slot);
            }
        }
        return slots;
    }
    // An interval decides its rounds from two integers (`intervalBoundValue`): a bound the graph
    // holds as a constant is no slot at all -- it is read off the plan's record rather than out of
    // a frame -- and one the graph computes is a capture for a LOOP as well as for an EACH,
    // because the pair a LOOP takes as its space is one value that does not hand the two integers
    // out again.
    if (construct.intervalIterates) {
        if (!construct.intervalFrom.isConstant) {
            slots.push_back(construct.intervalFrom.slot);
        }
        if (!construct.intervalTo.isConstant) {
            slots.push_back(construct.intervalTo.slot);
        }
    }
    if (construct.join == camel::runtime::ExecLoop::Join::Loop) {
        for (size_t j = 0; j < construct.stateCount; ++j) {
            slots.push_back(construct.slots[j]);
        }
        // The space of a loop whose space is a stream: the loop reads it where it stands, once, at
        // its start, so a run of the construct alone reads a slot nothing of that run computed. It
        // is one value, and a slot the construct already lists is not listed twice -- two places
        // for one value is a frame laid out one cell wider than the construct reads.
        if (construct.iterableSlot != 0) {
            if (std::find(slots.begin(), slots.end(), construct.iterableSlot) == slots.end()) {
                slots.push_back(construct.iterableSlot);
            }
        }
        addSpaceCap();
        return slots;
    }
    if (construct.iterableSlot != 0) {
        slots.push_back(construct.iterableSlot);
    }
    addSpaceCap();
    return slots;
}

/// The nodes an EACH's body and condition read from outside it, and that are not constants.
/// `LoopView` is the LOOP's reader; an EACH has the same regions and the same question, but no
/// state and no round port, so the regions it owns are read here with the one `GraphView` both
/// node kinds answer through.
std::vector<camel::runtime::gc_node_ref_t>
eachCaptureRefs(const camel::runtime::GCGraph &graph, const camel::runtime::gc_node_ref_t nodeRef) {
    using camel::graph::kNoRegion;
    using camel::graph::NodeKind;
    using camel::graph::PortGroup;
    using camel::graph::RegionId;
    const camel::graph::GraphView &view = graph.view();
    const std::vector<RegionId> owned   = view.regionsOwnedBy(nodeRef);
    const auto inParts                  = [&](RegionId region) {
        for (int guard = 0; region != kNoRegion && guard < 4096; ++guard) {
            if (std::find(owned.begin(), owned.end(), region) != owned.end()) {
                return true;
            }
            region = view.region(region).parent;
        }
        return false;
    };
    std::vector<camel::runtime::gc_node_ref_t> inside;
    for (const camel::runtime::gc_node_ref_t ref : view.nodes()) {
        if (inParts(view.regionOf(ref))) {
            inside.push_back(ref);
        }
    }
    std::sort(inside.begin(), inside.end());
    inside.erase(std::unique(inside.begin(), inside.end()), inside.end());
    const std::unordered_set<camel::runtime::gc_node_ref_t> insideSet(inside.begin(), inside.end());
    std::unordered_set<camel::runtime::gc_node_ref_t> seen;
    std::vector<camel::runtime::gc_node_ref_t> refs;
    for (const camel::runtime::gc_node_ref_t ref : inside) {
        for (const PortGroup group : {PortGroup::Normal, PortGroup::Context}) {
            for (const camel::runtime::gc_node_ref_t input : view.inputs(ref, group)) {
                const bool constant =
                    view.kindOf(input) == NodeKind::Data || view.constantOf(input).has_value();
                if (constant || insideSet.contains(input) || !seen.insert(input).second) {
                    continue;
                }
                refs.push_back(input);
            }
        }
    }
    return refs;
}

/// The nodes outside a construct that its own regions read and that are not constants: an outer
/// loop's state, a runtime local or a parameter named in the loop's condition or body. Constants
/// are read where they stand and are not captures (design principles 4.3,
/// `LoopView::externalInputs(false)`), so they are left out.
std::vector<camel::runtime::gc_node_ref_t> constructCaptureRefs(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecLoop &construct) {
    std::vector<camel::runtime::gc_node_ref_t> refs;
    if (construct.position >= plan.topo.size()) {
        return refs;
    }
    const camel::runtime::gc_node_ref_t loopRef = plan.topo[construct.position];
    if (!graph.containsNodeRef(loopRef)) {
        return refs;
    }
    const auto *node = graph.node(loopRef);
    if (node == nullptr) {
        return refs;
    }
    if (node->kind == camel::runtime::GCNodeKind::Each) {
        return eachCaptureRefs(graph, loopRef);
    }
    if (node->kind != camel::runtime::GCNodeKind::Loop) {
        return refs;
    }
    const camel::runtime::LoopView view(graph, loopRef);
    for (const camel::runtime::gc_node_ref_t ref : view.externalInputs(false)) {
        refs.push_back(ref);
    }
    return refs;
}

/// The slots of the values a construct's own regions read from outside it and that are not
/// constants: what a recipe holds besides the graph's parameters and the construct's own inputs. A
/// recipe runs the construct in a frame of its own, so these are the values the fresh frame would
/// otherwise not have.
std::vector<camel::runtime::gc_data_idx_t> constructCaptureSlots(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecLoop &construct) {
    std::vector<camel::runtime::gc_data_idx_t> slots;
    for (const camel::runtime::gc_node_ref_t ref : constructCaptureRefs(plan, graph, construct)) {
        if (ref < plan.dataIndexByRef.size() && plan.dataIndexByRef[ref] != 0) {
            slots.push_back(plan.dataIndexByRef[ref]);
        }
    }
    return slots;
}

std::vector<camel::runtime::gc_data_idx_t>
constructInputSlots(const camel::runtime::ExecJoin &construct) {
    return construct.inputSlots;
}

std::vector<camel::runtime::gc_data_idx_t>
recipeParameterSlots(const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph) {
    std::vector<camel::runtime::gc_data_idx_t> slots;
    // A graph's parameters are node-like values of the graph itself, so the plan already holds the
    // slot each of them has: a port with no slot contributes nothing, because a value the graph
    // never put in a frame is not one a fresh frame can be given.
    const auto take = [&](std::span<const camel::runtime::gc_node_ref_t> ports) {
        for (const camel::runtime::gc_node_ref_t port : ports) {
            if (port < plan.dataIndexByRef.size() && plan.dataIndexByRef[port] != 0) {
                slots.push_back(plan.dataIndexByRef[port]);
            }
        }
    };
    take(graph.normPorts());
    take(graph.withPorts());
    return slots;
}

RecipeCaptures recipeCaptureSlots(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecLoop &construct) {
    RecipeCaptures answer;
    answer.slots                                            = recipeParameterSlots(plan, graph);
    answer.parameterCount                                   = answer.slots.size();
    const std::vector<camel::runtime::gc_data_idx_t> inputs = constructInputSlots(construct);
    answer.slots.insert(answer.slots.end(), inputs.begin(), inputs.end());
    for (const camel::runtime::gc_data_idx_t slot : constructCaptureSlots(plan, graph, construct)) {
        if (std::find(answer.slots.begin(), answer.slots.end(), slot) == answer.slots.end()) {
            answer.slots.push_back(slot);
        }
    }
    return answer;
}

RecipeCaptures recipeCaptureSlots(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecJoin &construct) {
    RecipeCaptures answer;
    answer.slots          = recipeParameterSlots(plan, graph);
    answer.parameterCount = answer.slots.size();
    const auto inputs     = constructInputSlots(construct);
    answer.slots.insert(answer.slots.end(), inputs.begin(), inputs.end());
    return answer;
}

const camel::runtime::ExecLoop *
deliveringLoopAt(const camel::runtime::ExecPlan &plan, std::size_t at) {
    for (const uint32_t code : plan.loopEventsAt(at)) {
        if (camel::runtime::execLoopEventOf(code) != camel::runtime::ExecLoopEvent::Begin) {
            continue;
        }
        const camel::runtime::ExecLoop &loop = plan.loops[camel::runtime::execLoopIndexOf(code)];
        if (loop.delivers) {
            return &loop;
        }
    }
    return nullptr;
}

const camel::runtime::ExecJoin *
deliveringJoinAt(const camel::runtime::ExecPlan &plan, std::size_t at, std::size_t limit) {
    // Several joins can begin at one position: each nested join whose segment begins where its
    // enclosing join's range begins starts there too. The one a walk hands on is the outermost
    // whose node the walk reaches, so the one whose node comes last before `limit`.
    const camel::runtime::ExecJoin *chosen = nullptr;
    for (const camel::runtime::ExecJoin &join : plan.joins) {
        if (join.begin == at && join.position < limit &&
            (chosen == nullptr || chosen->position < join.position)) {
            chosen = &join;
        }
    }
    return chosen;
}

void writeRegionRecipe(
    camel::core::context::Frame &frame, const camel::runtime::ExecPlan &plan,
    const camel::runtime::ExecLoop &construct, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, bool parallelChains) {
    (void)parallelChains;
    if (program == nullptr || graph == nullptr) {
        return;
    }
    // The place the recipe stands in is the construct's own, recorded when the plan laid the graph
    // out: the plan already says which data slot the loop's value is, so this asks nothing of the
    // graph's node table. A plan that holds no position for the construct is a fault of the plan
    // and says so; the graph's table is not where this asks.
    if (construct.position >= plan.topo.size()) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a repetition that delivers its product as a stream has no place in the plan of the "
             "graph that runs it: the plan records no position for the construct whose rounds "
             "would "
             "become a recipe, so the recipe has no slot to stand in. This is a gap of the "
             "execution layer, not an error of the program."});
    }
    // A construct that delivers its product as a stream is defined where it stands: its value is
    // the recipe, and the recipe holds the values the construct reads from outside it. A value the
    // construct depends on, or reads and captures, that has no value leaves it no recipe to hand
    // on: mark the whole construct, as the loop that runs where it stands is marked when its own
    // inputs have no value (`loopBegin` and `stepLoops`), so its readers are gated by the mark and
    // no producer is opened over a capture that is no value.
    {
        auto *faults = frame.faultState();
        if (faults != nullptr && !faults->empty()) {
            const camel::runtime::gc_node_ref_t loopNode = plan.topo[construct.position];
            bool blocked = nodeBlockedByFault(frame, *graph, &plan, loopNode);
            if (!blocked) {
                for (const camel::runtime::gc_node_ref_t capture :
                     constructCaptureRefs(plan, *graph, construct)) {
                    if (faults->marked(capture)) {
                        blocked = true;
                        break;
                    }
                }
            }
            if (blocked) {
                for (uint32_t pos = construct.begin; pos <= construct.position; ++pos) {
                    markNodeFaulted(frame, plan.topo[pos]);
                }
                return;
            }
        }
    }
    const camel::runtime::gc_data_idx_t slot = construct.stateSlot;
    if (slot == 0) {
        return;
    }
    // The values the construct reads from outside it go into the recipe: the run of the construct
    // starts at its first position in a frame of its own, so nothing it reads there was computed
    // in that frame, and the run that meets the construct is the one that has just computed them.
    const RecipeCaptures captured = recipeCaptureSlots(plan, *graph, construct);
    const std::vector<camel::runtime::gc_data_idx_t> &inputSlots = captured.slots;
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
    // The recipe holds its own reference to the captures; the maker's own count on the tuple is
    // given back here, as a container's write gives back the maker's count on what it stores. What
    // is left after this is the recipe's reference, the one its release gives back.
    if (captures != nullptr) {
        captures->releaseCount();
    }
    // The rows laid at the construct's position are its exit rows: they give back what a round held
    // a value for and place the value. They are about this value -- the recipe just written into
    // the slot -- so they run here, where it exists, and not where the construct leaves. The
    // holding period is from this write to the reader that gives it back.
    camel::runtime::applySlotRowsAtPosition(
        plan,
        &frame,
        construct.position,
        camel::execute::detail::loopRowScope(
            plan,
            static_cast<size_t>(&construct - plan.loops.data()),
            2));
}

void putRecipeCapturesBack(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecLoop &construct, const ::Tuple *captures,
    camel::core::context::Frame &frame) {
    // One list, the writer's: the graph's parameters then the values the construct reads from
    // outside it. A recipe with no values held says the same thing as a recipe with some -- the
    // count is compared, not the presence of a tuple -- so a construct that reads something and has
    // nothing to read it from is refused rather than run on an empty frame.
    const std::vector<camel::runtime::gc_data_idx_t> parameterSlots =
        recipeParameterSlots(plan, graph);
    std::vector<camel::runtime::gc_data_idx_t> inputSlots = constructInputSlots(construct);
    // The construct's own runtime captures follow its state and space, in the writer's order; a
    // slot already in the list is not held twice.
    for (const camel::runtime::gc_data_idx_t slot : constructCaptureSlots(plan, graph, construct)) {
        if (std::find(inputSlots.begin(), inputSlots.end(), slot) == inputSlots.end() &&
            std::find(parameterSlots.begin(), parameterSlots.end(), slot) == parameterSlots.end()) {
            inputSlots.push_back(slot);
        }
    }
    const size_t held = captures == nullptr ? 0 : captures->size();
    if (held != parameterSlots.size() + inputSlots.size()) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {std::format(
                "A region recipe holds {} value(s), the graph it names reads {} parameter(s) and "
                "the "
                "construct it names reads {} from outside it.",
                held,
                parameterSlots.size(),
                inputSlots.size())});
    }
    for (size_t i = 0; i < parameterSlots.size(); ++i) {
        frame.set(parameterSlots[i], captures->slotAt(i));
    }
    for (size_t i = 0; i < inputSlots.size(); ++i) {
        frame.set(inputSlots[i], captures->slotAt(parameterSlots.size() + i));
    }
    // The recipe holds these values for the whole run of its region; the region's frame has only
    // borrowed them. The plan's rows for a graph parameter assume the caller transferred a base,
    // which is true for an ordinary call and false here. Mark the slots so a base give-back row
    // leaves the reference alone (a base handoff takes its own copy instead).
    if (frame.holdsCounts()) {
        for (const camel::runtime::gc_data_idx_t slot : parameterSlots) {
            frame.markSlotBorrowed(slot);
        }
        for (const camel::runtime::gc_data_idx_t slot : inputSlots) {
            frame.markSlotBorrowed(slot);
        }
    }
    // The marks keep the recipe's base out of the base give-back rows; the formal's own entry rows
    // still run: a formal read more than once takes its prefetched copies at the port and each copy
    // comes back at the use that holds it. The walk starts at the construct's first node and never
    // visits a port position, so they run here.
    camel::runtime::applyRefIncomingFormals(plan, &frame);
}

void writeJoinRecipe(
    camel::core::context::Frame &frame, const camel::runtime::ExecPlan &plan,
    const camel::runtime::ExecJoin &construct, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, bool parallelChains) {
    (void)parallelChains;
    if (program == nullptr || graph == nullptr) {
        return;
    }
    if (construct.position >= plan.topo.size()) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a join that delivers its product as a stream has no place in the plan of the graph "
             "that runs it: the plan records no position for the join, so the recipe has no slot "
             "to stand in. This is a gap of the execution layer, not an error of the program."});
    }
    const camel::runtime::gc_data_idx_t slot = construct.slot;
    if (slot == 0) {
        return;
    }
    const RecipeCaptures captured = recipeCaptureSlots(plan, *graph, construct);
    const std::vector<camel::runtime::gc_data_idx_t> &inputSlots = captured.slots;
    ::Tuple *captures                                            = nullptr;
    const camel::core::type::TupleType *captureType              = nullptr;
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
            ::Stream::createJoin(
                program,
                graph->id(),
                static_cast<uint32_t>(&construct - plan.joins.data()),
                captures,
                captureType,
                camel::core::mm::autoSpace())));
    // The maker's count on the captures goes back here; the recipe's own reference is the one the
    // join's release gives back. See `writeRegionRecipe`.
    if (captures != nullptr) {
        captures->releaseCount();
    }
    // The rows of the join's own position -- the reads of its captures, the writing of its value
    // and the give-backs, the arm's tail among them -- are the walk's to run: the walk reaches
    // that position before it hands the segments to the consumption (nodevm.cpp, `deliveringJoin`).
}

void putRecipeCapturesBack(
    const camel::runtime::ExecPlan &plan, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecJoin &construct, const ::Tuple *captures,
    camel::core::context::Frame &frame) {
    const std::vector<camel::runtime::gc_data_idx_t> parameterSlots =
        recipeParameterSlots(plan, graph);
    const std::vector<camel::runtime::gc_data_idx_t> inputSlots = constructInputSlots(construct);
    const size_t held = captures == nullptr ? 0 : captures->size();
    if (held != parameterSlots.size() + inputSlots.size()) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {std::format(
                "A join recipe holds {} value(s), the graph it names reads {} parameter(s) and its "
                "segments read {} from outside the join.",
                held,
                parameterSlots.size(),
                inputSlots.size())});
    }
    for (size_t i = 0; i < parameterSlots.size(); ++i) {
        frame.set(parameterSlots[i], captures->slotAt(i));
    }
    for (size_t i = 0; i < inputSlots.size(); ++i) {
        frame.set(inputSlots[i], captures->slotAt(parameterSlots.size() + i));
    }
    // The recipe holds these values for the whole run of its region; the region's frame has only
    // borrowed them. The plan's rows for a graph parameter assume the caller transferred a base,
    // which is true for an ordinary call and false here. Mark the slots so a base give-back row
    // leaves the reference alone (a base handoff takes its own copy instead).
    if (frame.holdsCounts()) {
        for (const camel::runtime::gc_data_idx_t slot : parameterSlots) {
            frame.markSlotBorrowed(slot);
        }
        for (const camel::runtime::gc_data_idx_t slot : inputSlots) {
            frame.markSlotBorrowed(slot);
        }
    }
    // The marks keep the recipe's base out of the base give-back rows; the formal's own entry rows
    // still run: a formal read more than once takes its prefetched copies at the port and each copy
    // comes back at the use that holds it. The walk starts at the construct's first node and never
    // visits a port position, so they run here.
    camel::runtime::applyRefIncomingFormals(plan, &frame);
}

} // namespace camel::execute
