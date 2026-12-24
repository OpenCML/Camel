// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime draft graph clone helpers.
 *
 * The clone is intentionally graph-local:
 * - all runtime graph references remain untouched
 * - all internal node references are remapped to cloned node ids
 * - user lists are rebuilt from inputs during insertion rather than copied
 *
 * This keeps the primitive suitable for future runtime inline splice logic
 * without coupling it to one particular optimization pass.
 */

#include "camel/runtime/draft_clone.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph_txn.h"
#include "camel/utils/log.h"

#include "draft_node_map.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace camel::runtime {

namespace {

std::vector<gc_node_ref_t>
remapNodeSpan(std::span<const gc_node_ref_t> refs, const std::vector<gc_node_ref_t> &mapping) {
    std::vector<gc_node_ref_t> remapped;
    remapped.reserve(refs.size());
    for (gc_node_ref_t ref : refs) {
        remapped.push_back(remapNodeRef(ref, mapping));
    }
    return remapped;
}

std::vector<std::byte> loopPayloadBytes(GraphTransaction &transaction, const GCLoopBody &loop) {
    (void)transaction;
    const GCLoopRef ref{
        .kind            = loop.kind,
        .iterableForm    = loop.iterableForm,
        .collectionCount = loop.collectionCount,
    };
    std::vector<std::byte> bytes(sizeof(GCLoopRef));
    std::memcpy(bytes.data(), &ref, sizeof(ref));
    return bytes;
}

std::vector<std::byte> clonePayloadBytes(
    GraphTransaction &transaction, const GCGraph *sourceGraph, gc_node_ref_t sourceRef,
    const std::vector<gc_node_ref_t> &mapping) {
    auto &owner = transaction.edit();
    const GCNode *sourceNode = sourceGraph->node(sourceRef);
    ASSERT(sourceNode != nullptr, "Runtime draft clone encountered a null source node.");

    if (sourceNode->kind == GCNodeKind::Pick) {
        std::vector<std::byte> bytes(sizeof(GCPickBody));
        auto *payload     = reinterpret_cast<GCPickBody *>(bytes.data());
        payload->armCount = sourceGraph->nodeBodyAs<GCPickBody>(sourceRef)->armCount;
        return bytes;
    }

    if (sourceNode->kind == GCNodeKind::Func || sourceNode->kind == GCNodeKind::Bind) {
        // The index is into the source graph's reference table: the owner's has its own.
        const camel::core::SymId sourceName = sourceGraph->calleeNameOf(sourceRef);
        const auto targetIndex              = [&]() -> uint32_t {
            return sourceName != camel::core::kEmptySym
                       ? owner.payloadNameIndexOf(sourceName)
                       : owner.payloadGraphIndexOf(sourceGraph->calleeIdOf(sourceRef));
        };
        GCFuncRef callee{.ref = targetIndex()};
        const auto sourceBytes = sourceGraph->nodePayloadBytes(sourceRef);
        if (sourceBytes.size() >= sizeof(callee)) {
            std::memcpy(&callee, sourceBytes.data(), sizeof(callee));
            callee.ref = targetIndex();
        }
        std::vector<std::byte> bytes(sizeof(GCFuncRef));
        std::memcpy(bytes.data(), &callee, sizeof(callee));
        return bytes;
    }
    if (sourceNode->kind == GCNodeKind::Loop) {
        return loopPayloadBytes(transaction, loopBodyOf(*sourceGraph, sourceRef));
    }
    const auto body = sourceGraph->nodePayloadBytes(sourceRef);
    std::vector<std::byte> bytes(body.begin(), body.end());
    return bytes;
}

/// Whether a node's payload refers to something outside the node: a graph (`Func`'s callee,
/// `Loop`'s parts, `Call`'s target) or a slot of the graph the node is in (`Pick`'s choice slot).
///
/// This is the one place that answers it. The branches of `clonePayloadBytes` here and of its
/// draft-to-draft overload below are where the answer is used -- each of them rewrites exactly
/// those references, so a copy that skips one would leave the reference pointing into the graph
/// the node came from.
camel::core::type::Type *resolveRuntimeNodeDataType(const GCGraph *graph, const GCNode *node) {
    ASSERT(graph != nullptr, "Runtime draft clone type resolution requires a non-null graph.");
    ASSERT(node != nullptr, "Runtime draft clone type resolution requires a non-null node.");
    if (node->dataType() != nullptr) {
        return node->dataType();
    }
    if (node->dataIndex > 0) {
        const auto *runtimeTuple = graph->runtimeDataType();
        if (runtimeTuple != nullptr &&
            static_cast<size_t>(node->dataIndex) < runtimeTuple->size()) {
            return runtimeTuple->typeAt(static_cast<size_t>(node->dataIndex));
        }
    } else if (node->dataIndex < 0) {
        const auto *staticTuple  = graph->staticDataType();
        const size_t staticIndex = static_cast<size_t>(-node->dataIndex);
        if (staticTuple != nullptr && staticIndex < staticTuple->size()) {
            return staticTuple->typeAt(staticIndex);
        }
    }
    return nullptr;
}

std::vector<std::byte> clonePayloadBytes(
    GraphTransaction &target, const GraphTransaction &source, gc_node_ref_t sourceRef,
    const std::vector<gc_node_ref_t> &mapping) {
    auto &owner             = target.edit();
    const auto &sourceDraft = source.graph();
    const DraftNodeHeader *sourceNode = sourceDraft.header(sourceRef);
    ASSERT(sourceNode != nullptr, "Draft graph clone encountered a missing source node.");

    if (sourceNode->kind == GCNodeKind::Pick) {
        std::vector<std::byte> bytes(sizeof(GCPickBody));
        auto *payload = reinterpret_cast<GCPickBody *>(bytes.data());
        payload->armCount =
            reinterpret_cast<const GCPickBody *>(sourceDraft.payloadOf(sourceRef).data())->armCount;
        return bytes;
    }

    if (sourceNode->kind == GCNodeKind::Func || sourceNode->kind == GCNodeKind::Bind) {
        // The index is into the source draft's reference table: the owner's has its own.
        const camel::core::SymId sourceName = sourceDraft.calleeNameOf(sourceRef);
        const auto targetIndex              = [&]() -> uint32_t {
            return sourceName != camel::core::kEmptySym
                       ? owner.payloadNameIndexOf(sourceName)
                       : owner.payloadGraphIndexOf(sourceDraft.calleeIdOf(sourceRef));
        };
        GCFuncRef callee{.ref = targetIndex()};
        const auto sourceBytes = sourceDraft.payloadOf(sourceRef);
        if (sourceBytes.size() >= sizeof(callee)) {
            std::memcpy(&callee, sourceBytes.data(), sizeof(callee));
            callee.ref = targetIndex();
        }
        std::vector<std::byte> bytes(sizeof(GCFuncRef));
        std::memcpy(bytes.data(), &callee, sizeof(callee));
        return bytes;
    }
    if (sourceNode->kind == GCNodeKind::Loop) {
        return loopPayloadBytes(target, sourceDraft.loopGraphsOf(sourceRef));
    }

    std::vector<std::byte> bytes(
        sourceDraft.payloadOf(sourceRef).begin(),
        sourceDraft.payloadOf(sourceRef).end());
    return bytes;
}

camel::core::type::Type *resolveDraftNodeDataType(
    const GraphTransaction &source, gc_node_ref_t ref) {
    const auto &draft = source.graph();
    const DraftNodeHeader *node = draft.header(ref);
    ASSERT(node != nullptr, "Draft graph clone type resolution requires a live source node.");
    if (node->dataType != nullptr) {
        return node->dataType;
    }
    if (node->dataIndex > 0) {
        if (const auto slots = draft.runtimeSlotTypes();
            static_cast<size_t>(node->dataIndex) < slots.size()) {
            return slots[static_cast<size_t>(node->dataIndex)];
        }
    } else if (node->dataIndex < 0) {
        const size_t staticIndex = static_cast<size_t>(-node->dataIndex);
        const auto staticTypes   = draft.staticSlotTypes();
        if (staticIndex < staticTypes.size()) {
            return staticTypes[staticIndex];
        }
    }
    return nullptr;
}

const GCRegion &regionOf(const GraphDraft &draft, uint32_t id) { return draft.region(id); }
const GCRegion &regionOf(const GCGraph &graph, uint32_t id) { return *graph.region(id); }
std::span<const gc_node_ref_t> portsOf(const GraphDraft &draft, uint32_t id) {
    return draft.regionPortsOf(id);
}
std::span<const gc_node_ref_t> portsOf(const GCGraph &graph, uint32_t id) {
    return graph.regionPorts(id);
}

/// Puts the cloned nodes in regions of `owner`: those of the source in `intoRegion`, those of its
/// regions in regions made again as children of it. `Source` is a GCGraph or a GraphDraft.
template <typename Source>
void adoptRegions(
    GraphTransaction &transaction, const Source &source,
    const std::vector<gc_node_ref_t> &sourceToCloned, uint32_t intoRegion,
    const std::unordered_set<gc_node_ref_t> *skipNodes = nullptr) {
    auto &owner = transaction.edit();
    const size_t count = source.regionCount();
    if (count == 0 && intoRegion == 0) {
        return;
    }
    const auto mapNode = [&](gc_node_ref_t ref) {
        return ref < sourceToCloned.size() ? sourceToCloned[ref] : kInvalidNodeRef;
    };
    std::vector<uint32_t> regionMap(std::max<size_t>(count, 1), intoRegion);
    for (uint32_t r = 1; r < count; ++r) {
        const GCRegion &from = regionOf(source, r);
        if (from.kind == GCRegionKind::Dead) {
            continue;
        }
        const uint32_t made = owner.addRegion(from.kind, regionMap[from.parent], mapNode(from.owner), from.index);
        regionMap[r]        = made;
        owner.setRegionResult(made, mapNode(from.result));
        // The kind of value a region's exit hands on is part of the region: a JOIN segment that
        // spreads a stream and a body that hands out a run are read from it, and a copy that left
        // it at the default would run that segment or round as a single value.
        owner.setRegionExit(made, from.exit);
        owner.setRegionOrigin(made, from.origin);
        owner.setRegionAttrs(made, from.attrs);
        owner.setRegionParams(made, from.params);
        owner.setRegionInline(made, from.inlineOf, mapNode(from.callSite), from.inlineName);
        std::vector<gc_node_ref_t> ports;
        for (gc_node_ref_t port : portsOf(source, r)) {
            ports.push_back(mapNode(port));
        }
        owner.setRegionPorts(made, ports);
    }
    // A region's parent is not always made before the region: a join literal builds the
    // receiver's control regions first and the segment region that adopts them after
    // (`visitFollowedBy`), so the parent can have a higher id than the region it holds. Read the
    // parents from the completed map, not from the one being filled, or the earlier regions are
    // attached to `intoRegion` beside their segment instead of inside it.
    for (uint32_t r = 1; r < count; ++r) {
        const GCRegion &from = regionOf(source, r);
        if (from.kind == GCRegionKind::Dead) {
            continue;
        }
        owner.setRegionParent(regionMap[r], regionMap[from.parent]);
    }
    for (gc_node_ref_t ref = 0; ref < sourceToCloned.size(); ++ref) {
        if (skipNodes != nullptr && skipNodes->contains(ref)) {
            continue;
        }
        const gc_node_ref_t cloned = sourceToCloned[ref];
        if (cloned == kInvalidNodeRef) {
            continue;
        }
        const uint32_t target = regionMap[source.nodeRegion(ref)];
        if (target != 0) {
            owner.setNodeRegion(cloned, target);
        }
    }
}

} // namespace

