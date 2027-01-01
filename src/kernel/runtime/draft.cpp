// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime graph draft decode layer.
 *
 * This file introduces the first graph-native rewrite staging format. The
 * implementation intentionally focuses on decode and stable storage semantics
 * first: node ids are stable, nodes own their adjacency slices, and payload
 * bytes stay close to the runtime node layout. Encode is kept conservative for
 * now and will be completed after the editing primitives land.
 */

#include "camel/runtime/draft.h"
#include "camel/facts/arrangeable.h"
#include "camel/facts/chain_place.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/region_roots.h"
#include "runtime/graph_build.h"

#include "camel/graph/draft_view.h"

#include "camel/core/context/frame.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/slot_contract.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <format>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <unordered_set>

namespace camel::runtime {

namespace mm = camel::core::mm;

namespace {
/// Whether a slot of `type` holds a counted heap value: the types a value object has, as the
/// rest of the runtime reads a slot that holds one (`isGCTraced`, the raw reference aside).
bool staticSlotValueIsCounted(const camel::core::type::Type *type) {
    return type != nullptr && type->isGCTraced() &&
           type->code() != camel::core::type::TypeCode::Ref;
}

/// Gives back one count of the value in a static slot of `type`; nothing for a slot that holds
/// no counted value (a primitive, a null slot).
void dropStaticSlotValue(slot_t value, const camel::core::type::Type *type) {
    if (value == NullSlot || !staticSlotValueIsCounted(type)) {
        return;
    }
    if (auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value)) {
        object->releaseCount();
    }
}
} // namespace

void retainStaticSlotValue(slot_t value, camel::core::type::Type *type) {
    if (value == NullSlot || !staticSlotValueIsCounted(type)) {
        return;
    }
    if (auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value)) {
        object->retainCount();
    }
}

bool GraphDraft::isMacroGraph() const {
    // The declaration's `#macro` fact, recorded on the exit node by tag::markMacro. No flag: the
    // fact has one statement, on the declaration (see GCGraph::isMacro).
    return camel::core::tag::declaresMacro(*this);
}

uint64_t nextDraftEpoch() {
    // A number, not an address: the allocator hands a destroyed draft's memory to the next one, so
    // the address says where a draft lives and not which one it is. 0 stays free for the handle
    // that names no draft.
    static std::atomic<uint64_t> counter{0};
    return counter.fetch_add(1, std::memory_order_relaxed) + 1;
}

namespace {

uint32_t capacityBytesForStorageClass(DraftNodeStorageClass storageClass, size_t tailBytes) {
    switch (storageClass) {
    case DraftNodeStorageClass::Slab64:
        return 64;
    case DraftNodeStorageClass::Slab96:
        return 96;
    case DraftNodeStorageClass::Slab128:
        return 128;
    case DraftNodeStorageClass::Oversize:
        return static_cast<uint32_t>(tailBytes);
    }
    return 0;
}

size_t adjacencyBytes(
    gc_cnt_t normInputs, gc_cnt_t withInputs, gc_cnt_t orderInputs, gc_cnt_t syncInputs) {
    return (static_cast<size_t>(normInputs) + static_cast<size_t>(withInputs) +
            static_cast<size_t>(orderInputs) + static_cast<size_t>(syncInputs)) *
           sizeof(gc_node_ref_t);
}


camel::core::type::Type *resolveDraftNodeDataType(const GCGraph *graph, const GCNode *sourceNode) {
    ASSERT(graph != nullptr, "Draft node type resolution requires a non-null graph.");
    ASSERT(sourceNode != nullptr, "Draft node type resolution requires a non-null source node.");
    if (sourceNode->dataType() != nullptr) {
        return sourceNode->dataType();
    }

    if (sourceNode->dataIndex > 0) {
        const auto *runtimeTuple = graph->runtimeDataType();
        if (runtimeTuple != nullptr &&
            static_cast<size_t>(sourceNode->dataIndex) < runtimeTuple->size()) {
            return runtimeTuple->typeAt(static_cast<size_t>(sourceNode->dataIndex));
        }
    } else if (sourceNode->dataIndex < 0) {
        const auto *staticTuple  = graph->staticDataType();
        const size_t staticIndex = static_cast<size_t>(-sourceNode->dataIndex);
        if (staticTuple != nullptr && staticIndex < staticTuple->size()) {
            return staticTuple->typeAt(staticIndex);
        }
    }
    return nullptr;
}

DraftNodeInit makeInitFromNode(const DraftNode *node) {
    DraftNodeInit init;
    ASSERT(node != nullptr, "Draft node snapshot requires a non-null node.");
    init.dataIndex    = node->header.dataIndex;
    init.dataType     = node->header.dataType;
    init.kind         = node->header.kind;
    init.runtimeFlags = node->header.runtimeFlags;
    init.origin       = node->header.origin;
    init.permissions  = node->header.permissions;
    init.attrs        = node->header.attrs;
    init.region       = node->header.region;
    init.name         = node->header.name;
    init.payload      = DraftNodeView::payload(node);
    init.normInputs   = DraftNodeView::normInputs(node);
    init.withInputs   = DraftNodeView::withInputs(node);
    init.orderInputs  = DraftNodeView::orderInputs(node);
    init.syncInputs   = DraftNodeView::syncInputs(node);
    return init;
}

void initializeNodeStorage(
    GraphDraft *owner, DraftNode *draftNode, gc_node_ref_t id, const DraftNodeInit &init,
    DraftNodeStorageClass storageClass, uint32_t capacityBytes) {
    ASSERT(draftNode != nullptr, "Draft node storage initialization requires a non-null node.");
    draftNode->header.owner           = owner;
    draftNode->header.selfId          = id;
    draftNode->header.dataIndex       = init.dataIndex;
    draftNode->header.payloadBytes    = static_cast<uint32_t>(init.payload.size_bytes());
    draftNode->header.capacityBytes   = capacityBytes;
    draftNode->header.dataType        = init.dataType;
    draftNode->header.normInputCount  = static_cast<gc_cnt_t>(init.normInputs.size());
    draftNode->header.withInputCount  = static_cast<gc_cnt_t>(init.withInputs.size());
    draftNode->header.orderInputCount = static_cast<gc_cnt_t>(init.orderInputs.size());
    draftNode->header.syncInputCount  = static_cast<gc_cnt_t>(init.syncInputs.size());
    draftNode->header.kind            = init.kind;
    draftNode->header.runtimeFlags    = init.runtimeFlags;
    draftNode->header.origin          = init.origin;
    draftNode->header.permissions     = init.permissions;
    draftNode->header.attrs           = init.attrs;
    draftNode->header.name            = init.name;
    draftNode->header.storageCls      = storageClass;

    if (capacityBytes != 0) {
        ASSERT(draftNode->tail != nullptr, "Draft node storage requires a tail allocation.");
        std::memset(draftNode->tail, 0, capacityBytes);
    }
    if (!init.payload.empty()) {
        std::memcpy(
            DraftNodeView::payload(draftNode).data(),
            init.payload.data(),
            init.payload.size_bytes());
    }
    if (!init.normInputs.empty()) {
        std::ranges::copy(init.normInputs, DraftNodeView::normInputs(draftNode).begin());
    }
    if (!init.withInputs.empty()) {
        std::ranges::copy(init.withInputs, DraftNodeView::withInputs(draftNode).begin());
    }
    if (!init.orderInputs.empty()) {
        std::ranges::copy(init.orderInputs, DraftNodeView::orderInputs(draftNode).begin());
    }
    if (!init.syncInputs.empty()) {
        std::ranges::copy(init.syncInputs, DraftNodeView::syncInputs(draftNode).begin());
    }
}

std::byte *tailBytes(DraftNode *node) { return node->tail; }

const std::byte *tailBytes(const DraftNode *node) { return node->tail; }

std::span<gc_node_ref_t> edgeSpan(std::byte *base, gc_cnt_t count) {
    return {
        reinterpret_cast<gc_node_ref_t *>(base),
        static_cast<size_t>(count),
    };
}

std::span<const gc_node_ref_t> edgeSpan(const std::byte *base, gc_cnt_t count) {
    return {
        reinterpret_cast<const gc_node_ref_t *>(base),
        static_cast<size_t>(count),
    };
}

/// The byte offset of a slot's run in the tail: the payload, then the runs in the order
/// DraftEdgeSlot names (`[payload][normal ports][context ports][order][sync]`).
size_t slotOffset(const DraftNodeHeader &header, DraftEdgeSlot slot) {
    const size_t step = sizeof(gc_node_ref_t);
    size_t at         = header.payloadBytes;
    if (slot == DraftEdgeSlot::NormalPorts) {
        return at;
    }
    at += static_cast<size_t>(header.normInputCount) * step;
    if (slot == DraftEdgeSlot::ContextPorts) {
        return at;
    }
    at += static_cast<size_t>(header.withInputCount) * step;
    if (slot == DraftEdgeSlot::Order) {
        return at;
    }
    at += static_cast<size_t>(header.orderInputCount) * step;
    return at; // Sync, the last run.
}

/// How many edges a slot's run holds.
gc_cnt_t slotCount(const DraftNodeHeader &header, DraftEdgeSlot slot) {
    switch (slot) {
    case DraftEdgeSlot::NormalPorts:
        return header.normInputCount;
    case DraftEdgeSlot::ContextPorts:
        return header.withInputCount;
    case DraftEdgeSlot::Order:
        return header.orderInputCount;
    case DraftEdgeSlot::Sync:
        return header.syncInputCount;
    }
    return 0;
}

std::byte *slotBase(DraftNode *node, DraftEdgeSlot slot = DraftEdgeSlot::NormalPorts) {
    return tailBytes(node) + slotOffset(node->header, slot);
}

const std::byte *slotBase(const DraftNode *node, DraftEdgeSlot slot = DraftEdgeSlot::NormalPorts) {
    return tailBytes(node) + slotOffset(node->header, slot);
}

/// The count field of a slot in a node header, writable (appendInputEntry grows a run in place).
gc_cnt_t &slotCountRef(DraftNodeHeader &header, DraftEdgeSlot slot) {
    switch (slot) {
    case DraftEdgeSlot::NormalPorts:
        return header.normInputCount;
    case DraftEdgeSlot::ContextPorts:
        return header.withInputCount;
    case DraftEdgeSlot::Order:
        return header.orderInputCount;
    case DraftEdgeSlot::Sync:
        return header.syncInputCount;
    }
    return header.normInputCount;
}

/// The `DraftNodeInit` span of a slot, writable.
std::span<const gc_node_ref_t> &initSlot(DraftNodeInit &init, DraftEdgeSlot slot) {
    switch (slot) {
    case DraftEdgeSlot::NormalPorts:
        return init.normInputs;
    case DraftEdgeSlot::ContextPorts:
        return init.withInputs;
    case DraftEdgeSlot::Order:
        return init.orderInputs;
    case DraftEdgeSlot::Sync:
        return init.syncInputs;
    }
    return init.normInputs;
}

} // namespace

std::span<std::byte> DraftNodeView::payload(DraftNode *node) {
    GUARD(
        node != nullptr,
        std::string(
            "taking the payload view of a null draft node: there is no header to say how many "
            "payload bytes it has"));
    return {tailBytes(node), node->header.payloadBytes};
}

std::span<const std::byte> DraftNodeView::payload(const DraftNode *node) {
    GUARD(
        node != nullptr,
        std::string(
            "taking the payload view of a null draft node: there is no header to say how many "
            "payload bytes it has"));
    return {tailBytes(node), node->header.payloadBytes};
}

std::span<gc_node_ref_t> DraftNodeView::normInputs(DraftNode *node) {
    return edgeSpan(slotBase(node), node->header.normInputCount);
}

std::span<const gc_node_ref_t> DraftNodeView::normInputs(const DraftNode *node) {
    return edgeSpan(slotBase(node), node->header.normInputCount);
}

std::span<gc_node_ref_t> DraftNodeView::withInputs(DraftNode *node) {
    return edgeSpan(slotBase(node, DraftEdgeSlot::ContextPorts), node->header.withInputCount);
}

std::span<const gc_node_ref_t> DraftNodeView::withInputs(const DraftNode *node) {
    return edgeSpan(slotBase(node, DraftEdgeSlot::ContextPorts), node->header.withInputCount);
}

std::span<gc_node_ref_t> DraftNodeView::orderInputs(DraftNode *node) {
    return edgeSpan(slotBase(node, DraftEdgeSlot::Order), node->header.orderInputCount);
}

std::span<const gc_node_ref_t> DraftNodeView::orderInputs(const DraftNode *node) {
    return edgeSpan(slotBase(node, DraftEdgeSlot::Order), node->header.orderInputCount);
}

std::span<gc_node_ref_t> DraftNodeView::syncInputs(DraftNode *node) {
    return edgeSpan(slotBase(node, DraftEdgeSlot::Sync), node->header.syncInputCount);
}

std::span<const gc_node_ref_t> DraftNodeView::syncInputs(const DraftNode *node) {
    return edgeSpan(slotBase(node, DraftEdgeSlot::Sync), node->header.syncInputCount);
}

DraftNodePool::~DraftNodePool() { clear(); }

size_t DraftNodePool::capacityForStorageClass(DraftNodeStorageClass storageClass) {
    switch (storageClass) {
    case DraftNodeStorageClass::Slab64:
        return 64;
    case DraftNodeStorageClass::Slab96:
        return 96;
    case DraftNodeStorageClass::Slab128:
        return 128;
    case DraftNodeStorageClass::Oversize:
        return 0;
    }
    return 0;
}

DraftNodeStorageClass DraftNodePool::classify(size_t tailBytes) {
    if (tailBytes <= 64) {
        return DraftNodeStorageClass::Slab64;
    }
    if (tailBytes <= 96) {
        return DraftNodeStorageClass::Slab96;
    }
    if (tailBytes <= 128) {
        return DraftNodeStorageClass::Slab128;
    }
    return DraftNodeStorageClass::Oversize;
}

std::byte *DraftNodePool::allocFromArena(SlabArena &arena) {
    const size_t blocksPerPage = std::max<size_t>(1, kPageBytes / arena.blockBytes);
    if (arena.pages.empty() || arena.cursor >= blocksPerPage) {
        arena.pages.push_back(std::make_unique<std::byte[]>(arena.blockBytes * blocksPerPage));
        arena.cursor = 0;
    }
    std::byte *base = arena.pages.back().get() + arena.cursor * arena.blockBytes;
    arena.cursor++;
    std::memset(base, 0, arena.blockBytes);
    return base;
}

DraftNode *DraftNodePool::allocNode() {
    return reinterpret_cast<DraftNode *>(allocFromArena(nodeArena_));
}

std::byte *DraftNodePool::allocTail(size_t tailBytes, DraftNodeStorageClass *storageClass) {
    const auto resolvedStorageClass = classify(tailBytes);
    if (storageClass) {
        *storageClass = resolvedStorageClass;
    }

    switch (resolvedStorageClass) {
    case DraftNodeStorageClass::Slab64:
        return allocFromArena(slab64_);
    case DraftNodeStorageClass::Slab96:
        return allocFromArena(slab96_);
    case DraftNodeStorageClass::Slab128:
        return allocFromArena(slab128_);
    case DraftNodeStorageClass::Oversize: {
        void *mem = std::malloc(tailBytes);
        if (mem == nullptr) {
            throw std::bad_alloc{};
        }
        std::memset(mem, 0, tailBytes);
        oversizeBlocks_.push_back(mem);
        return reinterpret_cast<std::byte *>(mem);
    }
    }

    throw std::logic_error("Unreachable draft node storage class.");
}

void DraftNodePool::clear() {
    nodeArena_.pages.clear();
    slab64_.pages.clear();
    slab96_.pages.clear();
    slab128_.pages.clear();
    nodeArena_.cursor = 0;
    slab64_.cursor    = 0;
    slab96_.cursor    = 0;
    slab128_.cursor   = 0;
    for (void *block : oversizeBlocks_) {
        std::free(block);
    }
    oversizeBlocks_.clear();
}

bool GraphDraft::containsNode(gc_node_ref_t id) const {
    return id < nodesById_.size() && nodesById_[id] != nullptr;
}

bool GraphDraft::containsNode(const DraftNode *nodePtr) const {
    return nodePtr != nullptr && nodePtr->header.owner == this &&
           containsNode(nodePtr->header.selfId) && nodesById_[nodePtr->header.selfId] == nodePtr;
}

bool GraphDraft::alive(gc_node_ref_t id) const { return node(id) != nullptr; }

bool GraphDraft::alive(const DraftNode *nodePtr) const { return containsNode(nodePtr); }

const DraftNodeHeader *GraphDraft::header(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? &draftNode->header : nullptr;
}

const DraftNodeHeader *GraphDraft::header(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? &nodePtr->header : nullptr;
}

gc_node_ref_t GraphDraft::nodeId(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? nodePtr->header.selfId : kInvalidNodeRef;
}

gc_node_ref_t GraphDraft::draftIdOfSourceRef(gc_node_ref_t sourceRef) const {
    if (sourceRef == kInvalidNodeRef || sourceRef >= draftIdsBySourceRef_.size()) {
        return kInvalidNodeRef;
    }
    return draftIdsBySourceRef_[sourceRef];
}

gc_node_ref_t GraphDraft::sourceRefOf(gc_node_ref_t draftId) const {
    if (draftId == kInvalidNodeRef || draftId >= sourceRefsById_.size()) {
        return kInvalidNodeRef;
    }
    return sourceRefsById_[draftId];
}

std::span<const std::byte> GraphDraft::payloadOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? DraftNodeView::payload(draftNode) : std::span<const std::byte>{};
}

std::span<const std::byte> GraphDraft::payloadOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? DraftNodeView::payload(nodePtr) : std::span<const std::byte>{};
}

gc_cnt_t GraphDraft::armCountOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    if (draftNode == nullptr || draftNode->header.kind != GCNodeKind::Pick) {
        return 0;
    }
    return DraftNodeView::payloadAs<GCPickBody>(draftNode)->armCount;
}

const DraftNode *GraphDraft::node(gc_node_ref_t id) const {
    if (id >= nodesById_.size()) {
        return nullptr;
    }
    return nodesById_[id];
}

DraftNode *GraphDraft::node(gc_node_ref_t id) {
    ++mutations_;
    if (id >= nodesById_.size()) {
        return nullptr;
    }
    return nodesById_[id];
}

std::span<const gc_node_ref_t> GraphDraft::normInputsOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? DraftNodeView::normInputs(draftNode) : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::normInputsOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? DraftNodeView::normInputs(nodePtr)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::withInputsOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? DraftNodeView::withInputs(draftNode) : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::withInputsOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? DraftNodeView::withInputs(nodePtr)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::contextPortsOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? DraftNodeView::withInputs(draftNode) : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::contextPortsOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? DraftNodeView::withInputs(nodePtr)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::orderInputsOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? DraftNodeView::orderInputs(draftNode) : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::orderInputsOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? DraftNodeView::orderInputs(nodePtr)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::syncInputsOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? DraftNodeView::syncInputs(draftNode) : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::syncInputsOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? DraftNodeView::syncInputs(nodePtr)
                                 : std::span<const gc_node_ref_t>{};
}

std::vector<gc_node_ref_t> GraphDraft::waitInputsOf(gc_node_ref_t id) const {
    return std::vector<gc_node_ref_t>(syncInputsOf(id).begin(), syncInputsOf(id).end());
}

std::vector<gc_node_ref_t> GraphDraft::waitUsersOf(gc_node_ref_t id) const {
    return std::vector<gc_node_ref_t>(syncUsersOf(id).begin(), syncUsersOf(id).end());
}

bool GraphDraft::hasWaiters(gc_node_ref_t id) const { return !syncUsersOf(id).empty(); }

bool GraphDraft::hasWaits(gc_node_ref_t id) const { return !syncInputsOf(id).empty(); }

gc_node_ref_t GraphDraft::soleWaitOf(gc_node_ref_t id) const {
    const auto waits = syncInputsOf(id);
    return waits.size() == 1 ? waits.front() : kInvalidNodeRef;
}

bool GraphDraft::isInChain(gc_node_ref_t id) const {
    return !syncInputsOf(id).empty() || !syncUsersOf(id).empty();
}

namespace {

/// The sync predecessor of `id` that is its place in the chain, told by `syncWaitOf`: a sync edge
/// of kind `None` is the chain link. When every sync predecessor is a wait (`ReadOnWrite` or
/// `InlinedBody`), the node is a statement that follows a statement whose write it reads: that one
/// edge is both its place and its
/// wait, and the others are waits on writes written before the statement before it. The place is
/// then the last of those statements built, the one written directly before this one: a draft's
/// node ids keep build order, and the sync inputs themselves are kept sorted by the graph a draft
/// was cloned from, so the stored order says nothing. A node that is no statement of a chain has no
/// place: a pure read has only waits.
///
/// A read in a plain block waits on the writes it reads and follows no statement; the edge is then
/// its only sync edge, and the write it waits on is a statement too. What tells the two apart is
/// that a statement placed in a chain that reads the write before it still reaches what follows
/// the chain (the next statement, or the GATE that takes the block's value): it has a sync user.
/// A plain block's read has none, its value being taken through its data users.
///
/// An effect of a body an inline splice moved into the block waits on the statement written before
/// the call (`InlinedBody`), and that edge is beside the chain and no place: the body's own chain
/// is where its statements follow one another, and the outer chain goes on from the statement
/// before the call to the next statement of the block. Only a read's wait (`ReadOnWrite`) can stand
/// for the place the statement follows the write of.
gc_node_ref_t chainPlaceOf(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || !draft.alive(id) || header->kind == GCNodeKind::Gate) {
        return kInvalidNodeRef;
    }
    if (!isChainStatement(draft, id)) {
        return kInvalidNodeRef;
    }
    const auto inputs       = draft.syncInputsOf(id);
    gc_node_ref_t place     = kInvalidNodeRef;
    bool everyIsInlinedWait = !inputs.empty();
    for (const gc_node_ref_t pred : inputs) {
        const SyncWaitKind kind = syncWaitOf(draft, pred, id);
        if (kind == SyncWaitKind::None) {
            // The one sync predecessor that is not a wait beside the chain is the place the node
            // follows in its chain.
            return pred;
        }
        // An effect of an inlined body waiting on the statement before the call is a wait beside
        // the chain and no place: the body's own chain is here, and the outer one goes on from the
        // statement the call stood after to the statement after the call. The body's own first
        // statement is the exception below: it is chained after the statement before the call, and
        // that one edge is its place as well.
        if (kind == SyncWaitKind::InlinedBody) {
            continue;
        }
        everyIsInlinedWait = false;
        // Every sync predecessor is a read's wait on a write: the node is a statement that follows
        // a statement whose write it reads, so that one edge is both its place and its wait, and
        // the others are waits on writes written before the statement before it. The place is the
        // last of those statements built (a draft's ids keep build order; the stored inputs are
        // sorted, so their order says nothing). A direct call's kind reads as a chain statement
        // while the draft has no program, and a call is not a statement whose build order names a
        // place here: only a GATE or a non-call chain statement is a candidate.
        if (draft.syncUsersOf(id).empty()) {
            continue;
        }
        const DraftNodeHeader *predHeader = draft.header(pred);
        if (predHeader == nullptr) {
            continue;
        }
        if (predHeader->kind == GCNodeKind::Gate ||
            (predHeader->kind != GCNodeKind::Func && predHeader->kind != GCNodeKind::Call &&
             isChainStatement(draft, pred))) {
            if (place == kInvalidNodeRef || pred > place) {
                place = pred;
            }
        }
    }
    if (place == kInvalidNodeRef && everyIsInlinedWait) {
        // Every sync predecessor is the regions' wait of an inlined body on the statement before
        // the call. That edge is the body's place in the caller's chain only for a statement the
        // chain goes on from: the body's first statement, or a body statement that something of
        // the body follows (a LOOP after the statement it reads, a GATE that hands on the body's
        // value). The body's other effects and may-fault nodes wait on the statement before the
        // call and are no followers: reading every such wait as a place made a rewrite that
        // removed the statement before the call move them all into the caller's chain, which
        // forked it and left the body's own chain on nothing (a fold after an inline lost the
        // loop and its `println`, `fault_in_foreach`).
        bool continuesChain = false;
        for (const gc_node_ref_t user : draft.syncUsersOf(id)) {
            const DraftNodeHeader *userHeader = draft.header(user);
            if (userHeader == nullptr || !draft.alive(user)) {
                continue;
            }
            // The chain goes on from this statement to a Gate, to a statement that follows it
            // as a chain link, or to a statement whose own place is this one: the first statement
            // of a body the splice moved in is followed by the next statement of the block, and
            // that one may be the first statement of another body the splice moved in. Its wait
            // on this statement is the wait of a body on the statement before its call, yet the
            // chain goes on through it; reading the edge as no place left the chain of two
            // inlined bodies on nothing once a fold removed the branch it was carried by.
            if (userHeader->kind == GCNodeKind::Gate ||
                syncWaitOf(draft, id, user) == SyncWaitKind::None ||
                chainPlaceOf(draft, user) == id) {
                continuesChain = true;
                break;
            }
        }
        if (continuesChain) {
            return inputs.front();
        }
    }
    return place;
}

} // namespace

