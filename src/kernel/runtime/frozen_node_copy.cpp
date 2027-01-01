// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a node of a frozen graph carries into a draft, read in one place.
 */

#include "frozen_node_copy.h"

#include "camel/runtime/graph_refs.h"

#include <cstring>

namespace camel::runtime::frozen {

camel::core::type::Type *nodeType(const GCGraph &source, const GCNode *node) {
    if (node->dataType() != nullptr) {
        return node->dataType();
    }
    if (node->dataIndex > 0) {
        const auto *const runtimeTypes = source.runtimeDataType();
        if (runtimeTypes != nullptr &&
            static_cast<size_t>(node->dataIndex) < runtimeTypes->size()) {
            return runtimeTypes->typeAt(static_cast<size_t>(node->dataIndex));
        }
    } else if (node->dataIndex < 0) {
        const auto *const staticTypes = source.staticDataType();
        const size_t staticIndex      = static_cast<size_t>(-node->dataIndex);
        if (staticTypes != nullptr && staticIndex < staticTypes->size()) {
            return staticTypes->typeAt(staticIndex);
        }
    }
    return nullptr;
}

gc_slot_idx_t SlotCopy::slot(GraphDraft &owner, const GCGraph &source, const GCNode *node) {
    if (node->dataIndex > 0) {
        auto [it, inserted] = runtime_.try_emplace(node->dataIndex, 0);
        if (inserted) {
            camel::core::type::Type *const type = nodeType(source, node);
            if (type == nullptr) {
                runtime_.erase(it);
                return kNoSlot;
            }
            it->second = owner.allocateRuntimeSlot(type);
        }
        return it->second;
    }
    if (node->dataIndex < 0) {
        auto [it, inserted] = static_.try_emplace(node->dataIndex, 0);
        if (inserted) {
            const size_t index      = static_cast<size_t>(-node->dataIndex);
            const auto slots        = source.staticSlots();
            const auto *const types = source.staticDataType();
            if (types == nullptr || index >= slots.size() || index >= types->size()) {
                static_.erase(it);
                return kNoSlot;
            }
            // The graph's value stays the graph's: the draft's slot borrows it and takes a count
            // of its own (`GraphDraft::holdsStaticSlotCounts`).
            const size_t borrowed =
                owner.appendStaticSlot(slots[index], types->typeAt(index), true);
            it->second = static_cast<gc_slot_idx_t>(-static_cast<int32_t>(borrowed));
        }
        return it->second;
    }
    return node->dataIndex;
}

std::vector<std::byte>
nodePayload(GraphDraft &owner, const GCGraph &source, gc_node_ref_t ref, const GCNode *node) {
    if (node->kind == GCNodeKind::Func || node->kind == GCNodeKind::Bind) {
        // The index is into the source graph's reference table: the copy's has its own.
        const camel::core::SymId name = source.calleeNameOf(ref);
        const GCFuncRef callee{
            .ref = name != camel::core::kEmptySym
                       ? owner.payloadNameIndexOf(name)
                       : owner.payloadGraphIndexOf(source.calleeIdOf(ref))};
        std::vector<std::byte> bytes(sizeof(callee));
        std::memcpy(bytes.data(), &callee, sizeof(callee));
        return bytes;
    }
    if (node->kind == GCNodeKind::Loop) {
        const GCLoopBody loop = loopBodyOf(source, ref);
        const GCLoopRef plain{
            .kind            = loop.kind,
            .iterableForm    = loop.iterableForm,
            .collectionCount = loop.collectionCount};
        std::vector<std::byte> bytes(sizeof(plain));
        std::memcpy(bytes.data(), &plain, sizeof(plain));
        return bytes;
    }
    const auto body = source.nodePayloadBytes(ref);
    return std::vector<std::byte>(body.begin(), body.end());
}

DraftNodeInit nodeInit(
    const GCGraph &source, gc_node_ref_t ref, const GCNode *node, gc_slot_idx_t dataIndex,
    std::vector<std::byte> payload, uint32_t region) {
    return DraftNodeInit{
        .dataIndex    = dataIndex,
        .dataType     = nodeType(source, node),
        .kind         = node->kind,
        .runtimeFlags = node->flags,
        .origin       = source.nodeOrigin(ref),
        .permissions  = source.nodePermissions(ref),
        .attrs        = source.nodeAttrs(ref),
        .region       = region,
        .payload      = std::move(payload),
    };
}

} // namespace camel::runtime::frozen
