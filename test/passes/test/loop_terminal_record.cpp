// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The pass of loop_terminal_record.h.
 */

#include "camel/passes/test/loop_terminal_record.h"

#include "camel/core/mm.h"
#include "camel/core/oper_shape.h"
#include "camel/core/rtdata.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/utils/assert.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace {

using camel::core::type::ArrayType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;
using camel::runtime::gc_node_ref_t;
using camel::runtime::LoopView;
using camel::runtime::RuntimeGraphDraftSession;

/// The type of the terminal a loop hands out: the state itself for one state, the tuple of the
/// states for several. The lifted loop of P4a makes a pair or a tuple of pairs and sets it as the
/// record's first member; this test pass has the source loop's own state type to name.
Type *terminalTypeOf(const LoopView &view) {
    if (view.stateCount() == 1) {
        return view.stateType(0);
    }
    std::vector<Type *> states;
    for (size_t j = 0; j < view.stateCount(); ++j) {
        states.push_back(view.stateType(j));
    }
    return TupleType::create(std::move(states));
}

/// The users of a LOOP that read its visible sequence, and whether it has a user this pass cannot
/// turn into a record reader: a state component (the loop's value is no longer the state tuple),
/// or an operation other than a member read and a whole-value consumer. A member read of the
/// visible sequence is written as `std:op/access` / `std:op/access_key`; the member's place is its
/// `with` constant (`std:op/access`), and the sequence components are the members after the states.
bool sequenceReadsOf(
    const GCGraph &graph, gc_node_ref_t loop, const LoopView &loopView,
    std::vector<gc_node_ref_t> &sequenceReads) {
    const camel::graph::GraphView &view = graph.view();
    for (const auto group :
         {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
        for (const camel::graph::NodeRef user : view.users(loop, group)) {
            const camel::ops::OperShape shape = view.shapeOf(user);
            if (shape == camel::ops::OperShape::None) {
                // A consumer of the whole value (the program prints the loop's value): it gets the
                // record the node now makes, with no rewiring.
                continue;
            }
            if (shape != camel::ops::OperShape::Access) {
                return false;
            }
            const auto keys = view.inputs(user, camel::graph::PortGroup::Context);
            if (keys.empty()) {
                return false;
            }
            const std::optional<slot_t> key = view.constantOf(keys.front());
            if (!key.has_value()) {
                return false;
            }
            const std::int64_t member = camel::core::rtdata::fromSlot<std::int64_t>(*key);
            if (member < static_cast<std::int64_t>(loopView.stateCount())) {
                return false; // a read of a state component
            }
            const size_t slot = static_cast<size_t>(member) - loopView.stateCount();
            if (slot >= loopView.collectionCount()) {
                return false; // a member this loop's value does not have
            }
            // A read of one collection's array: its users are moved to the loop node, which now
            // makes the terminal record, so they print (or otherwise consume) the record.
            sequenceReads.push_back(user);
        }
    }
    return true;
}

/// Whether an EACH's users can all be moved to its record: a consumer of the whole value (the
/// program prints the EACH's value) is possible; a reader that interprets the value as an array
/// (an element, its end, its length) is not.
bool eachValueIsWhole(const GCGraph &graph, gc_node_ref_t each) {
    const camel::graph::GraphView &view = graph.view();
    for (const auto group :
         {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
        for (const camel::graph::NodeRef user : view.users(each, group)) {
            if (view.shapeOf(user) != camel::ops::OperShape::None) {
                return false;
            }
        }
    }
    return true;
}

size_t rewriteGraph(RuntimeGraphDraftSession &session, GCGraph *owner) {
    std::vector<gc_node_ref_t> loops;
    for (gc_node_ref_t id = 0; id < owner->nodeCount(); ++id) {
        const auto *node = owner->node(id);
        if (node != nullptr && (node->kind == GCNodeKind::Loop || node->kind == GCNodeKind::Each)) {
            loops.push_back(id);
        }
    }

    size_t changed = 0;
    for (gc_node_ref_t id : loops) {
        const auto *node = owner->node(id);
        const bool each    = node->kind == GCNodeKind::Each;
        const Type *oldType = node->dataType();
        Type *terminalType  = nullptr;
        std::vector<gc_node_ref_t> sequenceReads;
        bool eligible = oldType != nullptr;

        if (each) {
            // Value is the array of the values the EACH delivered: its terminal is the last of
            // them. A one-round join (`find`/`race`) has a nullable value, not this array, and is
            // not a sequence this pass marks; a `void` EACH delivered nothing.
            if (eligible && oldType->code() == camel::core::type::TypeCode::Array) {
                terminalType =
                    static_cast<const ArrayType *>(oldType)->firstDimensionElement();
                eligible = eachValueIsWhole(*owner, id);
            } else {
                eligible = false;
            }
        } else {
            // A state LOOP over a finite space: its value tuple is (states…, arrays…). A stream
            // delivery and a state-less loop are not the state sequence this pass marks.
            if (eligible && oldType->code() == camel::core::type::TypeCode::Tuple) {
                const LoopView view(*owner, id);
                if (view.stateCount() > 0) {
                    terminalType = terminalTypeOf(view);
                    eligible     = sequenceReadsOf(*owner, id, view, sequenceReads);
                } else {
                    eligible = false;
                }
            } else {
                eligible = false;
            }
        }
        if (!eligible || terminalType == nullptr) {
            continue;
        }

        Type *recordType = TupleType::create({terminalType, Type::Int64()});
        auto &transaction = session.edit(owner);
        auto &body        = transaction.edit();
        const gc_node_ref_t loopId = body.draftIdOfSourceRef(id);
        ASSERT(loopId != camel::runtime::kInvalidNodeRef, "A loop node is not in its graph's draft.");

        // The program's sequence is a member read of the loop's tuple value. The terminal record
        // replaces that value, so every use of the sequence read becomes a use of the loop node;
        // the read itself is dead. A direct user of the loop node (a generic print) already reads
        // the value the node makes and needs no rewiring.
        for (gc_node_ref_t read : sequenceReads) {
            const gc_node_ref_t readId = body.draftIdOfSourceRef(read);
            ASSERT(readId != camel::runtime::kInvalidNodeRef, "A loop value read is not in the draft.");
            body.replaceAllValueUses(readId, loopId);
            body.eraseNode(readId);
        }
        body.setNodeDataType(loopId, recordType);
        body.setNodeDataIndex(loopId, body.allocateRuntimeSlot(recordType));
        body.markTerminalRecord(loopId);
        ++changed;
    }
    return changed;
}

const camel::runtime::Program *applyTerminalRecord(
    const camel::core::context::context_ptr_t &context,
    const camel::runtime::Program *program) {
    if (program == nullptr || program->root() == nullptr) {
        return program;
    }
    RuntimeGraphDraftSession session(context, program);
    // The pass is a test producer for the program the case writes: only its entry graph is
    // rewritten, so a library graph a case calls keeps its loops.
    const size_t rewrites = rewriteGraph(session, program->root());
    return rewrites == 0 ? program : session.commit();
}

} // namespace

const camel::runtime::Program *
LoopTerminalRecordTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return applyTerminalRecord(context_, program);
}

namespace {

using camel::execute::makePass;

} // namespace
CAMEL_PASS_KERNEL(
    loopTerminalRecordKernel,
    kLoopTerminalRecordTestPass,
    camel::execute::makePass<LoopTerminalRecordTestPass>());