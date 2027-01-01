// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * GraphDraft construction-oriented editing API.
 *
 * `draft.cpp` implements decode/encode and low-level mutation primitives.
 * This file layers graph-construction helpers on top of that core so both
 * compile-time building and runtime rewriting can speak the same editable
 * graph vocabulary without reviving the legacy compile-time `Node` object
 * hierarchy.
 */

#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/string.h"
#include "camel/runtime/draft.h"

#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/graph_flags.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace camel::runtime {

namespace {

std::vector<std::byte> bytesForStruct(const auto &body) {
    std::vector<std::byte> bytes(sizeof(body));
    std::memcpy(bytes.data(), &body, sizeof(body));
    return bytes;
}

std::vector<std::byte> bytesForOperPayload(
    operator_t op, std::string_view uri,
    camel::core::type::TypeId signature = camel::core::type::kNoTypeId) {
    GCOperBody body;
    body.op        = op;
    body.oper      = camel::core::OperatorTable::instance().intern(uri);
    body.signature = signature;
    return bytesForStruct(body);
}

std::vector<std::byte> bytesForOperPayload(
    operator_t op, camel::core::OperId oper,
    camel::core::type::TypeId signature = camel::core::type::kNoTypeId) {
    GCOperBody body;
    body.op        = op;
    body.oper      = oper;
    body.signature = signature;
    return bytesForStruct(body);
}

std::vector<std::byte> bytesForBranchPayload(gc_cnt_t armCount) {
    GCPickBody body;
    body.armCount = armCount;
    return bytesForStruct(body);
}

std::vector<gc_node_ref_t> mutatedInputs(
    std::span<const gc_node_ref_t> current, gc_node_ref_t nodeId, bool insert, bool replace,
    gc_node_ref_t replacement, bool dedupInsert = false) {
    std::vector<gc_node_ref_t> inputs(current.begin(), current.end());
    if (replace) {
        for (gc_node_ref_t &value : inputs) {
            if (value == nodeId) {
                value = replacement;
            }
        }
        return inputs;
    }
    if (insert) {
        if (!dedupInsert || std::find(inputs.begin(), inputs.end(), nodeId) == inputs.end()) {
            inputs.push_back(nodeId);
        }
        return inputs;
    }
    auto it = std::find(inputs.begin(), inputs.end(), nodeId);
    if (it != inputs.end()) {
        inputs.erase(it);
    }
    return inputs;
}

gc_slot_idx_t
ensureValueSlot(GraphDraft &draft, camel::core::type::Type *type, gc_slot_idx_t dataIndex) {
    if (dataIndex != 0) {
        return dataIndex;
    }
    if (type == nullptr) {
        return 0;
    }
    return draft.allocateRuntimeSlot(type);
}

/// The same signature with one ordinary parameter taken out (`GraphDraft::removeNormPort`).
///
/// Everything that makes the surviving parameters the parameters they are stays: their names (a
/// diagnostic, a graph dump and a translation refer to a parameter by name), their `var` marks, the
/// `constas` marks that record a compile-time value, a trailing rest parameter, and the resources
/// the signature publishes. That is why this is built through the factory instead of with
/// `FunctionType::create`, which states a list of parameter types and drops the four other things a
/// parameter list carries.
camel::core::type::FunctionType *
withoutNormParameter(const camel::core::type::FunctionType &type, size_t dropped) {
    camel::core::type::FunctionTypeFactory factory;
    const bool named = type.hasArgNames();
    factory.setHasCompileInfo(named);
    factory.setResources(type.resources());
    factory.setExitType(type.hasExitType() ? type.exitType() : camel::core::type::Type::Void());
    const auto nameAt = [&type, named](size_t index) {
        return named ? std::string(type.argNameAt(index)) : std::string();
    };
    // The `with` parameters are copied as they stand: this is one parameter of the ordinary list.
    for (size_t i = 0; i < type.withTypesCount(); ++i) {
        if (type.hasWithRest() && i + 1 == type.withTypesCount()) {
            factory.addWithRest(nameAt(i), type.withRestType());
        } else if (type.withIsConstasAt(i)) {
            factory.addWithConstasArg(nameAt(i), type.withTypeAt(i));
        } else {
            factory.addWithArg(
                nameAt(i),
                type.withTypeAt(i),
                type.withIsVarAt(i),
                type.withNeedsCompileTimeAt(i));
        }
    }
    for (size_t i = 0; i < type.normTypesCount(); ++i) {
        if (i == dropped) {
            continue;
        }
        const size_t name = type.withTypesCount() + i;
        if (type.hasRest() && i + 1 == type.normTypesCount()) {
            factory.addRestArg(nameAt(name), type.restPack());
        } else if (type.normIsConstasAt(i)) {
            factory.addConstasArg(nameAt(name), type.normTypeAt(i));
        } else {
            factory.addNormArg(nameAt(name), type.normTypeAt(i), type.normIsVarAt(i));
        }
    }
    return factory.build();
}

} // namespace

std::span<std::byte> GraphDraft::mutablePayloadOf(gc_node_ref_t id) {
    requireOneWriting("mutablePayloadOf");
    // A writable payload is a write of the node's body, so the node is recorded before the bytes
    // are handed out: the caller writes through the span, and a segment that took the view and
    // rewrote the operator, the write mask or a loop's form is a segment that changed the node.
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(draftNode != nullptr, "Cannot get mutable payload view from a missing draft node.");
    touchRefs();
    return DraftNodeView::payload(draftNode);
}