std::vector<gc_node_ref_t> GraphDraft::chainPredecessorsOf(gc_node_ref_t id) const {
    const DraftNodeHeader *nodeHeader = header(id);
    if (nodeHeader == nullptr || !alive(id)) {
        return {};
    }
    if (nodeHeader->kind == GCNodeKind::Gate) {
        return std::vector<gc_node_ref_t>(syncInputsOf(id).begin(), syncInputsOf(id).end());
    }
    const gc_node_ref_t place = chainPlaceOf(*this, id);
    return place == kInvalidNodeRef ? std::vector<gc_node_ref_t>{}
                                    : std::vector<gc_node_ref_t>{place};
}

std::vector<gc_node_ref_t> GraphDraft::writeWaitsOf(gc_node_ref_t id) const {
    std::vector<gc_node_ref_t> waits;
    for (const gc_node_ref_t pred : syncInputsOf(id)) {
        if (readsWaitOnWrite(*this, pred, id)) {
            waits.push_back(pred);
        }
    }
    return waits;
}

bool GraphDraft::isChainFollowerOf(gc_node_ref_t pred, gc_node_ref_t user) const {
    return pred != user && chainPlaceOf(*this, user) == pred;
}

void GraphDraft::setChainInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> chain) {
    std::vector<gc_node_ref_t> inputs(chain.begin(), chain.end());
    // A wait stays beside the place: it says the node must read what was written before it, which
    // placing the node elsewhere in its chain does not change. Only a wait of the node's own block
    // can be a sync edge, and a wait already named as the place is not one.
    for (const gc_node_ref_t pred : writeWaitsOf(id)) {
        if (pred != id && alive(pred) && std::ranges::find(inputs, pred) == inputs.end() &&
            sameSyncBlock(*this, pred, id)) {
            inputs.push_back(pred);
        }
    }
    setSyncInputs(id, inputs);
}

bool GraphDraft::carryWaitEdge(gc_node_ref_t earlier, gc_node_ref_t later) {
    if (earlier == later || earlier == kInvalidNodeRef || later == kInvalidNodeRef ||
        !alive(earlier) || !alive(later)) {
        return false;
    }
    const auto blockOf = [&](gc_node_ref_t id) {
        return camel::facts::statementRegionOf(view(), id);
    };
    auto ownerOf = [&](gc_node_ref_t id) -> gc_node_ref_t {
        const uint32_t region = camel::runtime::decidingRegionOf(view(), id);
        return camel::runtime::decidingOwnerOf(view(), region);
    };
    // A wait joins two statements of one block: bring both ends to the block that holds them. A
    // node of an arm, a round or a filter is not in the block around it; the region's owner stands
    // there for it (the reading the front end writes a region's effects with).
    for (uint32_t step = 0; step < 64 && blockOf(earlier) != blockOf(later); ++step) {
        const gc_node_ref_t earlyOwner = ownerOf(earlier);
        const gc_node_ref_t lateOwner  = ownerOf(later);
        const bool earlyLifts          = earlyOwner != earlier && earlyOwner != kInvalidNodeRef;
        const bool lateLifts           = lateOwner != later && lateOwner != kInvalidNodeRef;
        if (!earlyLifts && !lateLifts) {
            break;
        }
        bool liftEarly = false;
        bool liftLate  = false;
        if (!earlyLifts) {
            liftLate = true;
        } else if (!lateLifts) {
            liftEarly = true;
        } else {
            // Both ends are in chosen regions of their own: the earlier one is lifted first when it
            // is the deeper of the two, so the pair meets in their nearest shared block.
            liftEarly = true;
            liftLate  = true;
        }
        earlier = liftEarly ? earlyOwner : earlier;
        later   = liftLate ? lateOwner : later;
        if (earlier == later) {
            return true;
        }
    }
    if (blockOf(earlier) != blockOf(later)) {
        return false;
    }
    if (syncWaitOf(*this, earlier, later) == SyncWaitKind::None) {
        // The pair is no wait once the owners stand for their regions (a region whose owner reads
        // nothing of the write is not ordered against it); the owner stands for both sides, so
        // there is no wait edge to write.
        return false;
    }
    const auto sync = syncInputsOf(later);
    if (std::ranges::find(sync, earlier) != sync.end()) {
        return false;
    }
    appendInput(DraftEdgeKind::Sync, later, earlier);
    return true;
}

bool GraphDraft::isOrdered(gc_node_ref_t id) const {
    return !orderInputsOf(id).empty() || !orderUsersOf(id).empty();
}

std::vector<gc_node_ref_t> GraphDraft::orderedAfterOf(gc_node_ref_t id) const {
    return std::vector<gc_node_ref_t>(orderInputsOf(id).begin(), orderInputsOf(id).end());
}

DraftNodeInit GraphDraft::nodeInitOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    GUARD(draftNode != nullptr, "nodeInitOf: the draft has no such node");
    return makeInitFromNode(draftNode);
}

std::span<const gc_node_ref_t> GraphDraft::dataPortsOf(const DraftNode *nodePtr) const {
    if (!containsNode(nodePtr)) {
        return {};
    }
    const auto ports = DraftNodeView::normInputs(nodePtr);
    if (DraftNodeView::withInputs(nodePtr).empty()) {
        return ports;
    }
    // The ports are stored normal first, context second, and are contiguous: the frozen graph
    // stores one data run with the same role boundary (GCNode::inBegin .. withBegin).
    const auto all = edgeSpan(
        slotBase(nodePtr),
        nodePtr->header.normInputCount + nodePtr->header.withInputCount);
    ASSERT(all.data() == ports.data(), "The data port runs of a draft node are not contiguous.");
    (void)ports;
    return all;
}

std::span<const gc_node_ref_t> GraphDraft::dataPortsOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? dataPortsOf(draftNode) : std::span<const gc_node_ref_t>{};
}

PortRole GraphDraft::portRoleOf(const DraftNode *nodePtr, size_t port) const {
    if (!containsNode(nodePtr)) {
        return PortRole::Normal;
    }
    return port < nodePtr->header.normInputCount ? PortRole::Normal : PortRole::Context;
}

PortRole GraphDraft::portRoleOf(gc_node_ref_t id, size_t port) const {
    const DraftNode *draftNode = node(id);
    return draftNode ? portRoleOf(draftNode, port) : PortRole::Normal;
}

std::span<const gc_node_ref_t> GraphDraft::usersOf(gc_node_ref_t id, DraftEdgeSlot slot) const {
    if (id >= users_.size() || !users_[id]) {
        return {};
    }
    return users_[id]->of(slot);
}

std::vector<gc_node_ref_t> &GraphDraft::userListOf(gc_node_ref_t id, DraftEdgeSlot slot) {
    ++mutations_;
    if (users_.size() <= id) {
        users_.resize(nodesById_.size());
    }
    if (!users_[id]) {
        users_[id] = std::make_unique<DraftUserLists>();
    }
    return users_[id]->of(slot);
}

void GraphDraft::cacheRegionResultReaders() const {
    if (regionResultReadersBuilt_ == mutations_ &&
        regionResultNormalReaders_.size() >= nodesById_.size()) {
        return;
    }
    regionResultReadersBuilt_ = mutations_;
    regionResultNormalReaders_.assign(nodesById_.size(), {});
    // The normal-user lists are kept per node so a span a caller still holds for another node
    // stays valid across an edit; only the node asked for after the edit is rebuilt.
    if (normUsersWithRegionReaders_.size() < nodesById_.size()) {
        normUsersWithRegionReaders_.resize(nodesById_.size());
        normUsersWithRegionReadersBuilt_.resize(nodesById_.size(), ~uint64_t{0});
    }
    const auto ownerReadsResult = [&](gc_node_ref_t owner, gc_node_ref_t result) {
        const auto reads = [&](std::span<const gc_node_ref_t> inputs) {
            return std::find(inputs.begin(), inputs.end(), result) != inputs.end();
        };
        return reads(normInputsOf(owner)) || reads(withInputsOf(owner));
    };
    for (uint32_t region = 1; region < regions_.size(); ++region) {
        const GCRegion &record = regions_[region];
        if (!isControlRegionKind(record.kind) || record.result == kInvalidNodeRef ||
            record.owner == kInvalidNodeRef || record.result >= nodesById_.size() ||
            record.owner >= nodesById_.size()) {
            continue;
        }
        if (node(record.result) == nullptr || node(record.owner) == nullptr) {
            continue;
        }
        if (!controlRegionResultAddsNormalReader(
                record.kind,
                record.result,
                record.owner,
                ownerReadsResult(record.owner, record.result))) {
            continue;
        }
        auto &owners = regionResultNormalReaders_[record.result];
        if (std::find(owners.begin(), owners.end(), record.owner) == owners.end()) {
            owners.push_back(record.owner);
        }
    }
}

std::span<const gc_node_ref_t> GraphDraft::normUsersOf(gc_node_ref_t id) const {
    if (id >= nodesById_.size() || node(id) == nullptr) {
        return {};
    }
    cacheRegionResultReaders();
    if (normUsersWithRegionReadersBuilt_[id] != mutations_) {
        auto &list = normUsersWithRegionReaders_[id];
        list.clear();
        const auto direct = usersOf(id, DraftEdgeSlot::NormalPorts);
        list.insert(list.end(), direct.begin(), direct.end());
        for (const gc_node_ref_t owner : regionResultNormalReaders_[id]) {
            if (std::find(list.begin(), list.end(), owner) == list.end()) {
                list.push_back(owner);
            }
        }
        normUsersWithRegionReadersBuilt_[id] = mutations_;
    }
    return normUsersWithRegionReaders_[id];
}

std::span<const gc_node_ref_t> GraphDraft::normUsersOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? normUsersOf(nodePtr->header.selfId)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::withUsersOf(gc_node_ref_t id) const {
    return usersOf(id, DraftEdgeSlot::ContextPorts);
}

std::span<const gc_node_ref_t> GraphDraft::withUsersOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? usersOf(nodePtr->header.selfId, DraftEdgeSlot::ContextPorts)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::orderUsersOf(gc_node_ref_t id) const {
    return usersOf(id, DraftEdgeSlot::Order);
}

std::span<const gc_node_ref_t> GraphDraft::orderUsersOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? usersOf(nodePtr->header.selfId, DraftEdgeSlot::Order)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t> GraphDraft::syncUsersOf(gc_node_ref_t id) const {
    return usersOf(id, DraftEdgeSlot::Sync);
}

std::span<const gc_node_ref_t> GraphDraft::syncUsersOf(const DraftNode *nodePtr) const {
    return containsNode(nodePtr) ? usersOf(nodePtr->header.selfId, DraftEdgeSlot::Sync)
                                 : std::span<const gc_node_ref_t>{};
}

std::span<const gc_node_ref_t>
GraphDraft::inputsOf(gc_node_ref_t id, DraftEdgeKind kind, PortRole role) const {
    switch (edgeSlotOf(kind, role)) {
    case DraftEdgeSlot::NormalPorts:
        return normInputsOf(id);
    case DraftEdgeSlot::ContextPorts:
        return withInputsOf(id);
    case DraftEdgeSlot::Order:
        return orderInputsOf(id);
    case DraftEdgeSlot::Sync:
        return syncInputsOf(id);
    }
    return {};
}

void GraphDraft::setInputs(
    gc_node_ref_t id, DraftEdgeKind kind, PortRole role, std::span<const gc_node_ref_t> inputs) {
    switch (edgeSlotOf(kind, role)) {
    case DraftEdgeSlot::NormalPorts:
        setNormInputs(id, inputs);
        return;
    case DraftEdgeSlot::ContextPorts:
        setWithInputs(id, inputs);
        return;
    case DraftEdgeSlot::Order:
        setOrderInputs(id, inputs);
        return;
    case DraftEdgeSlot::Sync:
        setSyncInputs(id, inputs);
        return;
    }
}

std::span<gc_node_ref_t> GraphDraft::mutableInputs(DraftNode *node, DraftEdgeSlot slot) {
    ++mutations_;
    switch (slot) {
    case DraftEdgeSlot::NormalPorts:
        return DraftNodeView::normInputs(node);
    case DraftEdgeSlot::ContextPorts:
        return DraftNodeView::withInputs(node);
    case DraftEdgeSlot::Order:
        return DraftNodeView::orderInputs(node);
    case DraftEdgeSlot::Sync:
        return DraftNodeView::syncInputs(node);
    }
    return DraftNodeView::normInputs(node);
}

bool GraphDraft::isControlAnchor(gc_node_ref_t id) const {
    if (header(id) == nullptr) {
        return false;
    }
    // The kind is asked of the graph, not read from the record: `Data` and `Port` carry no control,
    // everything else does. The view folds the stored `Dead` to `Data`, so the answer is the same.
    const camel::graph::DraftGraphAdapter view(*this);
    switch (view.kindOf(id)) {
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
        return false;
    default:
        return true;
    }
}

bool GraphDraft::isControlAnchor(const DraftNode *nodePtr) const {
    return isControlAnchor(nodeId(nodePtr));
}

gc_node_ref_t GraphDraft::resolveForwardedValueRef(gc_node_ref_t id) const {
    gc_node_ref_t current = id;
    while (current != kInvalidNodeRef) {
        const DraftNodeHeader *draftHeader = header(current);
        if (!draftHeader) {
            return kInvalidNodeRef;
        }
        if (draftHeader->kind != GCNodeKind::Gate) {
            return current;
        }
        if (!syncInputsOf(current).empty()) {
            // A gate with predecessors that order it is an observable completion anchor, not a
            // transparent value-only forwarding node: what it waits on is a sync edge, and that
            // makes it an anchor (docs/design/graph-model/model.cn.md 5.3).
            return current;
        }
        const auto normInputs = normInputsOf(current);
        if (!normInputs.empty()) {
            // The value a GATE hands on is its first normal input; the ones after it are the reads
            // of the region's writes (design principles 3.1).
            current = normInputs.front();
            continue;
        }
        const auto withInputs = withInputsOf(current);
        if (!withInputs.empty()) {
            current = withInputs.front();
            continue;
        }
        return kInvalidNodeRef;
    }
    return kInvalidNodeRef;
}

gc_node_ref_t GraphDraft::translateNodeRef(
    gc_node_ref_t sourceRef, const std::vector<gc_node_ref_t> &sourceToDraft) {
    if (sourceRef == kInvalidNodeRef) {
        return kInvalidNodeRef;
    }
    GUARD(
        sourceRef < sourceToDraft.size(),
        std::format(
            "translating source node {} of a graph being decoded, but the map built from that "
            "graph "
            "covers only {} of its nodes",
            sourceRef,
            sourceToDraft.size()));
    const gc_node_ref_t translated = sourceToDraft[sourceRef];
    GUARD(
        translated != kInvalidNodeRef,
        std::format(
            "translating source node {} of a graph being decoded: the map has an entry for it, but "
            "the entry is kInvalidNodeRef, so it was never mapped",
            sourceRef));
    return translated;
}

size_t GraphDraft::payloadBytesForSourceNode(const GCGraph *graph, gc_node_ref_t sourceRef) {
    const GCNode *sourceNode = graph->node(sourceRef);
    GUARD(
        sourceNode != nullptr,
        std::format(
            "decoding source node {} of a graph being decoded, but that graph has no node there "
            "(its payload size is being read)",
            sourceRef));
    if (sourceNode->kind == GCNodeKind::Pick) {
        return sizeof(GCPickBody);
    }
    return graph->nodePayloadBytes(sourceRef).size();
}

DraftNode *GraphDraft::createDecodedNode(
    const GCGraph *graph, gc_node_ref_t sourceRef,
    const std::vector<gc_node_ref_t> &sourceToDraft) {
    ++mutations_;
    const GCNode *sourceNode = graph->node(sourceRef);
    GUARD(
        sourceNode != nullptr,
        std::format(
            "decoding source node {} of a graph being decoded, but that graph has no node there "
            "(its kind and inputs are being read)",
            sourceRef));

    const auto normInputs = graph->normInputsOf(sourceRef);
    const auto withInputs = graph->withInputsOf(sourceRef);

    // The order and the sync predecessors are runs of the node's inputs; a draft holds them in the
    // tail of the user, like its other predecessors. A sync edge carries "used", an order edge
    // does not.
    std::vector<gc_node_ref_t> orderInputs;
    orderInputs.reserve(graph->orderInputsOf(sourceRef).size());
    for (const gc_node_ref_t pred : graph->orderInputsOf(sourceRef)) {
        orderInputs.push_back(translateNodeRef(pred, sourceToDraft));
    }
    std::vector<gc_node_ref_t> syncInputs;
    syncInputs.reserve(graph->syncInputsOf(sourceRef).size());
    for (const gc_node_ref_t pred : graph->syncInputsOf(sourceRef)) {
        syncInputs.push_back(translateNodeRef(pred, sourceToDraft));
    }

    const uint32_t payloadBytes =
        static_cast<uint32_t>(payloadBytesForSourceNode(graph, sourceRef));
    const size_t tailBytes =
        static_cast<size_t>(payloadBytes) + adjacencyBytes(
                                                static_cast<gc_cnt_t>(normInputs.size()),
                                                static_cast<gc_cnt_t>(withInputs.size()),
                                                static_cast<gc_cnt_t>(orderInputs.size()),
                                                static_cast<gc_cnt_t>(syncInputs.size()));

    DraftNodeStorageClass storageClass = DraftNodeStorageClass::Oversize;
    DraftNode *draftNode               = pool_.allocNode();
    draftNode->tail                    = pool_.allocTail(tailBytes, &storageClass);
    draftNode->header.owner            = this;
    draftNode->header.selfId           = sourceToDraft[sourceRef];
    draftNode->header.dataIndex        = sourceNode->dataIndex;
    draftNode->header.payloadBytes     = payloadBytes;
    draftNode->header.capacityBytes    = capacityBytesForStorageClass(storageClass, tailBytes);
    draftNode->header.dataType         = resolveDraftNodeDataType(graph, sourceNode);
    draftNode->header.normInputCount   = static_cast<gc_cnt_t>(normInputs.size());
    draftNode->header.withInputCount   = static_cast<gc_cnt_t>(withInputs.size());
    draftNode->header.orderInputCount  = static_cast<gc_cnt_t>(orderInputs.size());
    draftNode->header.syncInputCount   = static_cast<gc_cnt_t>(syncInputs.size());
    draftNode->header.kind             = sourceNode->kind;
    draftNode->header.runtimeFlags     = sourceNode->flags;
    draftNode->header.origin           = graph->nodeOrigin(sourceRef);
    draftNode->header.permissions      = graph->nodePermissions(sourceRef);
    draftNode->header.attrs            = graph->nodeAttrs(sourceRef);
    draftNode->header.region           = graph->nodeRegion(sourceRef);
    draftNode->header.name             = graph->nodeNameSym(sourceRef);
    draftNode->header.storageCls       = storageClass;

    if (const auto body = graph->nodePayloadBytes(sourceRef); !body.empty()) {
        std::memcpy(DraftNodeView::payload(draftNode).data(), body.data(), body.size());
    }

    auto copyTranslated = [&](std::span<gc_node_ref_t> out, std::span<const gc_node_ref_t> in) {
        for (size_t i = 0; i < in.size(); ++i) {
            out[i] = translateNodeRef(in[i], sourceToDraft);
        }
    };
    copyTranslated(DraftNodeView::normInputs(draftNode), normInputs);
    copyTranslated(DraftNodeView::withInputs(draftNode), withInputs);
    copyTranslated(DraftNodeView::orderInputs(draftNode), orderInputs);
    copyTranslated(DraftNodeView::syncInputs(draftNode), syncInputs);

    return draftNode;
}

camel::core::type::TupleType *GraphDraft::closureType() const {
    using camel::core::type::TupleType;
    using camel::core::type::Type;
    const std::span<const gc_node_ref_t> ports = closureNodes_;
    if (ports.empty()) {
        return nullptr;
    }
    std::vector<Type *> types;
    types.reserve(ports.size());
    for (const gc_node_ref_t port : ports) {
        const DraftNodeHeader *node = header(port);
        ASSERT(
            node != nullptr && node->dataType != nullptr,
            "A capture port of the draft graph states no type.");
        types.push_back(const_cast<Type *>(node->dataType));
    }
    return TupleType::create(std::move(types));
}

