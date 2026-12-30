// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The pass of loop_terminal_record.h.
 */

#include "camel/passes/test/loop_terminal_record.h"

#include "camel/core/mm.h"
#include "camel/core/oper_shape.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using camel::core::type::ArrayType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::gc_node_ref_t;
using camel::runtime::kInvalidNodeRef;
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

/// A node that carries its operand's whole value through unchanged: a copy or a conversion of the
/// value to the same type. A consumer of the whole value (a generic print) has shape None. A
/// reader that interprets the value as an array (an element, its end, its length) is not one of
/// these and keeps the pass from marking the producer.
bool wholeValuePreserving(camel::ops::OperShape shape) {
    return shape == camel::ops::OperShape::Clone || shape == camel::ops::OperShape::Conversion ||
           shape == camel::ops::OperShape::Entering || shape == camel::ops::OperShape::Refining;
}

/// The users of a LOOP or EACH whose value is a whole-value consumer or a chain of same-typed
/// whole-value carriers. The carriers are returned so their node type can move to the record
/// beside the producer's; false when some user reads the value as a sequence.
bool wholeValueUsersOf(
    const GCGraph &graph, gc_node_ref_t value, const Type *valueType,
    std::vector<gc_node_ref_t> &carriers) {
    const camel::graph::GraphView &view = graph.view();
    std::vector<gc_node_ref_t> pending{value};
    for (size_t i = 0; i < pending.size(); ++i) {
        for (const auto group :
             {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
            for (const camel::graph::NodeRef user : view.users(pending[i], group)) {
                const camel::ops::OperShape shape = view.shapeOf(user);
                if (shape == camel::ops::OperShape::None) {
                    continue; // a consumer of the whole value, such as the program's print
                }
                if (!wholeValuePreserving(shape)) {
                    return false;
                }
                const GCNode *node = graph.node(user);
                if (node == nullptr || node->dataType() != valueType) {
                    return false; // a conversion to another type is not this value
                }
                carriers.push_back(user);
                if (std::find(pending.begin(), pending.end(), user) == pending.end()) {
                    pending.push_back(user);
                }
            }
        }
    }
    return true;
}

/// Whether `access` reads the member whose place is the one constant it carries.
bool accessReadsMember(const GCGraph &graph, gc_node_ref_t access, std::int64_t &member) {
    const camel::graph::GraphView &view = graph.view();
    if (view.shapeOf(access) != camel::ops::OperShape::Access) {
        return false;
    }
    const auto keys = view.inputs(access, camel::graph::PortGroup::Context);
    if (keys.empty()) {
        return false;
    }
    const std::optional<slot_t> key = view.constantOf(keys.front());
    if (!key.has_value()) {
        return false;
    }
    member = camel::core::rtdata::fromSlot<std::int64_t>(*key);
    return true;
}

bool isEndingNode(const GCGraph &graph, gc_node_ref_t id) {
    const auto *node = graph.node(id);
    if (node == nullptr || node->kind != GCNodeKind::Oper || !node->hasPayload()) {
        return false;
    }
    const auto *body = graph.nodeBodyAs<GCOperBody>(id);
    return body != nullptr && body->uri() == camel::core::kEndingOperatorUri;
}

/// The JOIN of this graph whose stream type is exactly `streamType`, when there is one; a graph
/// with several such JOINs is left alone rather than guessing which one a marker meant.
gc_node_ref_t streamJoinOf(const GCGraph &graph, Type *streamType) {
    gc_node_ref_t found = kInvalidNodeRef;
    size_t matches      = 0;
    for (gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
        const auto *node = graph.node(id);
        if (node == nullptr || node->kind != GCNodeKind::Join) {
            continue;
        }
        Type *joinType = node->dataType();
        if (joinType != nullptr && joinType->code() == camel::core::type::TypeCode::Stream &&
            joinType->equals(streamType)) {
            found = id;
            ++matches;
        }
    }
    return matches == 1 ? found : kInvalidNodeRef;
}

/// A JOIN ending is the same read as a loop ending, applied to the joined stream. The test case
/// writes a state read after a loop of the same stream type, which makes the ending node and its
/// `(terminal, rounds)` type; pointing that read at the JOIN lets the case print the joined
/// stream's record without adding a source surface for the compiler's own operator.
bool repointEndingToJoin(
    RuntimeGraphDraftSession &session, GCGraph *owner, gc_node_ref_t ending) {
    const camel::graph::GraphView &view = owner->view();
    const auto normals = view.inputs(ending, camel::graph::PortGroup::Normal);
    if (normals.size() != 1) {
        return false;
    }
    const gc_node_ref_t source = normals[0];
    const auto *sourceNode    = owner->node(source);
    if (sourceNode == nullptr || sourceNode->kind != GCNodeKind::Loop) {
        return false;
    }
    Type *streamType = sourceNode->dataType();
    if (streamType == nullptr || streamType->code() != camel::core::type::TypeCode::Stream) {
        return false;
    }
    const gc_node_ref_t join = streamJoinOf(*owner, streamType);
    if (join == kInvalidNodeRef) {
        return false;
    }
    auto &body = session.edit(owner).edit();
    const gc_node_ref_t endingId = body.draftIdOfSourceRef(ending);
    const gc_node_ref_t sourceId = body.draftIdOfSourceRef(source);
    const gc_node_ref_t joinId   = body.draftIdOfSourceRef(join);
    if (endingId == kInvalidNodeRef || sourceId == kInvalidNodeRef ||
        joinId == kInvalidNodeRef) {
        return false;
    }
    body.replaceInput(
        camel::runtime::DraftEdgeKind::Data,
        endingId,
        sourceId,
        joinId,
        camel::runtime::PortRole::Normal);
    return true;
}

/// Replace a state read of an ending's terminal member with the ending node itself, so the read's
/// consumer prints the whole `(terminal, rounds)` record. A multi-state loop reads its terminal
/// tuple through a member read and then reads the state out of that tuple; the state read is the
/// leaf whose users move to the ending. The tuple read is dead once its leaves are gone.
size_t exposeEndingRecord(
    RuntimeGraphDraftSession &session, GCGraph *owner, gc_node_ref_t ending) {
    const camel::graph::GraphView &view = owner->view();
    std::vector<gc_node_ref_t> leaves;
    std::vector<gc_node_ref_t> rootsToErase;

    for (const auto group :
         {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
        for (const camel::graph::NodeRef root : view.users(ending, group)) {
            std::int64_t member = 0;
            if (!accessReadsMember(*owner, root, member) || member != 0) {
                continue;
            }
            std::vector<gc_node_ref_t> children;
            for (const auto childGroup :
                 {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
                for (const camel::graph::NodeRef child : view.users(root, childGroup)) {
                    if (view.shapeOf(child) == camel::ops::OperShape::Access) {
                        children.push_back(child);
                    }
                }
            }
            if (children.empty()) {
                leaves.push_back(root);
                continue;
            }
            bool allLeaves = true;
            for (gc_node_ref_t child : children) {
                bool childHasAccessUser = false;
                for (const auto childGroup :
                     {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
                    for (const camel::graph::NodeRef grand : view.users(child, childGroup)) {
                        if (view.shapeOf(grand) == camel::ops::OperShape::Access) {
                            childHasAccessUser = true;
                        }
                    }
                }
                if (childHasAccessUser) {
                    allLeaves = false;
                } else {
                    leaves.push_back(child);
                }
            }
            if (allLeaves) {
                rootsToErase.push_back(root);
            }
        }
    }

    if (leaves.empty()) {
        return 0;
    }
    // Replacing a leaf's uses changes the argument an operator reads, so the operator's chosen
    // call record falls behind exactly as it does for a retyped producer. The commit refreshes
    // records only for nodes its draft names; `replaceAllValueUses` names none, so name the leaf
    // readers here and refresh their records after the replacement.
    std::vector<gc_node_ref_t> leafUsers;
    for (gc_node_ref_t leaf : leaves) {
        for (const auto group :
             {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
            for (const camel::graph::NodeRef user : view.users(leaf, group)) {
                leafUsers.push_back(user);
            }
        }
    }
    auto &body = session.edit(owner).edit();
    const gc_node_ref_t endingId = body.draftIdOfSourceRef(ending);
    if (endingId == kInvalidNodeRef) {
        return 0;
    }
    size_t changed = 0;
    for (gc_node_ref_t leaf : leaves) {
        const gc_node_ref_t leafId = body.draftIdOfSourceRef(leaf);
        if (leafId == kInvalidNodeRef) {
            continue;
        }
        body.replaceAllValueUses(leafId, endingId);
        body.eraseNode(leafId);
        ++changed;
    }
    for (gc_node_ref_t user : leafUsers) {
        const gc_node_ref_t userId = body.draftIdOfSourceRef(user);
        if (userId != camel::runtime::kInvalidNodeRef) {
            body.refreshOperRecord(userId);
        }
    }
    for (gc_node_ref_t root : rootsToErase) {
        const gc_node_ref_t rootId = body.draftIdOfSourceRef(root);
        if (rootId != kInvalidNodeRef) {
            body.eraseNode(rootId);
        }
    }
    return changed;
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
        std::vector<gc_node_ref_t> valueCarriers;
        bool eligible = oldType != nullptr;

        if (each) {
            // Value is the array of the values the EACH delivered: its terminal is the last of
            // them. A one-round join (`find`/`race`) has a nullable value, not this array, and is
            // not a sequence this pass marks; a `void` EACH delivered nothing.
            if (eligible && oldType->code() == camel::core::type::TypeCode::Array) {
                terminalType =
                    static_cast<const ArrayType *>(oldType)->firstDimensionElement();
                eligible = wholeValueUsersOf(*owner, id, oldType, valueCarriers);
            } else {
                eligible = false;
            }
        } else {
            // A state LOOP over a finite space: without collection slots its value is the array of
            // the states after its rounds; with them it is the tuple (states…, arrays…). A stream
            // delivery and a state-less loop are not the state sequence this pass marks.
            const LoopView view(*owner, id);
            if (eligible && view.stateCount() > 0 &&
                oldType->code() == camel::core::type::TypeCode::Array) {
                terminalType =
                    static_cast<const ArrayType *>(oldType)->firstDimensionElement();
                eligible = wholeValueUsersOf(*owner, id, oldType, valueCarriers);
            } else if (eligible && view.stateCount() > 0 &&
                       oldType->code() == camel::core::type::TypeCode::Tuple) {
                terminalType = terminalTypeOf(view);
                eligible     = sequenceReadsOf(*owner, id, view, sequenceReads);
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
        for (gc_node_ref_t carrier : valueCarriers) {
            const gc_node_ref_t carrierId = body.draftIdOfSourceRef(carrier);
            if (carrierId == camel::runtime::kInvalidNodeRef) {
                continue;
            }
            body.setNodeDataType(carrierId, recordType);
            body.setNodeDataIndex(carrierId, body.allocateRuntimeSlot(recordType));
        }
        ++changed;
    }

    // A state read after a delivering loop is the ending operator's member read. Expose the whole
    // record to the read's consumer, and when the graph also holds a JOIN of the same stream type
    // (the JOIN ending shape), read the joined stream's ending through that node.
    std::vector<gc_node_ref_t> endings;
    for (gc_node_ref_t id = 0; id < owner->nodeCount(); ++id) {
        if (isEndingNode(*owner, id)) {
            endings.push_back(id);
        }
    }
    for (gc_node_ref_t ending : endings) {
        if (repointEndingToJoin(session, owner, ending)) {
            ++changed;
        }
        changed += exposeEndingRecord(session, owner, ending);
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
    // The pass is a test producer for the program the case writes: every graph of that program is
    // rewritten (its entry and its own functions), while a library graph a call reaches is a
    // different program and keeps its loops.
    size_t rewrites = 0;
    for (GCGraph *graph : program->graphs()) {
        if (graph == nullptr || !graph->hasNodePayload()) {
            continue;
        }
        // A library graph the program instantiates (prelude's `collect`, for one) is not the case's
        // own code: its loops have the library's declared shape and its readers expect that shape.
        const std::string &name = graph->name();
        if (name.rfind("prelude::", 0) == 0 || name.rfind("std::", 0) == 0) {
            continue;
        }
        rewrites += rewriteGraph(session, graph);
    }
    return rewrites == 0 ? program : session.commit();
}

} // namespace

const Function *LoopTerminalRecordTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(applyTerminalRecord(context_, program));
}

namespace {

using camel::execute::makePass;

} // namespace
CAMEL_PASS_KERNEL(
    loopTerminalRecordKernel,
    kLoopTerminalRecordTestPass,
    camel::execute::makePass<LoopTerminalRecordTestPass>());