std::span<std::byte> GraphDraft::mutablePayloadOf(DraftNode *draftNode) {
    requireOneWriting("mutablePayloadOf");
    ASSERT(containsNode(draftNode), "Cannot get mutable payload view from a foreign draft node.");
    noteOriginalNode(nodeId(draftNode));
    ++mutations_;
    touchRefs();
    return DraftNodeView::payload(draftNode);
}

void GraphDraft::retargetOperNode(gc_node_ref_t id, std::string_view uri) {
    requireOneWriting("retargetOperNode");
    ++mutations_;
    // Changing which operator a node runs is the table's second low-level edit ("change an
    // operator", docs/design/evaluation/effect-facts.cn.md 4): the node is the same node, so
    // nothing is made, and what the graph reaches past its own type can have changed all the same.
    noteLowLevelEdit(id);
    DraftNode *draftNode = node(id);
    ASSERT(
        draftNode != nullptr && draftNode->header.kind == GCNodeKind::Oper,
        "Can only retarget an OPER node.");
    std::span<std::byte> payload = mutablePayloadOf(draftNode);
    ASSERT(payload.size() >= sizeof(GCOperBody), "OPER payload is too small.");
    auto *body = reinterpret_cast<GCOperBody *>(payload.data());
    // The operator is now named by its URI: whatever `op` the node resolved to belongs to the
    // operator it ran before. This write does not ask any group whether it would select the
    // operator again, and it cannot: the group the name was chosen from is not in hand here, only
    // the name. The write that does ask is `setOperRecord`, whose callers hand it the group they
    // selected from
    // (`DraftGraphBuilder::retargetOperNode`); a caller that already decided the record by name
    // comes here and states that decision instead of re-reading it.
    body->op   = nullptr;
    body->oper = camel::core::OperatorTable::instance().intern(uri);
}
/// The types a run of nodes is of, as a refusal spells them.
static std::string draftTypesText(const std::vector<camel::core::type::Type *> &types) {
    std::string text;
    for (size_t i = 0; i < types.size(); ++i) {
        if (i != 0) {
            text += ", ";
        }
        text += types[i] != nullptr ? types[i]->toString() : std::string("<none>");
    }
    return text;
}

void GraphDraft::setOperRecord(
    gc_node_ref_t id, const oper_group_ptr_t &group, camel::core::OperId oper) {
    ASSERT(group != nullptr, "An operator record is written with the group that selected it.");
    DraftNode *draftNode = node(id);
    ASSERT(
        draftNode != nullptr && draftNode->header.kind == GCNodeKind::Oper,
        "Can only retarget an OPER node.");
    // The arguments the node is given now, in the order it hands them to the operator.
    std::vector<camel::core::type::Type *> withTypes;
    std::vector<camel::core::type::Type *> normTypes;
    for (gc_node_ref_t arg : withInputsOf(id)) {
        withTypes.push_back(header(arg)->dataType);
    }
    for (gc_node_ref_t arg : normInputsOf(id)) {
        normTypes.push_back(header(arg)->dataType);
    }
    const auto chosen = group->resolve(withTypes, normTypes);
    if (!chosen.has_value() || chosen.value()->oper() != oper) {
        const std::string uri(camel::core::OperatorTable::instance().uri(oper));
        throw std::runtime_error(
            std::format(
                "node {} ({}): is given ordinary arguments of type ({}), records '{}', and {}",
                id,
                static_cast<int>(GCNodeKind::Oper),
                draftTypesText(normTypes),
                uri,
                chosen.has_value() ? std::format(
                                         "selecting again in '{}' gives '{}' which takes ({})",
                                         group->name(),
                                         chosen.value()->uri(),
                                         draftTypesText([&] {
                                             std::vector<camel::core::type::Type *> taken;
                                             const auto *fn = chosen.value()->funcType();
                                             for (size_t i = 0; i < fn->normTypesCount(); ++i) {
                                                 taken.push_back(fn->normTypeAt(i));
                                             }
                                             return taken;
                                         }()))
                                   : std::format(
                                         "no rule of '{}' takes them (selecting again: no match)",
                                         group->name())));
    }
    retargetOperNode(id, camel::core::OperatorTable::instance().uri(oper));
}

void GraphDraft::retargetOperNodeForTest(
    gc_node_ref_t id, const oper_group_ptr_t &group, camel::core::OperId oper) {
    setOperRecord(id, group, oper);
}

gc_node_ref_t GraphDraft::addDataNode(
    camel::core::type::Type *type, gc_slot_idx_t dataIndex, uint8_t runtimeFlags) {
    ++mutations_;
    return addNode(
        DraftNodeInit{
            .dataIndex    = dataIndex,
            .dataType     = type,
            .kind         = GCNodeKind::Data,
            .runtimeFlags = runtimeFlags});
}

gc_node_ref_t GraphDraft::addPortNode(
    camel::core::type::Type *type, gc_slot_idx_t dataIndex, uint8_t runtimeFlags) {
    ++mutations_;
    return addNode(
        DraftNodeInit{
            .dataIndex    = dataIndex,
            .dataType     = type,
            .kind         = GCNodeKind::Port,
            .runtimeFlags = runtimeFlags});
}