std::unique_ptr<GraphDraft> GraphDraft::decode(const Program &program, const GCGraph *graph) {
    ASSERT(graph != nullptr, "Runtime graph draft decode requires a non-null graph.");
    CAMEL_LOG_INFO_S(
        "GraphDraft",
        "Decode begin for graph '{}' with {} nodes.",
        graph->name(),
        graph->nodeCount());
    auto draft                     = std::make_unique<GraphDraft>();
    draft->id_                     = graph->id();
    draft->outerGraphId_           = graph->outerGraphId();
    draft->program_                = &program;
    draft->typeSpecializationRoot_ = graph->typeSpecializationRoot();
    draft->flags_                  = graph->flags();
    draft->implKernelUri_          = graph->implKernelUri();
    draft->nameComesFromSource_    = graph->nameComesFromSource();
    draft->declarationFacts_       = graph->declarationFacts();
    draft->funcType_               = graph->funcType();
    draft->captureNames_.assign(graph->captureNames().begin(), graph->captureNames().end());
    if (const auto *layout = graph->runtimeDataType()) {
        // The slots at the end of a frame are the branches' (`GCGraph::branchChoiceSlots`) and the
        // collection arrays of the collecting loops (`FrameTail`): they are not slots of values,
        // and the encoder makes them again.
        const auto types     = layout->types();
        const FrameTail tail = frameTailOf(*graph);
        draft->setRuntimeSlotTypes(types.first(std::min(tail.nodeSlots, types.size())));
    }
    draft->returnKind_  = graph->returnKind();
    draft->staticSlots_.assign(graph->staticSlots().begin(), graph->staticSlots().end());
    if (const auto *staticType = graph->staticDataType()) {
        draft->staticSlotTypes_.assign(staticType->types().begin(), staticType->types().end());
    } else {
        draft->staticSlotTypes_.clear();
    }
    // The values the graph's pool holds are the graph's, borrowed here: the draft holds no count
    // for them (`holdsStaticSlotCounts`).
    draft->ownedStaticSlots_.assign(draft->staticSlots_.size(), 0);
    // Views of the reference table by role, built once each. A by-name entry holds no graph; its
    // name is kept beside the invalid id and the value index does not take it. A draft names its
    // targets by graph id (a draft is not bound to the graphs it was decoded from), so the held
    // graphs are written down as the ids they carry.
    draft->payloadGraphs_.clear();
    draft->payloadGraphs_.reserve(graph->refs().size());
    for (const GCGraph *ref : graph->refs()) {
        draft->payloadGraphs_.push_back(ref != nullptr ? ref->id() : kInvalidGraphId);
    }
    draft->payloadRefNames_.assign(graph->refNames().begin(), graph->refNames().end());
    for (uint32_t i = 0; i < draft->payloadGraphs_.size(); ++i) {
        if (draft->payloadRefNames_[i] != camel::core::kEmptySym) {
            draft->payloadNameIndex_.emplace(draft->payloadRefNames_[i], i);
        } else if (isValid(draft->payloadGraphs_[i])) {
            draft->payloadGraphIndex_.emplace(draft->payloadGraphs_[i], i);
        }
    }
    const auto idsOf = [](const std::vector<GCGraph *> &graphs) {
        std::vector<GraphId> ids;
        ids.reserve(graphs.size());
        for (const GCGraph *held : graphs) {
            if (held != nullptr) {
                ids.push_back(held->id());
            }
        }
        return ids;
    };
    draft->dependencies_    = idsOf(graph->dependencies());
    draft->subGraphs_       = graph->subGraphs();
    draft->staticGraphRefs_ = idsOf(graph->staticGraphRefs());
    draft->ruleGraphs_      = idsOf(graph->ruleGraphs());
    // A rule whose argument is a declaration the environment tables name is a by-name entry: it
    // holds no graph, so its key is what the draft keeps (`ruleNames_`, `namedReferenceEntries`).
    draft->ruleNames_.clear();
    for (size_t i = 0; i < draft->payloadRefNames_.size(); ++i) {
        if (draft->payloadRefNames_[i] != camel::core::kEmptySym &&
            (graph->refRoles(i) & kGraphRefRule) != 0 &&
            std::find(
                draft->ruleNames_.begin(),
                draft->ruleNames_.end(),
                draft->payloadRefNames_[i]) == draft->ruleNames_.end()) {
            draft->ruleNames_.push_back(draft->payloadRefNames_[i]);
        }
    }
    draft->lineageRefs_     = graph->lineageRefs();
    draft->draftIdsBySourceRef_.assign(graph->nodeCount(), kInvalidNodeRef);

    std::vector<gc_node_ref_t> sourceToDraft(graph->nodeCount(), kInvalidNodeRef);
    draft->nodesById_.reserve(graph->nodeCount());
    draft->sourceRefsById_.reserve(graph->nodeCount());
    draft->decoded_ = true;
    draft->base_    = graph;
    for (gc_node_ref_t sourceRef = 0; sourceRef < graph->nodeCount(); ++sourceRef) {
        GUARD(
            sourceRef < sourceToDraft.size(),
            std::format(
                "decoding source node {} into the draft, but the map being filled covers only {} "
                "nodes: "
                "the graph grew while it was being decoded",
                sourceRef,
                sourceToDraft.size()));
        const gc_node_ref_t draftId = static_cast<gc_node_ref_t>(draft->nodesById_.size());
        sourceToDraft[sourceRef]    = draftId;
        draft->draftIdsBySourceRef_[sourceRef] = draftId;
        draft->nodesById_.push_back(nullptr);
        draft->sourceRefsById_.push_back(sourceRef);
    }

    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const gc_node_ref_t sourceRef = it.ref();
        const gc_node_ref_t draftId   = sourceToDraft[sourceRef];
        CAMEL_LOG_INFO_S(
            "GraphDraft",
            "Decode node graph='{}' sourceRef={} draftId={} kind={}.",
            graph->name(),
            sourceRef,
            draftId,
            static_cast<int>((*it)->kind));
        draft->nodesById_[draftId] = draft->createDecodedNode(graph, sourceRef, sourceToDraft);
        // The users of a node are those the frozen graph's use index lists, in its order.
        const auto decodeUsers = [&](DraftEdgeKind kind,
                                     std::span<const gc_node_ref_t>
                                         users,
                                     PortRole role = PortRole::Normal) {
            if (users.empty()) {
                return;
            }
            auto &list = draft->userListOf(draftId, edgeSlotOf(kind, role));
            list.reserve(users.size());
            for (gc_node_ref_t user : users) {
                list.push_back(translateNodeRef(user, sourceToDraft));
            }
        };
        decodeUsers(DraftEdgeKind::Data, graph->normOutputsOf(sourceRef));
        decodeUsers(DraftEdgeKind::Data, graph->withOutputsOf(sourceRef), PortRole::Context);
        draft->noteNodeKind(draftId, draft->nodesById_[draftId]->header.kind);
        draft->liveNodeCount_++;
    }

    // Order edges are not in the input runs: their users are read from the graph's own array,
    // in one pass, after every node has a draft id to translate to.
    if (graph->hasOrderEdges()) {
        for (gc_node_ref_t edgeUser = 0; edgeUser < graph->nodeCount(); ++edgeUser) {
            for (const gc_node_ref_t edgePred : graph->orderInputsOf(edgeUser)) {
                const gc_node_ref_t pred = translateNodeRef(edgePred, sourceToDraft);
                const gc_node_ref_t user = translateNodeRef(edgeUser, sourceToDraft);
                if (pred != kInvalidNodeRef && user != kInvalidNodeRef) {
                    draft->userListOf(pred, DraftEdgeSlot::Order).push_back(user);
                }
            }
        }
    }
    // The sync edges are read from their own array as well; they carry "used", but they are not
    // ports either (docs/design/evaluation/evaluation.cn.md 2).
    if (graph->hasSyncEdges()) {
        for (gc_node_ref_t edgeUser = 0; edgeUser < graph->nodeCount(); ++edgeUser) {
            for (const gc_node_ref_t edgePred : graph->syncInputsOf(edgeUser)) {
                const gc_node_ref_t pred = translateNodeRef(edgePred, sourceToDraft);
                const gc_node_ref_t user = translateNodeRef(edgeUser, sourceToDraft);
                if (pred != kInvalidNodeRef && user != kInvalidNodeRef) {
                    draft->userListOf(pred, DraftEdgeSlot::Sync).push_back(user);
                }
            }
        }
    }

    auto translateVector = [&](std::span<const gc_node_ref_t> sourceRefs,
                               std::vector<gc_node_ref_t> &target) {
        target.clear();
        target.reserve(sourceRefs.size());
        for (gc_node_ref_t ref : sourceRefs) {
            target.push_back(translateNodeRef(ref, sourceToDraft));
        }
    };

    // The regions, with their node references in the draft's numbering.
    if (graph->regionCount() != 0) {
        draft->regions_.assign(
            graph->nodePayload()->regionTable,
            graph->nodePayload()->regionTable + graph->regionCount());
        for (GCRegion &region : draft->regions_) {
            region.owner    = translateNodeRef(region.owner, sourceToDraft);
            region.result   = translateNodeRef(region.result, sourceToDraft);
            region.callSite = translateNodeRef(region.callSite, sourceToDraft);
        }
        const auto *ports = graph->nodePayload()->regionPorts;
        for (size_t i = 0; i < graph->nodePayload()->regionPortCount; ++i) {
            draft->regionPorts_.push_back(translateNodeRef(ports[i], sourceToDraft));
        }
    }
    for (WritingUnion entry : graph->writings()) {
        entry.a = translateNodeRef(entry.a, sourceToDraft);
        entry.b = translateNodeRef(entry.b, sourceToDraft);
        draft->writings_.push_back(entry);
    }
    translateVector(graph->normPorts(), draft->normPorts_);
    translateVector(graph->withPorts(), draft->withPorts_);
    translateVector(graph->closureNodes(), draft->closureNodes_);

    draft->entry_      = translateNodeRef(graph->entryNodeRef(), sourceToDraft);
    draft->exit_       = translateNodeRef(graph->exitNodeRef(), sourceToDraft);
    draft->output_     = translateNodeRef(graph->outputNodeRef(), sourceToDraft);
    draft->returnNode_ = translateNodeRef(graph->returnNodeRef(), sourceToDraft);
    CAMEL_LOG_INFO_S("GraphDraft", "Decode finished for graph '{}'.", graph->name());
    draft->mutations_ = 0;
    return draft;
}

DraftNode *GraphDraft::rebuildNode(gc_node_ref_t id, const DraftNodeInit &init) {
    // Every in-place change of a body goes through here, and the node still stands as it was: this
    // is where a segment's journal keeps the old body.
    noteOriginalNode(id);
    ++mutations_;
    const size_t tailBytes =
        init.payload.size_bytes() + adjacencyBytes(
                                        static_cast<gc_cnt_t>(init.normInputs.size()),
                                        static_cast<gc_cnt_t>(init.withInputs.size()),
                                        static_cast<gc_cnt_t>(init.orderInputs.size()),
                                        static_cast<gc_cnt_t>(init.syncInputs.size()));

    DraftNode *existing = node(id);
    if (existing != nullptr && tailBytes <= existing->header.capacityBytes) {
        // `init` is often assembled from the current node through `makeInitFromNode`.
        // When we rebuild in place, its payload and adjacency spans may alias the same
        // tail block we are about to reinitialize. Snapshot them first so structured
        // payloads such as merge/PICK bodies survive in-place mutations.
        std::vector<std::byte> payloadCopy(init.payload.begin(), init.payload.end());
        std::vector<gc_node_ref_t> normInputsCopy(init.normInputs.begin(), init.normInputs.end());
        std::vector<gc_node_ref_t> withInputsCopy(init.withInputs.begin(), init.withInputs.end());
        std::vector<gc_node_ref_t> orderInputsCopy(
            init.orderInputs.begin(),
            init.orderInputs.end());
        std::vector<gc_node_ref_t> syncInputsCopy(init.syncInputs.begin(), init.syncInputs.end());
        DraftNodeInit copiedInit{
            .dataIndex    = init.dataIndex,
            .dataType     = init.dataType,
            .kind         = init.kind,
            .runtimeFlags = init.runtimeFlags,
            .origin       = init.origin,
            .permissions  = init.permissions,
            .attrs        = init.attrs,
            .name         = init.name,
            .payload      = payloadCopy,
            .normInputs   = normInputsCopy,
            .withInputs   = withInputsCopy,
            .orderInputs  = orderInputsCopy,
            .syncInputs   = syncInputsCopy,
        };
        initializeNodeStorage(
            this,
            existing,
            id,
            copiedInit,
            existing->header.storageCls,
            existing->header.capacityBytes);
        return existing;
    }
    // A node that has outgrown its storage once is likely to grow again: a block that holds many
    // inputs doubles, so that adding them one by one costs the inputs and not their square (the
    // old block stays with the pool until the draft goes).
    size_t reservedTailBytes = tailBytes + kindFactsOf(init.kind).growthSlackBytes;
    if (existing != nullptr && existing->header.capacityBytes >= 128) {
        reservedTailBytes = std::max<size_t>(reservedTailBytes, 2 * existing->header.capacityBytes);
    }
    DraftNodeStorageClass storageClass = DraftNodeStorageClass::Oversize;
    DraftNode *draftNode               = existing != nullptr ? existing : pool_.allocNode();
    draftNode->tail                    = pool_.allocTail(reservedTailBytes, &storageClass);
    initializeNodeStorage(
        this,
        draftNode,
        id,
        init,
        storageClass,
        capacityBytesForStorageClass(storageClass, reservedTailBytes));
    return draftNode;
}

void GraphDraft::replaceNodeStorage(gc_node_ref_t id, DraftNode *nodePtr) {
    ++mutations_;
    GUARD(
        id < nodesById_.size(),
        std::format(
            "replacing the storage of draft node {}: this graph holds only {} nodes, so the id is "
            "out of range",
            id,
            nodesById_.size()));
    GUARD(
        nodePtr != nullptr,
        std::format(
            "replacing the storage of draft node {} with null: the id is in range, but there is no "
            "node to put there",
            id));
    nodePtr->header.owner  = this;
    nodePtr->header.selfId = id;
    nodesById_[id]         = nodePtr;
    // A node's body is where its arguments are: the slots it writes (or stops writing) are read
    // off the body that now stands at this id (draft_writes.h, WrittenSlotsIndex).
    if (writtenSlots_) {
        writtenSlots_->noteUser(*this, id);
        if (nodePtr->header.kind == GCNodeKind::Gate) {
            writtenSlots_->noteGateChanged();
        }
    }
}

void GraphDraft::removeUserRef(gc_node_ref_t id, gc_node_ref_t userId, DraftEdgeSlot slot) {
    // A producer's list of readers is not the producer's own body: it changes when some other node
    // is detached from it, and the journal keeps it beside the body.
    noteOriginalNode(id);
    ++mutations_;
    if (node(id) == nullptr || id >= users_.size() || !users_[id]) {
        return;
    }
    DraftUserLists &lists = *users_[id];
    const auto eraseOne   = [&](DraftEdgeSlot which) {
        auto &items = lists.of(which);
        if (auto *place = lists.index(which)) {
            const auto found = place->find(userId);
            if (found == place->end()) {
                return;
            }
            const uint32_t at = found->second;
            place->erase(found);
            if (at + 1 != items.size()) {
                items[at]           = items.back();
                (*place)[items[at]] = at;
            }
            items.pop_back();
            return;
        }
        // A short list keeps its order; the user linked last is the one most often unlinked first.
        auto it = std::find(items.rbegin(), items.rend(), userId);
        if (it != items.rend()) {
            items.erase(std::next(it).base());
        }
    };
    eraseOne(slot);
}

void GraphDraft::appendUserRef(gc_node_ref_t id, gc_node_ref_t userId, DraftEdgeSlot slot) {
    noteOriginalNode(id);
    // `inheritRegion` can move the reader into the region it reads from, so the reader is a node
    // the segment changed in place as well.
    noteOriginalNode(userId);
    ++mutations_;
    if (node(id) == nullptr) {
        return;
    }
    inheritRegion(id, userId, slot);
    const auto appendUnique = [&](DraftEdgeSlot which) {
        auto &items           = userListOf(id, which);
        DraftUserLists &lists = *users_[id];
        if (!items.empty() && items.back() == userId) {
            return;
        }
        if (auto *place = lists.index(which)) {
            if (place->emplace(userId, static_cast<uint32_t>(items.size())).second) {
                items.push_back(userId);
            }
            return;
        }
        if (std::find(items.begin(), items.end(), userId) == items.end()) {
            items.push_back(userId);
        }
    };
    appendUnique(slot);
}

uint64_t GraphDraft::nodeOrigin(gc_node_ref_t id) const {
    const DraftNodeHeader *h = header(id);
    return h ? h->origin : 0;
}

uint64_t GraphDraft::boundNodeOrigin(gc_node_ref_t id) const {
    const auto it = boundNodeOrigins_.find(id);
    return it == boundNodeOrigins_.end() ? 0 : it->second;
}

void GraphDraft::setBoundNodeOrigin(gc_node_ref_t id, uint64_t origin) {
    if (origin == 0) {
        boundNodeOrigins_.erase(id);
        return;
    }
    boundNodeOrigins_[id] = origin;
}

std::size_t GraphDraft::boundNodeOriginCount() const { return boundNodeOrigins_.size(); }

uint64_t GraphDraft::firstNodeOrigin() const {
    for (gc_node_ref_t id = 0; id < nodesById_.size(); ++id) {
        if (const DraftNodeHeader *h = header(id); h && h->origin != 0) {
            return h->origin;
        }
    }
    return 0;
}

void GraphDraft::setWritings(std::vector<WritingUnion> log) {
    if (log != writings_) {
        // The draft's copy of the equivalence log, which the encoder reads. It is a copy of the
        // store's log and not state of its own, so the journal does not keep it and a rollback does
        // not put it back: the store's `rollbackTo` is the one undo of the log, and the next `save`
        // makes this copy true again (writings.h, `DraftWritings::ApplicationMark`).
        ++mutations_;
        writings_ = std::move(log);
    }
}

void GraphDraft::refuseWithWritings(const char *what) const {
    throw std::logic_error(
        std::string("GraphDraft::") + what +
        ": the draft has values with several writings; only nodes can be added until they are "
        "extracted.");
}

camel::core::sem::PermissionMask GraphDraft::nodePermissions(gc_node_ref_t id) const {
    const DraftNodeHeader *h = header(id);
    return h ? h->permissions : 0;
}

void GraphDraft::setNodePermissions(
    gc_node_ref_t id, camel::core::sem::PermissionMask permissions) {
    requireOneWriting("setNodePermissions");
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set the permissions of draft node {}, which this graph does not have (it holds {} "
            "nodes)",
            id,
            nodesById_.size()));
    draftNode->header.permissions = permissions;
}

uint32_t GraphDraft::nodeAttrs(gc_node_ref_t id) const {
    const DraftNodeHeader *h = header(id);
    return h ? h->attrs : 0;
}

void GraphDraft::setNodeAttrs(gc_node_ref_t id, uint32_t attrs) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set the attributes of draft node {}, which this graph does not have (it holds {} "
            "nodes)",
            id,
            nodesById_.size()));
    draftNode->header.attrs = attrs;
}

uint32_t GraphDraft::nodeName(gc_node_ref_t id) const {
    const DraftNodeHeader *h = header(id);
    return h ? h->name : 0;
}

void GraphDraft::setNodeName(gc_node_ref_t id, uint32_t name) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set the name of draft node {}, which this graph does not have (it holds {} nodes)",
            id,
            nodesById_.size()));
    draftNode->header.name = name;
}

void GraphDraft::setNodeOrigin(gc_node_ref_t id, uint64_t origin) {
    noteOriginalNode(id);
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set the origin of draft node {}, which this graph does not have (it holds {} nodes)",
            id,
            nodesById_.size()));
    draftNode->header.origin = origin;
    // The low-level entry: an origin written on a node is a change in place, and the region the
    // node is in is what the record keeps of it.
    noteEditedNode(id, true);
}

gc_node_ref_t GraphDraft::addNode(const DraftNodeInit &init) {
    ++mutations_;
    ASSERT(
        nodesById_.size() < std::numeric_limits<gc_node_ref_t>::max(),
        "A draft graph has no node id left (the last id is kInvalidNodeRef).");
    gc_node_ref_t id = static_cast<gc_node_ref_t>(nodesById_.size());
    touchRefs();
    nodesById_.push_back(rebuildNode(id, init));
    // A constant is not executed and belongs to the body, whatever arm is being written. A port is
    // not executed either, but where it stands is a different question from whether it runs: a
    // region's parameter belongs to that region, and `setRegionPorts` puts it there. A port made
    // here starts in the body and moves to its region when that region's ports are written.
    const bool bodyKind           = init.kind == GCNodeKind::Data || init.kind == GCNodeKind::Port;
    nodesById_[id]->header.region = init.region != 0 ? init.region : bodyKind ? 0 : insertRegion_;
    sourceRefsById_.push_back(kInvalidNodeRef);
    noteNodeKind(id, init.kind);
    liveNodeCount_++;
    // The low-level entry of the edit record: a node the draft made, and the region it landed in.
    // Not a change in place (`made` names it at the commit), but the same three things -- the kind,
    // the region, the listeners -- are owed for it.
    noteEditedNode(id, false);

    for (gc_node_ref_t input : init.normInputs) {
        appendUserRef(input, id, DraftEdgeSlot::NormalPorts);
    }
    for (gc_node_ref_t input : init.withInputs) {
        appendUserRef(input, id, DraftEdgeSlot::ContextPorts);
    }
    for (gc_node_ref_t input : init.orderInputs) {
        appendUserRef(input, id, DraftEdgeSlot::Order);
    }
    for (gc_node_ref_t input : init.syncInputs) {
        appendUserRef(input, id, DraftEdgeSlot::Sync);
    }
    // A node the draft made can write an argument from the first moment it stands there.
    if (writtenSlots_) {
        writtenSlots_->noteUser(*this, id);
        if (init.kind == GCNodeKind::Gate) {
            writtenSlots_->noteGateChanged();
        }
    }
    return id;
}

void GraphDraft::noteNodeKind(gc_node_ref_t id, GCNodeKind kind) {
    ++mutations_;
    // `kind` here is the caller's argument -- the kind the node is about to be given -- not the
    // stored column read back off a node, so there is no ref to ask the graph about. A reader that
    // wants a node's current kind asks the view; this function records the one it was handed.
    switch (kind) {
    case GCNodeKind::Gate:
        gateIds_.push_back(id);
        break;
    default:
        break;
    }
}

void GraphDraft::appendInputEntry(gc_node_ref_t userId, DraftEdgeSlot slot, gc_node_ref_t inputId) {
    ++mutations_;
    DraftNode *draftNode = node(userId);
    DraftNodeHeader &h   = draftNode->header;
    noteLowLevelEdit(userId);
    if (h.usedBytes() + sizeof(gc_node_ref_t) > h.capacityBytes) {
        // No room: lay the node out again with the new input (the block grows by doubling).
        DraftNodeInit init = makeInitFromNode(draftNode);
        std::vector<gc_node_ref_t> grown;
        std::span<const gc_node_ref_t> current = initSlot(init, slot);
        grown.assign(current.begin(), current.end());
        grown.push_back(inputId);
        initSlot(init, slot) = grown;
        replaceNodeStorage(userId, rebuildNode(userId, init));
        return;
    }
    // Room in the block: the entry goes at the end of its run, and the runs after it move up.
    auto *base = reinterpret_cast<gc_node_ref_t *>(draftNode->tail + h.payloadBytes);
    // `slotOffset` is in bytes; `base` counts entries, and so does the memmove below. The new
    // entry goes after the ones the run already holds: a run keeps the order it was written in
    // (`(x, x)` and the port order of a call both depend on it).
    const size_t at    = (slotOffset(h, slot) - h.payloadBytes) / sizeof(gc_node_ref_t) +
                         static_cast<size_t>(slotCount(h, slot));
    const size_t total = static_cast<size_t>(h.normInputCount) + h.withInputCount +
                         h.orderInputCount + h.syncInputCount;
    std::memmove(base + at + 1, base + at, (total - at) * sizeof(gc_node_ref_t));
    base[at] = inputId;
    slotCountRef(h, slot)++;
}

