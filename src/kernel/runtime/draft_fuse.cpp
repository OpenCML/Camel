// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/draft_fuse.h"
#include "camel/core/resource_semantics.h"
#include "camel/runtime/draft.h"

#include "camel/core/loop_kind.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/type_agreement.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::runtime {
namespace {

using camel::core::LoopIterableForm;
using Mapping = std::unordered_map<gc_node_ref_t, gc_node_ref_t>;

camel::core::type::Type *declaredType(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr) {
        return nullptr;
    }
    if (header->dataType != nullptr) {
        return header->dataType;
    }
    if (header->dataIndex > 0) {
        const auto types = draft.runtimeSlotTypes();
        if (static_cast<size_t>(header->dataIndex) < types.size()) {
            return types[static_cast<size_t>(header->dataIndex)];
        }
    } else if (header->dataIndex < 0) {
        const auto types   = draft.staticSlotTypes();
        const size_t index = static_cast<size_t>(-header->dataIndex);
        if (index < types.size()) {
            return types[index];
        }
    }
    return nullptr;
}

bool nodeInRegion(const GraphDraft &draft, gc_node_ref_t id, uint32_t region) {
    const DraftNodeHeader *header = draft.header(id);
    return header != nullptr && draft.alive(id) && header->region == region;
}

std::vector<gc_node_ref_t> nodesInRegion(const GraphDraft &draft, uint32_t region) {
    std::vector<gc_node_ref_t> ids;
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (nodeInRegion(draft, id, region)) {
            ids.push_back(id);
        }
    }
    return ids;
}

bool flatRegion(const GraphDraft &draft, uint32_t region) {
    if (region == 0 || region >= draft.regionCount()) {
        return false;
    }
    for (uint32_t inner = 1; inner < draft.regionCount(); ++inner) {
        if (inner == region || draft.region(inner).kind == GCRegionKind::Dead) {
            continue;
        }
        if (draft.regionWithin(inner, region)) {
            return false;
        }
    }
    return true;
}