/// A member read: a call of `:op/access` whose `with` argument is the place, as a constant of the
/// draft. The caller links the aggregate as the call's ordinary operand.
gc_node_ref_t GraphDraft::addMemberReadNode(
    camel::core::type::Type *type, uint32_t tupleIndex, gc_slot_idx_t dataIndex) {
    const gc_node_ref_t place = materializeStaticValue(
        camel::core::rtdata::toSlot<int64_t>(static_cast<int64_t>(tupleIndex)),
        camel::core::type::Type::Int64());
    const gc_node_ref_t read =
        addOperNode(type, nullptr, camel::core::constructedOperators().access, dataIndex);
    appendInput(DraftEdgeKind::Data, read, place, PortRole::Context);
    return read;
}

/// A member read by name: a call of `:op/access_key` whose `with` argument is the field's name.
gc_node_ref_t GraphDraft::addMemberReadNode(
    camel::core::type::Type *type, std::string_view structKey, gc_slot_idx_t dataIndex) {
    const gc_node_ref_t key = materializeStaticValue(
        camel::core::rtdata::toSlot<::String *>(
            ::String::from(std::string(structKey), camel::core::mm::autoSpace())),
        camel::core::type::Type::String());
    const gc_node_ref_t read =
        addOperNode(type, nullptr, camel::core::constructedOperators().accessKey, dataIndex);
    appendInput(DraftEdgeKind::Data, read, key, PortRole::Context);
    return read;
}

gc_node_ref_t GraphDraft::addConstruction(
    camel::core::type::Type *type, gc_node_ref_t tmpl, std::span<const gc_node_ref_t> values,
    std::span<const gc_slot_idx_t> slots, gc_slot_idx_t dataIndex) {
    GUARD(slots.empty() || slots.size() == values.size(), "a construction names a slot per value");
    bool inOrder = true;
    for (size_t i = 0; i < slots.size(); ++i) {
        inOrder = inOrder && slots[i] == static_cast<gc_slot_idx_t>(i);
    }
    const gc_node_ref_t made =
        addOperNode(type, nullptr, camel::core::constructedOperators().fill, dataIndex);
    appendInput(DraftEdgeKind::Data, made, tmpl, PortRole::Normal);
    for (const gc_node_ref_t value : values) {
        appendInput(DraftEdgeKind::Data, made, value, PortRole::Normal);
    }
    if (!inOrder) {
        for (const gc_slot_idx_t slot : slots) {
            const gc_node_ref_t at = materializeStaticValue(
                camel::core::rtdata::toSlot<int64_t>(static_cast<int64_t>(slot)),
                camel::core::type::Type::Int64());
            appendInput(DraftEdgeKind::Data, made, at, PortRole::Context);
        }
    }
    return made;
}

gc_node_ref_t
GraphDraft::addPickNode(camel::core::type::Type *type, gc_cnt_t armCount, gc_slot_idx_t dataIndex) {
    ++mutations_;
    // The value's slot is taken once the type is known (see `ensureValueSlot`).
    if (type != nullptr) {
        dataIndex = ensureValueSlot(*this, type, dataIndex);
    }
    const auto payload = bytesForBranchPayload(armCount);
    return addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Pick,
            .payload   = payload,
        });
}

gc_node_ref_t GraphDraft::addCallNode(
    camel::core::type::Type *type, const GCCallBody &body, gc_slot_idx_t dataIndex) {
    ++mutations_;
    dataIndex          = ensureValueSlot(*this, type, dataIndex);
    const auto payload = bytesForStruct(body);
    return addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Call,
            .payload   = payload,
        });
}

gc_node_ref_t GraphDraft::addFuncNode(
    GraphId calleeGraph, camel::core::type::Type *type, uint8_t runtimeFlags,
    gc_slot_idx_t dataIndex) {
    ++mutations_;
    dataIndex = ensureValueSlot(*this, type, dataIndex);
    GCFuncRef body{.ref = payloadGraphIndexOf(calleeGraph)};
    const auto payload       = bytesForStruct(body);
    const gc_node_ref_t made = addNode(
        DraftNodeInit{
            .dataIndex    = dataIndex,
            .dataType     = type,
            .kind         = GCNodeKind::Func,
            .runtimeFlags = runtimeFlags,
            .payload      = payload,
        });
    return made;
}

gc_node_ref_t GraphDraft::addBindNode(
    GraphId target, camel::core::type::Type *type, std::span<const gc_node_ref_t> captures,
    gc_slot_idx_t dataIndex) {
    ++mutations_;
    dataIndex = ensureValueSlot(*this, type, dataIndex);
    GCFuncRef body{.ref = payloadGraphIndexOf(target)};
    const auto payload       = bytesForStruct(body);
    const gc_node_ref_t made = addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Bind,
            .payload   = payload,
        });
    for (const gc_node_ref_t capture : captures) {
        appendInput(DraftEdgeKind::Data, made, capture, PortRole::Context);
    }
    return made;
}

gc_node_ref_t GraphDraft::addLoopNode(
    const GCLoopBody &body, camel::core::type::Type *type, gc_slot_idx_t dataIndex) {
    ++mutations_;
    dataIndex = ensureValueSlot(*this, type, dataIndex);
    const GCLoopRef ref{
        .kind            = body.kind,
        .iterableForm    = body.iterableForm,
        .collectionCount = body.collectionCount,
    };
    const auto payload = bytesForStruct(ref);
    return addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Loop,
            .payload   = payload,
        });
}