uint32_t controlRegionOfRegion(const GraphDraft &draft, uint32_t region) {
    // The answer is the graph's `core.controlRegions` fact, not a walk kept here: the validator,
    // the writer and the CSE key have to read the same control region of the same graph.
    const ControlRegions regions(draft);
    return regions.controlOfRegion(region);
}

uint32_t controlRegionOf(const GraphDraft &draft, gc_node_ref_t id) {
    return controlRegionOfRegion(draft, draft.nodeRegion(id));
}

bool sameSyncBlock(const GraphDraft &draft, gc_node_ref_t a, gc_node_ref_t b) {
    return camel::facts::sameSyncBlock(draft.view(), a, b);
}

namespace {

struct ChainPlaceEnds {
    gc_node_ref_t entry = kInvalidNodeRef;
    gc_node_ref_t exit  = kInvalidNodeRef;
};

ChainPlaceEnds prepareChainPlace(
    GraphDraft &draft, gc_node_ref_t replacement, std::span<const gc_node_ref_t> preds,
    std::span<const gc_node_ref_t> users);

bool reachesBlockValue(const GraphDraft &draft, gc_node_ref_t id) {
    // A draft keeps the node its value comes from (`exit`), the one it returns and the one it
    // outputs apart: all three are values of the body.
    return camel::facts::reachesBlockValue(
        draft.view(),
        id,
        {draft.outputNode(), draft.returnNode()});
}

} // namespace

bool GraphDraft::waitsOn(gc_node_ref_t from, gc_node_ref_t target, WaitEdges edges) const {
    std::vector<gc_node_ref_t> work{from};
    std::unordered_set<gc_node_ref_t> seen;
    while (!work.empty()) {
        const gc_node_ref_t current = work.back();
        work.pop_back();
        if (current == target) {
            return true;
        }
        if (!seen.insert(current).second) {
            continue;
        }
        for (const auto &group :
             {normInputsOf(current), withInputsOf(current), syncInputsOf(current)}) {
            work.insert(work.end(), group.begin(), group.end());
        }
        if (edges == WaitEdges::All) {
            const auto order = orderInputsOf(current);
            work.insert(work.end(), order.begin(), order.end());
        }
    }
    return false;
}

bool GraphDraft::chainReachesBlockValue(gc_node_ref_t id) const {
    return reachesBlockValue(*this, id);
}

namespace {

/// The statement `user` may follow when it is to stand after `pred`: `pred` itself, or the end of
/// the chain it already has -- a wait a gate made on `pred` does not make the gate its successor,
/// and a statement that follows `pred` already is not given a second one
/// (docs/design/graph-model/model.cn.md 5.3).
gc_node_ref_t chainEndAfter(
    const GraphDraft &draft, gc_node_ref_t pred, gc_node_ref_t user, gc_node_ref_t removed) {
    for (size_t step = 0; step < 4096; ++step) {
        gc_node_ref_t next = kInvalidNodeRef;
        for (gc_node_ref_t follower : draft.syncUsersOf(pred)) {
            const DraftNodeHeader *followerHeader = draft.header(follower);
            // The chain goes on through the statement written after `pred`, not through a read that
            // waits on its write: the wait is not a place in the chain (resources.cn.md 7). A GATE
            // only waits for `pred` and holds no place either: it is where a block or a region
            // hands its value on, not a successor a statement may follow.
            if (follower != user && follower != removed && draft.alive(follower) &&
                followerHeader != nullptr && followerHeader->kind != GCNodeKind::Gate &&
                (draft.isChainFollowerOf(pred, follower) ||
                 !readsWaitOnWrite(draft, pred, follower))) {
                next = follower;
                break;
            }
        }
        if (next == kInvalidNodeRef) {
            break;
        }
        pred = next;
    }
    return pred;
}

} // namespace

void GraphDraft::closeChainOver(gc_node_ref_t id) {
    requireOneWriting("closeChainOver");
    ++mutations_;
    const std::vector<gc_node_ref_t> syncInputs(syncInputsOf(id).begin(), syncInputsOf(id).end());
    const std::vector<gc_node_ref_t> syncUsers(syncUsersOf(id).begin(), syncUsersOf(id).end());
    // What the users take over is the place of the node closed over: its chain link. Its waits on
    // writes are its own reads, not a place, and are not handed on (resources.cn.md 7). A GATE and
    // a node that is no statement of a chain have no chain link: their predecessors are their
    // waits.
    const std::vector<gc_node_ref_t> placeInputs =
        header(id) != nullptr && header(id)->kind != GCNodeKind::Gate && isChainStatement(*this, id)
            ? chainPredecessorsOf(id)
            : syncInputs;
    // A predecessor of the node this chain closes over that belongs to another block cannot become
    // the successor's predecessor, that is not the successor itself and that is gone altogether
    // cannot either: an ordering joins two statements of one block, so the successor heads its own
    // block's chain instead (docs/design/graph-model/model.cn.md 5.2).
    //
    // "Another block" is read through `sameSyncBlock`, which is the block test the rest of this
    // file and `placeLostStatements` (src/stdlib/std/cxx/opt/generic/generic.cpp) already use, and
    // which looks through the `Inline` region a splice gives the code it moved
    // (docs/design/evaluation/evaluation.cn.md 4): that code is the code of the block it was moved
    // into, so a predecessor still carrying the annotation of the region it came from is a
    // predecessor of the same block. Comparing the raw `nodeRegion` instead refused that wait, and
    // refuses it silently -- the splice has no successor to hand a place to, so the statement the
    // erased node held keeps only the ORDER edge to the statement written after it, an order edge
    // carries no place, and the effects it carried fall out of the execution while the graph still
    // passes the seal check. That is how a fold after an inline lost the callee's `println` under
    // `std::opt`.
    for (gc_node_ref_t user : syncUsers) {
        if (user == id || !alive(user)) {
            continue;
        }
        // A read that waits on the node's write is not a statement that follows it: its place in
        // its own chain stays, and the wait edge goes with the node (resources.cn.md 7). What
        // takes the node's place carries the wait on its own write to the reader.
        const DraftNodeHeader *userHeader = header(user);
        if (userHeader == nullptr ||
            (userHeader->kind != GCNodeKind::Gate && !isChainFollowerOf(id, user))) {
            continue;
        }
        // A predecessor in another block cannot become this successor's predecessor. A splice
        // makes the inlined body a statement of the caller's block, so the structural statement
        // region decides rather than the annotation on the node
        // (docs/design/graph-model/model.cn.md 5.2).
        std::vector<gc_node_ref_t> kept;
        for (gc_node_ref_t pred : placeInputs) {
            // A wait on a node that is no statement of the chain (a constant a rewrite left a wait
            // on) is no place to follow: the chain goes on from the statements.
            const DraftNodeHeader *predHeader = header(pred);
            const bool holdsPlace =
                predHeader != nullptr &&
                (predHeader->kind == GCNodeKind::Gate || isChainStatement(*this, pred));
            if (pred != user && pred != id && alive(pred) && holdsPlace &&
                sameSyncBlock(*this, pred, user)) {
                kept.push_back(pred);
            }
        }
        // A GATE waits for any number of statements: it keeps the ones it waited for besides the
        // node closed over, and takes that node's predecessors in its place.
        if (const DraftNodeHeader *userHeader = header(user);
            userHeader != nullptr && userHeader->kind == GCNodeKind::Gate) {
            std::vector<gc_node_ref_t> waits;
            for (gc_node_ref_t pred : syncInputsOf(user)) {
                if (pred != id) {
                    waits.push_back(pred);
                }
            }
            for (gc_node_ref_t pred : kept) {
                if (std::ranges::find(waits, pred) == waits.end()) {
                    waits.push_back(pred);
                }
            }
            setSyncInputs(user, waits);
            continue;
        }
        // The user's waits on writes are not its place and stay beside the place it is handed.
        setChainInputs(user, {});
        // A wait that a gate made on a statement is not that statement's successor: when the
        // statement already has one, the user stands after the end of that chain, which is the one
        // place a second statement can follow it.
        for (gc_node_ref_t &pred : kept) {
            for (size_t step = 0; step < 4096; ++step) {
                gc_node_ref_t next = kInvalidNodeRef;
                for (gc_node_ref_t follower : syncUsersOf(pred)) {
                    const DraftNodeHeader *followerHeader = header(follower);
                    if (follower != user && follower != id && alive(follower) &&
                        followerHeader != nullptr && followerHeader->kind != GCNodeKind::Gate &&
                        (isChainFollowerOf(pred, follower) ||
                         !readsWaitOnWrite(*this, pred, follower))) {
                        next = follower;
                        break;
                    }
                }
                if (next == kInvalidNodeRef) {
                    break;
                }
                pred = next;
            }
        }
        if (kept.empty()) {
            continue;
        }
        // A GATE that waited for several statements is closed over by one place, the last of them:
        // a statement that is itself waited for (through the chain) by another of the gate's
        // predecessors stands before it, and the user follows the one that stands last. Taking the
        // first would write two followers behind a statement that has one already.
        if (kept.size() > 1) {
            const auto stands_before = [&](gc_node_ref_t early, gc_node_ref_t late) {
                std::vector<gc_node_ref_t> work(
                    syncInputsOf(late).begin(),
                    syncInputsOf(late).end());
                std::unordered_set<gc_node_ref_t> seen;
                while (!work.empty()) {
                    const gc_node_ref_t current = work.back();
                    work.pop_back();
                    if (current == early) {
                        return true;
                    }
                    if (!seen.insert(current).second) {
                        continue;
                    }
                    for (gc_node_ref_t in : syncInputsOf(current)) {
                        work.push_back(in);
                    }
                }
                return false;
            };
            std::vector<gc_node_ref_t> last;
            for (gc_node_ref_t candidate : kept) {
                bool before = false;
                for (gc_node_ref_t other : kept) {
                    before = before || (other != candidate && stands_before(candidate, other));
                }
                if (!before) {
                    last.push_back(candidate);
                }
            }
            if (!last.empty()) {
                kept = std::move(last);
            }
        }
        const std::vector<gc_node_ref_t> following(
            syncUsersOf(user).begin(),
            syncUsersOf(user).end());
        const ChainPlaceEnds place  = prepareChainPlace(*this, user, kept, following);
        const DraftNodeHeader *exit = header(place.exit);
        if (exit == nullptr) {
            continue;
        }
        const bool canEnd = isChainStatement(*this, place.entry) &&
                            (exit->kind != GCNodeKind::Gate || !syncUsersOf(place.exit).empty() ||
                             reachesBlockValue(*this, place.exit));
        if (!canEnd) {
            continue;
        }
        for (gc_node_ref_t pred : kept) {
            const DraftNodeHeader *entry = header(place.entry);
            if (entry == nullptr) {
                continue;
            }
            const std::vector<gc_node_ref_t> entryPreds =
                entry->kind == GCNodeKind::Gate ? std::vector<gc_node_ref_t>(
                                                      syncInputsOf(place.entry).begin(),
                                                      syncInputsOf(place.entry).end())
                                                : chainPredecessorsOf(place.entry);
            // A PICK that writes what the user reads is read and followed at once: the edge is both
            // a wait and the user's place, so `setChainInputs` above kept it as the wait. The node
            // is going away, and a place that is only that node is no place at all: the
            // predecessor that takes it is written here, and the wait on what the node wrote goes
            // with it (the node is unlinked from the user's waits when it is erased).
            const bool heldByClosed = entryPreds.size() == 1 && entryPreds.front() == id;
            if (entryPreds.empty() || heldByClosed) {
                const gc_node_ref_t only[1] = {pred};
                // The user's waits on writes stay beside the place handed to it.
                setChainInputs(place.entry, only);
            }
        }
        // A GATE the chain closes over waits for any number of statements, and they need not stand
        // in one chain: a `sync` block whose bodies were spliced into it can end in two effect
        // chains that write different resources and so are ordered against nothing (a wait is
        // kept for every chain -- it is the gate that joins them). The statement that follows the
        // gate follows one of them as its place, and every other one stays a wait beside it
        // (`appendWait`: a GATE on the value the statement reads, or an order edge). Following
        // only the first left the other chain unread: nothing else named its statements, so its
        // effects fell out of the execution. The predecessors that do stand in one chain were
        // already reduced to the one that stands last above, so this adds waits only where they
        // are not comparable.
        if (place.entry == user && kept.size() > 1) {
            for (size_t i = 1; i < kept.size(); ++i) {
                if (kept[i] != user && alive(kept[i])) {
                    (void)appendWait(user, kept[i]);
                }
            }
        }
    }
}

namespace {

ChainPlaceEnds prepareChainPlace(
    GraphDraft &draft, gc_node_ref_t replacement, std::span<const gc_node_ref_t> preds,
    std::span<const gc_node_ref_t> users) {
    gc_node_ref_t entry  = replacement;
    gc_node_ref_t exit   = replacement;
    const bool statement = isChainStatement(draft, replacement);
    // Only the chain predecessors of the replacement are a place: its waits on writes are its own,
    // and the value that takes the place keeps them (resources.cn.md 7).
    const bool hasPreds = std::ranges::any_of(
                              preds,
                              [&](gc_node_ref_t pred) {
                                  return pred != replacement && pred != entry &&
                                         !readsWaitOnWrite(draft, pred, replacement);
                              }) ||
                          !draft.chainPredecessorsOf(entry).empty();
    // A pure replacement may reach the block's value through data rather than another sync edge.
    // It then needs a GATE to carry the chain to that value instead of ending on the pure node.
    // When something chains into a pure replacement -- a statement before it, followers or a GATE
    // that waited for it -- the chain it takes must end on a GATE, never on the pure value itself
    // (a read that only waits on its write takes no place and is not re-pointed to the GATE).
    if (statement || !hasPreds) {
        return {entry, exit};
    }

    const DraftNodeHeader *value = draft.header(replacement);
    GUARD(value != nullptr, "A chain place requires a live replacement value.");
    const gc_node_ref_t gate = draft.addNode(
        DraftNodeInit{
            .dataIndex  = value->dataIndex,
            .dataType   = value->dataType,
            .kind       = GCNodeKind::Gate,
            .region     = draft.nodeRegion(replacement),
            .normInputs = std::span<const gc_node_ref_t>(&replacement, 1),
        });
    const std::vector<gc_node_ref_t> oldPreds = draft.chainPredecessorsOf(entry);
    if (!oldPreds.empty()) {
        draft.setSyncInputs(gate, oldPreds);
        // The replacement's waits stay on it: the gate carries the place, not the reads.
        draft.setChainInputs(entry, {});
    }
    std::vector<gc_node_ref_t> oldUsers(
        draft.syncUsersOf(exit).begin(),
        draft.syncUsersOf(exit).end());
    oldUsers.insert(oldUsers.end(), users.begin(), users.end());
    for (gc_node_ref_t user : oldUsers) {
        if (draft.isChainFollowerOf(exit, user) || draft.header(user)->kind == GCNodeKind::Gate ||
            !readsWaitOnWrite(draft, exit, user)) {
            const gc_node_ref_t only[1] = {gate};
            draft.setChainInputs(user, only);
        }
    }
    return {gate, gate};
}

} // namespace

size_t GraphDraft::normalizeChainPlaces() {
    requireOneWriting("normalizeChainPlaces");
    size_t made             = 0;
    const gc_node_ref_t end = static_cast<gc_node_ref_t>(nodeSlotCount());
    for (gc_node_ref_t id = 0; id < end; ++id) {
        if (!alive(id) || isChainStatement(*this, id) || syncInputsOf(id).empty() ||
            syncUsersOf(id).empty()) {
            continue;
        }
        // Only the chain link is a place; the waits on writes are the node's reads and are not
        // moved to a GATE (resources.cn.md 7).
        const std::vector<gc_node_ref_t> predecessors = chainPredecessorsOf(id);
        const std::vector<gc_node_ref_t> users(syncUsersOf(id).begin(), syncUsersOf(id).end());
        const auto otherBlock = [&](gc_node_ref_t other) {
            return !sameSyncBlock(*this, id, other);
        };
        if (std::ranges::any_of(predecessors, otherBlock) ||
            std::ranges::any_of(users, otherBlock)) {
            continue;
        }
        const ChainPlaceEnds place = prepareChainPlace(*this, id, predecessors, users);
        if (place.entry == id || place.entry != place.exit) {
            continue;
        }
        ++made;
    }
    made += eraseOrphanedChainGates();
    mutations_ += made;
    return made;
}

gc_node_ref_t GraphDraft::appendChainStatement(gc_node_ref_t id, gc_node_ref_t predecessor) {
    requireOneWriting("appendChainStatement");
    // A node that already has waits on writes may still take a place in the chain: the waits are
    // not a place (resources.cn.md 7), and the node keeps them beside the new one. A node that
    // already has a chain place cannot take a second.
    const std::vector<gc_node_ref_t> waits = writeWaitsOf(id);
    const bool onlyWaits                   = syncInputsOf(id).size() == waits.size();
    if (id == predecessor || !alive(id) || !alive(predecessor) || !onlyWaits) {
        return kInvalidNodeRef;
    }
    ++mutations_;
    const gc_node_ref_t entry = predecessor;
    const std::vector<gc_node_ref_t> preds = chainPredecessorsOf(entry);
    const gc_node_ref_t users[1] = {id};
    const ChainPlaceEnds place   = prepareChainPlace(*this, predecessor, preds, users);
    // A GATE waits on any number of nodes, so a GATE that follows the place does not make it a
    // place with a successor: only a statement after it does.
    for (gc_node_ref_t user : syncUsersOf(place.exit)) {
        const DraftNodeHeader *userHeader = header(user);
        if (userHeader == nullptr || userHeader->kind != GCNodeKind::Gate) {
            return kInvalidNodeRef;
        }
    }
    const gc_node_ref_t only[1] = {place.exit};
    setChainInputs(id, only);
    return place.exit;
}

void GraphDraft::handChainPlaceTo(gc_node_ref_t id, gc_node_ref_t tail, PlaceHandover how) {
    requireOneWriting("handChainPlaceTo");
    if (id == tail || node(id) == nullptr || node(tail) == nullptr) {
        return;
    }
    ++mutations_;
    const gc_node_ref_t oldEntry = id;
    const gc_node_ref_t oldExit  = id;
    // What the node followed and waited for is handed over with its place: its chain predecessors,
    // or its waits when it is no statement of a chain.
    const std::vector<gc_node_ref_t> preds = chainPredecessorsOf(oldEntry);
    // The users that take a place after the node: a statement that follows it in its block's
    // chain, and a GATE that waited for it. A read that waits on its write keeps its own place and
    // its wait is not a place being handed over (resources.cn.md 7).
    std::vector<gc_node_ref_t> users;
    for (gc_node_ref_t user : syncUsersOf(oldExit)) {
        const DraftNodeHeader *userHeader = header(user);
        if (userHeader == nullptr || !alive(user)) {
            continue;
        }
        if (userHeader->kind == GCNodeKind::Gate || isChainFollowerOf(oldExit, user) ||
            !readsWaitOnWrite(*this, oldExit, user)) {
            users.push_back(user);
        }
    }
    const ChainPlaceEnds place = prepareChainPlace(*this, tail, preds, users);
    const auto chainTo         = [&](gc_node_ref_t user, gc_node_ref_t pred) {
        // A GATE waits for several statements: it takes the new place instead of the one it had
        // and keeps the others it waited for.
        if (const DraftNodeHeader *userHeader = header(user);
            userHeader != nullptr && userHeader->kind == GCNodeKind::Gate) {
            std::vector<gc_node_ref_t> waits;
            for (gc_node_ref_t wait : syncInputsOf(user)) {
                if (wait != id && wait != pred) {
                    waits.push_back(wait);
                }
            }
            // What the node waited for stays waited for by the gate that waited on the node: the
            // node was a place that several statements led into, and only one of them is `pred`.
            for (gc_node_ref_t before : preds) {
                if (before != user && alive(before) &&
                    std::ranges::find(waits, before) == waits.end() && before != pred) {
                    waits.push_back(before);
                }
            }
            waits.push_back(pred);
            setSyncInputs(user, waits);
            return;
        }
        const gc_node_ref_t only[1] = {chainEndAfter(*this, pred, user, id)};
        // The user's waits on writes are its own and are not the place being handed over: they
        // stay beside the place (resources.cn.md 7).
        setChainInputs(user, only);
    };
    const bool keepsItsBlock = how == PlaceHandover::KeepsItsBlock;
    for (gc_node_ref_t user : users) {
        if (user == place.exit || !alive(user)) {
            continue;
        }
        if (!keepsItsBlock || sameSyncBlock(*this, user, place.exit)) {
            chainTo(user, place.exit);
            continue;
        }
        // The place does not leave the block: the user heads its own block's chain, and its waits
        // on writes stay beside it (resources.cn.md 7).
        setChainInputs(user, {});
    }
    // A read that waited on the node -- and any other node whose sync edge to it was a wait --
    // waits on the tail that took its place instead; its own place and its other waits stay.
    const gc_node_ref_t exit[1] = {place.exit};
    redirectWaitsOver(oldExit, exit);
    const DraftNodeHeader *entryHeader = header(place.entry);
    if (entryHeader != nullptr && entryHeader->kind == GCNodeKind::Gate) {
        // A gate that takes the place waits for the node's predecessors as well as for what it
        // waits for already (the statement whose running it keeps): it is a place several
        // statements lead into, so the chain that reached the node still reaches what follows.
        std::vector<gc_node_ref_t> waits(
            syncInputsOf(place.entry).begin(),
            syncInputsOf(place.entry).end());
        for (gc_node_ref_t pred : preds) {
            if (pred != place.entry && alive(pred) && pred != id &&
                std::ranges::find(waits, pred) == waits.end() &&
                (!keepsItsBlock || sameSyncBlock(*this, place.entry, pred))) {
                waits.push_back(pred);
            }
        }
        if (waits.size() != syncInputsOf(place.entry).size()) {
            setSyncInputs(place.entry, waits);
        }
        return;
    }
    if (syncInputsOf(place.entry).empty()) {
        for (gc_node_ref_t pred : preds) {
            if (pred != place.entry && alive(pred) &&
                (!keepsItsBlock || sameSyncBlock(*this, place.entry, pred))) {
                chainTo(place.entry, pred);
                break;
            }
        }
    }
}