DraftGraphCloneResult cloneRuntimeGraphIntoDraft(
    GraphTransaction &transaction, const GCGraph *sourceGraph, uint32_t intoRegion) {
    auto &owner = transaction.edit();
    ASSERT(sourceGraph != nullptr, "Runtime draft clone requires a non-null source graph.");
    CAMEL_LOG_INFO_S(
        "DraftClone",
        "Clone begin from graph '{}' with {} nodes.",
        sourceGraph->name(),
        sourceGraph->nodeCount());

    // Inline-style clone should preserve the source graph's cross-graph registry.
    // The owner draft may already reference some of them, so GraphDraft keeps the
    // vectors de-duplicated.
    for (const GCGraph *graph : sourceGraph->dependencies()) {
        if (graph != nullptr) {
            owner.addDependency(graph->id());
        }
    }
    for (GraphId graph : sourceGraph->subGraphs()) {
        owner.addSubGraph(graph);
    }
    for (const GCGraph *graph : sourceGraph->staticGraphRefs()) {
        if (graph != nullptr) {
            owner.addStaticGraphRef(graph->id());
        }
    }
    for (const GCGraph *graph : sourceGraph->ruleGraphs()) {
        if (graph != nullptr) {
            owner.addRuleGraphRef(graph->id());
        }
    }
    for (GraphId graph : sourceGraph->lineageRefs()) {
        owner.addLineageRef(graph);
    }
    CAMEL_LOG_INFO_S("DraftClone", "Clone copied cross-graph registries.");

    DraftGraphCloneResult result;
    result.sourceToCloned.assign(sourceGraph->nodeCount(), kInvalidNodeRef);
    const gc_node_ref_t baseId = static_cast<gc_node_ref_t>(owner.nodeSlotCount());
    std::unordered_map<gc_slot_idx_t, gc_slot_idx_t> slotMap;
    std::unordered_map<gc_slot_idx_t, gc_slot_idx_t> staticSlotMap;

    gc_node_ref_t ordinal = 0;
    for (auto it = sourceGraph->nodes().begin(); it != sourceGraph->nodes().end(); ++it) {
        result.sourceToCloned[it.ref()] = static_cast<gc_node_ref_t>(baseId + ordinal);
        ++ordinal;
    }
    CAMEL_LOG_INFO_S("DraftClone", "Clone planned {} node mappings.", ordinal);

    std::vector<std::vector<gc_node_ref_t>> pendingNormInputs;
    std::vector<std::vector<gc_node_ref_t>> pendingWithInputs;
    std::vector<std::vector<gc_node_ref_t>> pendingOrderInputs;
    std::vector<std::vector<gc_node_ref_t>> pendingSyncInputs;
    pendingNormInputs.reserve(sourceGraph->nodeCount());
    pendingWithInputs.reserve(sourceGraph->nodeCount());
    pendingOrderInputs.reserve(sourceGraph->nodeCount());
    pendingSyncInputs.reserve(sourceGraph->nodeCount());
    // The two orderings that are groups of a frozen node's inputs (GCGraph::orderInputsOf,
    // GCGraph::syncInputsOf) travel with the nodes they join: a clone is the same code, so the
    // statements of a copied block keep the chain they were written in
    // (docs/design/effects/edges.cn.md 1.5).
    const auto remappedPreds = [&](std::span<const gc_node_ref_t> sources) {
        std::vector<gc_node_ref_t> preds;
        preds.reserve(sources.size());
        for (const gc_node_ref_t pred : sources) {
            preds.push_back(remapNodeRef(pred, result.sourceToCloned));
        }
        return preds;
    };

    ordinal = 0;
    for (auto it = sourceGraph->nodes().begin(); it != sourceGraph->nodes().end(); ++it) {
        const gc_node_ref_t sourceRef = it.ref();
        const GCNode *sourceNode      = *it;
        ASSERT(sourceNode != nullptr, "Runtime draft clone encountered a null source node.");
        camel::core::type::Type *sourceDataType =
            resolveRuntimeNodeDataType(sourceGraph, sourceNode);
        CAMEL_LOG_INFO_S(
            "DraftClone",
            "Clone create node sourceRef={} kind={}.",
            sourceRef,
            static_cast<int>(sourceNode->kind));

        CAMEL_LOG_INFO_S("DraftClone", "Clone remap inputs for sourceRef={}.", sourceRef);
        const camel::graph::GraphView &sourceView = sourceGraph->view();
        pendingNormInputs.push_back(remapNodeSpan(
            sourceView.inputs(sourceRef, camel::graph::PortGroup::Normal),
            result.sourceToCloned));
        pendingWithInputs.push_back(remapNodeSpan(
            sourceView.inputs(sourceRef, camel::graph::PortGroup::Context),
            result.sourceToCloned));
        const std::vector<camel::graph::NodeRef> orderPreds =
            sourceView.predecessors(sourceRef, camel::graph::EdgeKind::Order);
        const std::vector<camel::graph::NodeRef> syncPreds =
            sourceView.predecessors(sourceRef, camel::graph::EdgeKind::Sync);
        pendingOrderInputs.push_back(remappedPreds(orderPreds));
        pendingSyncInputs.push_back(remappedPreds(syncPreds));
        CAMEL_LOG_INFO_S("DraftClone", "Clone remapped inputs for sourceRef={}.", sourceRef);

        CAMEL_LOG_INFO_S("DraftClone", "Clone payload for sourceRef={}.", sourceRef);
        const std::vector<std::byte> payload =
            clonePayloadBytes(transaction, sourceGraph, sourceRef, result.sourceToCloned);
        CAMEL_LOG_INFO_S(
            "DraftClone",
            "Clone payload ready for sourceRef={} bytes={}.",
            sourceRef,
            payload.size());

        gc_slot_idx_t mappedDataIndex = sourceNode->dataIndex;
        CAMEL_LOG_INFO_S(
            "DraftClone",
            "Clone remap data index for sourceRef={} originalIndex={}.",
            sourceRef,
            mappedDataIndex);
        if (mappedDataIndex > 0) {
            CAMEL_LOG_INFO_S(
                "DraftClone",
                "Clone positive slot remap sourceRef={} dataType={}.",
                sourceRef,
                static_cast<const void *>(sourceDataType));
            auto [it, inserted] = slotMap.try_emplace(mappedDataIndex, 0);
            if (inserted) {
                ASSERT(
                    sourceDataType != nullptr,
                    "Runtime draft clone cannot remap a positive slot without a data type.");
                CAMEL_LOG_INFO_S(
                    "DraftClone",
                    "Clone allocate runtime slot sourceRef={} originalIndex={}.",
                    sourceRef,
                    mappedDataIndex);
                it->second = owner.allocateRuntimeSlot(sourceDataType);
                CAMEL_LOG_INFO_S(
                    "DraftClone",
                    "Clone allocated runtime slot sourceRef={} mappedIndex={}.",
                    sourceRef,
                    it->second);
            }
            mappedDataIndex = it->second;
        } else if (mappedDataIndex < 0) {
            auto [it, inserted] = staticSlotMap.try_emplace(mappedDataIndex, 0);
            if (inserted) {
                const size_t staticIndex = static_cast<size_t>(-mappedDataIndex);
                const auto staticSlots   = sourceGraph->staticSlots();
                const auto *staticTypes  = sourceGraph->staticDataType();
                ASSERT(
                    staticTypes != nullptr && staticIndex < staticSlots.size() &&
                        staticIndex < staticTypes->size(),
                    "Runtime draft clone encountered an out-of-range static slot index.");
                // The graph's value stays the graph's: the new draft's slot holds a count of
                // its own for it (`GraphDraft::holdsStaticSlotCounts`).
                if (owner.holdsStaticSlotCounts()) {
                    retainStaticSlotValue(
                        staticSlots[staticIndex],
                        staticTypes->typeAt(staticIndex));
                }
                const size_t ownerStaticIndex = owner.appendStaticSlot(
                    staticSlots[staticIndex],
                    staticTypes->typeAt(staticIndex));
                ASSERT(
                    ownerStaticIndex <=
                        static_cast<size_t>(std::numeric_limits<gc_slot_idx_t>::max()),
                    "Runtime draft clone static-slot remap exceeds the data-index range.");
                it->second = static_cast<gc_slot_idx_t>(-static_cast<int32_t>(ownerStaticIndex));
            }
            mappedDataIndex = it->second;
        }
        CAMEL_LOG_INFO_S(
            "DraftClone",
            "Clone remapped data index for sourceRef={} mappedIndex={}.",
            sourceRef,
            mappedDataIndex);

        DraftNodeInit init{
            .dataIndex    = mappedDataIndex,
            .dataType     = sourceDataType,
            .kind         = sourceNode->kind,
            .runtimeFlags = sourceNode->flags,
            .origin       = sourceGraph->nodeOrigin(sourceRef),
            .permissions  = sourceGraph->nodePermissions(sourceRef),
            .attrs        = sourceGraph->nodeAttrs(sourceRef),
            .payload      = payload,
        };
        CAMEL_LOG_INFO_S("DraftClone", "Clone addNode for sourceRef={}.", sourceRef);
        const gc_node_ref_t clonedId = owner.addNode(init);
        CAMEL_LOG_INFO_S(
            "DraftClone",
            "Clone created node sourceRef={} -> clonedId={}.",
            sourceRef,
            clonedId);
        ASSERT(
            clonedId == static_cast<gc_node_ref_t>(baseId + ordinal),
            "Runtime draft clone node allocation order diverged from the planned id mapping.");
        result.clonedNodes.push_back(clonedId);
        ++ordinal;
    }
    CAMEL_LOG_INFO_S(
        "DraftClone",
        "Clone created {} nodes, now patching inputs.",
        result.clonedNodes.size());

    for (size_t i = 0; i < result.clonedNodes.size(); ++i) {
        const gc_node_ref_t clonedId = result.clonedNodes[i];
        owner.setNormInputs(clonedId, pendingNormInputs[i]);
        owner.setWithInputs(clonedId, pendingWithInputs[i]);
        owner.setOrderInputs(clonedId, pendingOrderInputs[i]);
        owner.setSyncInputs(clonedId, pendingSyncInputs[i]);
    }
    CAMEL_LOG_INFO_S("DraftClone", "Clone patched cloned node inputs.");

    auto remapGraphRefs = [&](std::span<const gc_node_ref_t> refs,
                              std::vector<gc_node_ref_t> &out) {
        out.clear();
        out.reserve(refs.size());
        for (gc_node_ref_t ref : refs) {
            out.push_back(remapNodeRef(ref, result.sourceToCloned));
        }
    };

    remapGraphRefs(sourceGraph->normPorts(), result.normPorts);
    remapGraphRefs(sourceGraph->withPorts(), result.withPorts);
    remapGraphRefs(sourceGraph->closureNodes(), result.closureNodes);
    result.entryNode  = remapNodeRef(sourceGraph->entryNodeRef(), result.sourceToCloned);
    result.exitNode   = remapNodeRef(sourceGraph->exitNodeRef(), result.sourceToCloned);
    result.outputNode = remapNodeRef(sourceGraph->outputNodeRef(), result.sourceToCloned);
    result.returnNode = remapNodeRef(sourceGraph->returnNodeRef(), result.sourceToCloned);
    result.returnKind = sourceGraph->returnKind();
    CAMEL_LOG_INFO_S("DraftClone", "Clone finished for graph '{}'.", sourceGraph->name());
    adoptRegions(transaction, *sourceGraph, result.sourceToCloned, intoRegion);
    return result;
}