gc_node_ref_t GraphDraft::addEachNode(
    const GCEachBody &body, camel::core::type::Type *type, gc_slot_idx_t dataIndex) {
    ++mutations_;
    dataIndex = ensureValueSlot(*this, type, dataIndex);
    const GCEachRef ref{.join = body.join, .spaceForm = body.spaceForm};
    const auto payload = bytesForStruct(ref);
    return addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Each,
            .payload   = payload,
        });
}

gc_node_ref_t GraphDraft::addJoinNode(camel::core::type::Type *type, gc_slot_idx_t dataIndex) {
    ++mutations_;
    dataIndex = ensureValueSlot(*this, type, dataIndex);
    return addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Join,
        });
}

gc_node_ref_t GraphDraft::addOperNode(
    camel::core::type::Type *type, operator_t op, std::string_view uri, gc_slot_idx_t dataIndex,
    camel::core::type::TypeId signature) {
    ++mutations_;
    dataIndex          = ensureValueSlot(*this, type, dataIndex);
    const auto payload = bytesForOperPayload(op, uri, signature);
    return addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Oper,
            .payload   = payload,
        });
}

gc_node_ref_t GraphDraft::addOperNode(
    camel::core::type::Type *type, operator_t op, camel::core::OperId oper, gc_slot_idx_t dataIndex,
    camel::core::type::TypeId signature) {
    ++mutations_;
    dataIndex          = ensureValueSlot(*this, type, dataIndex);
    const auto payload = bytesForOperPayload(op, oper, signature);
    return addNode(
        DraftNodeInit{
            .dataIndex = dataIndex,
            .dataType  = type,
            .kind      = GCNodeKind::Oper,
            .payload   = payload,
        });
}

gc_node_ref_t GraphDraft::addGateNode(camel::core::type::Type *type, gc_slot_idx_t dataIndex) {
    ++mutations_;
    dataIndex = ensureValueSlot(*this, type, dataIndex);
    return addNode(
        DraftNodeInit{.dataIndex = dataIndex, .dataType = type, .kind = GCNodeKind::Gate});
}

void GraphDraft::appendInput(
    DraftEdgeKind kind, gc_node_ref_t userId, gc_node_ref_t inputId, PortRole role) {
    requireOneWriting("appendInput");
    ++mutations_;
    ASSERT(node(userId) != nullptr, "Cannot append input to a missing draft node.");
    ASSERT(node(inputId) != nullptr, "Cannot append a missing input draft node.");
    const DraftEdgeSlot slot = edgeSlotOf(kind, role);
    // Value inputs are positional and may legitimately repeat, e.g. `(x, x)`, `[x, x]`, or
    // `x + x`; `with` inputs carry ordered payloads for FILL/merge/CALL. The runtime graph must
    // preserve that multiplicity instead of collapsing repeated edges into a set. Every other
    // kind states a dependency, each stated once: an order input, and a sync edge (one statement
    // is written directly before another, once).
    if (kind == DraftEdgeKind::Order || kind == DraftEdgeKind::Sync) {
        const auto present = inputsOf(userId, kind, role);
        const auto users   = usersOf(inputId, slot);
        const bool already =
            present.size() <= users.size()
                ? std::find(present.begin(), present.end(), inputId) != present.end()
                : std::find(users.begin(), users.end(), userId) != users.end();
        if (already) {
            return;
        }
        if (kind == DraftEdgeKind::Sync && node(userId)->header.kind != GCNodeKind::Gate) {
            const auto present = inputsOf(userId, kind, role);
            if (!present.empty()) {
                // A statement of a chain follows one other statement; a sync edge it takes beside
                // that one is its wait on a write it reads (resources.cn.md 7), and a read may
                // wait on several writes. So at most one predecessor is the chain link
                // (`readsWaitOnWrite` answers which edges are waits). A GATE is where a block or
                // a region hands its value on and may wait for several nodes.
                size_t chain = 0;
                for (const gc_node_ref_t pred : present) {
                    if (!readsWaitOnWrite(*this, pred, userId)) {
                        ++chain;
                    }
                }
                if (!readsWaitOnWrite(*this, inputId, userId)) {
                    ++chain;
                }
                if (chain > 1) {
                    throw std::logic_error(
                        std::format(
                            "A statement of a sync block already follows node {}, so it cannot "
                            "follow node {} as well (a sync edge beside the chain link is only a "
                            "read's wait on a write).",
                            present[0],
                            inputId));
                }
            }
        }
    }
    // The run of inputs lives in the tail of the user, and this appends to it in place: the
    // segment's journal keeps the body as it stood.
    noteOriginalNode(userId);
    appendInputEntry(userId, slot, inputId);
    appendUserRef(inputId, userId, slot);
}