namespace {

/// What the stations of one effect chain are computed after. A node is computed after a station
/// when what it reads -- its value, `with`, control and sync inputs, walked back through the nodes
/// on the way -- reaches that station. One walk answers for the whole chain: every node the
/// stations read is expanded once and the stations it reaches are kept as a bit set, so a pair of
/// stations asks the table instead of walking again. The walk has no step budget: one cut short
/// answers "not after it" and chains two stations the wrong way round, leaving the cycle of inputs
/// for the seal check to refuse far from the splice (docs/design/graph-model/storage.cn.md 4).
class EffectAfter {
  public:
    EffectAfter(const GraphDraft &draft, std::span<const gc_node_ref_t> stations)
        : draft_(draft), words_((stations.size() + 63) / 64), state_(draft.nodeSlotCount(), 0),
          stationIndex_(draft.nodeSlotCount(), -1), maskOf_(draft.nodeSlotCount(), kNoMask) {
        for (size_t i = 0; i < stations.size(); ++i) {
            stationIndex_[stations[i]] = static_cast<int32_t>(i);
        }
    }

    /// Whether `node` is computed after `wanted`.
    bool computedAfter(gc_node_ref_t node, gc_node_ref_t wanted) {
        if (node == wanted || wanted == kInvalidNodeRef) {
            return true;
        }
        grow();
        // A station of the chain is answered from the table; a node asked about besides them (a
        // chain predecessor, a place a GATE took) is walked when it comes up.
        const int32_t index  = wanted < stationIndex_.size() ? stationIndex_[wanted] : -1;
        const bool fromTable = index >= 0 && node < state_.size() && stationIndex_[node] >= 0;
        if (!fromTable) {
            return reaches(node, wanted);
        }
        if (state_[node] == 0) {
            walk(node);
        }
        const uint32_t mask = maskOf_[node];
        return mask != kNoMask &&
               ((masks_[mask][static_cast<size_t>(index) / 64] >> (index % 64)) & 1u) != 0;
    }

    /// The chain now runs into `user` after `pred`: what reaches `user` reaches `pred` too. The
    /// table the one walk filled stays true by adding to it what the pair already answered, so no
    /// pair is walked a second time.
    void chained(gc_node_ref_t user, gc_node_ref_t pred) {
        if (user >= state_.size() || stationIndex_[user] < 0 || stationIndex_[pred] < 0) {
            return;
        }
        if (state_[user] == 0) {
            walk(user);
        }
        const uint32_t userMask = maskOf_[user];
        const uint32_t predMask = maskOf_[pred];
        if (userMask == kNoMask || predMask == kNoMask) {
            return;
        }
        // What `pred` is computed after, and `pred` itself, join the answers of what reaches
        // `user`.
        const size_t userWord  = static_cast<size_t>(stationIndex_[user]) / 64;
        const uint64_t userBit = uint64_t{1} << (stationIndex_[user] % 64);
        const size_t predWord  = static_cast<size_t>(stationIndex_[pred]) / 64;
        const uint64_t predBit = uint64_t{1} << (stationIndex_[pred] % 64);
        for (gc_node_ref_t node = 0; node < state_.size(); ++node) {
            const uint32_t mask = maskOf_[node];
            if (mask == kNoMask || stationIndex_[node] < 0) {
                continue;
            }
            const bool reachesUser = (masks_[mask][userWord] & userBit) != 0 || (node == user);
            if (!reachesUser) {
                continue;
            }
            masks_[mask][predWord] |= predBit;
            for (size_t word = 0; word < words_; ++word) {
                masks_[mask][word] |= masks_[predMask][word];
            }
        }
    }

    /// The stations are unchanged, but an edge the walk did not see was written: start the table
    /// over when the next pair is asked.
    void reset() {
        masks_.clear();
        std::fill(state_.begin(), state_.end(), static_cast<uint8_t>(0));
        std::fill(maskOf_.begin(), maskOf_.end(), kNoMask);
    }

  private:
    static constexpr uint32_t kNoMask = std::numeric_limits<uint32_t>::max();
    struct Frame {
        gc_node_ref_t node;
        std::vector<gc_node_ref_t> deps;
        size_t next = 0;
    };

    void grow() {
        const size_t slots = draft_.nodeSlotCount();
        if (slots > state_.size()) {
            state_.resize(slots, 0);
            stationIndex_.resize(slots, -1);
            maskOf_.resize(slots, kNoMask);
        }
    }

    /// One walk of what the nodes reachable from `start` read, filled in from the far end: a node's
    /// mask is what its inputs' masks reach plus the stations among its inputs.
    void walk(gc_node_ref_t start) {
        std::vector<Frame> stack;
        const auto enter = [&](gc_node_ref_t id) {
            state_[id] = 1;
            stack.push_back(Frame{id, draft_.dependenciesOf(id), 0});
        };
        enter(start);
        while (!stack.empty()) {
            Frame &frame = stack.back();
            bool entered = false;
            while (frame.next < frame.deps.size()) {
                const gc_node_ref_t dep = frame.deps[frame.next++];
                // A node the draft no longer holds reaches no station; a node already on the
                // stack is a cycle of inputs, and the walk of what leaves it ends on its own.
                if (dep >= state_.size() || state_[dep] != 0 || draft_.header(dep) == nullptr) {
                    continue;
                }
                enter(dep);
                entered = true;
                break;
            }
            if (entered) {
                continue;
            }
            std::vector<uint64_t> mask(words_, 0);
            for (const gc_node_ref_t dep : frame.deps) {
                if (dep >= state_.size() || draft_.header(dep) == nullptr) {
                    continue;
                }
                if (const uint32_t inner = maskOf_[dep]; inner != kNoMask) {
                    for (size_t word = 0; word < words_; ++word) {
                        mask[word] |= masks_[inner][word];
                    }
                }
                if (const int32_t index = stationIndex_[dep]; index >= 0) {
                    mask[static_cast<size_t>(index) / 64] |= uint64_t{1} << (index % 64);
                }
            }
            maskOf_[frame.node] = static_cast<uint32_t>(masks_.size());
            masks_.push_back(std::move(mask));
            state_[frame.node] = 2;
            stack.pop_back();
        }
    }

    /// One walk from `node` to `wanted`, for a node or a target the table does not hold.
    bool reaches(gc_node_ref_t node, gc_node_ref_t wanted) const {
        std::vector<gc_node_ref_t> work = draft_.dependenciesOf(node);
        std::vector<uint8_t> seen(draft_.nodeSlotCount(), 0);
        while (!work.empty()) {
            const gc_node_ref_t n = work.back();
            work.pop_back();
            if (n == wanted) {
                return true;
            }
            if (n >= seen.size() || seen[n] || draft_.header(n) == nullptr) {
                continue;
            }
            seen[n] = 1;
            for (const gc_node_ref_t input : draft_.dependenciesOf(n)) {
                work.push_back(input);
            }
        }
        return false;
    }

    const GraphDraft &draft_;
    size_t words_;
    std::vector<uint8_t> state_;
    std::vector<int32_t> stationIndex_;
    std::vector<uint32_t> maskOf_;
    std::vector<std::vector<uint64_t>> masks_;
};

} // namespace

gc_node_ref_t GraphDraft::handEffectChainOver(
    gc_node_ref_t gone, std::span<const gc_node_ref_t> effects, PlaceHandover how) {
    requireOneWriting("handEffectChainOver");
    if (gone == kInvalidNodeRef || node(gone) == nullptr || effects.empty()) {
        return kInvalidNodeRef;
    }
    ++mutations_;
    // The effects in the order they run; an effect already gone or named twice is one station.
    std::vector<gc_node_ref_t> chain;
    for (gc_node_ref_t effect : effects) {
        if (effect == gone || effect == kInvalidNodeRef || !alive(effect) ||
            std::ranges::find(chain, effect) != chain.end()) {
            continue;
        }
        chain.push_back(effect);
    }
    if (chain.empty()) {
        return kInvalidNodeRef;
    }
    const std::vector<gc_node_ref_t> chainPreds = chainPredecessorsOf(gone);
    const auto chainTo                          = [&](gc_node_ref_t user, gc_node_ref_t pred) {
        // Only the place in the chain is rewritten; the waits on writes the user reads stay
        // beside it (docs/design/evaluation/resources.cn.md 7).
        setChainInputs(user, {});
        return appendChainStatement(user, pred);
    };
    EffectAfter after(*this, chain);
    for (size_t i = 1; i < chain.size(); ++i) {
        // A sync edge never leaves the block it joins: an effect of another block is no station
        // of this chain. Build order is not computation order -- an `each` node stands before the
        // `pick`s of the body it reads -- so an earlier station can be computed after a later
        // one. Chaining it the other way would close a cycle of inputs (docs/design/graph-model/
        // storage.cn.md 4); an effect the earlier station already runs after needs no link of its
        // own.
        if (!sameSyncBlock(*this, chain[i], chain[i - 1]) ||
            after.computedAfter(chain[i - 1], chain[i]) ||
            after.computedAfter(chain[i], chain[i - 1])) {
            continue;
        }
        const gc_node_ref_t exit = chainTo(chain[i], chain[i - 1]);
        if (exit == kInvalidNodeRef) {
            continue;
        }
        if (exit != chain[i - 1]) {
            // A GATE took the place: the chain's end is that node now, and the walk has an edge
            // it did not see.
            chain[i - 1] = exit;
            after.reset();
            continue;
        }
        after.chained(chain[i], chain[i - 1]);
    }
    handChainPlaceTo(gone, chain.back(), how);
    // The node is gone from the chain it stood in: the statement before it is free to be the place
    // of the chain's first effect, with no other follower in the way.
    setSyncInputs(gone, {});
    // What the node ran after is what the effects taking its place run after. An order
    // predecessor is what the node was written after when it has no chain link to name it (a node
    // that follows a statement has that statement for its predecessor; a node written after an
    // effect is ordered after it), and the place the handover gives is only the node's own. The
    // chain that closes over the node would leave the order edge behind (`eraseNode`), and with it
    // the write it ordered.
    for (gc_node_ref_t pred : orderedAfterOf(gone)) {
        if (pred == gone || pred == chain.back() || !alive(pred)) {
            continue;
        }
        (void)appendWait(chain.back(), pred);
    }
    // The chain `gone` stood in reaches the first effect: what the node was written after is what
    // the first effect is written after, and the place was handed to the last one above. An effect
    // that already holds a chain place of its own keeps it (it stands in a chain of its own, and
    // that place is not this one); a predecessor of another block cannot be the place of this one,
    // and one computed after the effect would close a cycle of inputs.
    if (alive(chain.front()) && chainPredecessorsOf(chain.front()).empty()) {
        for (gc_node_ref_t pred : chainPreds) {
            if (pred != chain.front() && alive(pred) && sameSyncBlock(*this, chain.front(), pred) &&
                !after.computedAfter(pred, chain.front())) {
                (void)chainTo(chain.front(), pred);
                break;
            }
        }
    }
    return alive(chain.back()) ? chain.back() : kInvalidNodeRef;
}

void GraphDraft::replaceOrderEdgesAt(gc_node_ref_t oldId, gc_node_ref_t newId) {
    requireOneWriting("replaceOrderEdgesAt");
    if (oldId == newId || !alive(oldId) || !alive(newId)) {
        return;
    }
    ++mutations_;
    const uint32_t region = nodeRegion(newId);
    // What ordered the replaced node orders its replacer (docs/design/evaluation/evaluation.cn.md
    // 7). An ordering never leaves the region that holds it, so a predecessor of another region is
    // not moved; the replacer heads the ordering of its own region instead.
    const std::vector<gc_node_ref_t> preds(
        orderInputsOf(oldId).begin(),
        orderInputsOf(oldId).end());
    for (gc_node_ref_t pred : preds) {
        if (pred == newId || !alive(pred) || nodeRegion(pred) != region) {
            continue;
        }
        if (std::ranges::find(orderInputsOf(newId), pred) != orderInputsOf(newId).end()) {
            continue;
        }
        appendOrderDependency(newId, pred);
    }
    // What the replaced node ordered is ordered by its replacer. A user of another region cannot
    // take the new predecessor either: its own region's ordering is not this one, and the edge is
    // dropped with the node rather than moved (the seal check reads the regions back).
    const std::vector<gc_node_ref_t> users(orderUsersOf(oldId).begin(), orderUsersOf(oldId).end());
    for (gc_node_ref_t user : users) {
        if (user == newId || !alive(user)) {
            continue;
        }
        std::vector<gc_node_ref_t> inputs(orderInputsOf(user).begin(), orderInputsOf(user).end());
        const auto at = std::ranges::find(inputs, oldId);
        if (at == inputs.end()) {
            continue;
        }
        if (nodeRegion(user) != region) {
            inputs.erase(at);
        } else {
            *at = newId;
        }
        setOrderInputs(user, inputs);
    }
}

void GraphDraft::spliceOrderEdgesOver(gc_node_ref_t id) {
    requireOneWriting("spliceOrderEdgesOver");
    if (!alive(id)) {
        return;
    }
    const std::vector<gc_node_ref_t> preds(orderInputsOf(id).begin(), orderInputsOf(id).end());
    const std::vector<gc_node_ref_t> users(orderUsersOf(id).begin(), orderUsersOf(id).end());
    if (preds.empty() || users.empty()) {
        return;
    }
    ++mutations_;
    // Removing a node keeps the ordering that passed through it: a node ordered after it is
    // ordered after what it was ordered after (A -> B -> C becomes A -> C;
    // docs/design/evaluation/resources.cn.md docs/design/evaluation/evaluation.cn.md 7). Both ends
    // already carried an order edge, so both are nodes an order may sit on; the copy is made
    // because appendOrderDependency rewrites the runs it reads from.
    for (gc_node_ref_t user : users) {
        if (!alive(user)) {
            continue;
        }
        for (gc_node_ref_t pred : preds) {
            if (pred == id || pred == user || !alive(pred) ||
                nodeRegion(pred) != nodeRegion(user)) {
                continue;
            }
            if (std::ranges::find(orderInputsOf(user), pred) != orderInputsOf(user).end()) {
                continue;
            }
            appendOrderDependency(user, pred);
        }
    }
}

void GraphDraft::takeStatementPlace(gc_node_ref_t oldId, gc_node_ref_t newId) {
    requireOneWriting("takeStatementPlace");
    if (oldId == newId) {
        return;
    }
    const DraftNodeHeader *oldHeader = header(oldId);
    const DraftNodeHeader *newHeader = header(newId);
    if (oldHeader == nullptr || newHeader == nullptr) {
        return;
    }
    // The node a rewrite writes stands where the node it replaced stood, so it reports from the
    // same place in the source: the position is the replaced node's, because a node the rewrite
    // made has none of its own to give. A node that already names one -- a copy a splice carried in
    // from the graph it came from -- keeps it, or a fault inside an inlined body would be reported
    // where the call that pulled the body in stands instead of where the body's own statement is.
    if (newHeader->origin == 0 && oldHeader->origin != 0) {
        setNodeOrigin(newId, oldHeader->origin);
    }
    const bool sameRegion        = nodeRegion(oldId) == nodeRegion(newId);
    const gc_node_ref_t oldEntry = oldId;
    const gc_node_ref_t oldExit  = oldId;
    // The place of the old node is its chain link; its waits on writes are its own reads and are
    // not handed to the node taking the place (resources.cn.md 7).
    const std::vector<gc_node_ref_t> preds = chainPredecessorsOf(oldEntry);
    // The users that take the old node's place: a statement that follows it in its block's chain,
    // and a GATE that waited for it. A read that waits on its write keeps its own place and its
    // wait is not a place being taken over (resources.cn.md 7).
    std::vector<gc_node_ref_t> users;
    for (gc_node_ref_t user : syncUsersOf(oldExit)) {
        const DraftNodeHeader *userHeader = header(user);
        if (userHeader == nullptr || !alive(user)) {
            continue;
        }
        if (userHeader->kind == GCNodeKind::Gate || isChainFollowerOf(oldExit, user) ||
            !readsWaitOnWrite(*this, oldExit, user)) {
            users.push_back(user);
        }
    }
    if (preds.empty() && users.empty()) {
        // No chain place to prepare: the node's place is taken by `newId` itself, and a read that
        // waited on the old node waits on it. A node that only followed it waits for nothing here.
        const gc_node_ref_t exit[1] = {newId};
        redirectWaitsOver(oldExit, exit);
        if (sameRegion) {
            replaceOrderEdgesAt(oldId, newId);
        }
        return;
    }
    if (!sameSyncBlock(*this, oldId, newId)) {
        // The place does not cross blocks: a wait that cannot be written here is left to the
        // erasure of the old node (`eraseNode` waits the waiters on what it waited on).
        if (sameRegion) {
            replaceOrderEdgesAt(oldId, newId);
        }
        return;
    }
    if (!syncInputsOf(newId).empty() || !syncUsersOf(newId).empty()) {
        // The replacer already holds a place of its own: it is that place the old node's waiters
        // wait on, not a new chain link.
        const gc_node_ref_t exit[1] = {newId};
        redirectWaitsOver(oldExit, exit);
        if (sameRegion) {
            replaceOrderEdgesAt(oldId, newId);
        }
        return;
    }
    ++mutations_;
    const ChainPlaceEnds place = prepareChainPlace(*this, newId, preds, users);
    if (sameRegion) {
        replaceOrderEdgesAt(oldId, place.entry);
    }
    std::vector<gc_node_ref_t> kept;
    for (gc_node_ref_t pred : preds) {
        // The block is read through `sameSyncBlock`, which looks through the `Inline` region a
        // splice gave the code it moved: a predecessor that came from an inlined body is a
        // statement of this block all the same.
        // Only a gate is taken from another region of the block, and only one nothing follows: it
        // is the tail place of a spliced body. Taking the end of any statement chain in an Inline
        // region fails mnist (a println loses its place in fold of train_step$spec5); the likely
        // reason is a statement that ends the caller's chain but is also reached by the call's own
        // old place, which the end-of-chain walk then steps over. Not confirmed.
        const bool sameRaw = nodeRegion(pred) == nodeRegion(place.entry);
        // A wait the splice wrote beside the caller's chain stands on a statement of the block
        // around an inlined body, while the call it waits for is inside the body's `Inline`
        // region. A replacement that keeps the call's own region -- the derivative's forward
        // rewrite gives the direct call the region of the call it replaces -- then has a
        // predecessor in a region the entry's region is annotated from: both are the same
        // block's statements, and the wait stays where the splice wrote it.
        const bool fromEnclosing = !sameRaw &&
                                   regionWithin(nodeRegion(place.entry), nodeRegion(pred)) &&
                                   sameSyncBlock(*this, pred, place.entry);
        bool free                = true;
        for (gc_node_ref_t follower : syncUsersOf(pred)) {
            const DraftNodeHeader *followerHeader = header(follower);
            // A reader whose sync edge is only its wait on the write is not a statement following
            // the predecessor: it holds no place there (resources.cn.md 7).
            if (followerHeader != nullptr && followerHeader->kind != GCNodeKind::Gate &&
                follower != oldId && follower != place.entry && isChainFollowerOf(pred, follower)) {
                free = false;
            }
        }
        if (alive(pred) && (sameRaw || fromEnclosing ||
                            (free && header(pred)->kind == GCNodeKind::Gate &&
                             sameSyncBlock(*this, pred, place.entry)))) {
            kept.push_back(pred);
        }
    }
    setSyncInputs(place.entry, kept);
    for (gc_node_ref_t user : users) {
        if (user == place.entry || user == place.exit || !alive(user) ||
            !sameSyncBlock(*this, user, place.exit)) {
            continue;
        }
        // A GATE waits on any number of nodes (docs/design/graph-model/model.cn.md 5.3), so a gate
        // that waited on the node whose place is taken keeps the other statements it waited for and
        // takes the place in that node's stead. Writing the place alone took every other wait with
        // it, and a statement whose only place was that wait stood on nothing: an effect written
        // after an inlined call lost the region's gate that way, and the commit refused the graph
        // ("with neither a read of its value nor a place in its chain", execute/pass.cpp). The
        // reading is the one `handChainPlaceTo` and `closeChainOver` take for a gate.
        if (const DraftNodeHeader *userHeader = header(user);
            userHeader != nullptr && userHeader->kind == GCNodeKind::Gate) {
            std::vector<gc_node_ref_t> waits;
            for (gc_node_ref_t wait : syncInputsOf(user)) {
                if (wait != oldExit && wait != place.exit && wait != user) {
                    waits.push_back(wait);
                }
            }
            waits.push_back(place.exit);
            setSyncInputs(user, waits);
            continue;
        }
        const gc_node_ref_t only[1] = {place.exit};
        // The user's waits on writes stay beside the place: taking the old node's place says
        // nothing about what the user reads (resources.cn.md 7).
        setChainInputs(user, only);
    }
    // A read that waited on the old node -- and any other node whose sync edge to it was a wait --
    // waits on the node that took its place instead; its own place and its other waits stay.
    const gc_node_ref_t exit[1] = {place.exit};
    redirectWaitsOver(oldExit, exit);
}

void GraphDraft::redirectWaitsOver(gc_node_ref_t gone, std::span<const gc_node_ref_t> exits) {
    requireOneWriting("redirectWaitsOver");
    if (gone == kInvalidNodeRef || !alive(gone)) {
        return;
    }
    // The nodes that took the gone node's place: the statements that write where it wrote. An
    // inlined body may end in several of them -- writes to different resources need no order among
    // themselves -- and each is waited on: the last of them alone is not where every write the gone
    // node stood for went. When no node takes its place, what it waited on is what its waiters wait
    // on.
    std::vector<gc_node_ref_t> targets;
    for (const gc_node_ref_t exit : exits) {
        if (exit != gone && exit != kInvalidNodeRef && alive(exit) &&
            std::ranges::find(targets, exit) == targets.end()) {
            targets.push_back(exit);
        }
    }
    if (targets.empty()) {
        for (const gc_node_ref_t pred : syncInputsOf(gone)) {
            if (pred != gone && pred != kInvalidNodeRef && alive(pred) &&
                std::ranges::find(targets, pred) == targets.end()) {
                targets.push_back(pred);
            }
        }
    }
    if (targets.empty()) {
        return;
    }
    // A waiter is a GATE -- which waits for any number of nodes -- or a node whose sync edge from
    // the gone node is a wait (`syncWaitOf`): a read's wait on its write, or a body's wait on the
    // statement before its call. A node the gone node was merely followed by in a chain has a sync
    // edge that is no wait; its place is the caller's to hand over, and it is left alone here.
    const std::vector<gc_node_ref_t> users(syncUsersOf(gone).begin(), syncUsersOf(gone).end());
    for (const gc_node_ref_t user : users) {
        if (user == gone || !alive(user)) {
            continue;
        }
        const DraftNodeHeader *userHeader = header(user);
        if (userHeader == nullptr) {
            continue;
        }
        // A statement the gone node was merely followed by in its chain holds that edge as its
        // place, not as a wait (`syncWaitOf` finds no wait between the two): the caller hands the
        // place over (`handChainPlaceTo`, `takeStatementPlace`), also where it moves the readers'
        // waits before doing so (an inline splice moves the waits the call's write is read with
        // before it hands the call's place over). Touching it here took its place away from the
        // handover. A node that follows the gone node and reads what it wrote has both a place and
        // a wait on that one edge, and the wait is still carried below; a GATE holds no place.
        if (userHeader->kind != GCNodeKind::Gate && isChainFollowerOf(gone, user) &&
            syncWaitOf(*this, gone, user) == SyncWaitKind::None) {
            continue;
        }
        const std::vector<gc_node_ref_t> inputs(
            syncInputsOf(user).begin(),
            syncInputsOf(user).end());
        if (std::ranges::find(inputs, gone) == inputs.end()) {
            continue;
        }
        std::vector<gc_node_ref_t> waits;
        for (const gc_node_ref_t pred : inputs) {
            if (pred != gone) {
                waits.push_back(pred);
            }
        }
        // The exits a waiter waits on are all the exits that are waits for it -- writes it reads,
        // or a body's wait. An exit that is no wait for it can only be the place it stands after,
        // and it is added only while the node has no place left.
        std::vector<gc_node_ref_t> later;
        for (const gc_node_ref_t target : targets) {
            if (target == user || target == gone || !alive(target) ||
                std::ranges::find(waits, target) != waits.end() ||
                !sameSyncBlock(*this, target, user)) {
                continue;
            }
            if (userHeader->kind == GCNodeKind::Gate ||
                syncWaitOf(*this, target, user) != SyncWaitKind::None) {
                waits.push_back(target);
            } else {
                later.push_back(target);
            }
        }
        if (userHeader->kind != GCNodeKind::Gate) {
            bool hasPlace = false;
            for (const gc_node_ref_t pred : waits) {
                hasPlace = hasPlace || syncWaitOf(*this, pred, user) == SyncWaitKind::None;
            }
            if (!hasPlace && !later.empty()) {
                waits.push_back(later.front());
            }
        }
        setSyncInputs(user, waits);
    }
}

