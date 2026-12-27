// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a LOOP adds itself to the effect summary, for its form and its iteration space: whether it
 * may fault and whether it may not end (design principles 3.10; evaluation/effect-facts 27-28).
 * One reading of the loop's own two terms, taken from the graph face, shared by the effect walk
 * (`effect_walk_detail.h`) and by `core.arrangeable` (`facts.cpp`), so the summary of a graph and
 * the answer for one loop cannot disagree about that loop.
 */

#pragma once

#include "camel/core/loop_kind.h"
#include "camel/core/type.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/node_kind.h"

#include <cstdint>
#include <span>

namespace camel::facts {

/// The two terms a LOOP node adds itself for its form and its iteration space.
struct LoopEffectTerms {
    bool mayFault        = false;
    bool mayNotTerminate = false;
};

/// A `while` has no bound to read and may not end. A `for` and a `for ... while` take their
/// element from a space that is one value or a tuple of several. An array or an interval is finite
/// and read by position, so the rounds end with it, and what a round faults is its regions'. A
/// stream is a recipe: the element does not exist until it is pulled, pulling it runs the
/// producer's body in this loop, which may fault, and the stream may hand out elements without
/// end. So a space that is a stream -- a value whose type is a stream, or a tuple whose components
/// are all streams -- answers like a call through a function value: it may fault and may not end.
/// A space written as several sequences where only some are streams has a counted component too,
/// the shortest of which the builder links after the space as the loop's second normal input and
/// which ends the rounds (`builder_control.cpp`), so it may fault but ends. A tagged tuple, a type
/// that is not read, and any other space are counted: that is the reading the execution plan takes
/// of the same space (`exec_plan.cpp`, `streamFields`), so which loops pull a stream is one answer
/// in both places.
///
/// This is the one reading of the loop's own terms -- the walk over a graph and the answer for a
/// single node both read it (`EffectWalkT::ofNodes` and `ofNode` through their reader's
/// `loopEffectOf`), and `core.arrangeable` reads the same two bits as its fault and termination
/// terms, so `core.effects`, `core.nodeEffects` and `core.arrangeable` cannot disagree about one
/// loop.
inline LoopEffectTerms
loopFormEffect(const camel::graph::GraphView &view, const camel::graph::NodeRef ref) {
    LoopEffectTerms out;
    const camel::graph::LoopForm form = view.loopFormOf(ref);
    if (form.kind == camel::core::LoopKind::While) {
        out.mayNotTerminate = true;
    }
    // A `while` has no space to read: its normal inputs are the state it carries.
    if (!camel::core::loopHasIterable(form.kind)) {
        return out;
    }
    const std::span<const camel::graph::NodeRef> inputs =
        view.inputs(ref, camel::graph::PortGroup::Normal);
    // The value a chain of gates forwards: the space's type is the one the node behind them holds
    // (as `exec_plan.cpp` reads the same space through `valueBehindGates`).
    std::uint32_t spaceRef = inputs.empty() ? camel::runtime::kInvalidNodeRef : inputs.front();
    while (spaceRef != camel::runtime::kInvalidNodeRef && view.contains(spaceRef) &&
           view.kindOf(spaceRef) == camel::graph::NodeKind::Gate) {
        const std::span<const camel::graph::NodeRef> norm =
            view.inputs(spaceRef, camel::graph::PortGroup::Normal);
        if (!norm.empty()) {
            spaceRef = norm.front();
            continue;
        }
        const std::span<const camel::graph::NodeRef> with =
            view.inputs(spaceRef, camel::graph::PortGroup::Context);
        spaceRef = with.empty() ? camel::runtime::kInvalidNodeRef : with.front();
    }
    const camel::core::type::Type *space =
        spaceRef == camel::runtime::kInvalidNodeRef ? nullptr : view.typeOf(spaceRef);
    if (space == nullptr) {
        return out;
    }
    if (space->code() == camel::core::type::TypeCode::Stream) {
        out.mayFault        = true;
        out.mayNotTerminate = true;
        return out;
    }
    if (space->code() != camel::core::type::TypeCode::Tuple) {
        return out;
    }
    const auto *components = dynamic_cast<const camel::core::type::TupleType *>(space);
    if (components == nullptr || components->isTagged()) {
        return out;
    }
    bool stream  = false;
    bool counted = false;
    for (size_t i = 0; i < components->size(); ++i) {
        const camel::core::type::Type *component = components->typeAt(i);
        if (component != nullptr && component->code() == camel::core::type::TypeCode::Stream) {
            stream = true;
        } else {
            counted = true;
        }
    }
    if (stream) {
        out.mayFault        = true;
        out.mayNotTerminate = out.mayNotTerminate || !counted;
    }
    return out;
}

} // namespace camel::facts