bool GraphDraft::unlinkInput(
    DraftEdgeKind kind, gc_node_ref_t userId, gc_node_ref_t inputId, PortRole role) {
    requireOneWriting("unlinkInput");
    ++mutations_;
    DraftNode *draftNode = node(userId);
    ASSERT(draftNode != nullptr, "Cannot unlink input from a missing draft node.");
    noteOriginalNode(userId);
    const DraftEdgeSlot slot = edgeSlotOf(kind, role);
    // The first entry that names `inputId` goes; the entries after it move down.
    auto group = mutableInputs(draftNode, slot);
    auto it    = std::find(group.begin(), group.end(), inputId);
    if (it == group.end()) {
        return false;
    }
    DraftNodeHeader &h = draftNode->header;
    auto *base         = reinterpret_cast<gc_node_ref_t *>(draftNode->tail + h.payloadBytes);
    const size_t total = static_cast<size_t>(h.normInputCount) + h.withInputCount +
                         h.orderInputCount + h.syncInputCount;
    const size_t at    = static_cast<size_t>(&*it - base);
    std::memmove(base + at, base + at + 1, (total - at - 1) * sizeof(gc_node_ref_t));
    switch (slot) {
    case DraftEdgeSlot::NormalPorts:
        h.normInputCount--;
        break;
    case DraftEdgeSlot::ContextPorts:
        h.withInputCount--;
        break;
    case DraftEdgeSlot::Order:
        h.orderInputCount--;
        break;
    case DraftEdgeSlot::Sync:
        h.syncInputCount--;
        break;
    }
    // The user stays a user of `inputId` while another entry of the run names it.
    group = mutableInputs(draftNode, slot);
    if (std::find(group.begin(), group.end(), inputId) == group.end()) {
        removeUserRef(inputId, userId, slot);
        if (slot == DraftEdgeSlot::Sync && h.chainPrev == inputId) {
            // A chain predecessor the node no longer waits on is no place in its chain either.
            h.chainPrev = kInvalidNodeRef;
        }
    }
    return true;
}

void GraphDraft::replaceInput(
    DraftEdgeKind kind, gc_node_ref_t userId, gc_node_ref_t oldInputId, gc_node_ref_t newInputId,
    PortRole role) {
    requireOneWriting("replaceInput");
    ++mutations_;
    ASSERT(node(userId) != nullptr, "Cannot replace input on a missing draft node.");
    ASSERT(node(newInputId) != nullptr, "Cannot replace with a missing draft node.");
    const auto inputs =
        mutatedInputs(inputsOf(userId, kind, role), oldInputId, false, true, newInputId);
    setInputs(userId, kind, role, inputs);
    if (kind == DraftEdgeKind::Sync) {
        DraftNode *draftNode = node(userId);
        if (draftNode != nullptr && draftNode->header.kind != GCNodeKind::Gate &&
            draftNode->header.chainPrev == oldInputId) {
            // A replaced chain predecessor is renumbered with the edge it stood on.
            draftNode->header.chainPrev = newInputId;
        }
    }
}

void GraphDraft::setNodeDataType(gc_node_ref_t id, camel::core::type::Type *type) {
    requireOneWriting("setNodeDataType");
    noteOriginalNode(id);
    // The record is the types a call's arguments have, so a node whose type is rewritten in place
    // leaves the same mark on its readers' records as a rewritten input edge does: both change what
    // the argument is, and the freeze refreshes the records of the nodes this list names and of
    // their operator readers (`lowLevelEdits`). Only the undo bookkeeping was written here before,
    // so a value that changed its type -- and read by an operator -- kept a record of its old type.
    noteLowLevelEdit(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(draftNode != nullptr, "Cannot set data type on a missing draft node.");
    draftNode->header.dataType = type;
}

void GraphDraft::setNodeDataIndex(gc_node_ref_t id, gc_slot_idx_t dataIndex) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(draftNode != nullptr, "Cannot set data index on a missing draft node.");
    draftNode->header.dataIndex = dataIndex;
}

void GraphDraft::setNodeRuntimeFlags(gc_node_ref_t id, uint8_t runtimeFlags) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(draftNode != nullptr, "Cannot set runtime flags on a missing draft node.");
    draftNode->header.runtimeFlags = runtimeFlags;
}

void GraphDraft::markTerminalRecord(gc_node_ref_t id) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(
        draftNode != nullptr && (draftNode->header.kind == GCNodeKind::Loop ||
                                 draftNode->header.kind == GCNodeKind::Each),
        "Only a LOOP or EACH node can make a terminal record.");
    draftNode->header.runtimeFlags =
        static_cast<uint8_t>(draftNode->header.runtimeFlags | kGCNodeFlagTerminalRecord);
}

void GraphDraft::setLoopCollectionCount(gc_node_ref_t id, uint32_t count) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(
        draftNode != nullptr && draftNode->header.kind == GCNodeKind::Loop,
        "Only a LOOP node has collection slots.");
    auto *body            = DraftNodeView::payloadAs<GCLoopRef>(draftNode);
    body->collectionCount = count;
}

void GraphDraft::setLoopIterableInterval(gc_node_ref_t id) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(
        draftNode != nullptr && draftNode->header.kind == GCNodeKind::Loop,
        "Only a LOOP node iterates an interval.");
    auto *body         = DraftNodeView::payloadAs<GCLoopRef>(draftNode);
    body->iterableForm = camel::core::LoopIterableForm::Interval;
}