void GraphDraft::eraseNode(gc_node_ref_t id) {
    requireOneWriting("eraseNode");
    // What an erasure takes out is the body, its place in the tables and the lists of every node
    // that read it: all of it is recorded before the first thing goes, so a rollback can put the
    // node back at its own id.
    noteOriginalNode(id);
    noteOriginalScalars();
    noteOriginalRegions();
    noteOriginalPorts();
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "erase draft node {}, which this graph does not have (it holds {} nodes)",
            id,
            nodesById_.size()));
    // What the node was decides what the written-slot index owes after it is gone (below).
    const GCNodeKind erasedKind = draftNode->header.kind;
    // The low-level entry of the edit record (src/kernel/runtime/draft_edit.cpp): the node goes and
    // the region it stood in changed, recorded before the body does -- an erased node has no region
    // to read afterwards, and a `PICK` or `LOOP` takes the regions under it with it.
    noteEditedNode(id, false);
    // The rewrite record's other end: this value goes and nothing carries it, which is the "no
    // longer computed" answer a reader gives instead of "not computed yet" (provenance design 3).
    recordValueMove(id, kInvalidNodeRef);
    if (ownsControlRegions(draftNode->header.kind)) {
        dissolveRegionsOf(id);
    }

    const auto copy = [](std::span<const gc_node_ref_t> refs) {
        return std::vector<gc_node_ref_t>(refs.begin(), refs.end());
    };
    const std::vector<gc_node_ref_t> normInputs  = copy(DraftNodeView::normInputs(draftNode));
    const std::vector<gc_node_ref_t> withInputs  = copy(DraftNodeView::withInputs(draftNode));
    const std::vector<gc_node_ref_t> orderInputs = copy(DraftNodeView::orderInputs(draftNode));
    const std::vector<gc_node_ref_t> syncInputs  = copy(DraftNodeView::syncInputs(draftNode));
    const std::vector<gc_node_ref_t> normUsers   = copy(usersOf(id, DraftEdgeSlot::NormalPorts));
    const std::vector<gc_node_ref_t> withUsers   = copy(usersOf(id, DraftEdgeSlot::ContextPorts));
    const std::vector<gc_node_ref_t> orderUsers  = copy(usersOf(id, DraftEdgeSlot::Order));
    const std::vector<gc_node_ref_t> syncUsers   = copy(usersOf(id, DraftEdgeSlot::Sync));
    // The waits this node carried on writes it read go with the node: the statement that takes its
    // place in the chain waits on them the way this one did. Read before the chain closes over the
    // node, while the edge kinds still read as they were written (resources.cn.md 7).
    std::vector<gc_node_ref_t> carriedWaits;
    for (const gc_node_ref_t pred : syncInputs) {
        if (syncWaitOf(*this, pred, id) == SyncWaitKind::ReadOnWrite) {
            carriedWaits.push_back(pred);
        }
    }
    std::vector<gc_node_ref_t> placeTakers;
    for (const gc_node_ref_t user : syncUsers) {
        const DraftNodeHeader *userHeader = header(user);
        if (userHeader != nullptr && alive(user) &&
            (userHeader->kind == GCNodeKind::Gate || isChainFollowerOf(id, user))) {
            placeTakers.push_back(user);
        }
    }
    // The block's chain closes over a statement the graph loses: its successors follow what it
    // followed, and the control edge naming the same pair is written beside the sync edge.
    closeChainOver(id);
    // The waits of the erased node are handed to the statement that took its place, judged and
    // placed by the one `carryWaitEdge` reading (a wait that crosses a chosen region's owner is
    // written on the owner, or counted as dropped rather than lost).
    for (const gc_node_ref_t user : placeTakers) {
        for (const gc_node_ref_t pred : carriedWaits) {
            (void)carryWaitEdge(pred, user);
        }
    }
    // A read that waited on the erased node's write, and every other node whose wait on it is still
    // there, waits on what the erased node waited on: nothing took its place in the graph as the
    // writer it was. A node that took its place was handed the readers' waits by the call that
    // handed the place over (`handChainPlaceTo`, `takeStatementPlace`) before the erasure.
    redirectWaitsOver(id, {});
    // The orderings that passed through the node survive it the same way
    // (docs/design/evaluation/resources.cn.md docs/design/evaluation/evaluation.cn.md 7), and both
    // splices run before the node's own runs go.
    spliceOrderEdgesOver(id);

    for (gc_node_ref_t input : normInputs) {
        removeUserRef(input, id, DraftEdgeSlot::NormalPorts);
    }
    for (gc_node_ref_t input : withInputs) {
        removeUserRef(input, id, DraftEdgeSlot::ContextPorts);
    }
    for (gc_node_ref_t input : orderInputs) {
        removeUserRef(input, id, DraftEdgeSlot::Order);
    }
    for (gc_node_ref_t input : syncInputs) {
        removeUserRef(input, id, DraftEdgeSlot::Sync);
    }
    // Whoever reads the node stops reading it, as often as it did. The lists of users are
    // kept in step with the inputs, so nothing else needs looking at.
    const auto unlinkAll = [&](DraftEdgeKind kind,
                               const std::vector<gc_node_ref_t> &users,
                               PortRole role = PortRole::Normal) {
        for (gc_node_ref_t userId : users) {
            if (userId != id && alive(userId)) {
                while (unlinkInput(kind, userId, id, role)) {
                }
            }
        }
    };
    unlinkAll(DraftEdgeKind::Data, normUsers);
    unlinkAll(DraftEdgeKind::Data, withUsers, PortRole::Context);
    unlinkAll(DraftEdgeKind::Order, orderUsers);
    unlinkAll(DraftEdgeKind::Sync, syncUsers);
    if (id < users_.size()) {
        users_[id].reset();
    }

    touchRefs();
    nodesById_[id] = nullptr;
    liveNodeCount_--;
    std::erase(normPorts_, id);
    std::erase(withPorts_, id);
    std::erase(closureNodes_, id);
    // The graph's own scalars go through the setters that record them. The journal already has
    // this segment's record (`noteOriginalScalars` above), so these calls record nothing further;
    // they are here because a node is dropped by exactly the writes a segment makes, and a write
    // that went round the hook would be one the self-check has to catch (`dissolveUnorderedGates`
    // wrote them before the erase, which is the defect that put the hooks on this path).
    if (entry_ == id)
        setEntryNode(kInvalidNodeRef);
    if (exit_ == id)
        setExitNode(kInvalidNodeRef);
    if (output_ == id)
        setOutputNode(kInvalidNodeRef);
    if (returnNode_ == id) {
        setReturnNode(kInvalidNodeRef, GCReturnKind::None);
    }
    // The index forgets what the node wrote and what was written through it; the values a write
    // lands in are not known from the chains of a graph a gate left, so a gate that went is
    // answered by walking again (draft_writes.h, WrittenSlotsIndex).
    if (writtenSlots_) {
        writtenSlots_->noteErased(id);
        if (erasedKind == GCNodeKind::Gate) {
            writtenSlots_->noteGateChanged();
        }
    }
}

bool GraphDraft::eraseUnreadNodes(std::span<const gc_node_ref_t> nodes) {
    requireOneWriting("eraseUnreadNodes");
    if (nodes.empty()) {
        return true;
    }
    const auto inSet = [nodes](gc_node_ref_t id) {
        return std::ranges::find(nodes, id) != nodes.end();
    };
    // The permission first, and over the whole set: a refused set leaves the graph as it was found,
    // and an erasure cannot be taken back. A normal or a `with` port of a node outside the set is a
    // reader (a chain, a control edge and an ordering are not:
    // docs/design/evaluation/evaluation.cn.md 2, 5.3), and a node the graph names is not a unit's
    // part whatever reads it (namesNode).
    for (const gc_node_ref_t id : nodes) {
        if (id == kInvalidNodeRef || header(id) == nullptr || !alive(id) || namesNode(id) ||
            std::ranges::count(nodes, id) > 1) {
            return false;
        }
        for (const auto users : {normUsersOf(id), withUsersOf(id)}) {
            for (const gc_node_ref_t user : users) {
                if (!inSet(user)) {
                    return false;
                }
            }
        }
    }
    // The set's own readers go before what they read: the two orders are one, found by asking again
    // after each erasure. Nothing outside the set reads these nodes, so every node ends up with no
    // reader and the loop reaches the empty set. A value cycle would be a graph the seal refuses,
    // and a caller that hands one over gets the guard rather than a half-erased unit.
    std::vector<gc_node_ref_t> pending(nodes.begin(), nodes.end());
    while (!pending.empty()) {
        bool erased = false;
        for (auto item = pending.begin(); item != pending.end();) {
            if (!normUsersOf(*item).empty() || !withUsersOf(*item).empty()) {
                ++item;
                continue;
            }
            eraseNode(*item);
            item   = pending.erase(item);
            erased = true;
        }
        GUARD(
            erased,
            std::format(
                "eraseUnreadNodes: {} node(s) of the set read one another in a cycle and none of "
                "them has no reader, so the unit cannot be taken apart; a value cycle is a graph "
                "the seal refuses",
                pending.size()));
    }
    return true;
}

void GraphDraft::eraseUnusedInputs(
    std::span<const gc_node_ref_t> first, gc_node_ref_t replacement,
    const std::function<bool(gc_node_ref_t, bool)> &mayErase, bool forceFirst,
    const std::function<void(gc_node_ref_t)> &beforeErase) {
    requireOneWriting("eraseUnusedInputs");
    if (first.empty()) {
        return;
    }
    // A node leaves only while it has no reader left; taking one out can leave its inputs unread in
    // turn. Work is popped from the back, so the caller's first nodes are asked in their order and
    // then an erased node's inputs from the last to the first.
    const gc_node_ref_t forcedNode = first.front();
    std::vector<gc_node_ref_t> work(first.rbegin(), first.rend());
    while (!work.empty()) {
        const gc_node_ref_t node = work.back();
        work.pop_back();
        const bool forced = forceFirst && node == forcedNode;
        // The questions the graph owns are asked here, once for every caller. A node the graph
        // names, one whose value is written in place (unless the caller forces the first node), a
        // node a normal, `with` or chain port still reads, and the replacement stay; the caller's
        // deletion guard answers the rest.
        if (node == kInvalidNodeRef || node == replacement || !alive(node) || namesNode(node) ||
            (!forced && isWrittenInPlace(*this, node)) || !normUsersOf(node).empty() ||
            !withUsersOf(node).empty() || !syncUsersOf(node).empty() ||
            (mayErase && !mayErase(node, forced))) {
            continue;
        }
        std::vector<gc_node_ref_t> inputs;
        for (const auto part : {normInputsOf(node), withInputsOf(node)}) {
            inputs.insert(inputs.end(), part.begin(), part.end());
        }
        for (gc_node_ref_t wait : waitInputsOf(node)) {
            inputs.push_back(wait);
        }
        if (beforeErase) {
            beforeErase(node);
        }
        eraseNode(node);
        work.insert(work.end(), inputs.begin(), inputs.end());
    }
}

namespace {

/// Whether a whole-list edge edit writes down the list the node already has: such a call is no
/// change to the graph, so it is not one the commit checks have to answer for.
bool edgesUnchanged(std::span<const gc_node_ref_t> current, std::span<const gc_node_ref_t> wanted) {
    return current.size() == wanted.size() &&
           std::equal(current.begin(), current.end(), wanted.begin());
}

} // namespace

void GraphDraft::setNormInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs) {
    requireOneWriting("setNormInputs");
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set norm inputs for draft node {}, which this graph does not have (it holds {} nodes)",
            id,
            nodesById_.size()));
    if (!edgesUnchanged(DraftNodeView::normInputs(draftNode), inputs)) {
        noteLowLevelEdit(id);
    }
    for (gc_node_ref_t oldInput : DraftNodeView::normInputs(draftNode)) {
        removeUserRef(oldInput, id, DraftEdgeSlot::NormalPorts);
    }

    DraftNodeInit init = makeInitFromNode(draftNode);
    init.normInputs    = inputs;
    replaceNodeStorage(id, rebuildNode(id, init));

    for (gc_node_ref_t input : inputs) {
        appendUserRef(input, id, DraftEdgeSlot::NormalPorts);
    }
}

void GraphDraft::setWithInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs) {
    requireOneWriting("setWithInputs");
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set with inputs for draft node {}, which this graph does not have (it holds {} nodes)",
            id,
            nodesById_.size()));
    if (!edgesUnchanged(DraftNodeView::withInputs(draftNode), inputs)) {
        noteLowLevelEdit(id);
    }
    for (gc_node_ref_t oldInput : DraftNodeView::withInputs(draftNode)) {
        removeUserRef(oldInput, id, DraftEdgeSlot::ContextPorts);
    }

    DraftNodeInit init = makeInitFromNode(draftNode);
    init.withInputs    = inputs;
    replaceNodeStorage(id, rebuildNode(id, init));

    for (gc_node_ref_t input : inputs) {
        appendUserRef(input, id, DraftEdgeSlot::ContextPorts);
    }
}

void GraphDraft::setOrderInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs) {
    requireOneWriting("setOrderInputs");
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set order inputs for draft node {}, which this graph does not have (it holds {} "
            "nodes)",
            id,
            nodesById_.size()));
    for (gc_node_ref_t input : inputs) {
        if (input == id) {
            throw std::logic_error("An order edge cannot order a node after itself.");
        }
    }
    if (!edgesUnchanged(DraftNodeView::orderInputs(draftNode), inputs)) {
        noteLowLevelEdit(id);
    }
    for (gc_node_ref_t oldInput : DraftNodeView::orderInputs(draftNode)) {
        removeUserRef(oldInput, id, DraftEdgeSlot::Order);
    }

    DraftNodeInit init = makeInitFromNode(draftNode);
    init.orderInputs   = inputs;
    replaceNodeStorage(id, rebuildNode(id, init));

    for (gc_node_ref_t input : inputs) {
        appendUserRef(input, id, DraftEdgeSlot::Order);
    }
}

void GraphDraft::setSyncInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs) {
    requireOneWriting("setSyncInputs");
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set sync inputs for draft node {}, which this graph does not have (it holds {} nodes)",
            id,
            nodesById_.size()));
    for (gc_node_ref_t input : inputs) {
        if (input == id) {
            throw std::logic_error("A sync edge cannot chain a node to itself.");
        }
    }
    // The chain is a chain: one statement is written directly before another, so a statement has
    // one sync predecessor that is its place in the chain. The other sync predecessors a statement
    // may have are its waits on the writes it reads (resources.cn.md 7), and a read may wait on
    // several writes; a GATE may wait for several nodes. Which of the inputs is the chain link and
    // which is a read's wait is the one answer `readsWaitOnWrite` gives, read by the chain facts,
    // the edge writers and the commit's checks. The count is not refused here: a draft is written
    // node by node, and its operator, callee or value may not be set when its sync inputs are, so
    // a reading taken mid-draft can call a wait a chain link. The finished graph is judged by the
    // commit's check (graph_edges.cpp), where the readings are complete.
    if (!edgesUnchanged(DraftNodeView::syncInputs(draftNode), inputs)) {
        noteLowLevelEdit(id);
    }
    for (gc_node_ref_t oldInput : DraftNodeView::syncInputs(draftNode)) {
        removeUserRef(oldInput, id, DraftEdgeSlot::Sync);
    }

    DraftNodeInit init = makeInitFromNode(draftNode);
    init.syncInputs    = inputs;
    replaceNodeStorage(id, rebuildNode(id, init));

    for (gc_node_ref_t input : inputs) {
        appendUserRef(input, id, DraftEdgeSlot::Sync);
    }
}

bool GraphDraft::setSyncPredecessor(gc_node_ref_t id, gc_node_ref_t predecessor) {
    if (predecessor == id || node(id) == nullptr || node(predecessor) == nullptr) {
        return false;
    }
    // The waits of an id on writes are not a place: the id can take the place after `predecessor`
    // and keep them. The predecessor must end its chain, and a read waiting on its write is not a
    // follower that ends it (resources.cn.md 7).
    const std::vector<gc_node_ref_t> waits = writeWaitsOf(id);
    const bool onlyWaits                   = syncInputsOf(id).size() == waits.size();
    bool hasFollower                       = false;
    for (const gc_node_ref_t user : syncUsersOf(predecessor)) {
        if (user != id &&
            (!readsWaitOnWrite(*this, predecessor, user) || isChainFollowerOf(predecessor, user))) {
            hasFollower = true;
            break;
        }
    }
    if (!onlyWaits || hasFollower) {
        // Both are the statement's own place in the chain: a node already in one chain cannot be
        // put into another, and a chain never forks.
        return false;
    }
    const gc_node_ref_t only[1] = {predecessor};
    setChainInputs(id, only);
    return true;
}

bool GraphDraft::appendWait(gc_node_ref_t user, gc_node_ref_t pred) {
    if (user == pred || !alive(user) || !alive(pred)) {
        return false;
    }
    // A wait on a value that runs nothing -- a constant or a parameter -- says nothing, as a wait
    // of a node nothing orders does not: there is no statement there to follow. (A pure
    // computation is not skipped here: a gate that stands for the value of one still waits for it.)
    if (header(pred)->kind == GCNodeKind::Data || header(pred)->kind == GCNodeKind::Port) {
        return false;
    }
    if (std::ranges::find(syncInputsOf(user), pred) != syncInputsOf(user).end()) {
        return false;
    }
    // What waits on a PICK is in one of its arms, and an arm is a region of the branch: the
    // membership is the place, so there is no edge to write.
    // A GATE of the PICK's own region is the exception: it waits for the statements of its block,
    // and the branch is one of them (a statement of a sync block, whose arms ran inside it) --
    // when it carries ordering. A branch whose arms hold no effect and no node that may fault
    // gives the gate nothing to wait for, as for any node nothing orders.
    if (header(pred)->kind == GCNodeKind::Pick &&
        !(header(user)->kind == GCNodeKind::Gate &&
          controlRegionOf(*this, pred) == controlRegionOf(*this, user) &&
          !camel::facts::nodeIsFreelyArrangeable(*this, pred))) {
        return false;
    }
    // A GATE waits through sync edges, from any statement of its own region and in any number: it
    // is where a block or a region hands its value on, and the sync edge is what keeps the
    // statement it waits for used.
    if (header(user)->kind == GCNodeKind::Gate &&
        controlRegionOf(*this, pred) == controlRegionOf(*this, user)) {
        // The value a gate forwards is already read, so it ran before the gate: a wait on it says
        // nothing the data edge does not.
        // (A gate keeps at least one wait of its own: it is what makes it a gate.)
        if (!syncInputsOf(user).empty() &&
            std::ranges::find(normInputsOf(user), pred) != normInputsOf(user).end()) {
            return false;
        }
        appendInput(DraftEdgeKind::Sync, user, pred);
        return true;
    }
    // A GATE waits through sync edges only, and a sync edge stays inside one region: a wait from
    // another region has no edge to be written as (an order edge on a gate is not a wait).
    if (header(user)->kind == GCNodeKind::Gate) {
        return false;
    }
    // A statement of a block that has no place in the chain yet and waits for the statement that
    // ends one takes the place: the wait is the chain link, which also keeps `pred` used.
    if (isChainStatement(*this, user) && syncInputsOf(user).empty() && syncUsersOf(pred).empty() &&
        isChainStatement(*this, pred) && sameSyncBlock(*this, user, pred) &&
        appendChainStatement(user, pred) != kInvalidNodeRef) {
        return true;
    }
    // A node nothing orders -- a pure computation -- waits for nothing: an order edge says nothing
    // between nodes that are not both effects or may-fault nodes, and a gate laid on its value
    // would only be a wait in the path of every rewrite that reads it. It is asked before the
    // wait: a pure value reaches no resource a write reaches (`nodeIsFreelyArrangeable`'s terms),
    // so what reads as a wait on it is a reading the program cannot mean.
    if (camel::facts::nodeIsFreelyArrangeable(*this, user)) {
        return false;
    }
    // A read waits on every write it reads by its own sync edge (resources.cn.md 7), beside its
    // place in the chain: the wait is not a statement the read follows, so a node that already
    // follows one statement takes this wait directly and no GATE is written on its value for it.
    // The edge is a sync edge of one block: a wait that crosses blocks has no edge to be written
    // as. Whether an edge is a wait, and which wait, is the one answer `syncWaitOf` gives; the
    // wait this edge is written for is the read's own (`ReadOnWrite`). An effect of an inlined
    // body waiting on the statement before the call is the splice's edge, beside the chain, and
    // an ordering a rewrite asks for between two effects is the chain's or a GATE's, not that
    // wait. At the freeze, where the program's tables are not attached yet, the operator table is
    // the reading, and a node whose operator payload is not written yet reads as one that may
    // touch anything -- a wait on such a node is written by this edge when the user is not a pure
    // value, as the gate path below would write it.
    if (syncWaitOf(*this, pred, user) == SyncWaitKind::ReadOnWrite &&
        sameSyncBlock(*this, user, pred)) {
        appendInput(DraftEdgeKind::Sync, user, pred);
        return true;
    }
    // A statement of a chain waits for one statement of its block only
    // (docs/design/evaluation/resources.cn.md docs/design/graph-model/model.cn.md 5.2), so a node
    // that waits for another one and cannot take the place joins the wait through a GATE on the
    // value it reads (5.3): the GATE reads the value as it was, waits for `pred` with a sync edge,
    // and the node reads the GATE. `pred` stays used for as long as the node is, and no other
    // reader of the value is pushed behind it.
    // A repetition's round is not the block around it. An EACH that waits for a value of one of its
    // own rounds reads it as its body or condition -- the node is what runs the rounds, and the
    // read rule exempts exactly that (`validateRuntimeBranchArms`) -- so the wait belongs on the
    // EACH itself and no GATE beside it is needed: such a GATE would stand in the block and read a
    // value of the round, which no node outside a round reads. What the round's value keeps being
    // used by is the region's own result, not this wait.
    if (header(user)->kind == GCNodeKind::Each) {
        const uint32_t predRegion = nodeRegion(pred);
        if (predRegion != nodeRegion(user)) {
            const GCRegion &part = region(predRegion);
            if ((part.kind == GCRegionKind::EachBody || part.kind == GCRegionKind::EachCond ||
                 part.kind == GCRegionKind::EachKey) &&
                part.owner == user) {
                return false;
            }
        }
    }
    if (isChainStatement(*this, pred) &&
        controlRegionOf(*this, pred) == controlRegionOf(*this, user)) {
        const std::vector<gc_node_ref_t> norm(normInputsOf(user).begin(), normInputsOf(user).end());
        const std::vector<gc_node_ref_t> with(withInputsOf(user).begin(), withInputsOf(user).end());
        const bool inNorm = !norm.empty();
        const gc_node_ref_t input =
            inNorm ? norm.front() : (with.empty() ? kInvalidNodeRef : with.front());
        const DraftNodeHeader *inputHeader = input == kInvalidNodeRef ? nullptr : header(input);
        if (inputHeader != nullptr && input != pred) {
            // The GATE a previous wait put there, read by this node alone, takes the wait too --
            // but not when `pred` already reads that gate: a gate cannot wait on a node that waits
            // on it, so the wait goes through a gate of its own on the one already there.
            const auto readsGate = [&](gc_node_ref_t from, gc_node_ref_t target) {
                return waitsOn(from, target);
            };
            if (inputHeader->kind == GCNodeKind::Gate &&
                normUsersOf(input).size() + withUsersOf(input).size() == 1 &&
                controlRegionOf(*this, input) == controlRegionOf(*this, user) &&
                !readsGate(pred, input)) {
                if (std::ranges::find(syncInputsOf(input), pred) != syncInputsOf(input).end()) {
                    return false;
                }
                appendInput(DraftEdgeKind::Sync, input, pred);
                return true;
            }
            const gc_node_ref_t gate = addGateNode(inputHeader->dataType, inputHeader->dataIndex);
            setNodeRegion(gate, nodeRegion(user));
            setNormInputs(gate, std::span<const gc_node_ref_t>(&input, 1));
            appendInput(DraftEdgeKind::Sync, gate, pred);
            if (inNorm) {
                std::vector<gc_node_ref_t> inputs(norm.begin(), norm.end());
                inputs.front() = gate;
                setNormInputs(user, inputs);
            } else {
                std::vector<gc_node_ref_t> inputs(with.begin(), with.end());
                inputs.front() = gate;
                setWithInputs(user, inputs);
            }
            return true;
        }
    }
    return appendOrderDependency(user, pred);
}