std::vector<gc_node_ref_t>
ownedNodes(const GraphDraft &draft, gc_node_ref_t loop, const LoopView &view) {
    std::vector<gc_node_ref_t> ids;
    for (const uint32_t region : {view.bodyRegion(), view.condRegion()}) {
        if (region == 0) {
            continue;
        }
        const auto nodes = nodesInRegion(draft, region);
        ids.insert(ids.end(), nodes.begin(), nodes.end());
    }
    const gc_node_ref_t round = view.roundPort();
    if (round != kInvalidNodeRef) {
        ids.push_back(round);
    }
    ids.erase(std::remove(ids.begin(), ids.end(), kInvalidNodeRef), ids.end());
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

bool onlyReadByItself(
    const GraphDraft &draft, const std::vector<gc_node_ref_t> &owned, gc_node_ref_t loop) {
    std::unordered_set<gc_node_ref_t> inside(owned.begin(), owned.end());
    inside.insert(loop);
    for (const gc_node_ref_t id : owned) {
        for (const auto users : {draft.normUsersOf(id), draft.withUsersOf(id)}) {
            for (const gc_node_ref_t user : users) {
                if (inside.find(user) == inside.end()) {
                    return false;
                }
            }
        }
    }
    return true;
}

uint32_t regionIndex(const GraphDraft &draft, uint32_t region) {
    return draft.region(region).index;
}

std::string argName(const camel::core::type::FunctionType *params, size_t index) {
    if (params == nullptr || index >= params->argNamesCount()) {
        return {};
    }
    return std::string(params->argNameAt(index));
}

gc_node_ref_t addPort(
    GraphDraft &draft, camel::core::type::Type *type, uint32_t region, uint32_t name,
    uint64_t origin) {
    if (type == nullptr) {
        throw std::runtime_error("fuse: a fused loop region has a port with no type");
    }
    const gc_slot_idx_t slot = draft.allocateRuntimeSlot(type);
    const gc_node_ref_t id   = draft.addPortNode(type, slot);
    if (region != 0) {
        draft.setNodeRegion(id, region);
    }
    if (name != 0) {
        draft.setNodeName(id, name);
    }
    if (origin != 0) {
        draft.setNodeOrigin(id, origin);
    }
    return id;
}

/// A tuple construction of `members` in the target region: the static template is the shape the
/// fill copies, and the values follow it. A fused body whose state is kept as separate state values
/// folds its next state with this, the one order the loop layout reads.
gc_node_ref_t tupleOf(
    GraphDraft &draft, camel::core::type::Type *type, std::span<const gc_node_ref_t> members,
    uint32_t region) {
    ::Tuple *emptyMembers = ::Tuple::create(members.size(), camel::core::mm::autoSpace());
    const gc_node_ref_t templateNode = draft.materializeStaticValue(
        camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(emptyMembers),
        type);
    const gc_node_ref_t made = draft.addConstruction(type, templateNode, members);
    draft.setNodeRegion(made, region);
    return made;
}

/// Clones a flat region's nodes, remapping their value slots and the ports the caller already
/// mapped. Nodes of other regions the source reads stay exactly as they are (the captures).
class RegionCloner {
  public:
    explicit RegionCloner(GraphDraft &draft) : draft_(draft) {}

    Mapping &mapping() { return map_; }

    /// Copies `source` into `target`; every port of `source` not already in the mapping becomes a
    /// new port in `target`, in the source region's port order.
    void cloneRegion(uint32_t source, uint32_t target, std::vector<gc_node_ref_t> &createdPorts) {
        const auto ports = draft_.regionPortsOf(source);
        std::unordered_set<gc_node_ref_t> portSet(ports.begin(), ports.end());
        for (const gc_node_ref_t sourcePort : ports) {
            if (!map_.contains(sourcePort)) {
                const gc_node_ref_t made = cloneNode(sourcePort, target, true);
                map_[sourcePort]         = made;
                createdPorts.push_back(made);
            }
        }
        for (const gc_node_ref_t sourceNode : nodesInRegion(draft_, source)) {
            if (map_.contains(sourceNode)) {
                continue;
            }
            if (portSet.contains(sourceNode)) {
                throw std::runtime_error("fuse: a region port was not mapped before the nodes");
            }
            (void)cloneNode(sourceNode, target, false);
        }
    }

    void finish() {
        for (const Pending &pending : pending_) {
            patch(
                pending.dst,
                pending.norm,
                pending.with,
                pending.order,
                pending.sync,
                pending.chainPrev);
        }
        pending_.clear();
    }

  private:
    struct Pending {
        gc_node_ref_t dst = kInvalidNodeRef;
        std::vector<gc_node_ref_t> norm;
        std::vector<gc_node_ref_t> with;
        std::vector<gc_node_ref_t> order;
        std::vector<gc_node_ref_t> sync;
        gc_node_ref_t chainPrev = kInvalidNodeRef;
    };

    gc_node_ref_t cloneNode(gc_node_ref_t source, uint32_t target, bool isPort) {
        DraftNodeInit init                  = draft_.nodeInitOf(source);
        const DraftNodeHeader *sourceHeader = draft_.header(source);
        const GCNodeKind sourceKind      = sourceHeader != nullptr ? sourceHeader->kind : init.kind;
        const std::vector<std::byte> payload(init.payload.begin(), init.payload.end());
        Pending pending;
        pending.norm.assign(init.normInputs.begin(), init.normInputs.end());
        pending.with.assign(init.withInputs.begin(), init.withInputs.end());
        pending.order.assign(init.orderInputs.begin(), init.orderInputs.end());
        pending.sync.assign(init.syncInputs.begin(), init.syncInputs.end());
        pending.chainPrev = init.chainPrev;

        camel::core::type::Type *type = init.dataType;
        if (type == nullptr) {
            type = declaredType(draft_, source);
        }
        if (isPort) {
            init.dataIndex = draft_.allocateRuntimeSlot(type);
        } else if (init.dataIndex > 0) {
            const auto found = slotMap_.find(init.dataIndex);
            if (found != slotMap_.end()) {
                init.dataIndex = found->second;
            } else {
                if (type == nullptr) {
                    throw std::runtime_error(
                        "fuse: a fused node reads a value slot whose type is unknown");
                }
                const gc_slot_idx_t slot = draft_.allocateRuntimeSlot(type);
                slotMap_.emplace(init.dataIndex, slot);
                init.dataIndex = slot;
            }
        }
        init.dataType    = type;
        init.kind        = sourceKind;
        init.region      = target;
        init.payload     = payload;
        init.normInputs  = {};
        init.withInputs  = {};
        init.orderInputs = {};
        init.syncInputs  = {};

        const gc_node_ref_t made = draft_.addNode(init);
        map_[source] = made;
        pending.dst  = made;
        pending_.push_back(std::move(pending));
        return made;
    }

    void patch(
        gc_node_ref_t dst, const std::vector<gc_node_ref_t> &norm,
        const std::vector<gc_node_ref_t> &with, const std::vector<gc_node_ref_t> &order,
        const std::vector<gc_node_ref_t> &sync, gc_node_ref_t chainPrev) {
        const auto remap = [this](const std::vector<gc_node_ref_t> &inputs) {
            std::vector<gc_node_ref_t> out;
            out.reserve(inputs.size());
            for (const gc_node_ref_t input : inputs) {
                const auto found = map_.find(input);
                out.push_back(found == map_.end() ? input : found->second);
            }
            return out;
        };
        const std::vector<gc_node_ref_t> newNorm  = remap(norm);
        const std::vector<gc_node_ref_t> newWith  = remap(with);
        const std::vector<gc_node_ref_t> newOrder = remap(order);
        const std::vector<gc_node_ref_t> newSync  = remap(sync);
        gc_node_ref_t newChainPrev                = chainPrev;
        if (chainPrev != kInvalidNodeRef) {
            const auto found = map_.find(chainPrev);
            newChainPrev     = found == map_.end() ? chainPrev : found->second;
        }
        draft_.setNormInputs(dst, newNorm);
        draft_.setWithInputs(dst, newWith);
        draft_.setOrderInputs(dst, newOrder);
        draft_.setSyncInputs(dst, newSync);
        if (newChainPrev != kInvalidNodeRef &&
            std::ranges::find(newSync, newChainPrev) != newSync.end()) {
            draft_.setChainPrev(dst, newChainPrev);
        }
    }

    GraphDraft &draft_;
    Mapping map_;
    std::unordered_map<gc_slot_idx_t, gc_slot_idx_t> slotMap_;
    std::vector<Pending> pending_;
};

/// The non-value nodes a region result ends after: itself when it is a statement or a gate, or
/// the effects its ordering inputs reach when it is a value or a port.
std::vector<gc_node_ref_t>
effectEndpoints(const GraphDraft &draft, gc_node_ref_t result, uint32_t region) {
    std::vector<gc_node_ref_t> endpoints;
    std::unordered_set<gc_node_ref_t> seen;
    std::vector<gc_node_ref_t> work{result};
    while (!work.empty()) {
        const gc_node_ref_t id = work.back();
        work.pop_back();
        if (!seen.insert(id).second || !nodeInRegion(draft, id, region)) {
            continue;
        }
        const DraftNodeHeader *header = draft.header(id);
        if (header == nullptr) {
            continue;
        }
        if (header->kind == GCNodeKind::Data || header->kind == GCNodeKind::Port) {
            for (const gc_node_ref_t input : draft.orderedAfterOf(id)) {
                if (nodeInRegion(draft, input, region)) {
                    work.push_back(input);
                }
            }
            for (const gc_node_ref_t input : draft.waitInputsOf(id)) {
                if (nodeInRegion(draft, input, region)) {
                    work.push_back(input);
                }
            }
        } else {
            endpoints.push_back(id);
        }
    }
    return endpoints;
}

/// The statements a region result waits on, from the order and chain edges only.
std::vector<gc_node_ref_t>
orderRoots(const GraphDraft &draft, gc_node_ref_t result, uint32_t region) {
    std::unordered_set<gc_node_ref_t> seen;
    std::vector<gc_node_ref_t> work{result};
    std::vector<gc_node_ref_t> roots;
    while (!work.empty()) {
        const gc_node_ref_t id = work.back();
        work.pop_back();
        if (!seen.insert(id).second || !nodeInRegion(draft, id, region)) {
            continue;
        }
        bool hasPredecessor = false;
        for (const gc_node_ref_t input : draft.orderedAfterOf(id)) {
            if (nodeInRegion(draft, input, region)) {
                hasPredecessor = true;
                work.push_back(input);
            }
        }
        for (const gc_node_ref_t input : draft.waitInputsOf(id)) {
            if (nodeInRegion(draft, input, region)) {
                hasPredecessor = true;
                work.push_back(input);
            }
        }
        if (!hasPredecessor) {
            roots.push_back(id);
        }
    }
    return roots;
}

gc_node_ref_t mapped(const Mapping &map, gc_node_ref_t source) {
    const auto found = map.find(source);
    return found == map.end() ? kInvalidNodeRef : found->second;
}

void ensureNoOldInputs(
    const GraphDraft &draft, uint32_t region, const std::unordered_set<gc_node_ref_t> &oldNodes) {
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!nodeInRegion(draft, id, region)) {
            continue;
        }
        for (const gc_node_ref_t input : draft.dependenciesOf(id, true)) {
            if (oldNodes.contains(input)) {
                throw std::runtime_error("fuse: a fused region still reads a node it replaced");
            }
        }
    }
}

} // namespace