DraftGraphCloneResult cloneRuntimeGraphWhole(GraphTransaction &transaction, const GCGraph *sourceGraph) {
    DraftGraphCloneResult cloned = cloneRuntimeGraphIntoDraft(transaction, sourceGraph);
    auto &draft                  = transaction.edit();
    for (const gc_node_ref_t port : cloned.normPorts) {
        draft.appendNormPort(port);
    }
    for (const gc_node_ref_t port : cloned.withPorts) {
        draft.appendWithPort(port);
    }
    // The captures are ports too: a copy that declared none would bind nothing for a call through
    // its function value.
    for (const gc_node_ref_t port : cloned.closureNodes) {
        draft.appendClosureNode(port);
    }
    if (!cloned.closureNodes.empty() && sourceGraph->closureType() != nullptr) {
        draft.setClosureType(const_cast<camel::core::type::TupleType *>(sourceGraph->closureType()));
    }
    if (cloned.entryNode != kInvalidNodeRef) {
        draft.setEntryNode(cloned.entryNode);
    }
    if (cloned.exitNode != kInvalidNodeRef) {
        draft.setExitNode(cloned.exitNode);
    }
    if (cloned.outputNode != kInvalidNodeRef) {
        draft.setOutputNode(cloned.outputNode);
    }
    if (cloned.returnNode != kInvalidNodeRef) {
        draft.setReturnNode(cloned.returnNode, cloned.returnKind);
    }
    draft.setFlags(sourceGraph->flags());
    // The copy is still the same function, so it keeps what the copied function's exit does with a
    // fault: the flags `setFlags` copied above carry it. Only a transform that makes a different
    // function (a derivative, a split's forward and reverse, `first_with_as_param`) states its own.
    return cloned;
}