bool GraphDraft::appendOrderDependency(gc_node_ref_t id, gc_node_ref_t predecessor) {
    if (predecessor == id || node(id) == nullptr || node(predecessor) == nullptr) {
        return false;
    }
    if (std::ranges::find(orderInputsOf(id), predecessor) != orderInputsOf(id).end()) {
        return false;
    }
    std::vector<gc_node_ref_t> inputs(orderInputsOf(id).begin(), orderInputsOf(id).end());
    inputs.push_back(predecessor);
    setOrderInputs(id, inputs);
    return true;
}

void GraphDraft::setPorts(
    gc_node_ref_t id, std::span<const gc_node_ref_t> ports,
    std::span<const gc_node_ref_t> withPorts) {
    requireOneWriting("setPorts");
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr,
        std::format(
            "set ports for draft node {}, which this graph does not have (it holds {} nodes)",
            id,
            nodesById_.size()));
    if (!edgesUnchanged(DraftNodeView::normInputs(draftNode), ports) ||
        !edgesUnchanged(DraftNodeView::withInputs(draftNode), withPorts)) {
        noteLowLevelEdit(id);
    }
    for (gc_node_ref_t oldInput : DraftNodeView::normInputs(draftNode)) {
        removeUserRef(oldInput, id, DraftEdgeSlot::NormalPorts);
    }
    for (gc_node_ref_t oldInput : DraftNodeView::withInputs(draftNode)) {
        removeUserRef(oldInput, id, DraftEdgeSlot::ContextPorts);
    }

    DraftNodeInit init = makeInitFromNode(draftNode);
    init.normInputs    = ports;
    init.withInputs    = withPorts;
    replaceNodeStorage(id, rebuildNode(id, init));

    for (gc_node_ref_t input : ports) {
        appendUserRef(input, id, DraftEdgeSlot::NormalPorts);
    }
    for (gc_node_ref_t input : withPorts) {
        appendUserRef(input, id, DraftEdgeSlot::ContextPorts);
    }
}

void GraphDraft::replaceUsesInList(
    gc_node_ref_t ownerId, std::span<const gc_node_ref_t> users, gc_node_ref_t oldId,
    gc_node_ref_t newId, DraftEdgeSlot slot) {
    ++mutations_;
    for (gc_node_ref_t userId : users) {
        DraftNode *userNode = node(userId);
        if (userNode == nullptr) {
            continue;
        }
        DraftNodeInit init = makeInitFromNode(userNode);
        std::vector<gc_node_ref_t> replaced(
            initSlot(init, slot).begin(),
            initSlot(init, slot).end());
        bool readsOwner = false;
        for (gc_node_ref_t &item : replaced) {
            if (item == oldId) {
                item       = newId;
                readsOwner = true;
            }
        }
        // A control region's owner is a reader of its result without a port for it
        // (`controlRegionResultAddsNormalReader`); `replaceValueStructuralRefs` moves the region's
        // result, and there is no input edge here to rewrite.
        if (!readsOwner) {
            continue;
        }
        initSlot(init, slot) = replaced;
        replaceNodeStorage(userId, rebuildNode(userId, init));
        removeUserRef(ownerId, userId, slot);
        appendUserRef(newId, userId, slot);
    }
}

void GraphDraft::replaceValueStructuralRefs(gc_node_ref_t oldId, gc_node_ref_t newId) {
    noteOriginalScalars();
    // A region's `result` is one of the tables this writes.
    noteOriginalRegions();
    ++mutations_;
    auto replaceOne = [&](gc_node_ref_t &ref) {
        if (ref == oldId) {
            ref = newId;
        }
    };

    replaceOne(output_);
    replaceOne(returnNode_);
    // A region's `result` names a value as well, and it is read as one by everything that keeps a
    // node alive (`draft_writes`, `isNamed`): the region ends in whatever ends there now. Left
    // naming the node it replaced, the record says the region ends where it no longer does, and
    // that is not bookkeeping: the node that owns the region may read the region's exit and no
    // other port of it (`graph.h`, `regionIsVisibleFrom`). `pruneBranch` is where this was met --
    // folding a loop body written `do if true then s else 0` to `do s` hands the body's place to
    // the state port, the LOOP still reads its body's exit, and the exit the record named was the
    // merge that went: commit refused the loop's one legitimate read as a read of a port of another
    // region (17_graph_rewrite_api_contracts 4.1, docs/design/evaluation/evaluation.cn.md 4).
    for (uint32_t id = 1; id < regions_.size(); ++id) {
        replaceOne(regions_[id].result);
    }
}

void GraphDraft::replaceCompletionRefs(gc_node_ref_t oldId, gc_node_ref_t newId) {
    noteOriginalScalars();
    ++mutations_;
    auto replaceOne = [&](gc_node_ref_t &ref) {
        if (ref == oldId) {
            ref = newId;
        }
    };

    replaceOne(entry_);
    replaceOne(exit_);
}

void GraphDraft::replaceAllNormUses(gc_node_ref_t oldId, gc_node_ref_t newId) {
    requireOneWriting("replaceAllNormUses");
    ++mutations_;
    // The rewrite record is the interface's (provenance design 2): the operation that moves the
    // reads of one value to another is also the one that knows the value moved.
    recordValueMove(oldId, newId);
    std::vector<gc_node_ref_t> users(normUsersOf(oldId).begin(), normUsersOf(oldId).end());
    replaceUsesInList(oldId, users, oldId, newId, DraftEdgeSlot::NormalPorts);
    replaceValueStructuralRefs(oldId, newId);
}

void GraphDraft::replaceAllWithUses(gc_node_ref_t oldId, gc_node_ref_t newId) {
    requireOneWriting("replaceAllWithUses");
    ++mutations_;
    recordValueMove(oldId, newId);
    std::vector<gc_node_ref_t> users(withUsersOf(oldId).begin(), withUsersOf(oldId).end());
    replaceUsesInList(oldId, users, oldId, newId, DraftEdgeSlot::ContextPorts);
    replaceValueStructuralRefs(oldId, newId);
}

void GraphDraft::replaceAllOrderUses(gc_node_ref_t oldId, gc_node_ref_t newId) {
    requireOneWriting("replaceAllOrderUses");
    ++mutations_;
    std::vector<gc_node_ref_t> users(orderUsersOf(oldId).begin(), orderUsersOf(oldId).end());
    replaceUsesInList(oldId, users, oldId, newId, DraftEdgeSlot::Order);
}

void GraphDraft::replaceAllValueUses(gc_node_ref_t oldId, gc_node_ref_t newId) {
    requireOneWriting("replaceAllValueUses");
    ++mutations_;
    replaceAllNormUses(oldId, newId);
    replaceAllWithUses(oldId, newId);
}

size_t GraphDraft::eraseOrphanedChainGates() {
    size_t removed = 0;
    for (gc_node_ref_t id = 0; id < nodeSlotCount(); ++id) {
        const DraftNodeHeader *header = this->header(id);
        if (header == nullptr || !camel::facts::isOrphanedChainGate(view(), id)) {
            continue;
        }
        const gc_node_ref_t value =
            normInputsOf(id).empty() ? kInvalidNodeRef : normInputsOf(id).front();
        const std::vector<gc_node_ref_t> predecessors(
            syncInputsOf(id).begin(),
            syncInputsOf(id).end());
        std::vector<gc_node_ref_t> users;
        for (auto group : {normUsersOf(id), withUsersOf(id)}) {
            for (gc_node_ref_t user : group) {
                if (user != id && alive(user) && std::ranges::find(users, user) == users.end()) {
                    users.push_back(user);
                }
            }
        }
        gc_node_ref_t completionUser = kInvalidNodeRef;
        for (gc_node_ref_t user : users) {
            const DraftNodeHeader *userHeader = this->header(user);
            if (userHeader == nullptr || userHeader->kind != GCNodeKind::Gate ||
                !syncUsersOf(user).empty() || !isBlockValue(*this, user) ||
                !sameSyncBlock(*this, id, user)) {
                continue;
            }
            if (completionUser != kInvalidNodeRef) {
                completionUser = kInvalidNodeRef;
                break;
            }
            completionUser = user;
        }
        if (completionUser != kInvalidNodeRef &&
            appendChainStatement(completionUser, id) != kInvalidNodeRef) {
            continue;
        }
        for (gc_node_ref_t user : users) {
            for (gc_node_ref_t pred : predecessors) {
                if (pred == user || !alive(pred)) {
                    continue;
                }
                const DraftNodeHeader *userHeader = this->header(user);
                const bool terminalGate = userHeader != nullptr &&
                                          userHeader->kind == GCNodeKind::Gate &&
                                          syncUsersOf(user).empty() && !isBlockValue(*this, user);
                if (isChainStatement(*this, user) && !terminalGate && syncInputsOf(user).empty() &&
                    sameSyncBlock(*this, user, pred)) {
                    (void)appendChainStatement(user, pred);
                    continue;
                }
                (void)appendWait(user, pred);
            }
        }
        if (value != kInvalidNodeRef) {
            replaceAllValueUses(id, value);
        }
        eraseNode(id);
        ++removed;
    }
    return removed;
}

size_t GraphDraft::dissolveUnorderedGates() {
    size_t removed = 0;
    for (bool changed = true; changed;) {
        changed = false;
        // The ascending ids of the gates: the order a scan of every node would take.
        std::erase_if(gateIds_, [&](gc_node_ref_t id) {
            const DraftNodeHeader *h = header(id);
            return !h || h->kind != GCNodeKind::Gate;
        });
        std::ranges::sort(gateIds_);
        gateIds_.erase(std::ranges::unique(gateIds_).begin(), gateIds_.end());
        const std::vector<gc_node_ref_t> gates = gateIds_;
        for (gc_node_ref_t id : gates) {
            const DraftNodeHeader *h = header(id);
            if (!h || h->kind != GCNodeKind::Gate) {
                continue;
            }
            // A gate a pass emptied is not a gate: it forwards no value, so the region whose exit
            // it stood on has nothing left to hand out. This is the shape an editing pass leaves
            // when the region's *writes* were what the gate read -- a region's GATE is `[the value
            // it hands out, the region's writes...]` (design principles 3.1), and the value is
            // itself a write when the body ends in one (`func main() sync { ... println(v) }`
            // hands out the trailing print), so a pass that erases the prints takes every input
            // with it. Keeping it is what the check below the commit refuses, in either of its
            // arms (src/kernel/runtime/graph.cpp: "without a wait", and, when the erase left the
            // gate holding a chain place, "without value input"). There is no value to hand a
            // reader and no place that needs a gate to hold it: `eraseNode` splices the chain over
            // the node and clears the graph's own names that pointed at it. 5.3's "may not be
            // deleted, and may not be replaced by its input" is about a gate that forwards a value
            // through its sync predecessor; a gate with no value input is not that node, and the
            // chain it holds is what `eraseNode`'s `closeChainOver` hands on.
            if (normInputsOf(id).empty()) {
                // Not this arm when the erase could be the *producer* of a value something still
                // wants: a reader of the gate, or the graph returning through it. That is another
                // defect -- an edge with no source -- and the check below the commit should say
                // so; erasing the gate here would only move the dangling edge.
                // Neither guard has a case: the front end cannot write a gate without a value
                // (`Builder::layRegionWriteEdges` lays one only when there is a value and a write),
                // so both shapes are a pass's making, and nothing in the tree makes one. If a
                // mechanism can ever leave an empty GATE that a reader or the graph's return still
                // names, this arm must not take it, and the case that fires the check below has to
                // be added then -- the arm is not to be widened to cover it.
                if (!normUsersOf(id).empty() || !withUsersOf(id).empty() ||
                    (returnNode_ == id && returnKind_ != GCReturnKind::None)) {
                    continue;
                }
                eraseNode(id);
                ++removed;
                changed = true;
                continue;
            }
            // A GATE waits on the sync chain's tail (docs/design/graph-model/model.cn.md 5.3): its
            // wait is a **sync predecessor**, and 5.3 keeps a GATE with one -- it "may not be
            // deleted, and may not be replaced by its input, unless its sync predecessor is already
            // gone". A gate with no sync predecessor waits on nothing, and is plain forwarding.
            if (!syncInputsOf(id).empty()) {
                continue;
            }
            // A gate that reads more than the value it forwards is not plain forwarding: the inputs
            // after the first are reads it takes, and the last of them is often the only read a
            // region's write has (design principles 3.1: the
            // region `GATE` of `Builder::layRegionWriteEdges` is `[the value, the region's
            // writes...]`). Dissolving it would take that read with it and the write would stop
            // running, which is the one thing this walk may not do; the gate is kept and orders its
            // reads by reading them.
            if (normInputsOf(id).size() > 1) {
                continue;
            }
            const gc_node_ref_t value = normInputsOf(id).front();
            // Plain forwarding is a gate **with a data user**: dissolving it hands that user the
            // value the gate carried, so nothing stops running
            // (src/compile/src/gir/graph_encode.cpp quotes the answer that settled it). A gate with
            // no data user and no wait forwards nothing -- the value is read by this node alone --
            // so dissolving it takes the last
            // **read** of whatever computed that value, and an effect that stands on a read (a
            // call, an operator with effects, a computation that may fault, design principles 3.1)
            // is then in the graph and in no chain. `std::cxx::inline` splices an inlined body's
            // tail as a GATE and the fold prunes the branch whose chain entered it, which leaves
            // exactly this gate standing where the branch's arm stood.
            //
            // What such a gate holds is not a value but a **place**: it is where the code after it
            // waits. That place is what the erase would take with it, so it is handed to what the
            // gate read rather than kept on the gate -- a gate without a wait is a violation of its
            // own (src/kernel/runtime/graph.cpp, the GATE check), and keeping one to hold a place
            // would trade a dropped effect for an unbuildable graph. The successors follow the
            // effect through the control kind, which is the kind this wait is carried in while the
            // migration runs (docs/design/graph-model/model.cn.md 5.3), and the gate still goes.
            //
            // Which node the place goes to, and why it is the effect and not the arm's tail:
            //
            // 1. Place. The effect ran inside the arm, before the merge. Handing it the block's
            //    result or `return` instead would move it after the merge, past code already
            //    ordered against the merge -- that is not keeping the place, it is taking another
            //    one.
            // 2. One rule, not two. `pruneBranch` already treats the merge's successors this way
            //    (`handChainPlaceTo`): the code that stood after the branch follows the arm's tail.
            //    The same rule for the nodes that must survive inside the arm is what this does; a
            //    second rule is exactly the shape of the defect this fixes -- two paths, only one
            //    of which keeps the observed run.
            // 3. The arm's tail cannot be the anchor here. When the tail is this gate -- the shape
            //    `std::cxx::inline` leaves, the arm's value being what the gate forwards --
            //    ordering the effect after `armTail` is ordering it after the gate that reads it,
            //    which is a cycle of inputs. The place it stood in is therefore handed to the
            //    effect itself, and the successors wait on the effect: the equivalent form of "put
            //    it where the branch's arm left its place", and the one that has no cycle in it.
            //
            // The case that locks this is test/cases/opt/effects/inline_reduce_in_folded_arm.cml,
            // with its entries in test/plans/feat/opt/effects_kept.plan.toml -- that plan's subject
            // is "a pass never changes which effects run", which is this defect; the `trans` plans
            // are dumps and traces and do not run programs.
            // The guard asks the pass layer's own question -- `carriesOrdering` with the shape
            // rule, the predicate `pruneBranch` and `replaceNode` read: a node another reader keeps
            // is not the one this erase endangers, and a node whose running the program does not
            // observe has no place to lose.
            const bool holdsEffectPlace =
                normUsersOf(id).empty() && withUsersOf(id).empty() &&
                normUsersOf(value).size() + withUsersOf(value).size() == 1 &&
                carriesOrdering(*this, value);
            std::vector<gc_node_ref_t> successors;
            if (holdsEffectPlace) {
                for (auto group : {syncUsersOf(id)}) {
                    for (gc_node_ref_t user : group) {
                        if (user != id && std::ranges::find(successors, user) == successors.end()) {
                            successors.push_back(user);
                        }
                    }
                }
            }
            // The graph's own names move off the node before it goes, through the setters that
            // record them: `eraseNode` records this segment's scalars at its first line, so a write
            // made here first would be the one the record holds -- a rollback would then name
            // `value` instead of the gate it put back.
            if (exit_ == id) {
                setExitNode(value);
            }
            if (output_ == id) {
                setOutputNode(value);
            }
            if (returnNode_ == id) {
                setReturnNode(value, returnKind_);
            }
            replaceAllValueUses(id, value);
            eraseNode(id); // its control users lose nothing: it waited on nothing
            for (gc_node_ref_t user : successors) {
                // The place is handed on only to a successor the erase left waiting on nothing:
                // one that already waits somewhere keeps waiting there.
                if (user != value && alive(user) && syncInputsOf(user).empty() &&
                    orderInputsOf(user).empty()) {
                    (void)appendWait(user, value);
                }
            }
            ++removed;
            changed = true;
        }
    }
    return removed;
}

gc_slot_idx_t GraphDraft::allocateRuntimeSlot(camel::core::type::Type *type) {
    ++mutations_;
    ASSERT(type != nullptr, "Draft runtime slot allocation requires a non-null type.");
    if (runtimeSlotTypes_.empty()) {
        runtimeSlotTypes_.push_back(camel::core::type::Type::Void()); // slot 0 is reserved
    }
    hasFrameLayout_        = true;
    const size_t slotIndex = runtimeSlotTypes_.size();
    ASSERT(
        slotIndex < static_cast<size_t>(std::numeric_limits<gc_slot_idx_t>::max()),
        "Draft runtime slot count exceeds the data-index range.");
    // A value of `never` never exists (design principles 3.6): the expression that has this type
    // gives no value at all, so its slot holds nothing, like the slot of a `void` value. The
    // graph keeps the name (the type of an `exit` call, the result type of a function that never
    // returns), and no runtime layout is ever made of it.
    runtimeSlotTypes_.push_back(
        type->code() == camel::core::type::TypeCode::Never ? camel::core::type::Type::Void()
                                                           : type);
    return static_cast<gc_slot_idx_t>(slotIndex);
}

size_t GraphDraft::appendStaticSlot(slot_t value, camel::core::type::Type *type, bool borrowed) {
    ++mutations_;
    if (staticSlots_.empty()) {
        staticSlots_.push_back(NullSlot);
        staticSlotTypes_.push_back(camel::core::type::Type::Void());
        ownedStaticSlots_.push_back(0);
    }
    touchRefs();
    // The slot holds one count of the value it takes (values-memory, "a holder holds one count of
    // what it holds now"): the count the maker had, or, when the value is already one of the
    // draft's or another holder keeps it (`borrowed`), one more, because the draft keeps the
    // count of the slot it was in. The compiler's draft holds no counts (`holdStaticSlotCounts`).
    bool held = false;
    if (holdStaticSlotCounts_ && value != NullSlot && staticSlotValueIsCounted(type)) {
        const bool alreadyInDraft =
            std::any_of(staticSlots_.begin(), staticSlots_.end(), [value](slot_t slot) {
                return slot == value;
            });
        if (borrowed || alreadyInDraft) {
            retainStaticSlotValue(value, type);
        }
        held = true;
    }
    staticSlots_.push_back(value);
    staticSlotTypes_.push_back(type);
    ownedStaticSlots_.push_back(held ? 1 : 0);
    return staticSlots_.size() - 1;
}

gc_node_ref_t GraphDraft::materializeStaticValue(
    slot_t value, camel::core::type::Type *type, uint8_t runtimeFlags,
    const std::source_location &site) {
    camel::core::rtdata::requireSlotFitsType(
        value,
        type,
        "GraphDraft::materializeStaticValue",
        site);
    ++mutations_;
    const size_t slotIndex = appendStaticSlot(value, type);
    ASSERT(
        slotIndex <= static_cast<size_t>(std::numeric_limits<gc_slot_idx_t>::max()),
        "Draft static slot index exceeds the data-index range.");
    DraftNodeInit init{
        .dataIndex    = static_cast<gc_slot_idx_t>(-static_cast<int32_t>(slotIndex)),
        .dataType     = type,
        .kind         = GCNodeKind::Data,
        .runtimeFlags = runtimeFlags,
    };
    return addNode(init);
}