void GraphDraft::rewriteNode(gc_node_ref_t id, const DraftNodeInit &init) {
    requireOneWriting("rewriteNode");
    // The node keeps its id and gets another body: the segment found the old one, so the body, its
    // input runs and its user lists are recorded before anything is replaced.
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(draftNode != nullptr, "Cannot rewrite a missing draft node.");
    touchRefs();

    const std::vector<gc_node_ref_t> oldNormInputs(
        DraftNodeView::normInputs(draftNode).begin(),
        DraftNodeView::normInputs(draftNode).end());
    const std::vector<gc_node_ref_t> oldWithInputs(
        DraftNodeView::withInputs(draftNode).begin(),
        DraftNodeView::withInputs(draftNode).end());
    const std::vector<gc_node_ref_t> oldOrderInputs(
        DraftNodeView::orderInputs(draftNode).begin(),
        DraftNodeView::orderInputs(draftNode).end());
    const std::vector<gc_node_ref_t> oldSyncInputs(
        DraftNodeView::syncInputs(draftNode).begin(),
        DraftNodeView::syncInputs(draftNode).end());

    for (gc_node_ref_t oldInput : oldNormInputs) {
        removeUserRef(oldInput, id, DraftEdgeSlot::NormalPorts);
    }
    for (gc_node_ref_t oldInput : oldWithInputs) {
        removeUserRef(oldInput, id, DraftEdgeSlot::ContextPorts);
    }
    for (gc_node_ref_t oldInput : oldOrderInputs) {
        removeUserRef(oldInput, id, DraftEdgeSlot::Order);
    }
    for (gc_node_ref_t oldInput : oldSyncInputs) {
        removeUserRef(oldInput, id, DraftEdgeSlot::Sync);
    }

    // A rewritten node keeps its source origin, its numeric permissions, its attributes and
    // its source name unless the rewrite gives it others.
    const uint64_t origin                              = draftNode->header.origin;
    const camel::core::sem::PermissionMask permissions = draftNode->header.permissions;
    const uint32_t attrs                               = draftNode->header.attrs;
    const uint32_t name                                = draftNode->header.name;
    const GCNodeKind oldKind                           = draftNode->header.kind;
    replaceNodeStorage(id, rebuildNode(id, init));
    // A node's type and the slot it writes are one answer. The frame layout the collector traces
    // against is built from `runtimeSlotTypes_` (allocateRuntimeSlot records the type a slot was
    // allocated with), so a node whose type changes here changes its slot's declaration with it, in
    // this same place. Retyping the slot afterwards would let the two say different things -- a
    // value of one form in a slot that declared another, which the collector reads as the wrong
    // type; a `Variant` held in a function-typed slot is exactly that (the crash at
    // Variant::updateRefs).
    if (init.dataType != nullptr && init.dataIndex > 0 &&
        static_cast<size_t>(init.dataIndex) < runtimeSlotTypes_.size() &&
        runtimeSlotTypes_[static_cast<size_t>(init.dataIndex)] != init.dataType) {
        runtimeSlotTypes_[static_cast<size_t>(init.dataIndex)] = init.dataType;
    }
    if (init.kind != oldKind) {
        noteNodeKind(id, init.kind);
    }
    if (init.origin == 0) {
        node(id)->header.origin = origin;
    }
    if (init.permissions == 0) {
        node(id)->header.permissions = permissions;
    }
    if (init.attrs == 0) {
        node(id)->header.attrs = attrs;
    }
    if (init.name == 0) {
        node(id)->header.name = name;
    }
    if (init.region != 0) {
        node(id)->header.region = init.region;
    }

    // The input lists are read back from the rebuilt node, not from `init`: `init` describes the
    // node as the caller found it (`snapshotNodeInit`), and a caller that specializes or inlines a
    // call changes some of those lists before the rewrite, so the user references are rebuilt from
    // what the node holds now. Reading them from `init` also used to go wrong in a second way: the
    // snapshot's spans viewed the node's own tail block, which this rebuild lays out anew (in place
    // when it fits), so with one norm input fewer the span that covered the order and sync inputs
    // covered other entries and they were left without their user reference -- a call specialized
    // and then inlined in one session (`std::opt`) lost the edge from the statement before it, and
    // that statement's effects never ran. That aliasing is gone: the snapshot's two side lists now
    // point into the caller's own lists. The first reason stands.
    const auto copy = [](std::span<const gc_node_ref_t> refs) {
        return std::vector<gc_node_ref_t>(refs.begin(), refs.end());
    };
    const DraftNode *rebuilt  = node(id);
    const auto newNormInputs  = copy(DraftNodeView::normInputs(rebuilt));
    const auto newWithInputs  = copy(DraftNodeView::withInputs(rebuilt));
    const auto newOrderInputs = copy(DraftNodeView::orderInputs(rebuilt));
    const auto newSyncInputs  = copy(DraftNodeView::syncInputs(rebuilt));
    for (gc_node_ref_t input : newNormInputs) {
        appendUserRef(input, id, DraftEdgeSlot::NormalPorts);
    }
    for (gc_node_ref_t input : newWithInputs) {
        appendUserRef(input, id, DraftEdgeSlot::ContextPorts);
    }
    for (gc_node_ref_t input : newOrderInputs) {
        appendUserRef(input, id, DraftEdgeSlot::Order);
    }
    for (gc_node_ref_t input : newSyncInputs) {
        appendUserRef(input, id, DraftEdgeSlot::Sync);
    }
}