namespace {

DraftGraphCloneResult cloneDraftGraphIntoDraftImpl(
    GraphTransaction &target, const GraphTransaction &source, uint32_t intoRegion,
    const DraftGraphCloneOptions *options) {
    auto &owner             = target.edit();
    const auto &sourceDraft = source.graph();
    for (GraphId graph : sourceDraft.dependencies()) {
        owner.addDependency(graph);
    }
    for (GraphId graph : sourceDraft.subGraphs()) {
        owner.addSubGraph(graph);
    }
    for (GraphId graph : sourceDraft.staticGraphRefs()) {
        owner.addStaticGraphRef(graph);
    }
    for (GraphId graph : sourceDraft.ruleGraphs()) {
        owner.addRuleGraphRef(graph);
    }
    for (GraphId graph : sourceDraft.lineageRefs()) {
        owner.addLineageRef(graph);
    }

    DraftGraphCloneResult result;
    result.sourceToCloned.assign(sourceDraft.nodeSlotCount(), kInvalidNodeRef);
    const gc_node_ref_t baseId = static_cast<gc_node_ref_t>(owner.nodeSlotCount());
    std::unordered_map<gc_slot_idx_t, gc_slot_idx_t> slotMap;
    std::unordered_map<gc_slot_idx_t, gc_slot_idx_t> staticSlotMap;

    gc_node_ref_t ordinal = 0;
    for (gc_node_ref_t sourceRef = 0; sourceRef < sourceDraft.nodeSlotCount(); ++sourceRef) {
        if (!sourceDraft.alive(sourceRef)) {
            continue;
        }
        const bool skipped     = options != nullptr && options->skipNodes != nullptr &&
                                 options->skipNodes->contains(sourceRef);
        gc_node_ref_t assigned = kInvalidNodeRef;
        if (options != nullptr && options->nodeTargets != nullptr) {
            const auto found = options->nodeTargets->find(sourceRef);
            if (found != options->nodeTargets->end()) {
                assigned = found->second;
            } else {
                ASSERT(
                    skipped,
                    "Draft graph clone was given target ids for some nodes and none for a node it "
                    "would clone.");
            }
        }
        if (skipped) {
            result.sourceToCloned[sourceRef] = assigned;
            continue;
        }
        if (assigned == kInvalidNodeRef) {
            assigned = static_cast<gc_node_ref_t>(baseId + ordinal);
        }
        result.sourceToCloned[sourceRef] = assigned;
        ++ordinal;
    }

    std::vector<std::vector<gc_node_ref_t>> pendingNormInputs;
    std::vector<std::vector<gc_node_ref_t>> pendingWithInputs;
    std::vector<std::vector<gc_node_ref_t>> pendingOrderInputs;
    std::vector<std::vector<gc_node_ref_t>> pendingSyncInputs;
    pendingNormInputs.reserve(ordinal);
    pendingWithInputs.reserve(ordinal);
    pendingOrderInputs.reserve(ordinal);
    pendingSyncInputs.reserve(ordinal);

    for (gc_node_ref_t sourceRef = 0; sourceRef < sourceDraft.nodeSlotCount(); ++sourceRef) {
        if (options != nullptr && options->skipNodes != nullptr &&
            options->skipNodes->contains(sourceRef)) {
            continue;
        }
        const DraftNodeHeader *sourceNode = sourceDraft.header(sourceRef);
        if (!sourceNode) {
            continue;
        }

        camel::core::type::Type *sourceDataType = resolveDraftNodeDataType(source, sourceRef);
        const camel::graph::GraphView &sourceView = sourceDraft.view();
        pendingNormInputs.push_back(remapNodeSpan(
            sourceView.inputs(sourceRef, camel::graph::PortGroup::Normal),
            result.sourceToCloned));
        pendingWithInputs.push_back(remapNodeSpan(
            sourceView.inputs(sourceRef, camel::graph::PortGroup::Context),
            result.sourceToCloned));
        // The two orderings travel with the nodes they join: the copied statements keep the chain
        // the source block wrote them in (docs/design/effects/edges.cn.md 1.5).
        const std::vector<camel::graph::NodeRef> orderPreds =
            sourceView.predecessors(sourceRef, camel::graph::EdgeKind::Order);
        const std::vector<camel::graph::NodeRef> syncPreds =
            sourceView.predecessors(sourceRef, camel::graph::EdgeKind::Sync);
        pendingOrderInputs.push_back(remapNodeSpan(orderPreds, result.sourceToCloned));
        pendingSyncInputs.push_back(remapNodeSpan(syncPreds, result.sourceToCloned));

        const std::vector<std::byte> payload =
            clonePayloadBytes(target, source, sourceRef, result.sourceToCloned);

        gc_slot_idx_t mappedDataIndex = sourceNode->dataIndex;
        if (mappedDataIndex > 0) {
            auto [it, inserted] = slotMap.try_emplace(mappedDataIndex, 0);
            if (inserted) {
                ASSERT(
                    sourceDataType != nullptr,
                    "Draft graph clone cannot remap a positive slot without a data type.");
                it->second = owner.allocateRuntimeSlot(sourceDataType);
            }
            mappedDataIndex = it->second;
        } else if (mappedDataIndex < 0) {
            auto [it, inserted] = staticSlotMap.try_emplace(mappedDataIndex, 0);
            if (inserted) {
                const size_t staticIndex = static_cast<size_t>(-mappedDataIndex);
                const auto staticSlots   = sourceDraft.staticSlots();
                const auto staticTypes   = sourceDraft.staticSlotTypes();
                ASSERT(
                    staticIndex < staticSlots.size() && staticIndex < staticTypes.size(),
                    "Draft graph clone encountered an out-of-range static slot index.");
                // The source draft keeps its count: the new draft's slot holds a count of its
                // own (`GraphDraft::holdsStaticSlotCounts`).
                if (owner.holdsStaticSlotCounts()) {
                    retainStaticSlotValue(staticSlots[staticIndex], staticTypes[staticIndex]);
                }
                const size_t ownerStaticIndex =
                    owner.appendStaticSlot(staticSlots[staticIndex], staticTypes[staticIndex]);
                ASSERT(
                    ownerStaticIndex <=
                        static_cast<size_t>(std::numeric_limits<gc_slot_idx_t>::max()),
                    "Draft graph clone static-slot remap exceeds the data-index range.");
                it->second = static_cast<gc_slot_idx_t>(-static_cast<int32_t>(ownerStaticIndex));
            }
            mappedDataIndex = it->second;
        }

        DraftNodeInit init{
            .dataIndex    = mappedDataIndex,
            .dataType     = sourceDataType,
            .kind         = sourceNode->kind,
            .runtimeFlags = sourceNode->runtimeFlags,
            .origin       = sourceNode->origin,
            .permissions  = sourceNode->permissions,
            .attrs        = sourceNode->attrs,
            .payload      = payload,
        };
        const gc_node_ref_t plannedId = result.sourceToCloned[sourceRef];
        const gc_node_ref_t clonedId  = owner.addNode(init);
        ASSERT(
            clonedId == plannedId,
            "Draft graph clone node allocation order diverged from the planned id mapping.");
        result.clonedNodes.push_back(clonedId);
    }

    for (size_t i = 0; i < result.clonedNodes.size(); ++i) {
        const gc_node_ref_t clonedId = result.clonedNodes[i];
        owner.setNormInputs(clonedId, pendingNormInputs[i]);
        owner.setWithInputs(clonedId, pendingWithInputs[i]);
        owner.setOrderInputs(clonedId, pendingOrderInputs[i]);
        owner.setSyncInputs(clonedId, pendingSyncInputs[i]);
    }

    auto remapDraftRefs = [&](std::span<const gc_node_ref_t> refs,
                              std::vector<gc_node_ref_t> &out) {
        out.clear();
        out.reserve(refs.size());
        for (gc_node_ref_t ref : refs) {
            out.push_back(remapNodeRef(ref, result.sourceToCloned));
        }
    };

    remapDraftRefs(sourceDraft.normPorts(), result.normPorts);
    remapDraftRefs(sourceDraft.withPorts(), result.withPorts);
    remapDraftRefs(sourceDraft.closureNodes(), result.closureNodes);
    result.entryNode  = remapNodeRef(sourceDraft.entryNode(), result.sourceToCloned);
    result.exitNode   = remapNodeRef(sourceDraft.exitNode(), result.sourceToCloned);
    result.outputNode = remapNodeRef(sourceDraft.outputNode(), result.sourceToCloned);
    result.returnNode = remapNodeRef(sourceDraft.returnNode(), result.sourceToCloned);
    result.returnKind = sourceDraft.returnKind();
    adoptRegions(
        target,
        sourceDraft,
        result.sourceToCloned,
        intoRegion,
        options != nullptr ? options->skipNodes : nullptr);
    return result;
}

} // namespace