std::optional<gc_node_ref_t> fuseLoopConsumer(GraphDraft &draft, gc_node_ref_t consumerRef) {
    const DraftNodeHeader *consumerHeader = draft.header(consumerRef);
    if (consumerHeader == nullptr || !draft.alive(consumerRef)) {
        throw std::runtime_error("the node was removed");
    }
    if (consumerHeader->kind != GCNodeKind::Loop) {
        throw std::runtime_error("the node is not a loop");
    }

    const LoopView consumer(draft, consumerRef);
    if (consumer.kind() != camel::core::LoopKind::For &&
        consumer.kind() != camel::core::LoopKind::ForWhile) {
        throw std::runtime_error("the loop has no iteration space");
    }

    const auto consumerNorm = draft.normInputsOf(consumerRef);
    if (consumerNorm.empty()) {
        return std::nullopt;
    }
    const gc_node_ref_t producerRef       = consumerNorm.front();
    const DraftNodeHeader *producerHeader = draft.header(producerRef);
    if (producerHeader == nullptr || !draft.alive(producerRef) ||
        producerHeader->kind != GCNodeKind::Loop || producerRef == consumerRef) {
        return std::nullopt;
    }
    // The producer and the consumer have to stand in one control region. Inline, Block and Atomic
    // regions only record where their code came from; a producer that a call handed back lives in
    // the inline region of that call while its consumer stands in the caller's region, and they are
    // still the same loop pair. `controlRegionOf` is the reading of that rule the region checks and
    // the layout use; the fused loop takes the consumer's place and its bodies are rebuilt there.
    if (controlRegionOf(draft, producerRef) != controlRegionOf(draft, consumerRef)) {
        return std::nullopt;
    }

    const LoopView producer(draft, producerRef);
    const auto producerNorm       = draft.normInputsOf(producerRef);
    const GCLoopBody producerBody = draft.loopGraphsOf(producerRef);
    const GCLoopBody consumerBody = draft.loopGraphsOf(consumerRef);
    const size_t cs               = consumer.stateCount();
    if (consumerNorm.size() != cs + 1 || consumerBody.iterableForm != LoopIterableForm::Array) {
        return std::nullopt;
    }
    if (producer.collectionCount() != 0) {
        return std::nullopt;
    }
    camel::core::type::Type *producerType = producerHeader->dataType;
    if (producerType == nullptr || producerType->code() != camel::core::type::TypeCode::Stream) {
        return std::nullopt;
    }
    camel::core::type::Type *const producerStateType =
        static_cast<const camel::core::type::StreamType *>(producerType)->elemType();
    if (producer.bodyRegion() == 0 || consumer.bodyRegion() == 0) {
        return std::nullopt;
    }
    if (!flatRegion(draft, producer.bodyRegion()) ||
        (producer.condRegion() != 0 && !flatRegion(draft, producer.condRegion())) ||
        !flatRegion(draft, consumer.bodyRegion()) ||
        (consumer.condRegion() != 0 && !flatRegion(draft, consumer.condRegion()))) {
        return std::nullopt;
    }

    const gc_node_ref_t producerResult = producer.bodyResult();
    const gc_node_ref_t consumerResult = consumer.bodyResult();
    if (!nodeInRegion(draft, producerResult, producer.bodyRegion()) ||
        !nodeInRegion(draft, consumerResult, consumer.bodyRegion())) {
        return std::nullopt;
    }
    if (producer.condRegion() != 0 &&
        !nodeInRegion(draft, producer.condResult(), producer.condRegion())) {
        return std::nullopt;
    }
    if (consumer.condRegion() != 0 &&
        !nodeInRegion(draft, consumer.condResult(), consumer.condRegion())) {
        return std::nullopt;
    }
    const auto consumerElement = consumer.bodyElementParam();
    if (!consumerElement.has_value() ||
        !nodeInRegion(draft, *consumerElement, consumer.bodyRegion())) {
        return std::nullopt;
    }
    const gc_node_ref_t producerRound = producer.roundPort();
    const gc_node_ref_t consumerRound = consumer.roundPort();
    if (producerRound == kInvalidNodeRef || consumerRound == kInvalidNodeRef ||
        draft.header(producerRound) == nullptr || draft.header(consumerRound) == nullptr) {
        return std::nullopt;
    }

    const size_t ps   = producer.stateCount();
    const bool shape1 = ps == 0;
    const bool shape2 = ps > 0 && cs == 0;
    const bool shape3 = ps > 0 && cs > 0;
    if (!shape1 && !shape2 && !shape3) {
        return std::nullopt;
    }

    camel::core::type::Type *consumerStateType = nullptr;
    if (shape3) {
        if (producer.kind() != camel::core::LoopKind::While ||
            consumer.kind() != camel::core::LoopKind::For || producer.condRegion() == 0 ||
            consumer.condRegion() != 0 || producer.collectionCount() != 0 ||
            consumer.collectionCount() != 0 || producerNorm.size() != ps) {
            return std::nullopt;
        }
        if (consumerHeader->dataType == nullptr ||
            consumerHeader->dataType->code() != camel::core::type::TypeCode::Stream) {
            return std::nullopt;
        }
        consumerStateType =
            static_cast<const camel::core::type::StreamType *>(consumerHeader->dataType)
                ->elemType();
        if (consumerStateType == nullptr ||
            draft.regionExit(producer.bodyRegion()) != GCRegionExit::Value ||
            draft.regionExit(consumer.bodyRegion()) != GCRegionExit::Value ||
            !typesCompatible(
                declaredType(draft, producerResult),
                declaredType(draft, *consumerElement))) {
            return std::nullopt;
        }
        // A stream the graph hands out carries the terminal a reader can still ask for; the
        // projection below hands on the consumer's positions only, so a consumer the graph returns
        // or a JOIN receives as a segment keeps both loops until the terminal is carried too.
        if (draft.outputNode() == consumerRef || draft.returnNode() == consumerRef ||
            draft.exitNode() == consumerRef) {
            return std::nullopt;
        }
        for (uint32_t region = draft.nodeRegion(consumerRef); region != 0;
             region          = draft.region(region).parent) {
            if (draft.region(region).kind == GCRegionKind::JoinSegment) {
                return std::nullopt;
            }
        }
        // One layer: a loop that reads this consumer's value is another layer's consumer and is
        // left for the shape that handles chains.
        for (const auto users : {draft.normUsersOf(consumerRef), draft.withUsersOf(consumerRef)}) {
            for (const gc_node_ref_t user : users) {
                const DraftNodeHeader *userHeader = draft.header(user);
                if (userHeader != nullptr && userHeader->kind == GCNodeKind::Loop) {
                    return std::nullopt;
                }
            }
        }
    }

    if (shape1) {
        if (producer.condRegion() != 0 || producerNorm.size() != 1 ||
            producerBody.iterableForm != LoopIterableForm::Array) {
            return std::nullopt;
        }
        if (cs == 0 && consumer.collectionCount() == 0) {
            return std::nullopt;
        }
        const auto producerElement = producer.bodyElementParam();
        if (!producerElement.has_value() ||
            !nodeInRegion(draft, *producerElement, producer.bodyRegion())) {
            return std::nullopt;
        }
        if (draft.regionExit(producer.bodyRegion()) != GCRegionExit::Value) {
            return std::nullopt;
        }
        if (draft.regionExit(consumer.bodyRegion()) != GCRegionExit::Value &&
            draft.regionExit(consumer.bodyRegion()) != GCRegionExit::Spread) {
            return std::nullopt;
        }
        if (!typesCompatible(
                declaredType(draft, producerResult),
                declaredType(draft, *consumerElement))) {
            return std::nullopt;
        }
    } else if (shape2) {
        if (consumer.condRegion() != 0 || consumer.collectionCount() != 0) {
            return std::nullopt;
        }
        if (!draft.normUsersOf(consumerRef).empty() || !draft.withUsersOf(consumerRef).empty() ||
            draft.namesNode(consumerRef)) {
            return std::nullopt;
        }
        if (draft.regionExit(producer.bodyRegion()) != GCRegionExit::Value) {
            return std::nullopt;
        }
    }

    const std::vector<gc_node_ref_t> producerOwned = ownedNodes(draft, producerRef, producer);
    const std::vector<gc_node_ref_t> consumerOwned = ownedNodes(draft, consumerRef, consumer);
    if (!onlyReadByItself(draft, consumerOwned, consumerRef)) {
        return std::nullopt;
    }
    if (!onlyReadByItself(draft, producerOwned, producerRef)) {
        return std::nullopt;
    }

    const std::vector<gc_node_ref_t> producerEndpoints =
        effectEndpoints(draft, producerResult, producer.bodyRegion());
    std::vector<gc_node_ref_t> consumerEndpoints;
    if (consumer.bodyRegion() != 0) {
        consumerEndpoints = effectEndpoints(draft, consumerResult, consumer.bodyRegion());
    }
    // Shape two drops the consumer body when it has no effect the result waits on; its value is
    // not read, and its pure nodes would end as unread nodes of the fused region. The other shapes
    // keep the consumer's value, so its body stays: the fused loop's value has to carry it.
    const bool cloneConsumerBody = shape1 || shape3 || !consumerEndpoints.empty();

    // Copying the headers, because adding the new loop and its regions may move the header table
    // the pointers above point into.
    const uint32_t consumerName   = consumerHeader->name;
    const uint64_t consumerOrigin = consumerHeader->origin;
    const camel::core::sem::PermissionMask fusedPermissions =
        producerHeader->permissions | consumerHeader->permissions;
    const uint32_t fusedAttrs = producerHeader->attrs | consumerHeader->attrs;
    const uint8_t fusedFlags =
        static_cast<uint8_t>(producerHeader->runtimeFlags | consumerHeader->runtimeFlags);
    // A stateful producer over an effect-only consumer is a plain loop whose value no one reads:
    // the producer's state value, not its stream, so the rounds run instead of standing as a
    // stream recipe. The stateless-producer shape keeps the value the consumer hands on. The
    // stateful-producer / stateful-consumer shape hands out the round's producer state and
    // consumer state together; an EACH projection below keeps the consumer's own value.
    camel::core::type::Type *fusedType      = nullptr;
    camel::core::type::Type *fusedStateType = nullptr;
    std::vector<camel::core::type::Type *> fusedStateTypes;
    if (shape2) {
        fusedType = producerStateType;
    } else if (shape3) {
        fusedStateTypes.reserve(ps + cs);
        for (size_t j = 0; j < ps; ++j) {
            fusedStateTypes.push_back(producer.stateType(j));
        }
        for (size_t j = 0; j < cs; ++j) {
            fusedStateTypes.push_back(consumer.stateType(j));
        }
        camel::core::type::Type *const stateTuple =
            camel::core::type::TupleType::create(fusedStateTypes);
        fusedStateType = stateTuple;
        // Pulling the fused loop's stream runs both rounds, so the stream it hands out reaches
        // what pulling the producer's stream and the consumer's stream each reaches. A side
        // whose stream is still open leaves the union open.
        const auto *producerStream =
            static_cast<const camel::core::type::StreamType *>(producerType);
        const auto *consumerStream =
            static_cast<const camel::core::type::StreamType *>(consumerHeader->dataType);
        fusedType = camel::core::type::StreamType::create(
            stateTuple,
            camel::core::sem::both(producerStream->resources(), consumerStream->resources()),
            stateTuple);
    } else {
        fusedType = consumerHeader->dataType;
    }
    if (fusedType == nullptr) {
        return std::nullopt;
    }

    const uint32_t targetRegion = draft.nodeRegion(consumerRef);
    const auto undoMark         = draft.beginUndo();
    try {
        GCLoopBody fusedBody = shape2 ? producerBody : consumerBody;
        if (shape1) {
            fusedBody.iterableForm = producerBody.iterableForm;
        } else if (shape3) {
            fusedBody = producerBody;
        }
        const gc_node_ref_t newLoop = draft.addLoopNode(fusedBody, fusedType, 0);
        draft.setNodeRegion(newLoop, targetRegion);
        draft.setNodeName(newLoop, shape3 ? 0 : consumerName);
        draft.setNodeOrigin(newLoop, consumerOrigin);
        draft.setNodePermissions(newLoop, fusedPermissions);
        draft.setNodeAttrs(newLoop, fusedAttrs);
        draft.setNodeRuntimeFlags(newLoop, fusedFlags);

        const uint32_t sourceConditionRegion =
            (shape2 || shape3) ? producer.condRegion() : consumer.condRegion();
        const uint32_t sourceConditionResult =
            (shape2 || shape3) ? producer.condResult() : consumer.condResult();
        const uint32_t bodySourceRegion =
            (shape2 || shape3) ? producer.bodyRegion() : consumer.bodyRegion();
        const gc_node_ref_t roundSource = shape3 ? producerRound : consumerRound;
        const gc_node_ref_t newRound    = addPort(
            draft,
            declaredType(draft, roundSource),
            targetRegion,
            draft.nodeName(roundSource),
            draft.nodeOrigin(roundSource));

        const uint32_t newBodyRegion = draft.addRegion(
            draft.region(bodySourceRegion).kind,
            targetRegion,
            newLoop,
            regionIndex(draft, bodySourceRegion));
        const uint32_t newCondRegion = sourceConditionRegion == 0
                                           ? 0
                                           : draft.addRegion(
                                                 draft.region(sourceConditionRegion).kind,
                                                 targetRegion,
                                                 newLoop,
                                                 regionIndex(draft, sourceConditionRegion));

        RegionCloner bodyCloner(draft);
        bodyCloner.mapping()[producerRound] = newRound;
        bodyCloner.mapping()[consumerRound] = newRound;

        std::vector<gc_node_ref_t> newBodyPorts;
        gc_node_ref_t newElementPort = kInvalidNodeRef;
        if (shape1) {
            const auto producerElement = producer.bodyElementParam();
            newElementPort             = addPort(
                draft,
                declaredType(draft, *producerElement),
                newBodyRegion,
                draft.nodeName(*producerElement),
                draft.nodeOrigin(*producerElement));
            bodyCloner.mapping()[*producerElement] = newElementPort;
        }
        if (shape3) {
            // The fused body keeps the producer and consumer states side by side: the producer's
            // states first, the consumer's after them, so both bodies' state ports keep their
            // meaning without reading a tuple apart.
            for (size_t j = 0; j < ps; ++j) {
                const gc_node_ref_t sourceState = producer.bodyStateParam(j);
                const gc_node_ref_t statePort   = addPort(
                    draft,
                    producer.stateType(j),
                    newBodyRegion,
                    draft.nodeName(sourceState),
                    draft.nodeOrigin(sourceState));
                bodyCloner.mapping()[sourceState] = statePort;
                newBodyPorts.push_back(statePort);
            }
            for (size_t j = 0; j < cs; ++j) {
                const gc_node_ref_t sourceState = consumer.bodyStateParam(j);
                const gc_node_ref_t statePort   = addPort(
                    draft,
                    consumer.stateType(j),
                    newBodyRegion,
                    draft.nodeName(sourceState),
                    draft.nodeOrigin(sourceState));
                bodyCloner.mapping()[sourceState] = statePort;
                newBodyPorts.push_back(statePort);
            }
        }

        std::vector<gc_node_ref_t> createdProducerPorts;
        bodyCloner.cloneRegion(producer.bodyRegion(), newBodyRegion, createdProducerPorts);

        const gc_node_ref_t clonedProducerResult = mapped(bodyCloner.mapping(), producerResult);
        if (clonedProducerResult == kInvalidNodeRef) {
            throw std::runtime_error("fuse: the producer's body result was not copied");
        }
        if (shape3 && !createdProducerPorts.empty()) {
            throw std::runtime_error("fuse: the producer's body kept a port it was not given");
        }

        if (shape1) {
            newBodyPorts.push_back(newElementPort);
            for (size_t j = 0; j < cs; ++j) {
                const gc_node_ref_t sourceState = consumer.bodyStateParam(j);
                const gc_node_ref_t statePort   = addPort(
                    draft,
                    consumer.stateType(j),
                    newBodyRegion,
                    draft.nodeName(sourceState),
                    draft.nodeOrigin(sourceState));
                bodyCloner.mapping()[sourceState] = statePort;
                newBodyPorts.push_back(statePort);
            }
        } else if (!shape3) {
            newBodyPorts = createdProducerPorts;
        }

        if (cloneConsumerBody) {
            bodyCloner.mapping()[*consumerElement] = clonedProducerResult;
            std::vector<gc_node_ref_t> createdConsumerPorts;
            bodyCloner.cloneRegion(consumer.bodyRegion(), newBodyRegion, createdConsumerPorts);
            if (!createdConsumerPorts.empty()) {
                throw std::runtime_error("fuse: the consumer body kept a port it was not given");
            }
        }
        bodyCloner.finish();

        const gc_node_ref_t clonedConsumerResult =
            cloneConsumerBody ? mapped(bodyCloner.mapping(), consumerResult) : kInvalidNodeRef;
        if (cloneConsumerBody && clonedConsumerResult == kInvalidNodeRef) {
            throw std::runtime_error("fuse: the consumer's body result was not copied");
        }

        gc_node_ref_t fusedValue = shape2 ? clonedProducerResult : clonedConsumerResult;
        if (shape3) {
            std::vector<gc_node_ref_t> components;
            components.reserve(ps + cs);
            const auto appendStateComponents =
                [&](const LoopView &view, size_t count, const char *who) {
                    const gc_node_ref_t whole = mapped(bodyCloner.mapping(), view.nextState());
                    if (whole == kInvalidNodeRef) {
                        throw std::runtime_error(
                            std::format("fuse: the {} next state was not copied", who));
                    }
                    if (count == 1) {
                        components.push_back(whole);
                        return;
                    }
                    for (size_t j = 0; j < count; ++j) {
                        const gc_node_ref_t read = draft.addMemberReadNode(view.stateType(j), j);
                        draft.setNodeRegion(read, newBodyRegion);
                        draft.setNormInputs(read, std::span<const gc_node_ref_t>(&whole, 1));
                        components.push_back(read);
                    }
                };
            appendStateComponents(producer, ps, "producer's");
            appendStateComponents(consumer, cs, "consumer's");
            if (fusedStateType == nullptr) {
                throw std::runtime_error("fuse: the fused state has no type");
            }
            fusedValue = tupleOf(draft, fusedStateType, components, newBodyRegion);
        }
        if (fusedValue == kInvalidNodeRef) {
            throw std::runtime_error("fuse: the fused body has no value");
        }

        // Every producer effect is before every consumer effect. The producer's wait endpoints
        // are the last statements its body result follows; the consumer's order roots are the
        // first statements its own result follows, so ordering a root after an endpoint orders
        // the whole consumer chain after the producer's work.
        std::vector<gc_node_ref_t> producerBarriers;
        for (const gc_node_ref_t endpoint : producerEndpoints) {
            const gc_node_ref_t target = mapped(bodyCloner.mapping(), endpoint);
            if (target != kInvalidNodeRef) {
                producerBarriers.push_back(target);
            }
        }
        if (cloneConsumerBody) {
            const std::vector<gc_node_ref_t> roots =
                orderRoots(draft, consumerResult, consumer.bodyRegion());
            for (const gc_node_ref_t root : roots) {
                const gc_node_ref_t rootTarget = mapped(bodyCloner.mapping(), root);
                if (rootTarget == kInvalidNodeRef ||
                    draft.header(rootTarget)->kind == GCNodeKind::Port ||
                    draft.header(rootTarget)->kind == GCNodeKind::Data) {
                    continue;
                }
                for (const gc_node_ref_t barrier : producerBarriers) {
                    if (barrier != rootTarget) {
                        draft.appendInput(DraftEdgeKind::Order, rootTarget, barrier);
                    }
                }
            }
        }

        const gc_node_ref_t value = fusedValue;
        std::vector<gc_node_ref_t> waits;
        for (const gc_node_ref_t endpoint : producerEndpoints) {
            const gc_node_ref_t target = mapped(bodyCloner.mapping(), endpoint);
            if (target != kInvalidNodeRef && target != value &&
                draft.header(target)->kind != GCNodeKind::Data &&
                draft.header(target)->kind != GCNodeKind::Port) {
                waits.push_back(target);
            }
        }
        if (cloneConsumerBody) {
            for (const gc_node_ref_t endpoint : consumerEndpoints) {
                const gc_node_ref_t target = mapped(bodyCloner.mapping(), endpoint);
                if (target != kInvalidNodeRef && target != value &&
                    draft.header(target)->kind != GCNodeKind::Data &&
                    draft.header(target)->kind != GCNodeKind::Port) {
                    waits.push_back(target);
                }
            }
        }
        std::sort(waits.begin(), waits.end());
        waits.erase(std::unique(waits.begin(), waits.end()), waits.end());

        gc_node_ref_t bodyResult = value;
        if (!waits.empty()) {
            const gc_node_ref_t gate = draft.addGateNode(declaredType(draft, value), 0);
            draft.setNodeRegion(gate, newBodyRegion);
            draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&value, 1));
            bool waited = false;
            for (const gc_node_ref_t wait : waits) {
                waited = draft.appendWait(gate, wait) || waited;
            }
            if (!waited) {
                draft.eraseNode(gate);
            } else {
                bodyResult = gate;
            }
        }

        // Region records: body and condition, their ports, parameters and exit.
        draft.setRegionPorts(newBodyRegion, newBodyPorts);
        if (shape1) {
            const auto *producerParams = draft.region(producer.bodyRegion()).params;
            const auto *consumerParams = draft.region(consumer.bodyRegion()).params;
            camel::core::type::FunctionTypeFactory params;
            params.addNormArg(
                argName(producerParams, 0),
                declaredType(draft, newBodyPorts.front()),
                false);
            for (size_t j = 0; j < cs; ++j) {
                params.addNormArg(argName(consumerParams, j + 1), consumer.stateType(j), false);
            }
            params.setExitType(
                consumerParams != nullptr ? consumerParams->exitType()
                                          : camel::core::type::Type::Void());
            draft.setRegionParams(newBodyRegion, params.build());
            draft.setRegionOrigin(newBodyRegion, draft.region(consumer.bodyRegion()).origin);
            draft.setRegionAttrs(newBodyRegion, draft.region(consumer.bodyRegion()).attrs);
            draft.setRegionExit(newBodyRegion, draft.region(consumer.bodyRegion()).exit);
        } else if (shape3) {
            const auto *producerParams = draft.region(producer.bodyRegion()).params;
            const auto *consumerParams = draft.region(consumer.bodyRegion()).params;
            camel::core::type::FunctionTypeFactory params;
            for (size_t j = 0; j < ps; ++j) {
                params.addNormArg(argName(producerParams, j), producer.stateType(j), false);
            }
            for (size_t j = 0; j < cs; ++j) {
                params.addNormArg(argName(consumerParams, j), consumer.stateType(j), false);
            }
            params.setExitType(
                producerParams != nullptr ? producerParams->exitType()
                                          : camel::core::type::Type::Void());
            draft.setRegionParams(newBodyRegion, params.build());
            draft.setRegionOrigin(newBodyRegion, draft.region(producer.bodyRegion()).origin);
            draft.setRegionAttrs(newBodyRegion, draft.region(producer.bodyRegion()).attrs);
            draft.setRegionExit(newBodyRegion, draft.region(producer.bodyRegion()).exit);
        } else {
            draft.setRegionParams(newBodyRegion, draft.region(producer.bodyRegion()).params);
            draft.setRegionOrigin(newBodyRegion, draft.region(producer.bodyRegion()).origin);
            draft.setRegionAttrs(newBodyRegion, draft.region(producer.bodyRegion()).attrs);
            draft.setRegionExit(newBodyRegion, draft.region(producer.bodyRegion()).exit);
        }
        draft.setRegionResult(newBodyRegion, bodyResult);

        gc_node_ref_t newCondResult = kInvalidNodeRef;
        if (newCondRegion != 0) {
            std::vector<gc_node_ref_t> createdCondPorts;
            RegionCloner condCloner(draft);
            condCloner.mapping()[producerRound] = newRound;
            condCloner.mapping()[consumerRound] = newRound;
            std::vector<gc_node_ref_t> conditionPorts;
            if (shape3) {
                // The condition sees both states. The producer's condition reads the producer's
                // states through the ports it already had; the consumer's states are extra ports
                // it does not read, kept so the condition has one entry per state.
                for (size_t j = 0; j < ps; ++j) {
                    const gc_node_ref_t sourceState = producer.condStateParam(j);
                    const gc_node_ref_t statePort   = addPort(
                        draft,
                        producer.stateType(j),
                        newCondRegion,
                        draft.nodeName(sourceState),
                        draft.nodeOrigin(sourceState));
                    condCloner.mapping()[sourceState] = statePort;
                    conditionPorts.push_back(statePort);
                }
                for (size_t j = 0; j < cs; ++j) {
                    const gc_node_ref_t sourceState = consumer.bodyStateParam(j);
                    const gc_node_ref_t statePort   = addPort(
                        draft,
                        consumer.stateType(j),
                        newCondRegion,
                        draft.nodeName(sourceState),
                        draft.nodeOrigin(sourceState));
                    conditionPorts.push_back(statePort);
                }
            }
            condCloner.cloneRegion(sourceConditionRegion, newCondRegion, createdCondPorts);
            condCloner.finish();
            newCondResult = mapped(condCloner.mapping(), sourceConditionResult);
            if (newCondResult == kInvalidNodeRef) {
                throw std::runtime_error("fuse: the condition result was not copied");
            }
            if (shape3) {
                if (!createdCondPorts.empty()) {
                    throw std::runtime_error("fuse: the condition kept a port it was not given");
                }
                const auto *producerParams = draft.region(producer.condRegion()).params;
                const auto *consumerParams = draft.region(consumer.bodyRegion()).params;
                camel::core::type::FunctionTypeFactory params;
                for (size_t j = 0; j < ps; ++j) {
                    params.addNormArg(argName(producerParams, j), producer.stateType(j), false);
                }
                for (size_t j = 0; j < cs; ++j) {
                    params.addNormArg(argName(consumerParams, j), consumer.stateType(j), false);
                }
                params.setExitType(
                    producerParams != nullptr ? producerParams->exitType()
                                              : camel::core::type::Type::Bool());
                draft.setRegionPorts(newCondRegion, conditionPorts);
                draft.setRegionParams(newCondRegion, params.build());
            } else {
                draft.setRegionPorts(newCondRegion, createdCondPorts);
                draft.setRegionParams(newCondRegion, draft.region(sourceConditionRegion).params);
            }
            draft.setRegionOrigin(newCondRegion, draft.region(sourceConditionRegion).origin);
            draft.setRegionAttrs(newCondRegion, draft.region(sourceConditionRegion).attrs);
            draft.setRegionExit(newCondRegion, draft.region(sourceConditionRegion).exit);
            draft.setRegionResult(newCondRegion, newCondResult);
        }

        std::unordered_set<gc_node_ref_t> oldNodes(producerOwned.begin(), producerOwned.end());
        oldNodes.insert(consumerOwned.begin(), consumerOwned.end());
        ensureNoOldInputs(draft, newBodyRegion, oldNodes);
        if (newCondRegion != 0) {
            ensureNoOldInputs(draft, newCondRegion, oldNodes);
        }

        std::vector<gc_node_ref_t> normInputs;
        if (shape2) {
            normInputs.assign(producerNorm.begin(), producerNorm.end());
        } else if (shape3) {
            for (size_t j = 0; j < ps; ++j) {
                normInputs.push_back(producer.initialState(j));
            }
            for (size_t j = 0; j < cs; ++j) {
                normInputs.push_back(consumer.initialState(j));
            }
        } else {
            const auto iterable = producer.iterable();
            if (!iterable.has_value()) {
                throw std::runtime_error("fuse: the producer has no iteration space");
            }
            normInputs.push_back(*iterable);
            for (size_t j = 0; j < cs; ++j) {
                normInputs.push_back(consumer.initialState(j));
            }
        }
        std::vector<gc_node_ref_t> withInputs{bodyResult};
        if (newCondRegion != 0) {
            withInputs.push_back(newCondResult);
        }
        withInputs.push_back(newRound);
        draft.setNormInputs(newLoop, normInputs);
        draft.setWithInputs(newLoop, withInputs);

        gc_node_ref_t newEach = kInvalidNodeRef;
        if (shape3) {
            // The loop hands out `(producer state, consumer state)` round by round. The consumer's
            // readers expect only its own state, so an EACH over that stream projects the consumer
            // half out; the consumer's value keeps its type and reading it does not change.
            newEach = draft.addEachNode(
                GCEachBody{.join = EachJoin::Collect, .spaceForm = 0},
                consumerHeader->dataType);
            draft.setNodeRegion(newEach, targetRegion);
            draft.setNodeName(newEach, consumerName);
            draft.setNodeOrigin(newEach, consumerOrigin);
            draft.setNodePermissions(newEach, consumerHeader->permissions);
            const uint32_t eachBodyRegion =
                draft.addRegion(GCRegionKind::EachBody, targetRegion, newEach, 1);
            const gc_node_ref_t elementPort = addPort(draft, fusedStateType, eachBodyRegion, 0, 0);
            std::vector<gc_node_ref_t> projected;
            projected.reserve(cs);
            for (size_t j = 0; j < cs; ++j) {
                const gc_node_ref_t read =
                    draft.addMemberReadNode(consumer.stateType(j), static_cast<uint32_t>(ps + j));
                draft.setNodeRegion(read, eachBodyRegion);
                draft.setNormInputs(read, std::span<const gc_node_ref_t>(&elementPort, 1));
                projected.push_back(read);
            }
            gc_node_ref_t projection = projected.front();
            if (cs > 1) {
                projection = tupleOf(draft, consumerStateType, projected, eachBodyRegion);
            }
            draft.setRegionPorts(eachBodyRegion, std::span<const gc_node_ref_t>(&elementPort, 1));
            camel::core::type::FunctionTypeFactory projectionParams;
            projectionParams.addNormArg("$element", fusedStateType, false);
            projectionParams.setExitType(camel::core::type::Type::Void());
            draft.setRegionParams(eachBodyRegion, projectionParams.build());
            draft.setRegionOrigin(eachBodyRegion, consumerOrigin);
            draft.setRegionExit(eachBodyRegion, GCRegionExit::Value);
            draft.setRegionResult(eachBodyRegion, projection);
            const gc_node_ref_t eachCount =
                addPort(draft, camel::core::type::Type::Int64(), 0, 0, 0);
            draft.setNormInputs(newEach, std::span<const gc_node_ref_t>(&newLoop, 1));
            const std::vector<gc_node_ref_t> eachWith{projection, eachCount};
            draft.setWithInputs(newEach, eachWith);
        }

        draft.takeStatementPlace(consumerRef, newLoop);
        draft.replaceCompletionRefs(consumerRef, newLoop);
        if (shape3) {
            draft.replaceAllValueUses(consumerRef, newEach);
            if (draft.outputNode() == consumerRef) {
                draft.setOutputNode(newEach);
            }
            if (draft.exitNode() == consumerRef) {
                draft.setExitNode(newEach);
            }
            if (draft.returnNode() == consumerRef) {
                draft.setReturnNode(newEach, draft.returnKind());
            }
            for (uint32_t region = 0; region < draft.regionCount(); ++region) {
                if (draft.region(region).result == consumerRef) {
                    draft.setRegionResult(region, newEach);
                }
            }
        } else {
            draft.replaceAllValueUses(consumerRef, newLoop);
        }
        draft.eraseNode(consumerRef);

        // The producer a call handed back is the result of the call's transparent Inline region.
        // That provenance name would keep the old producer and its effects alive after its consumer
        // is fused away, beside the round that now carries the same effects; hand the inline result
        // to the fused loop so the old producer's bodies can be erased.
        for (uint32_t region = 1; region < draft.regionCount(); ++region) {
            if (draft.region(region).kind == GCRegionKind::Inline &&
                draft.region(region).result == producerRef) {
                draft.setRegionResult(region, newLoop);
            }
        }

        const bool producerKept = draft.namesNode(producerRef) ||
                                  !draft.normUsersOf(producerRef).empty() ||
                                  !draft.withUsersOf(producerRef).empty();
        if (!producerKept) {
            draft.eraseNode(producerRef);
        }

        if (!draft.eraseUnreadNodes(consumerOwned)) {
            throw std::runtime_error("fuse: the consumer's region could not be taken out");
        }
        if (!producerKept && !draft.eraseUnreadNodes(producerOwned)) {
            throw std::runtime_error("fuse: the producer's region could not be taken out");
        }

        draft.endUndo();
        return newLoop;
    } catch (...) {
        draft.rollbackTo(undoMark);
        draft.endUndo();
        throw;
    }
}

} // namespace camel::runtime