void GraphDraft::appendNormPort(gc_node_ref_t id) {
    requireOneWriting("appendNormPort");
    // The port lists are a table a segment writes, so each of the six edits records the table
    // before it changes it: the lists are one value (`UndoPorts`), written three ways (norm, with,
    // closure) and recorded once per segment.
    noteOriginalPorts();
    ++mutations_;
    GUARD(node(id) != nullptr, "Cannot register a missing draft node as a norm port.");
    // The two port lists are one classification, not two: a node is a normal parameter or a `with`
    // parameter, and a draft that lists it in both states two different things about the same node.
    // What makes this worth a check in the shipped build is that the pair `removeWithPort` /
    // `appendNormPort` (or the reverse) is a *reclassification* and easy to half-write: the append
    // looks right on its own, and no reader of the list complains. Today every reclassification
    // names the removal first (`captures.cpp`, `builder_calls.cpp`, `entry_args.cpp`,
    // `draft_inline.cpp`); this is what says so if one stops doing it.
    GUARD(
        std::find(withPorts_.begin(), withPorts_.end(), id) == withPorts_.end(),
        "A draft node is registered as a with port and appended again as a norm port: a port is "
        "reclassified by removing it from the other list first, not by appending it to both.");
    appendUniqueNodeRef(normPorts_, id);
}

void GraphDraft::setNormPorts(std::span<const gc_node_ref_t> ports) {
    requireOneWriting("setNormPorts");
    noteOriginalPorts();
    ++mutations_;
    // A port list is one classification, the one `appendNormPort` states: every entry is a live
    // node of this draft, listed once, and not a `with` port (which is reclassified by removing it
    // from the other list first). The caller (the graph module's `d.ports` write) refuses these
    // before it comes here; the guards are what says the list stays a port list if a later writer
    // forgets one.
    for (size_t i = 0; i < ports.size(); ++i) {
        const gc_node_ref_t id = ports[i];
        GUARD(node(id) != nullptr, "Cannot register a missing draft node as a norm port.");
        GUARD(
            std::find(ports.begin(), ports.begin() + i, id) == ports.begin() + i,
            "A norm port is listed twice: a parameter is one node of the graph, once.");
        GUARD(
            std::find(withPorts_.begin(), withPorts_.end(), id) == withPorts_.end(),
            "A draft node is registered as a with port and set again as a norm port: a port is "
            "reclassified by removing it from the other list first, not by setting both.");
    }
    normPorts_.assign(ports.begin(), ports.end());
}

void GraphDraft::appendWithPort(gc_node_ref_t id) {
    requireOneWriting("appendWithPort");
    noteOriginalPorts();
    ++mutations_;
    GUARD(node(id) != nullptr, "Cannot register a missing draft node as a with port.");
    // The other half of the check above; see the comment there.
    GUARD(
        std::find(normPorts_.begin(), normPorts_.end(), id) == normPorts_.end(),
        "A draft node is registered as a norm port and appended again as a with port: a port is "
        "reclassified by removing it from the other list first, not by appending it to both.");
    appendUniqueNodeRef(withPorts_, id);
}

void GraphDraft::appendClosureNode(gc_node_ref_t id) {
    requireOneWriting("appendClosureNode");
    noteOriginalPorts();
    ++mutations_;
    ASSERT(node(id) != nullptr, "Cannot register a missing draft node as a closure node.");
    appendUniqueNodeRef(closureNodes_, id);
}

void GraphDraft::removeNormPort(gc_node_ref_t id) {
    requireOneWriting("removeNormPort");
    noteOriginalPorts();
    ++mutations_;
    const auto it = std::find(normPorts_.begin(), normPorts_.end(), id);
    if (it == normPorts_.end()) {
        return;
    }
    const size_t port = static_cast<size_t>(it - normPorts_.begin());
    normPorts_.erase(it);
    // The signature loses the same parameter, for the reason `removeWithPort` below gives for the
    // `with` list: the two are one statement about one parameter, written twice. A graph that keeps
    // declaring a parameter whose port is gone publishes two answers to one question, and every
    // reader that pairs the two lists by position -- a call site checking the port
    // (`EdgeChecker::checkCall`), a translation printing the signature, the entry-argument reader
    // -- places the parameters after it one slot too early.
    //
    // For example, `test/cases/opt/generic/specialize_dim_name_recursion.cml` publishes a
    // `walk$spec0` that declares `(n: int, xs: f32[n]) => f32 pure` over the one port node it kept,
    // whose type is `f32[n]` -- the port of the parameter declared `int` was gone and the one left
    // stood for it. `reinferDraftTypes` refuses to rebuild a signature whose two counts disagree
    // (src/kernel/runtime/draft_types.cpp), so nothing else corrected it.
    //
    // The parameter is looked up among the fixed ones: a rest parameter is the last entry of the
    // signature and not a port a call binds a value to (a specialization walks the formal port
    // nodes, and a rest pack has none), so what is erased here pairs with the signature entry at
    // the same index.
    const size_t declared = funcType_ != nullptr ? funcType_->normTypesCount() : 0;
    const size_t fixed    = funcType_ != nullptr && funcType_->hasRest() ? declared - 1 : declared;
    if (port < fixed) {
        setFuncType(withoutNormParameter(*funcType_, port));
    }
}