DraftGraphCloneResult cloneDraftGraphIntoDraft(
    GraphTransaction &target, const GraphTransaction &source, uint32_t intoRegion) {
    return cloneDraftGraphIntoDraftImpl(target, source, intoRegion, nullptr);
}

DraftGraphCloneResult cloneDraftGraphIntoDraft(
    GraphTransaction &target, const GraphTransaction &source, uint32_t intoRegion,
    const DraftGraphCloneOptions &options) {
    return cloneDraftGraphIntoDraftImpl(target, source, intoRegion, &options);
}

gc_node_ref_t GraphDraft::ensureDraftNode(gc_node_ref_t sourceRef) {
    // Already a draft id: the node is here.
    const gc_node_ref_t present = draftIdOfSourceRef(sourceRef);
    if (present != kInvalidNodeRef) {
        return present;
    }
    // Already a node of this draft, though not yet recorded as the copy of a source ref.
    if (node(sourceRef) != nullptr) {
        return sourceRef;
    }
    const GCGraph *source = baseGraph();
    const std::string graphName =
        source != nullptr ? std::string(source->name()) : std::string("(no source graph)");
    const GCNode *sourceNode = nullptr;
    if (source != nullptr && sourceRef < source->nodeCount()) {
        sourceNode = source->node(sourceRef);
    }
    if (sourceNode != nullptr) {
        GUARD(
            !kindFactsOf(sourceNode->kind).payloadCarriesReferences,
            "ensureDraftNode: the payload of node " + std::to_string(sourceRef) + " of '" +
                graphName +
                "' refers to another node or graph, so it cannot be brought in on its own; bring "
                "the "
                "whole graph in with cloneRuntimeGraphIntoDraft.");
        // Its inputs have to be in the draft already: an edge remapped to `kInvalidNodeRef` would
        // be the same defect in another place.
        const std::array<std::span<const gc_node_ref_t>, 2> inputGroups{
            source->normInputsOf(sourceRef),
            source->withInputsOf(sourceRef)};
        for (const std::span<const gc_node_ref_t> &inputs : inputGroups) {
            for (const gc_node_ref_t input : inputs) {
                GUARD(
                    draftIdOfSourceRef(input) != kInvalidNodeRef,
                    "ensureDraftNode: node " + std::to_string(sourceRef) + " of '" + graphName +
                        "' reads a node that is not in the draft; bring the whole graph in with "
                        "cloneRuntimeGraphIntoDraft.");
            }
        }
        const auto body = source->nodePayloadBytes(sourceRef);
        std::vector<std::byte> payload(body.begin(), body.end());
        camel::core::type::Type *sourceType = resolveRuntimeNodeDataType(source, sourceNode);
        gc_slot_idx_t dataIndex             = sourceNode->dataIndex;
        if (dataIndex > 0) {
            dataIndex = allocateRuntimeSlot(sourceType);
        } else if (dataIndex < 0) {
            const size_t staticIndex = static_cast<size_t>(-dataIndex);
            const auto staticSlots   = source->staticSlots();
            const auto *staticTypes  = source->staticDataType();
            GUARD(
                staticTypes != nullptr && staticIndex < staticSlots.size() &&
                    staticIndex < staticTypes->size(),
                "ensureDraftNode: node " + std::to_string(sourceRef) + " of '" + graphName +
                    "' stands in a static slot that is not there.");
            // The source keeps its count: the slot this draft adds holds one of its own.
            if (holdsStaticSlotCounts()) {
                retainStaticSlotValue(staticSlots[staticIndex], staticTypes->typeAt(staticIndex));
            }
            const size_t ownerStaticIndex =
                appendStaticSlot(staticSlots[staticIndex], staticTypes->typeAt(staticIndex));
            dataIndex = static_cast<gc_slot_idx_t>(-static_cast<int32_t>(ownerStaticIndex));
        }
        DraftNodeInit init{
            .dataIndex    = dataIndex,
            .dataType     = sourceType,
            .kind         = sourceNode->kind,
            .runtimeFlags = sourceNode->flags,
            .origin       = source->nodeOrigin(sourceRef),
            .permissions  = source->nodePermissions(sourceRef),
            .attrs        = source->nodeAttrs(sourceRef),
            .payload      = payload,
        };
        const gc_node_ref_t made = addNode(init);
        std::vector<gc_node_ref_t> norm, with;
        for (const gc_node_ref_t input : source->normInputsOf(sourceRef)) {
            norm.push_back(draftIdOfSourceRef(input));
        }
        for (const gc_node_ref_t input : source->withInputsOf(sourceRef)) {
            with.push_back(draftIdOfSourceRef(input));
        }
        setNormInputs(made, norm);
        setWithInputs(made, with);
        return made;
    }
    // Neither here nor in the graph: the ref belongs to no graph this draft knows, so there is
    // nothing to bring in. That is the caller's mistake and it is reported, not answered empty.
    GUARD(
        false,
        "ensureDraftNode: node " + std::to_string(sourceRef) +
            " is neither in this draft nor in the graph it was made over ('" + graphName + "').");
    return kInvalidNodeRef;
}
} // namespace camel::runtime