gc_node_ref_t GraphDraft::materializeBorrowedStaticValue(
    slot_t value, camel::core::type::Type *type, uint8_t runtimeFlags,
    const std::source_location &site) {
    camel::core::rtdata::requireSlotFitsType(
        value,
        type,
        "GraphDraft::materializeBorrowedStaticValue",
        site);
    ++mutations_;
    const size_t slotIndex = appendStaticSlot(value, type, true);
    ASSERT(
        slotIndex <= static_cast<size_t>(std::numeric_limits<gc_slot_idx_t>::max()),
        "Draft static slot index exceeds the data-index range.");
    DraftNodeInit init{
        .dataIndex    = static_cast<gc_slot_idx_t>(-static_cast<int32_t>(slotIndex)),
        .dataType     = type,
        .kind         = GCNodeKind::Data,
        .runtimeFlags = runtimeFlags,
    };
    return addNode(init);
}

void GraphDraft::setStaticSlot(size_t index, slot_t value) {
    requireOneWriting("setStaticSlot");
    ++mutations_;
    GUARD(
        index < staticSlots_.size(),
        std::format(
            "writing static slot {} of a draft that declares {} static slots",
            index,
            staticSlots_.size()));
    touchRefs();
    if (staticSlots_[index] == value) {
        return;
    }
    if (ownedStaticSlots_.size() < staticSlots_.size()) {
        ownedStaticSlots_.resize(staticSlots_.size(), 0);
    }
    camel::core::type::Type *slotType =
        index < staticSlotTypes_.size() ? staticSlotTypes_[index] : nullptr;
    // What the slot held and the draft held a count for is given up with the value it is
    // replaced by; a slot that held a value of the graph the draft was decoded from gives up
    // nothing, that value is the graph's.
    if (ownedStaticSlots_[index] != 0) {
        dropStaticSlotValue(staticSlots_[index], slotType);
        ownedStaticSlots_[index] = 0;
    }
    // The slot takes the count of the value it now holds; a value the draft already holds for
    // another slot takes one more count.
    if (holdStaticSlotCounts_ && value != NullSlot && staticSlotValueIsCounted(slotType)) {
        const bool alreadyInDraft =
            std::any_of(staticSlots_.begin(), staticSlots_.end(), [value](slot_t slot) {
                return slot == value && slot != NullSlot;
            });
        if (alreadyInDraft) {
            retainStaticSlotValue(value, slotType);
        }
        ownedStaticSlots_[index] = 1;
    }
    staticSlots_[index] = value;
}

void GraphDraft::handOverCarriedStaticSlots(std::span<const slot_t> carried) const {
    if (!holdStaticSlotCounts_) {
        return;
    }
    const size_t count = std::min({carried.size(), staticSlots_.size(), ownedStaticSlots_.size()});
    for (size_t i = 0; i < count; ++i) {
        if (staticSlots_[i] == NullSlot || carried[i] != staticSlots_[i]) {
            continue;
        }
        camel::core::type::Type *type = i < staticSlotTypes_.size() ? staticSlotTypes_[i] : nullptr;
        if (!staticSlotValueIsCounted(type)) {
            continue;
        }
        if (ownedStaticSlots_[i] != 0) {
            // The graph holds the value as the draft had it: its pool keeps the one count.
            ownedStaticSlots_[i] = 0;
        } else {
            // The graph carries a value the draft only borrows (a slot decoded from another
            // graph, a value it did not make): the graph's pool takes a count of its own, so
            // that the holder the draft borrowed it from can give its count back when it goes.
            retainStaticSlotValue(staticSlots_[i], type);
        }
    }
}

void GraphDraft::releaseStaticSlotCountsFrom(size_t from) {
    const size_t count = std::min(staticSlots_.size(), ownedStaticSlots_.size());
    for (size_t i = std::min(from, count); i < count; ++i) {
        if (ownedStaticSlots_[i] == 0) {
            continue;
        }
        const camel::core::type::Type *type =
            i < staticSlotTypes_.size() ? staticSlotTypes_[i] : nullptr;
        dropStaticSlotValue(staticSlots_[i], type);
        ownedStaticSlots_[i] = 0;
    }
    if (ownedStaticSlots_.size() > from) {
        ownedStaticSlots_.resize(from);
    }
}

void GraphDraft::releaseStaticSlotCounts() { releaseStaticSlotCountsFrom(0); }

void GraphDraft::relocateStaticValues(const camel::core::rtdata::Object::RefRelocator &relocate) {
    for (size_t i = 0; i < staticSlots_.size(); ++i) {
        const camel::core::type::Type *type =
            i < staticSlotTypes_.size() ? staticSlotTypes_[i] : nullptr;
        if (!type || !type->isGCTraced() || staticSlots_[i] == NullSlot) {
            continue;
        }
        auto *ref = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(staticSlots_[i]);
        if (!ref) {
            continue;
        }
        ref = relocate(
            ref,
            type,
            camel::core::rtdata::RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = type,
                .ownerKind = "GraphDraft",
                .slotName  = {},
                .slotIndex = i,
            });
        relocateStaticSlot(i, camel::core::rtdata::toSlot(ref));
    }
}

void GraphDraft::addDependency(GraphId graph) {
    ++mutations_;
    touchRefs();
    if (isValid(graph) &&
        std::find(dependencies_.begin(), dependencies_.end(), graph) == dependencies_.end()) {
        dependencies_.push_back(graph);
    }
}

void GraphDraft::addSubGraph(GraphId graph) {
    ++mutations_;
    touchRefs();
    if (isValid(graph) &&
        std::find(subGraphs_.begin(), subGraphs_.end(), graph) == subGraphs_.end()) {
        subGraphs_.push_back(graph);
    }
}

void GraphDraft::addCaptureName(std::string_view name) {
    ++mutations_;
    captureNames_.push_back(camel::core::internSymbol(name));
}

void GraphDraft::addStaticGraphRef(GraphId graph) {
    ++mutations_;
    touchRefs();
    if (isValid(graph) && std::find(staticGraphRefs_.begin(), staticGraphRefs_.end(), graph) ==
                              staticGraphRefs_.end()) {
        staticGraphRefs_.push_back(graph);
    }
}

void GraphDraft::addRuleGraphRef(GraphId graph) {
    ++mutations_;
    touchRefs();
    if (isValid(graph) &&
        std::find(ruleGraphs_.begin(), ruleGraphs_.end(), graph) == ruleGraphs_.end()) {
        ruleGraphs_.push_back(graph);
    }
}

void GraphDraft::addRuleGraphNameRef(camel::core::SymId name) {
    ++mutations_;
    touchRefs();
    if (name != camel::core::kEmptySym &&
        std::find(ruleNames_.begin(), ruleNames_.end(), name) == ruleNames_.end()) {
        ruleNames_.push_back(name);
    }
}

void GraphDraft::addLineageRef(GraphId graph) {
    ++mutations_;
    touchRefs();
    if (isValid(graph) &&
        std::find(lineageRefs_.begin(), lineageRefs_.end(), graph) == lineageRefs_.end()) {
        lineageRefs_.push_back(graph);
    }
}

uint32_t GraphDraft::payloadGraphIndexOf(GraphId graph) {
    ++mutations_;
    if (!isValid(graph)) {
        return kNoLoopGraph;
    }
    const auto [it, added] =
        payloadGraphIndex_.emplace(graph, static_cast<uint32_t>(payloadGraphs_.size()));
    if (added) {
        payloadGraphs_.push_back(graph);
        payloadRefNames_.push_back(camel::core::kEmptySym);
    }
    return it->second;
}

uint32_t GraphDraft::payloadNameIndexOf(camel::core::SymId name) {
    ++mutations_;
    if (name == camel::core::kEmptySym) {
        return kNoLoopGraph;
    }
    const auto [it, added] =
        payloadNameIndex_.emplace(name, static_cast<uint32_t>(payloadGraphs_.size()));
    if (added) {
        payloadGraphs_.push_back(kInvalidGraphId);
        payloadRefNames_.push_back(name);
    }
    return it->second;
}

GraphId GraphDraft::payloadGraphAt(uint32_t index) const {
    if (index == kNoLoopGraph) {
        return kInvalidGraphId;
    }
    if (index >= payloadGraphs_.size()) {
        throw std::runtime_error(
            std::format(
                "A payload names graph {} of {} in the reference table.",
                index,
                payloadGraphs_.size()));
    }
    return payloadGraphs_[index];
}

GraphId GraphDraft::calleeIdOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr && (draftNode->header.kind == GCNodeKind::Func ||
                                 draftNode->header.kind == GCNodeKind::Bind),
        std::format(
            "reading the callee of node {}, whose kind is {}: a callee is a GCFuncRef payload, "
            "which only a FUNC node (kind 10) or a BIND node (kind 9) carries, so what this node "
            "holds is not a graph index",
            id,
            draftNode == nullptr ? -1 : static_cast<int>(draftNode->header.kind)));
    return payloadGraphAt(DraftNodeView::payloadAs<GCFuncRef>(draftNode)->ref);
}

camel::core::SymId GraphDraft::calleeNameOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr && (draftNode->header.kind == GCNodeKind::Func ||
                                 draftNode->header.kind == GCNodeKind::Bind),
        std::format(
            "reading the callee name of node {}, whose kind is {}: a callee is a GCFuncRef "
            "payload, which only a FUNC node (kind 10) or a BIND node (kind 9) carries",
            id,
            draftNode == nullptr ? -1 : static_cast<int>(draftNode->header.kind)));
    const uint32_t index = DraftNodeView::payloadAs<GCFuncRef>(draftNode)->ref;
    if (index == kNoLoopGraph || index >= payloadRefNames_.size()) {
        return camel::core::kEmptySym;
    }
    return payloadRefNames_[index];
}

GraphId GraphDraft::namedGraphOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    if (draftNode == nullptr || (draftNode->header.kind != GCNodeKind::Func &&
                                 draftNode->header.kind != GCNodeKind::Bind)) {
        return kInvalidGraphId;
    }
    return payloadGraphAt(DraftNodeView::payloadAs<GCFuncRef>(draftNode)->ref);
}

GCGraph *GraphDraft::calleeGraphOf(gc_node_ref_t id) const {
    if (const camel::core::SymId name = calleeNameOf(id); name != camel::core::kEmptySym) {
        if (program_ == nullptr) {
            return nullptr;
        }
        // The draft's graph reads its names in its own table when the program holds it (an entry,
        // or a graph under the same id): the table is derived from the program's set, no table is
        // guessed by name. A draft graph the program does not hold yet reads the names in the
        // table the key's module declares, for the program holds that module's table. A name
        // neither table holds is a miss.
        const GCGraph *held = program_->graph(this->id());
        GCGraph *callee     = held != nullptr
                                  ? program_->calleeOfName(program_->enclosingTable(held), name)
                                  : nullptr;
        if (callee == nullptr) {
            callee = program_->calleeOfName(program_->declaredTable(name), name);
        }
        return callee;
    }
    const GraphId callee = calleeIdOf(id);
    return program_ != nullptr && isValid(callee) ? program_->graph(callee) : nullptr;
}

void GraphDraft::setCalleeGraph(gc_node_ref_t id, GraphId callee) {
    requireOneWriting("setCalleeGraph");
    ++mutations_;
    DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr && (draftNode->header.kind == GCNodeKind::Func ||
                                 draftNode->header.kind == GCNodeKind::Bind),
        std::format(
            "pointing node {}, whose kind is {}, at a callee: the payload slot holds a GCFuncRef "
            "only when the node is a FUNC node (kind 10) or a BIND node (kind 9)",
            id,
            draftNode == nullptr ? -1 : static_cast<int>(draftNode->header.kind)));
    touchRefs();
    DraftNodeView::payloadAs<GCFuncRef>(draftNode)->ref = payloadGraphIndexOf(callee);
}

GCLoopBody GraphDraft::loopGraphsOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr && draftNode->header.kind == GCNodeKind::Loop,
        std::format(
            "reading the loop of node {}, whose kind is {}: a loop payload is a GCLoopRef, which "
            "only "
            "a LOOP node carries",
            id,
            draftNode == nullptr ? -1 : static_cast<int>(draftNode->header.kind)));
    const auto *ref = DraftNodeView::payloadAs<GCLoopRef>(draftNode);
    return GCLoopBody{
        .kind            = ref->kind,
        .iterableForm    = ref->iterableForm,
        .collectionCount = ref->collectionCount,
    };
}

GCEachBody GraphDraft::eachBodyOf(gc_node_ref_t id) const {
    const DraftNode *draftNode = node(id);
    GUARD(
        draftNode != nullptr && draftNode->header.kind == GCNodeKind::Each,
        std::format(
            "reading the Each of node {}, whose kind is {}: an Each payload is a GCEachRef, which "
            "only an EACH node carries",
            id,
            draftNode == nullptr ? -1 : static_cast<int>(draftNode->header.kind)));
    const auto *ref = DraftNodeView::payloadAs<GCEachRef>(draftNode);
    return GCEachBody{.join = ref->join, .spaceForm = ref->spaceForm};
}

namespace {

using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Object;
using camel::core::type::ArrayType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

/// Visits the function values of one static slot and adds the environment-table keys of those
/// written by name (Function::nameSym()). The same walk as the draft session's named-ref
/// collector, so a draft encoded on its own keeps the by-name static entries of its values.
void collectSlotFunctionNames(
    slot_t slot, Type *type, std::vector<camel::core::SymId> &names,
    std::unordered_set<const Object *> &visited) {
    if (!shouldTraverseStaticSlotType(type) || slot == NullSlot) {
        return;
    }
    Object *object = fromSlot<Object *>(slot);
    if (object == nullptr || !visited.insert(object).second) {
        return;
    }
    switch (type->code()) {
    case TypeCode::Function: {
        auto *func = fromSlot<::Function *>(slot);
        if (func == nullptr) {
            return;
        }
        if (const camel::core::SymId name = func->nameSym();
            name != camel::core::kEmptySym &&
            std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(name);
        }
        if (::Tuple *closure = func->tuple()) {
            auto *closureType = const_cast<TupleType *>(func->closureType());
            for (size_t i = 0; i < closureType->size(); ++i) {
                collectSlotFunctionNames(
                    closure->get<slot_t>(i),
                    closureType->typeAt(i),
                    names,
                    visited);
            }
        }
        break;
    }
    case TypeCode::Tuple: {
        auto *tuple     = fromSlot<::Tuple *>(slot);
        auto *tupleType = static_cast<TupleType *>(type);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            collectSlotFunctionNames(tuple->get<slot_t>(i), tupleType->typeAt(i), names, visited);
        }
        break;
    }
    case TypeCode::Array: {
        auto *array     = fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<ArrayType *>(type);
        // A flat read indexes the elements the array holds (`numel`), not the first extent
        // (`size`): an array whose first extent is positive and a later extent is zero holds no
        // element at all, and reading element 0 of it would abort the encoder.
        for (size_t i = 0; i < array->numel(); ++i) {
            collectSlotFunctionNames(array->get<slot_t>(i), arrayType->elemType(), names, visited);
        }
        break;
    }
    case TypeCode::Struct: {
        auto *st         = fromSlot<::Struct *>(slot);
        auto *structType = static_cast<StructType *>(type);
        for (size_t i = 0; i < structType->size(); ++i) {
            collectSlotFunctionNames(st->get<slot_t>(i), structType->typeAt(i), names, visited);
        }
        break;
    }
    default: {
        if (const auto *coll = camel::core::type::asCollectionType(type)) {
            camel::core::rtdata::table::forEachSlot(
                fromSlot<camel::core::rtdata::Table *>(slot),
                coll,
                [&](slot_t inner, Type *innerType) {
                    collectSlotFunctionNames(inner, innerType, names, visited);
                });
        }
        break;
    }
    }
}

} // namespace

std::vector<GCGraphRef> GraphDraft::namedReferenceEntries(const std::vector<bool> *live) const {
    std::vector<GCGraphRef> namedRefs;
    const auto addName = [&namedRefs](const camel::core::SymId name, const uint8_t roles) {
        if (name == camel::core::kEmptySym) {
            return;
        }
        const auto found =
            std::find_if(namedRefs.begin(), namedRefs.end(), [&](const GCGraphRef &entry) {
                return entry.name == name;
            });
        if (found == namedRefs.end()) {
            namedRefs.push_back(GCGraphRef{.id = kInvalidGraphId, .name = name, .roles = roles});
        } else {
            found->roles |= roles;
        }
    };
    // The names a graph resolves are the ones its live nodes call by: the callee a FUNC or a BIND
    // node names. The reference table the draft was decoded from carries every name the graph read
    // then, among them the name of a callee a rewrite has since retargeted (to a specialization)
    // or erased; that table is only the index the payloads use (`payloadRefNames_`), not the
    // answer. A graph holding no live node calls none by name, whatever its decoded table says.
    for (gc_node_ref_t id = 0; id < nodeSlotCount(); ++id) {
        const DraftNodeHeader *nodeHeader = this->header(id);
        if (nodeHeader == nullptr ||
            (nodeHeader->kind != GCNodeKind::Func && nodeHeader->kind != GCNodeKind::Bind)) {
            continue;
        }
        addName(calleeNameOf(id), kGraphRefCallee);
    }
    // A function value written by name names its graph through a by-name static reference entry:
    // the entry the value's environment-table key gives, which the target program resolves. The
    // name belongs to the value, not to the way a node reads its slot: a commit that keeps a slot
    // as a value (`keepValueHeldFunctions`) keeps the value and with it the key.
    std::vector<camel::core::SymId> staticNames;
    {
        std::unordered_set<const Object *> visited;
        const auto slotTypes = staticSlotTypes();
        for (size_t i = 1; i < staticSlots_.size(); ++i) {
            if (live != nullptr && (i >= live->size() || !(*live)[i])) {
                continue;
            }
            Type *slotType = i < slotTypes.size() ? slotTypes[i] : nullptr;
            if (!shouldTraverseStaticSlotType(slotType)) {
                continue;
            }
            collectSlotFunctionNames(staticSlots_[i], slotType, staticNames, visited);
        }
    }
    for (const camel::core::SymId name : staticNames) {
        addName(name, kGraphRefStatic);
    }
    // A rule whose argument is a declaration the environment tables name names its graph through a
    // by-name rule entry: the entry the rule's environment-table key gives, which the target
    // program resolves. The key is the rule's own; a key a call or a function constant also reads
    // is one entry carrying the rule role beside theirs. A rule tag is a fact on the declaration,
    // not a name a live node calls or a live slot holds, so its key is kept for as long as the
    // draft carries the tag (`ruleNames_`), whatever its nodes read.
    for (const camel::core::SymId name : ruleNames_) {
        addName(name, kGraphRefRule);
    }
    return namedRefs;
}

std::vector<GCGraphRef> GraphDraft::referenceTable() const {
    const std::vector<GCGraphRef> namedRefs = namedReferenceEntries(nullptr);
    return mergeGraphRefs(
        dependencies_,
        subGraphs_,
        staticGraphRefs_,
        ruleGraphs_,
        namedRefs,
        base_);
}

void GraphDraft::bindForwardReferences(GCGraph *graph, const Program &program) const {
    ASSERT(graph != nullptr, "Binding the forward references of a draft requires a graph.");
    const std::vector<GCGraphRef> refs = referenceTable();
    for (size_t i = 0; i < refs.size() && i < graph->refs().size(); ++i) {
        const GCGraphRef &entry = refs[i];
        // A by-name entry holds no graph of its own (`GCGraphRef::byName`); it is not a forward
        // reference. A by-value entry the encoder resolved already holds the graph it names.
        if (entry.name != camel::core::kEmptySym || !isValid(entry.id) ||
            graph->refs()[i] != nullptr) {
            continue;
        }
        GCGraph *target = program.graph(entry.id);
        if (target != nullptr) {
            GCGraphBuildAccess::bindReference(graph, i, target);
        }
    }
}

GCGraph *GraphDraft::encode(
    const std::string &mangledName, const std::string &name, const Program *resolveIn) const {
    auto *debugRecord = createGraphDebugRecord(mangledName, name, nameComesFromSource_);
    recordDraftDebugData(debugRecord, *this);
    camel::core::type::TupleType *staticDataType = nullptr;
    if (!staticSlotTypes_.empty()) {
        staticDataType = camel::core::type::TupleType::layout(staticSlotTypes_);
    }
    const auto payloadShape = describeDraftNativePayload(*this);

    ASSERT(isValid(id_), "Encoding a graph draft requires its GraphId.");
    const std::vector<GCGraphRef> refs = referenceTable();
    // The by-value entries become the graphs they name. A draft decoded from a program resolves
    // them in that program; a draft no program was named for takes the program the caller names
    // (the one whose graph table the draft's ids come from). A target the program does not hold
    // yet leaves its entry empty; `bindForwardReferences` binds it once the target is there.
    const Program *const resolveInProgram = resolveIn != nullptr ? resolveIn : program_;
    const auto resolveRef                 = [resolveInProgram](GraphId target) {
        return resolveInProgram != nullptr ? resolveInProgram->graph(target) : nullptr;
    };
    const std::vector<camel::core::type::Type *> collectionFrameSlots =
        loopCollectionFrameSlots(*this);
    GCGraph *encoded = GCGraphBuildAccess::create(
        id_,
        GCGraphDerivation{typeSpecializationRoot_, flags_, holdStaticSlotCounts_},
        debugRecord,
        funcType_,
        frameSlotTypes(),
        collectionFrameSlots,
        staticDataType,
        closureType(),
        outerGraphId_,
        refs,
        payloadShape,
        [&](GCGraphPayloadArena &payload) { emitDraftNativePayload(*this, payload); },
        staticSlots_,
        resolveRef);
    // The graph's static area holds every static slot the draft had, as the draft had it: the
    // pool of the graph keeps the one count of each value, and the draft gives up the counts it
    // held for them; a value the draft only borrowed (a slot of a graph it was decoded from) is
    // retained for the pool, since no count of the draft's is there to hand over. A build that
    // failed above gives nothing up here; the draft still holds them.
    if (encoded != nullptr) {
        handOverCarriedStaticSlots(staticSlots_);
        for (auto &owned : ownedStaticSlots_) {
            owned = 0;
        }
    }
    return encoded;
}

} // namespace camel::runtime

namespace camel::graph {

std::span<const camel::runtime::gc_node_ref_t>
syncInputsStorage(const camel::runtime::GraphDraft &draft, camel::runtime::gc_node_ref_t ref) {
    return draft.syncInputsOf(ref);
}

std::span<const camel::runtime::gc_node_ref_t>
orderInputsStorage(const camel::runtime::GraphDraft &draft, camel::runtime::gc_node_ref_t ref) {
    return draft.orderInputsOf(ref);
}

} // namespace camel::graph