void GraphDraft::removeWithPort(gc_node_ref_t id) {
    requireOneWriting("removeWithPort");
    noteOriginalPorts();
    ++mutations_;
    const auto it = std::find(withPorts_.begin(), withPorts_.end(), id);
    if (it == withPorts_.end()) {
        return;
    }
    const size_t port = static_cast<size_t>(it - withPorts_.begin());
    withPorts_.erase(it);
    // The declared `with` parameters are the first with ports and the captures follow them. A
    // graph that loses a declared one loses its type with it: a type that keeps it makes the graph
    // state a parameter it no longer has, and every reader places the captures one port too late.
    if (funcType_ != nullptr && port < funcType_->withTypesCount()) {
        camel::core::type::param_vec_t withTypes;
        withTypes.reserve(funcType_->withTypesCount() - 1);
        for (size_t i = 0; i < funcType_->withTypesCount(); ++i) {
            if (i != port) {
                withTypes.emplace_back(funcType_->withTypeAt(i), funcType_->withIsVarAt(i));
            }
        }
        camel::core::type::param_vec_t normTypes;
        normTypes.reserve(funcType_->normTypesCount());
        for (size_t i = 0; i < funcType_->normTypesCount(); ++i) {
            normTypes.emplace_back(funcType_->normTypeAt(i), funcType_->normIsVarAt(i));
        }
        setFuncType(
            camel::core::type::FunctionType::create(withTypes, normTypes, funcType_->exitType()));
    }
}

void GraphDraft::removeClosureNode(gc_node_ref_t id) {
    requireOneWriting("removeClosureNode");
    noteOriginalPorts();
    ++mutations_;
    // The capture ports are the closure: `closureType()` reads them in their order, so the port
    // that goes takes its slot with it and there is no layout written beside the ports to keep in
    // step.
    std::erase(closureNodes_, id);
}

void GraphDraft::appendUniqueNodeRef(std::vector<gc_node_ref_t> &refs, gc_node_ref_t id) {
    ++mutations_;
    if (std::find(refs.begin(), refs.end(), id) == refs.end()) {
        refs.push_back(id);
    }
}

gc_node_ref_t addParameterPort(GraphDraft &draft, camel::core::type::Type *type, uint64_t origin) {
    // The slot last: a graph's parameters are the first slots it lays out (draft.h,
    // `allocateRuntimeSlot`), so a new one appended after the frame was built still has a place of
    // its own to be written into, and the port node names it by that place.
    const gc_slot_idx_t slot = draft.allocateRuntimeSlot(type);
    const gc_node_ref_t port = draft.addPortNode(type, slot);
    draft.appendNormPort(port);
    draft.setNodeOrigin(port, origin);
    return port;
}

} // namespace camel::runtime

void camel::runtime::GraphDraft::refreshOperRecord(gc_node_ref_t id) {
    const DraftNodeHeader *head = header(id);
    if (head == nullptr || head->kind != GCNodeKind::Oper) {
        return;
    }
    // A draft that carries values with several writings is not the graph a commit reads: the
    // extraction takes it out of that state first, and the record is written at the freeze of the
    // graph this refresh is part of. Asking for the payload now would be the write the state
    // refuses (`requireOneWriting`), which would turn "this pass left a saturation behind" into an
    // internal error at the pass boundary -- the encode of a saturated graph has no record to
    // write, because the call each record names is not the call the commit will judge.
    if (carriesSeveralWritings()) {
        return;
    }
    auto payload = mutablePayloadOf(id);
    if (payload.size() < sizeof(camel::runtime::GCOperBody)) {
        return;
    }
    camel::core::type::FunctionTypeFactory record;
    bool aTypeWasMissing = false;
    for (const gc_node_ref_t input : normInputsOf(id)) {
        const DraftNodeHeader *inputHead = header(input);
        camel::core::type::Type *type    = inputHead != nullptr ? inputHead->dataType : nullptr;
        aTypeWasMissing                  = aTypeWasMissing || type == nullptr;
        record.addNormArg("", type, false);
    }
    for (const gc_node_ref_t input : withInputsOf(id)) {
        const DraftNodeHeader *inputHead = header(input);
        camel::core::type::Type *type    = inputHead != nullptr ? inputHead->dataType : nullptr;
        aTypeWasMissing                  = aTypeWasMissing || type == nullptr;
        record.addWithArg("", type, false);
    }
    record.setExitType(head->dataType);
    if (aTypeWasMissing) {
        // A parameter of no type is not a type the table can hold: FunctionType's constructor
        // dereferences every parameter type, so interning this record would end the process there
        // instead of letting the boundary port check refuse the graph. The record is left as it
        // was -- the signature the node carries no longer matches the types it now reads, which is
        // the mismatch the commit's Oper check judges -- and the refusal stays the driver's
        // (`RuntimeDiag::PassBoundaryPorts`, asked after the commit). This layer does not speak in
        // the driver's name, and it does not pretend the record was written.
        return;
    }
    ASSERT(!aTypeWasMissing, "An operator record is never interned from a parameter of no type.");
    const camel::core::type::FunctionType *signature = record.build();
    auto *body      = reinterpret_cast<camel::runtime::GCOperBody *>(payload.data());
    body->signature = signature != nullptr ? signature->typeId() : camel::core::type::kNoTypeId;
}

void camel::runtime::GraphDraft::refreshOperRecords() {
    const size_t count = nodeSlotCount();
    for (size_t i = 0; i < count; ++i) {
        refreshOperRecord(static_cast<gc_node_ref_t>(i));
    }
}
