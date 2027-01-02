// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime graph allocation, native payload storage, and payload accessors.
 *
 * This file targets
 * the final runtime layout rather than the earlier
 * bridge-style node-record arrays. The payload
 * keeps one variable-length node
 * blob, one unified edge arena, and a compact branch-arm arena.
 */

#include "camel/runtime/graph.h"
#include "camel/facts/arrangeable.h"
#include "camel/facts/chain_place.h"
#include "camel/facts/control_regions.h"
#include "camel/facts/facts.h"
#include "camel/graph/draft_view.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/graph/graph_placement.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/fact_slots.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_flags.h"
#include "camel/runtime/graph_limits.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/region_roots.h"
#include "camel/runtime/resources.h"
#include "closure_programs.h"
#include "graph/node_kind_table.h"
#include "runtime/graph_build.h"

#include "camel/core/context/frame.h"
#include "camel/core/frame_layout.h"
#include "camel/core/mm.h"
#include "camel/core/mm/deferred.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/composite.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/intern.h"
#include "camel/graph/oper_shape.h"
#include "camel/ops/operator_record.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {

bool ownsControlRegions(GCNodeKind kind) {
    return camel::graph::kindInfo(camel::graph::viewKindOf(kind)).ownsRegions;
}

std::string_view GCOperBody::uri() const {
    return camel::core::OperatorTable::instance().uri(oper);
}

const camel::core::type::FunctionType *GCOperBody::chosenSignature() const {
    const camel::core::type::TypeTable &table = camel::core::type::TypeTable::instance();
    if (!table.holds(signature)) {
        // A graph loaded from a checkpoint whose type table was rebuilt, or a node no compilation
        // built: nothing is claimed about the call, and a reader that has no record says nothing.
        return nullptr;
    }
    camel::core::type::Type *type = table.get(signature);
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
        return nullptr;
    }
    return static_cast<const camel::core::type::FunctionType *>(type);
}

/// Which of the four operations a node of a draft performs (`camel/graph/oper_shape.h`): the
/// shape its operator's record states, None for a node that is not an operator call. Every question
/// about a draft node whose answer depends on the operation -- is it freely arrangeable, may it
/// fault, does it take an order edge, is it a chain statement -- asks this.
///
/// It is declared in `camel/runtime/draft.h`, because the view a fact reads a draft through answers
/// `GraphView::shapeOf` with it, and it is defined here where the rest of the draft's questions
/// are.
camel::ops::OperShape draftOperationShape(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr) {
        return camel::ops::OperShape::None;
    }
    if (draft.view().kindOf(id) != camel::graph::NodeKind::Oper) {
        return camel::ops::OperShape::None;
    }
    const std::span<const std::byte> payload = draft.payloadOf(id);
    const camel::core::OperId oper =
        payload.size() >= sizeof(GCOperBody)
            ? reinterpret_cast<const GCOperBody *>(payload.data())->oper
            : camel::core::kNoOper;
    return shapeOfOperator(oper);
}

bool castMayFault(const camel::core::type::Type *target, const camel::core::type::Type *source) {
    if (target == nullptr || source == nullptr) {
        return true;
    }
    // One rule for `x as T` and `T(x)`: a scalar conversion pair asks the table the conversion
    // functions answer by (docs/design/operators/integers, sections 4 and 7).
    if (target->isPrimitive() && source->isPrimitive() &&
        camel::core::type::isScalarConversionPair(target->code(), source->code())) {
        return camel::core::type::conversionMayFault(target->code(), source->code());
    }
    return target->castSafetyFrom(const_cast<camel::core::type::Type *>(source)) !=
           camel::core::type::CastSafety::Safe;
}

bool shapesAreFixed(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return false;
    }
    const auto *array = dynamic_cast<const camel::core::type::ArrayType *>(type);
    if (array == nullptr) {
        return true;
    }
    if (array->openRank()) {
        return false;
    }
    for (const auto &extent : array->extents()) {
        if (!extent.isConstant()) {
            return false;
        }
    }
    return true;
}

bool nodeMayFault(
    GCNodeKind kind, camel::core::OperId oper, const camel::core::type::Type *castTarget,
    const camel::core::type::Type *castSource, bool fixedShapes) {
    // Design principles 3.6 makes "may fault" one item of the operator record, stated by `panic`,
    // and the answer below is that item for every node that names an operator.
    // A conversion, an entering and a refinement are asked by their **shape**: the compiler builds
    // them as calls of `:op/cast`, `:op/enter` and `:op/refine_extent`, and the shape the record
    // states is the one the deleted node kinds stood for. Their answers differ, so they are written
    // out one by one rather than as a family: a conversion's fault is the safety table's answer for
    // the pair, an entering never fails, and a refinement's fault is its own fault table's (the
    // record's `panic` covers it below, as it does for every other operator).
    if (kind == GCNodeKind::Oper) {
        const camel::ops::OperShape shape = shapeOfOperator(oper);
        if (shape == camel::ops::OperShape::Conversion) {
            return castMayFault(castTarget, castSource);
        }
        if (shape == camel::ops::OperShape::Entering) {
            return false;
        }
        if (shape == camel::ops::OperShape::Clone) {
            return false;
        }
    }

    // The kind's own fault, asked once in the table: an operator's is its record's, a node that
    // runs a graph answers for what it runs, and a structure's is not its own -- what faults inside
    // its regions is collected by the walk that enters them. A kind the table does not name answers
    // through kUnlistedKindFacts, which claims a fault rather than inventing 'cannot fail'.
    const OwnFault own = ownFaultOf(kindFactsOf(kind).effect);
    if (own == OwnFault::None) {
        return false;
    }
    if (own == OwnFault::CalleeGraph) {
        return true;
    }
    // The operator's own answer, from its record: `panic` is the one statement of it (design
    // principles 3.6), and a record nobody stated `panic` for answers that a call may fail.
    // `recordOf` is the join from the node's operator id to the record.
    const camel::ops::Record *record = camel::core::OperatorTable::instance().recordOf(oper);
    if (record == nullptr) {
        return true; // no operator, so no record: not known never to fault
    }
    // An elementwise operator fails only when its operands' shapes do not broadcast: asked with
    // every shape the type states in full, it cannot (the fact's `cannotFault` term, which is
    // the operator record's). The elementwise bit is a second item and is still read from the
    // table.
    const std::optional<camel::core::OperatorTraits> traits =
        camel::core::OperatorTable::instance().find(oper);
    return record->mayFault() && !(traits.has_value() && traits->elementwise && fixedShapes);
}

namespace graph {

bool is_chain_statement(const GCGraph &graph, gc_node_ref_t ref, const Program *program) {
    // The rule and the callee walk live in the fact layer (`facts/chain_place.cpp`); this entry
    // supplies the one reading a frozen graph adds: the callee is resolved in its `Program`.
    const camel::facts::ChainCalleeOf callee =
        [program](
            const camel::graph::Graph &body,
            camel::graph::NodeRef node) -> const camel::graph::Graph * {
        if (program == nullptr) {
            return nullptr;
        }
        return program->calleeOf(program->enclosingTable(body), body, node);
    };
    return camel::facts::isChainStatement(graph, ref, callee);
}

} // namespace graph

bool isUnreadClosure(const GCGraph &graph, gc_node_ref_t ref) {
    if (ref == kInvalidNodeRef || !graph.containsNodeRef(ref)) {
        return false;
    }
    const GCNode *node = graph.node(ref);
    if (node == nullptr || (node->kind != GCNodeKind::Func && node->kind != GCNodeKind::Bind)) {
        return false;
    }
    const auto exported = graph.closureNodes();
    if (std::find(exported.begin(), exported.end(), ref) != exported.end()) {
        return false;
    }
    // The two edges that are not ports are read by their own names on a frozen graph (an order edge
    // is a predicate, a sync edge a predecessor), which is the same six-way question either side.
    const auto anyOf = [&](auto... groups) { return (!groups.empty() || ...); };
    return !anyOf(
        graph.orderInputsOf(ref),
        graph.syncInputsOf(ref),
        graph.view().successors(ref, camel::graph::EdgeKind::Order),
        graph.view().successors(ref, camel::graph::EdgeKind::Sync));
}

bool nodeMayFault(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return true;
    }
    if (kindFactsOf(node->kind).body == NodeBody::OperBody) {
        const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
        return body == nullptr || nodeMayFault(node->kind, body->oper);
    }
    return nodeMayFault(node->kind, camel::core::kNoOper);
}

using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Object;
using camel::core::rtdata::toSlot;
namespace mm = camel::core::mm;
using camel::core::type::ArrayType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

bool shouldTraverseStaticSlotType(Type *type) {
    if (type == nullptr || !type->isGCTraced() || type->code() == TypeCode::Ref) {
        return false;
    }
    if (type->isComposite() && !static_cast<camel::core::type::CompositeType *>(type)->resolved()) {
        return false;
    }
    return true;
}

bool hasCountedSlotType(const TupleType *type) {
    if (type == nullptr) {
        return false;
    }
    for (size_t i = 0; i < type->size(); ++i) {
        const Type *slotType = type->typeAt(i);
        if (slotType != nullptr && slotType->isGCTraced()) {
            return true;
        }
    }
    return false;
}

namespace {

struct FixedBufferAllocator final : camel::core::mm::IAllocator {
    FixedBufferAllocator(void *base, size_t size)
        : base_(reinterpret_cast<std::byte *>(base)), cursor_(base_), end_(base_ + size) {}

    void *alloc(size_t size, size_t align = alignof(slot_t)) override {
        const size_t aligned =
            camel::core::mm::alignUp(static_cast<size_t>(cursor_ - base_), align);
        std::byte *next = base_ + aligned;
        if (next + size > end_) {
            return nullptr;
        }
        cursor_ = next + size;
        return next;
    }

    void free(void *payload, size_t payloadSize) override {
        (void)payload;
        (void)payloadSize;
    }
    bool contains(void *ptr) const override {
        auto *raw = reinterpret_cast<std::byte *>(ptr);
        return raw >= base_ && raw < end_;
    }
    size_t available() const override { return static_cast<size_t>(end_ - cursor_); }

  private:
    std::byte *base_   = nullptr;
    std::byte *cursor_ = nullptr;
    std::byte *end_    = nullptr;
};

size_t nodeChunkCount(size_t nodeCount) {
    return (nodeCount + kNodeChunkNodes - 1) / kNodeChunkNodes;
}

template <typename T> size_t bytesForArray(size_t count) {
    return count == 0 ? 0 : sizeof(T) * count;
}

Type *effectiveDraftNodeType(const GraphDraft &draft, const DraftNodeHeader &header) {
    if (header.dataType != nullptr) {
        return header.dataType;
    }
    if (header.dataIndex > 0) {
        if (const auto slots = draft.runtimeSlotTypes();
            static_cast<size_t>(header.dataIndex) < slots.size()) {
            return slots[static_cast<size_t>(header.dataIndex)];
        }
    } else if (header.dataIndex < 0) {
        const size_t staticIndex = static_cast<size_t>(-header.dataIndex);
        const auto staticTypes   = draft.staticSlotTypes();
        if (staticIndex < staticTypes.size()) {
            return staticTypes[staticIndex];
        }
    }
    return nullptr;
}

/// The TypeId a node record stores for `type`: the type's own id, which the type table handed out
/// when it interned the type. A type has no identity but its structure, so this is the id every
/// other occurrence of that type has too; a type the table does not hold is not named by a frozen
/// graph, and the assertion (debug builds) is what says which path let one through.
camel::core::type::TypeId typeIdOf(Type *type) {
    if (type == nullptr) {
        return camel::core::type::kNoTypeId;
    }
    // An open signature is not a type yet; `closed()` gives the interned signature of its parts
    // as they stand, so a graph records a type and not a builder's working object.
    Type *frozen = type->closed();
    ASSERT(
        frozen->isInterned(),
        "A frozen graph node names a type the type table does not hold: every type a graph "
        "records must come from the table's interning path (TypeTable::intern), not from an "
        "object built beside it.");
    return frozen->typeId();
}

struct GraphArenaLayout {
    size_t graphBytes       = 0;
    size_t refBytes         = 0; // the reference table
    size_t refRoleBytes     = 0; // its roles, padded to the next array's alignment
    size_t refNameBytes     = 0; // its by-name keys, padded to the next array's alignment
    size_t tupleBytes       = 0;
    size_t chunkDirBytes    = 0; // the directory of node chunks
    size_t regionBytes      = 0; // the region table
    size_t regionPortBytes  = 0; // the form ports of the regions
    size_t writingBytes     = 0; // the equivalences between nodes
    size_t normPortBytes    = 0;
    size_t withPortBytes    = 0;
    size_t closureBytes     = 0;
    size_t frameLayoutBytes = 0;
    size_t totalBytes       = 0;
};

/// The frame of a graph: the slots of its values, then one slot per branch in which a run keeps the
/// arm the branch took between its head and its merge, then the collection arrays of the loops
/// that collect. Which arm ran is state of a run, not part of what the program means, so the slots
/// are not named by any node of the graph; they are found from the branches' order
/// (`GCGraph::branchChoiceSlots`) and from the loops (`FrameTail`).
std::vector<camel::core::type::Type *> frameWithTailSlots(
    std::span<camel::core::type::Type *const> slots, gc_cnt_t branchCount,
    std::span<camel::core::type::Type *const> collectionSlots) {
    const FrameTail tail = frameTailOf(
        slots.size() + branchCount + collectionSlots.size(),
        branchCount,
        collectionSlots.size());
    std::vector<camel::core::type::Type *> frame(slots.begin(), slots.end());
    frame.resize(tail.collectionBegin, camel::core::type::Type::Int64());
    frame.insert(frame.end(), collectionSlots.begin(), collectionSlots.end());
    return frame;
}

GraphArenaLayout planGraphArenaLayout(
    std::span<const GCGraphRef> refs, const GCGraphPayloadShape &payload,
    std::span<const slot_t> staticSlots, const FrameSlotTypes &frameSlots,
    std::span<camel::core::type::Type *const> collectionFrameSlots) {
    const size_t refCount = refs.size();
    GraphArenaLayout layout{
        .graphBytes = camel::core::mm::alignUp(sizeof(GCGraph), alignof(GCGraph)),
        .refBytes =
            camel::core::mm::alignUp(bytesForArray<GCGraph *>(refCount), alignof(GCGraph *)),
        .refRoleBytes = camel::core::mm::alignUp(refCount, alignof(GCGraph *)),
        .refNameBytes = camel::core::mm::alignUp(
            bytesForArray<camel::core::SymId>(refCount),
            alignof(GCGraph *)),
        .tupleBytes    = staticSlots.empty()
                             ? 0
                             : camel::core::mm::alignUp(
                                   sizeof(::Tuple) + sizeof(slot_t) * staticSlots.size(),
                                   alignof(::Tuple)),
        .chunkDirBytes = camel::core::mm::alignUp(
            sizeof(GCNodeChunk *) * std::max<size_t>(nodeChunkCount(payload.nodeCount), 1),
            alignof(GCNodeChunk *)),
        .regionBytes     = bytesForArray<GCRegion>(payload.regionCount),
        .regionPortBytes = camel::core::mm::alignUp(
            bytesForArray<gc_node_ref_t>(payload.regionPortCount),
            alignof(gc_node_ref_t)),
        .writingBytes = camel::core::mm::alignUp(
            bytesForArray<WritingUnion>(payload.writingCount),
            alignof(WritingUnion)),
        .normPortBytes = camel::core::mm::alignUp(
            bytesForArray<gc_node_ref_t>(payload.normPortCount),
            alignof(gc_node_ref_t)),
        .withPortBytes = camel::core::mm::alignUp(
            bytesForArray<gc_node_ref_t>(payload.withPortCount),
            alignof(gc_node_ref_t)),
        .closureBytes = camel::core::mm::alignUp(
            bytesForArray<gc_node_ref_t>(payload.closureCount),
            alignof(gc_node_ref_t)),
    };
    const size_t beforeFrameLayout =
        layout.graphBytes + layout.refBytes + layout.refRoleBytes + layout.refNameBytes +
        layout.tupleBytes + layout.chunkDirBytes + layout.regionBytes + layout.regionPortBytes +
        layout.writingBytes + layout.normPortBytes + layout.withPortBytes + layout.closureBytes;
    // The frame layout comes last. The arrays before it may end at any 4-byte boundary, so the
    // padding up to the layout's alignment is part of its share.
    if (frameSlots) {
        const std::vector<camel::core::type::Type *> frame =
            frameWithTailSlots(*frameSlots, payload.branchCount, collectionFrameSlots);
        layout.frameLayoutBytes = camel::core::mm::alignUp(beforeFrameLayout, alignof(TupleType)) -
                                  beforeFrameLayout + TupleType::frameLayoutBytes(frame);
    }
    layout.totalBytes = beforeFrameLayout + layout.frameLayoutBytes;
    return layout;
}

} // namespace

FrameTail frameTailOf(size_t frameSize, size_t branchCount, size_t collectionCount) {
    ASSERT(
        branchCount + collectionCount <= frameSize,
        "A frame's tail is longer than the frame: the frame type's size does not hold the branches "
        "and the collection arrays the graph says it has.");
    FrameTail tail;
    tail.nodeSlots       = frameSize - branchCount - collectionCount;
    tail.branchBegin     = tail.nodeSlots;
    tail.collectionBegin = tail.nodeSlots + branchCount;
    tail.collectionCount = collectionCount;
    return tail;
}

std::vector<GCGraphRef> mergeGraphRefs(
    std::span<const GraphId> dependencies, std::span<const GraphId> subGraphs,
    std::span<const GraphId> staticGraphRefs, std::span<const GraphId> ruleGraphs,
    std::span<const GCGraphRef> namedRefs, const GCGraph *base) {
    std::vector<GCGraphRef> refs;
    std::unordered_map<GraphId, uint32_t> valueIndex;
    std::unordered_map<camel::core::SymId, uint32_t> nameIndex;
    const auto addValue = [&](GraphId id, uint8_t roles) {
        if (!isValid(id)) {
            return;
        }
        const auto [it, added] = valueIndex.emplace(id, static_cast<uint32_t>(refs.size()));
        if (added) {
            refs.push_back(GCGraphRef{.id = id, .name = camel::core::kEmptySym, .roles = roles});
        } else {
            refs[it->second].roles |= roles;
        }
    };
    const auto addNamed = [&](camel::core::SymId name, uint8_t roles) {
        if (name == camel::core::kEmptySym || roles == 0) {
            return;
        }
        const auto [it, added] = nameIndex.emplace(name, static_cast<uint32_t>(refs.size()));
        if (added) {
            refs.push_back(GCGraphRef{.id = kInvalidGraphId, .name = name, .roles = roles});
        } else {
            refs[it->second].roles |= roles;
        }
    };
    const auto namedRole = [&](camel::core::SymId name) -> uint8_t {
        for (const GCGraphRef &entry : namedRefs) {
            if (entry.name == name) {
                return entry.roles;
            }
        }
        return 0;
    };
    const auto listedValue = [&](GraphId id) {
        return std::find(dependencies.begin(), dependencies.end(), id) != dependencies.end() ||
               std::find(subGraphs.begin(), subGraphs.end(), id) != subGraphs.end() ||
               std::find(staticGraphRefs.begin(), staticGraphRefs.end(), id) !=
                   staticGraphRefs.end() ||
               std::find(ruleGraphs.begin(), ruleGraphs.end(), id) != ruleGraphs.end();
    };
    // A graph made from another keeps that graph's table order for the references it still
    // makes. Both kinds of entry keep their places; a by-name entry is matched by its name.
    if (base != nullptr) {
        for (size_t i = 0; i < base->refs().size(); ++i) {
            if (base->isNamedRef(i)) {
                const camel::core::SymId name = base->refName(i);
                const uint8_t roles           = namedRole(name);
                if (roles != 0) {
                    addNamed(name, roles);
                }
            } else {
                const GCGraph *held = base->refs()[i];
                if (held != nullptr && listedValue(held->id())) {
                    addValue(held->id(), base->refRoles(i));
                }
            }
        }
    }
    for (const GCGraphRef &entry : namedRefs) {
        addNamed(entry.name, entry.roles);
    }
    for (GraphId id : dependencies) {
        addValue(id, kGraphRefCallee);
    }
    for (GraphId id : subGraphs) {
        // A graph the graph holds as a value is a reference-table entry with no role. Which of the
        // entries are its subgraphs is cold data (`GCGraphDebugRecord::subGraphs`), not a role.
        addValue(id, 0);
    }
    for (GraphId id : staticGraphRefs) {
        addValue(id, kGraphRefStatic);
    }
    for (GraphId id : ruleGraphs) {
        addValue(id, kGraphRefRule);
    }
    return refs;
}

namespace {

template <typename T> T *arenaAllocArray(FixedBufferAllocator &arena, size_t count) {
    if (count == 0) {
        return nullptr;
    }
    void *mem = arena.alloc(sizeof(T) * count, alignof(T));
    if (!mem) {
        throw std::bad_alloc();
    }
    auto *ptr = reinterpret_cast<T *>(mem);
    std::memset(ptr, 0, sizeof(T) * count);
    return ptr;
}

template <typename T> void pushUnique(std::vector<T> &items, T value) {
    if (std::find(items.begin(), items.end(), value) == items.end()) {
        items.push_back(value);
    }
}

/// The regions of a graph are a tree rooted at the body, every node is in one of them, the nodes a
/// region names are nodes of the graph, and a control region's result is one of them. (Which nodes
/// may read which is checked once control regions exist.)
void validateRuntimeRegions(const GCGraph *graph) {
    const gc_cnt_t count = graph->regionCount();
    const auto bad       = [&](std::string_view what, uint32_t region) {
        throw std::runtime_error(
            std::format("Runtime graph '{}' has region {} {}.", graph->name(), region, what));
    };
    const auto inGraph = [&](gc_node_ref_t ref) {
        return ref == kInvalidNodeRef ||
               (graph->containsNodeRef(ref) && graph->node(ref)->kind != GCNodeKind::Dead);
    };
    if (count != 0 && graph->region(0)->kind != GCRegionKind::Root) {
        bad("as its body, which is not a root", 0);
    }
    for (uint32_t r = 1; r < count; ++r) {
        const GCRegion &region = *graph->region(r);
        if (region.kind == GCRegionKind::Dead) {
            continue;
        }
        if (region.kind == GCRegionKind::Root || region.parent >= count) {
            bad("with a parent that is not a region", r);
        }
        // The parents lead to the body, without a cycle.
        {
            uint32_t up = r;
            for (uint32_t hops = 0; up != 0; ++hops) {
                if (hops > count) {
                    bad("that is in a cycle of regions", r);
                }
                up = graph->region(up)->parent;
            }
        }
        if (!inGraph(region.owner) || !inGraph(region.result) || !inGraph(region.callSite)) {
            bad("that names a node the graph does not have", r);
        }
        // The regions a node owns, and so the regions whose owner is not `kInvalidNodeRef`: a
        // branch's arms, a loop's condition and body, and an EACH's condition and body (which the
        // node owns the way a LOOP owns its two -- the rounds are its, and so are the regions they
        // run in).
        const bool control = isControlRegionKind(region.kind);
        // A control region is run as a whole and yields a value, so its result is a node of the
        // graph. An annotation region yields nothing on its own and may name no result (`inGraph`
        // reads `kInvalidNodeRef` as "none", which is right there); a control region whose result
        // liveness dropped must not pass as one with no result. A loop filter's result is read from
        // the region rather than through a LOOP input, so nothing downstream asks for it until the
        // run does.
        if (control && region.result == kInvalidNodeRef) {
            bad("whose result is not a node of the graph", r);
        }
        if (control != (region.owner != kInvalidNodeRef)) {
            bad("whose owner does not fit its kind", r);
        }
        if (region.portBegin + static_cast<uint64_t>(region.portCount) >
            graph->nodePayload()->regionPortCount) {
            bad("with ports outside the table", r);
        }
        for (gc_node_ref_t port : graph->regionPorts(r)) {
            // An annotation region keeps no port a rewrite removed; a control region needs all.
            if (!inGraph(port) || (control && port == kInvalidNodeRef)) {
                bad("with a port the graph does not have", r);
            }
        }
    }
    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        const uint32_t region = graph->nodeRegion(ref);
        if (region != 0 && (region >= count || graph->region(region)->kind == GCRegionKind::Dead)) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has node {} in region {}, which is not there.",
                    graph->name(),
                    ref,
                    region));
        }
    }
}

void validateRuntimeGraphPayloadImpl(const GCGraph *graph) {
    if (!graph) {
        return;
    }
    if (!graph->hasNodePayload()) {
        throw std::runtime_error(
            std::format("Runtime graph '{}' has no native node payload.", graph->name()));
    }
    validateRuntimeRegions(graph);

    const auto validateRef = [&](gc_node_ref_t ref, std::string_view what) {
        if (ref == kInvalidNodeRef) {
            return;
        }
        if (!graph->containsNodeRef(ref)) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has invalid {} node ref {}.",
                    graph->name(),
                    what,
                    ref));
        }
    };

    validateRef(graph->entryNodeRef(), "entry");
    validateRef(graph->exitNodeRef(), "exit");
    validateRef(graph->outputNodeRef(), "output");
    validateRef(graph->returnNodeRef(), "return");

    // The exit check (from the calculus's list of what a
    // commit owes): the value a graph hands on is read at its exit, and the nodes a graph names as
    // what it hands on -- the exit, the output, the returned value -- must be nodes of the function
    // body, region 0. A rewrite that leaves one of them inside an arm or a loop publishes a graph
    // whose value is read out of a region that only runs when its owner says so: nothing needs that
    // region, so the read never happens and the run stops there. The counter-example the calculus
    // gives inlines an identity function into the exit of one whose true arm computes the value,
    // which lands the exit on the arm's value.
    //
    // Here, beside the cross-reference check and not in the commit's own checks, because it is a
    // property of the graph published and not of what a commit added: every commit runs this seal
    // in every build, whether or not it added an access, and no draft is exempt from it. "In the
    // function body" is "runs whenever the function runs", which is not the same as "region 0": a
    // block and an inlined body are regions the function enters unconditionally, and the front end
    // leaves the exit in one whenever the last thing a body says is inside one (an inlined call at
    // the tail, a tagged block). What never runs for a value nothing asks for is an arm, a loop's
    // condition and a loop's body -- those run only when their owner says so -- and that is what
    // this refuses, at any depth.
    const auto validateRunsWithTheBody = [&](gc_node_ref_t ref, std::string_view what) {
        if (ref == kInvalidNodeRef || !graph->containsNodeRef(ref)) {
            return; // no such node, or a number `validateRef` above has already thrown about
        }
        for (uint32_t region = graph->nodeRegion(ref); region != 0;
             region          = graph->region(region)->parent) {
            const GCRegionKind kind = graph->region(region)->kind;
            if (kind != GCRegionKind::Arm && kind != GCRegionKind::LoopCond &&
                kind != GCRegionKind::LoopBody && kind != GCRegionKind::LoopFilter) {
                continue;
            }
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has its {} at node {}, which is in region {} instead of "
                    "the "
                    "function body: that region runs only when its owner says so, so a value "
                    "nothing "
                    "asks for never runs there, and the read never happens.",
                    graph->name(),
                    what,
                    ref,
                    region));
        }
    };
    validateRunsWithTheBody(graph->exitNodeRef(), "exit");
    validateRunsWithTheBody(graph->outputNodeRef(), "output");
    validateRunsWithTheBody(graph->returnNodeRef(), "returned value");
    for (gc_node_ref_t ref : graph->normPorts()) {
        validateRef(ref, "norm-port");
    }
    for (gc_node_ref_t ref : graph->withPorts()) {
        validateRef(ref, "with-port");
    }
    for (gc_node_ref_t ref : graph->closureNodes()) {
        validateRef(ref, "closure-node");
    }

    // The captures a graph publishes (`closureNodes()`) and the closure its value carries
    // (`closureType()`) are one list read twice: the closure has one slot per capture port, and
    // slot i has the type port i holds. A draft reads the closure type from its capture ports when
    // the commit encodes it (`GraphDraft::closureType`); a graph read from bytes, or handed over
    // from another program, states the closure type itself, and whoever needs the slot names (the
    // lift of a captured function value, `capturedFunctionOf`) reads it rather than guessing that
    // the ports line up with the slots. So the seal refuses a disagreement in every build and for
    // every graph a commit encodes: the graph that states the two differently is reported here,
    // where the graph is judged, instead of being read back from the ports wherever a reader needs
    // the slot types.
    if (!graph->closureNodes().empty()) {
        const camel::core::type::TupleType *closureType = graph->closureType();
        const std::span<const gc_node_ref_t> captures   = graph->closureNodes();
        if (closureType == nullptr) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has {} capture port(s) and no closure type: a graph states "
                    "the closure its value carries as its capture ports in their order, with each "
                    "port's type, and the draft encoder writes it from the ports.",
                    graph->name(),
                    static_cast<size_t>(captures.size())));
        }
        if (closureType->size() != captures.size()) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has {} capture port(s) but its closure type holds {} "
                    "slot(s): the closure type lists the capture ports in their order, one slot "
                    "per port.",
                    graph->name(),
                    static_cast<size_t>(captures.size()),
                    static_cast<size_t>(closureType->size())));
        }
        for (size_t i = 0; i < captures.size(); ++i) {
            const GCNode *port                = graph->node(captures[i]);
            camel::core::type::Type *actual   = port != nullptr ? port->dataType() : nullptr;
            camel::core::type::Type *declared = closureType->typeAt(i);
            if (declared != nullptr && actual != nullptr && declared->equals(actual)) {
                continue;
            }
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has capture port {} of type '{}' but closure slot {} has "
                    "type '{}': the closure type lists the capture ports in their order, with the "
                    "type each port holds.",
                    graph->name(),
                    i,
                    actual != nullptr ? actual->toString() : std::string("<none>"),
                    i,
                    declared != nullptr ? declared->toString() : std::string("<none>")));
        }
    }

    // What a sequence is handed on as is the repetition's own value type (
    // docs/reference/repetition.cn.md 5, delivery 3.3): an expected stream, a stream space, a round
    // that spreads a stream or the `while` form are the builder's answer, and the type the
    // LOOP/EACH node states is the one record of it. A counted space under an expected stream is a
    // stream delivery as well -- its rounds run as the consumer asks for the positions
    // (streams 3.2) -- so the space is not asked here to be one that need never end; `loop.cpp`
    // holds the body and the states to the stream the node states.
    //
    // A stream is also a value of its own and not a thing inside another (streams note 3, "where a
    // stream may stand"): not an element of a collection, and not a value a closure captures to run
    // later -- "later" is what the elements of a stream do not promise across the boundary of the
    // call that holds it. The front end refuses both; this asks the same of the graph read back, so
    // that a graph from anywhere is asked it.
    const auto typeOf = [&](gc_node_ref_t ref) -> camel::core::type::Type * {
        const GCNode *node = graph->node(ref);
        return node == nullptr ? nullptr : node->dataType();
    };
    const auto isStreamType = [](const camel::core::type::Type *type) {
        return type != nullptr && type->code() == camel::core::type::TypeCode::Stream;
    };
    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        const GCNode *node = graph->node(ref);
        if (node == nullptr) {
            continue;
        }
        camel::core::type::Type *value = node->dataType();
        if (value != nullptr && value->code() == camel::core::type::TypeCode::Array &&
            isStreamType(static_cast<const camel::core::type::ArrayType *>(value)->elemType())) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has node {} whose value is a collection of streams: a "
                    "stream is a value of its own and not an element of a collection.",
                    graph->name(),
                    ref));
        }
        if (node->kind == GCNodeKind::Bind) {
            for (gc_node_ref_t actual : graph->normInputsOf(ref)) {
                if (isStreamType(typeOf(actual))) {
                    throw std::runtime_error(
                        std::format(
                            "Runtime graph '{}' has node {} binding a stream as a captured value: "
                            "a closure does not capture a stream.",
                            graph->name(),
                            ref));
                }
            }
        }
    }
    if (const camel::core::type::TupleType *captured = graph->closureType()) {
        for (const camel::core::type::Type *part : captured->types()) {
            if (isStreamType(part)) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' captures a stream: a closure does not capture one.",
                        graph->name()));
            }
        }
    }

    const size_t runtimeSlotCount = graph->runtimeDataType() ? graph->runtimeDataType()->size() : 0;
    const size_t staticSlotCount  = graph->staticSlots().size();

    const GCGraphNativePayload *payload = graph->nodePayload();
    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        const GCNode *node = graph->node(ref);
        // The input runs are consecutive and inside the input table of the node's chunk; the
        // last run of a chunk ends with the table.
        const GCNodeChunk &chunk = *payload->chunks[ref >> kNodeChunkShift];
        const gc_off_t runsEnd   = (ref & (kNodeChunkNodes - 1)) + 1 < chunk.nodeCount
                                       ? (node + 1)->inBegin
                                       : chunk.edgeCount;
        if (!(node->withOff <= node->syncOff && node->syncOff <= node->orderOff &&
              node->orderBegin() <= runsEnd && runsEnd <= chunk.edgeCount)) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has node {} with inputs outside the input table.",
                    graph->name(),
                    ref));
        }
        if (node->hasPayload() && node->payload >= chunk.payloadWordCount) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has node {} with a payload outside the payload area.",
                    graph->name(),
                    ref));
        }
        // A kind whose payload is a record has to have one; whether it does is the kind table's
        // answer (`bodyBytes`), not a list here that a kind can be added to without.
        if (kindFactsOf(node->kind).bodyBytes != 0 && !node->hasPayload()) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has node {} of a kind with a payload without one.",
                    graph->name(),
                    ref));
        }
        if (node->dataIndex > 0 && static_cast<size_t>(node->dataIndex) >= runtimeSlotCount) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has node {} with runtime slot {} outside runtime-data size "
                    "{}.",
                    graph->name(),
                    ref,
                    node->dataIndex,
                    runtimeSlotCount));
        }
        if (node->dataIndex < 0 && static_cast<size_t>(-node->dataIndex) >= staticSlotCount) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has node {} with static slot {} outside static-data size "
                    "{}.",
                    graph->name(),
                    ref,
                    -node->dataIndex,
                    staticSlotCount));
        }
        if (node->kind == GCNodeKind::Dead) {
            continue;
        }
        for (gc_node_ref_t input : graph->normInputsOf(ref)) {
            validateRef(input, "norm-input");
        }
        for (gc_node_ref_t input : graph->withInputsOf(ref)) {
            validateRef(input, "with-input");
        }
        if (node->kind == GCNodeKind::Func || node->kind == GCNodeKind::Bind) {
            // A graph names another graph only through its reference table (I12/I13).
            const auto *body = graph->nodeBodyAs<GCFuncRef>(ref);
            if (!body || body->ref >= graph->refs().size() ||
                (graph->refRoles(body->ref) & kGraphRefCallee) == 0 ||
                (graph->refs()[body->ref] == nullptr &&
                 graph->refName(body->ref) == camel::core::kEmptySym)) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has node {} (a FUNC or a BIND) without target graph or "
                        "environment-table name.",
                        graph->name(),
                        ref));
            }
        }
        if (node->kind == GCNodeKind::Loop) {
            // A loop is its regions: the condition and the body are two control regions of this
            // graph (design principles 4.3), so the node names no graph and there is nothing to
            // check against the reference table -- only that its form is one the language has.
            const auto *body = graph->nodeBodyAs<GCLoopRef>(ref);
            if (static_cast<uint8_t>(body->kind) >
                static_cast<uint8_t>(camel::core::LoopKind::ForWhile)) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has LOOP node {} of a form the language has not.",
                        graph->name(),
                        ref));
            }
        }
        if (node->kind == GCNodeKind::Call) {
            const auto calleeInputs = graph->withInputsOf(ref);
            if (calleeInputs.empty()) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has CALL node {} without callee input.",
                        graph->name(),
                        ref));
            }
        }
        if (node->kind == GCNodeKind::Gate) {
            // A GATE is "let a value through once the sync chain has", and it waits through a
            // **sync predecessor** (docs/design/graph-model/model.cn.md 5.3 -- it is a pure
            // value-forwarding node with one data port and one sync predecessor; control inputs no
            // longer exist). The wait a GATE carries is either a block's chain or an edge of its
            // own, and this refuses a gate with neither. It is a structural reading, and it is
            // written where it is read:
            // `EffectLivenessFacts` does not carry it (camel/runtime/effect_liveness.h says why --
            // four call sites filled that field in three spellings, and none of them was the
            // liveness answer).
            const bool isSyncStatement = !graph->syncInputsOf(ref).empty();
            // A JOIN hands a segment's terminal to the next segment through a port: a gate with
            // no data input of its own that the join writes when the segment ends. It is a
            // source, not a wait, so it has neither value input nor sync predecessor.
            bool terminalPort = false;
            if (graph->normInputsOf(ref).empty() && graph->withInputsOf(ref).empty()) {
                for (uint32_t region = graph->nodeRegion(ref); region != 0;
                     region          = graph->region(region)->parent) {
                    if (graph->region(region)->kind == GCRegionKind::JoinSegment) {
                        terminalPort = true;
                        break;
                    }
                }
            }
            // This is an assertion, not a rule programs reach: a gate whose waits are all taken
            // away is dissolved by the commit (`dissolveUnorderedGates`) before this check sees it.
            // If it ever fires, that removal stopped working or the builder started writing a gate
            // that nothing waits on. A gate reads one value and nothing else: the writes a region
            // owes are its sync predecessors (design principles 3.1).
            if (!isSyncStatement && !terminalPort) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has GATE node {} without a wait: no sync predecessor.",
                        graph->name(),
                        ref));
            }
            if (!terminalPort) {
                if (graph->normInputsOf(ref).size() != 1) {
                    throw std::runtime_error(
                        std::format(
                            "Runtime graph '{}' has GATE node {} with {} data inputs: a gate "
                            "forwards one value.",
                            graph->name(),
                            ref,
                            graph->normInputsOf(ref).size()));
                }
                if (graph->normInputsOf(ref).empty()) {
                    throw std::runtime_error(
                        std::format(
                            "Runtime graph '{}' has GATE node {} without value input.",
                            graph->name(),
                            ref));
                }
            }
        }
        if (node->kind == GCNodeKind::Pick) {
            const auto *body = graph->nodeBodyAs<GCPickBody>(ref);
            if (!body) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has PICK node {} without branch payload.",
                        graph->name(),
                        ref));
            }
            // The selector, then the value each arm hands the branch.
            const auto normInputs = graph->normInputsOf(ref);
            if (normInputs.size() != 1u + body->armCount) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has PICK node {} with {} norm inputs for {} arms: a "
                        "branch reads its selector and one result per arm.",
                        graph->name(),
                        ref,
                        normInputs.size(),
                        body->armCount));
            }
        }
    }
}

template <typename Body>
void writeBody(gc_payload_word_t *payload, const GCNode &node, const Body &body) {
    static_assert(
        std::is_trivially_copyable_v<Body>,
        "GC node bodies must remain trivially copyable.");
    std::memcpy(payload + node.payload, &body, sizeof(Body));
}

struct PlannedDraftNode {
    bool dead = false; // the place of an erased node (ids are kept)
    /// True when the finished node takes no order edge (nodeTakesNoOrder, asked here of the node
    /// as it will be once the payload is emitted): its order inputs are dropped, not carried into
    /// the graph. The answer is taken once, in the plan, and both the shape and the emission read
    /// it, so the two cannot disagree about how many order edges the graph has.
    bool dropsOrder         = false;
    gc_node_ref_t draftId   = kInvalidNodeRef;
    gc_node_ref_t ref       = kInvalidNodeRef;
    gc_off_t payload        = kNoPayload; // word offset in the payload area
    size_t payloadWordCount = 0;
};

struct DraftPayloadPlan {
    std::vector<PlannedDraftNode> nodes;
    std::vector<gc_node_ref_t> runtimeRefsByDraftId;
    // True when the plan is of a part of the draft's nodes (`live` in planDraftPayload): a control
    // region whose owner the part leaves out is dead in the graph the plan describes.
    bool subset               = false;
    gc_cnt_t edgeCount        = 0;
    gc_cnt_t orderEdgeCount   = 0;
    gc_cnt_t syncEdgeCount    = 0;
    gc_cnt_t payloadWordCount = 0;
};

/// Words of the payload area a node of this kind takes: its body (for OPER the bytes the draft
/// holds, since its boxed arguments follow the record), rounded up to whole words; 0 for kinds
/// without a payload. Which kinds have a body and how large it is is the kind table's answer; a
/// draft's operator payload is the one whose body is not the whole of it.
size_t draftPayloadWords(const DraftNodeHeader &header) {
    const KindFacts facts = kindFactsOf(header.kind);
    size_t bodyBytes      = facts.bodyBytes;
    if (facts.body == NodeBody::OperBody) {
        // A draft's operator payload is its record plus the boxed arguments written after it, so
        // the record's size is not what the plan has to leave room for.
        bodyBytes = std::max<size_t>(header.payloadBytes, 1);
    }
    return (bodyBytes + kPayloadWordBytes - 1) / kPayloadWordBytes;
}

/// The three answers `takesNoOrderFrom` asks of a draft: the operation its node performs, whether
/// a pass may arrange it freely, and whether it stands for a control region it owns.
struct DraftOrderReads {
    const GraphDraft &draft;
    camel::ops::OperShape shape(gc_node_ref_t id) const { return draftOperationShape(draft, id); }
    bool freelyArrangeable(gc_node_ref_t id) const {
        return camel::facts::nodeIsFreelyArrangeable(draft, id);
    }
    bool standsForItsRegion(gc_node_ref_t id) const {
        const DraftNodeHeader *header = draft.header(id);
        if (header == nullptr || !ownsControlRegions(header->kind)) {
            return false;
        }
        for (uint32_t region = 1; region < draft.regionCount(); ++region) {
            if (draft.region(region).owner == id) {
                return true;
            }
        }
        return false;
    }
};

/// Whether the finished node `id` carries no order edge: a node that arranges itself freely says
/// nothing with one, so the payload the graph holds does not keep them. Two readers ask this -- the
/// payload plan below, which decides the edge count and the edges emitted, and the delivery check
/// (`verifyDraftDelivery`), which would otherwise report every dropped order edge as lost -- and
/// they ask it here so that they cannot answer it two ways.
bool takesNoOrder(const GraphDraft &draft, gc_node_ref_t id) {
    // A place the draft erased is not a node: ids are kept, and an erased place is not asked the
    // question about a node's edges.
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind == GCNodeKind::Dead) {
        return false;
    }
    return takesNoOrderFrom(DraftOrderReads{draft}, id);
}

/// Every sync edge the draft has is built into the payload, whatever it ends on: the edges stay,
/// and the check side changes. An edge is built even when its end is neither a statement, a `GATE`
/// nor a node in the tail's region -- leaving it out so as not to build "a wait the seal would
/// refuse" would lose the waits
/// whose end was a block's `Join` or `Func`: docs/design/evaluation/evaluation.cn.md 2 say the
/// chain's tail reaches the block's value, and the value may be one of those.
///
/// So the wait is not dropped, and what the seal makes of it stays the seal's business: the check
/// side judges the ends of an edge the graph has, which is the half that the code
/// below is about.

DraftPayloadPlan planDraftPayload(
    const GraphDraft &draft, std::optional<std::span<const gc_node_ref_t>> live = std::nullopt) {
    // A caller that builds a graph from a part of the draft's nodes names them in `live`, sorted
    // (collectLiveDraftNodes). Every other node the draft still holds is not in the graph, and an
    // order edge that names one of them is dropped with it: an order edge carries no liveness of
    // its own (docs/design/evaluation/evaluation.cn.md 2).
    const bool subset = live.has_value();
    std::unordered_set<gc_node_ref_t> liveSet;
    if (subset) {
        ASSERT(!draft.keepsNodeIds(), "A subset of a draft's nodes cannot keep their ids.");
        liveSet.insert(live->begin(), live->end());
    }
    const auto inGraph = [&](gc_node_ref_t id) { return !subset || liveSet.contains(id); };
    auto requireAlive  = [&](gc_node_ref_t owner, gc_node_ref_t ref, std::string_view lane) {
        if (ref == kInvalidNodeRef) {
            return;
        }
        if (!draft.alive(ref) || !inGraph(ref)) {
            const auto *ownerHeader = owner == kInvalidNodeRef ? nullptr : draft.header(owner);
            throw std::runtime_error(
                std::format(
                    "Draft payload planning found dead node ref {} in {} list of node {} "
                    "(kind={}; the draft has {} places, {} nodes, keeps ids: {}).",
                    ref,
                    lane,
                    owner,
                    ownerHeader ? static_cast<int>(ownerHeader->kind) : -1,
                    draft.nodeSlotCount(),
                    draft.nodeCount(),
                    draft.keepsNodeIds()));
        }
    };

    DraftPayloadPlan plan;
    plan.subset = subset;
    plan.runtimeRefsByDraftId.assign(draft.nodeSlotCount(), kInvalidNodeRef);

    // Live nodes keep their draft order and take dense NodeIds.
    size_t nodeCount      = 0;
    size_t edgeCount      = 0;
    size_t orderEdgeCount = 0;
    size_t syncEdgeCount  = 0;
    size_t payloadWords   = 0;
    const bool keepIds    = draft.keepsNodeIds();
    for (gc_node_ref_t draftId = 0; draftId < draft.nodeSlotCount(); ++draftId) {
        if (!draft.alive(draftId)) {
            if (keepIds) {
                // The place stays, as a Dead record, so that the others keep their ids.
                plan.nodes.push_back(
                    PlannedDraftNode{
                        .dead    = true,
                        .draftId = draftId,
                        .ref     = static_cast<gc_node_ref_t>(nodeCount),
                    });
                ++nodeCount;
            }
            continue;
        }
        if (!inGraph(draftId)) {
            continue;
        }
        const DraftNodeHeader *header = draft.header(draftId);
        ASSERT(header != nullptr, "Draft payload plan requires a non-null node header.");
        for (gc_node_ref_t ref : draft.normInputsOf(draftId)) {
            requireAlive(draftId, ref, "norm-input");
        }
        for (gc_node_ref_t ref : draft.withInputsOf(draftId)) {
            requireAlive(draftId, ref, "with-input");
        }
        // The finished node answers for itself here: the payload the graph will hold is the one the
        // draft holds, so the question the seal check asks of the frozen graph (nodeTakesNoOrder,
        // graph_edges.cpp) is asked of this node before it is written, and the answer decides both
        // the edge count and the edges emitted. It cannot be asked where the edge is written: a
        // node still being built has no payload, so the fact answers for a half-made node and
        // every writer believes the edge is wanted.
        const bool dropsOrder  = takesNoOrder(draft, draftId);
        size_t keptOrderInputs = 0;
        for (gc_node_ref_t ref : draft.orderInputsOf(draftId)) {
            if (dropsOrder) {
                continue; // the edge says nothing on a node that arranges itself freely
            }
            if (subset && !inGraph(ref)) {
                continue; // dropped with the node it orders after
            }
            requireAlive(draftId, ref, "order-input");
            ++keptOrderInputs;
        }
        for (gc_node_ref_t ref : draft.syncInputsOf(draftId)) {
            requireAlive(draftId, ref, "sync-input");
        }
        const size_t words = draftPayloadWords(*header);
        // The NodeId kInvalidNodeRef and the payload offset kNoPayload are reserved.
        ASSERT(
            nodeCount < kInvalidNodeRef && payloadWords + words < kNoPayload,
            "A runtime graph is addressed with 32 bits; this one has no room left.");
        plan.nodes.push_back(
            PlannedDraftNode{
                .dead             = false,
                .dropsOrder       = dropsOrder,
                .draftId          = draftId,
                .ref              = static_cast<gc_node_ref_t>(nodeCount),
                .payload          = words == 0 ? kNoPayload : static_cast<gc_off_t>(payloadWords),
                .payloadWordCount = words,
            });
        plan.runtimeRefsByDraftId[draftId] = static_cast<gc_node_ref_t>(nodeCount);
        ++nodeCount;
        payloadWords += words;
        edgeCount += draft.normInputsOf(draftId).size() + draft.withInputsOf(draftId).size() +
                     draft.syncInputsOf(draftId).size() + keptOrderInputs;
        orderEdgeCount += keptOrderInputs;
        syncEdgeCount += draft.syncInputsOf(draftId).size();
    }

    for (gc_node_ref_t ref : draft.normPorts()) {
        requireAlive(kInvalidNodeRef, ref, "norm-port");
    }
    for (gc_node_ref_t ref : draft.withPorts()) {
        requireAlive(kInvalidNodeRef, ref, "with-port");
    }
    for (gc_node_ref_t ref : draft.closureNodes()) {
        requireAlive(kInvalidNodeRef, ref, "closure");
    }
    // A control region's ports are nodes the graph names, as its own ports are: the round is handed
    // them whether its region reads them or not, so a dropped one is a hole in the region's port
    // table and this is where it is named. Two regions are not asked. An annotation region
    // (`Inline`, `Block`) may keep a port a rewrite removed: that is its contract (test/regions.cpp
    // pins it), and no round is handed its ports. A control region whose owner is not in this graph
    // is marked dead by the encode below and is not published either, so what it held is not
    // published.
    for (uint32_t r = 1; r < draft.regionCount(); ++r) {
        const GCRegion region = draft.region(r);
        if (!isControlRegionKind(region.kind)) {
            continue;
        }
        if (region.owner == kInvalidNodeRef || !draft.alive(region.owner) ||
            !inGraph(region.owner)) {
            continue;
        }
        for (gc_node_ref_t port : draft.regionPortsOf(r)) {
            requireAlive(region.owner, port, "region-port");
        }
    }
    requireAlive(kInvalidNodeRef, draft.entryNode(), "entry");
    requireAlive(kInvalidNodeRef, draft.exitNode(), "exit");
    requireAlive(kInvalidNodeRef, draft.outputNode(), "output");
    requireAlive(kInvalidNodeRef, draft.returnNode(), "return");

    plan.edgeCount        = static_cast<gc_cnt_t>(edgeCount);
    plan.orderEdgeCount   = static_cast<gc_cnt_t>(orderEdgeCount);
    plan.syncEdgeCount    = static_cast<gc_cnt_t>(syncEdgeCount);
    plan.payloadWordCount = static_cast<gc_cnt_t>(payloadWords);
    return plan;
}

GCGraphPayloadShape describeDraftPayload(const GraphDraft &draft, const DraftPayloadPlan &plan) {
    return GCGraphPayloadShape{
        .nodeCount        = static_cast<gc_cnt_t>(plan.nodes.size()),
        .edgeCount        = plan.edgeCount,
        .payloadWordCount = plan.payloadWordCount,
        .normPortCount    = static_cast<gc_cnt_t>(draft.normPorts().size()),
        .withPortCount    = static_cast<gc_cnt_t>(draft.withPorts().size()),
        .closureCount     = static_cast<gc_cnt_t>(draft.closureNodes().size()),
        .permissions    = std::any_of(
            plan.nodes.begin(),
            plan.nodes.end(),
            [&](const auto &planned) { return draft.nodePermissions(planned.draftId) != 0; }),
        .attrs = std::any_of(
            plan.nodes.begin(),
            plan.nodes.end(),
            [&](const auto &planned) { return draft.nodeAttrs(planned.draftId) != 0; }),
        .regions = std::any_of(
            plan.nodes.begin(),
            plan.nodes.end(),
            [&](const auto &planned) {
                return !planned.dead && draft.nodeRegion(planned.draftId) != 0;
            }),
        .regionCount     = static_cast<gc_cnt_t>(draft.regionCount()),
        .regionPortCount = static_cast<gc_cnt_t>(draft.regionPortCount()),
        .writingCount    = static_cast<gc_cnt_t>(draft.writings().size()),
        .orderEdgeCount  = plan.orderEdgeCount,
        .syncEdgeCount   = plan.syncEdgeCount,
        .branchCount     = static_cast<gc_cnt_t>(std::count_if(
            plan.nodes.begin(),
            plan.nodes.end(),
            [&](const auto &planned) {
                const DraftNodeHeader *header = draft.header(planned.draftId);
                return !planned.dead && header != nullptr &&
                       draft.view().kindOf(planned.draftId) == camel::graph::NodeKind::Pick;
            })),
        .base            = draft.baseGraph(),
    };
}

void emitDraftPayload(
    const GraphDraft &draft, const DraftPayloadPlan &plan, GCGraphPayloadArena &payload) {
    ASSERT(
        payload.nodeCount == static_cast<gc_cnt_t>(plan.nodes.size()),
        "Draft payload arena shape does not match the planned node count.");

    size_t inputCursor = 0;
    // Appends the runtime refs of `refs` to the input table; returns where they begin.
    auto appendInputs =
        [&](gc_node_ref_t user, std::span<const gc_node_ref_t> refs, std::string_view role)
        -> gc_off_t {
        const auto begin = static_cast<gc_off_t>(inputCursor);
        for (gc_node_ref_t draftRef : refs) {
            if (CAMEL_UNLIKELY(draftRef >= plan.runtimeRefsByDraftId.size())) {
                // A draft node's input names a node of the same draft, and the plan holds one entry
                // per node of it. A reference outside the plan -- `kInvalidNodeRef` is 0xffffffff
                // -- is a graph built with a hole in it, and read as an index it walks 16 GB past
                // the table. An `ASSERT` would be `((void)0)` under `NDEBUG`: the build that
                // ships would have no check here at all, so a hole the passes made would arrive as
                // a SIGSEGV with an empty stdout and no sentence (a transposed half whose answer
                // tuple was handed an empty cotangent). A throw and not an abort: a pass that
                // builds a graph the encoder cannot write is the pass's answer to give, and the
                // driver reports it as one (`reportPassFailure`), by name.
                throw std::runtime_error(
                    std::format(
                        "The {} input list of node {} names draft node {}, which is not one of the "
                        "{} nodes this graph's payload plan holds (it holds {}, the reserved empty "
                        "reference being {}). The graph was built with a hole where an input "
                        "belongs, "
                        "and no text of a program writes one: this is a shape the encoding was "
                        "never "
                        "given, so read the pass that built the graph rather than the program it "
                        "was "
                        "built from.",
                        role,
                        user,
                        draftRef,
                        plan.runtimeRefsByDraftId.size(),
                        plan.nodes.size(),
                        static_cast<gc_node_ref_t>(kInvalidNodeRef)));
            }
            const gc_node_ref_t runtimeRef = plan.runtimeRefsByDraftId[draftRef];
            GUARD(
                runtimeRef != kInvalidNodeRef,
                std::format(
                    "emitting the inputs of a node from the payload plan: draft node {} is in the "
                    "plan "
                    "but has no runtime node (it was dropped), so the input list would name "
                    "nothing",
                    draftRef));
            payload.inputs[inputCursor++] = runtimeRef;
        }
        return begin;
    };

    // A GATE forwards its **first** norm input: FastVM reads the producer, NodeVM reads the gate's
    // slot, so the slot must be the input's. The inputs after the first are the reads the gate
    // takes and are not what it hands on (design principles 3.1), and the walk to the forwarding
    // value is the one walk (`camel/runtime/draft.h#ungated`). Rewrites that rebind a gate's input
    // (inlining binds parameter gates to the caller's arguments) leave a stale slot, so it is
    // derived here. The owner of this rule is the encoder -- the payload plan in this file -- not
    // the draft's writers: it is the place that decides what the frozen graph holds, which is where
    // the order-edge filter sits too.
    const auto slotOf = [&](gc_node_ref_t id) {
        const gc_node_ref_t value = ungated(draft, id);
        // A GATE with no forwarded input is a port the runtime writes directly (the JOIN's
        // terminal port): it has its own slot, and `ungated` answers no node for it.
        const gc_node_ref_t slotOwner = value == kInvalidNodeRef ? id : value;
        const DraftNodeHeader *h      = draft.header(slotOwner);
        return h ? h->dataIndex : static_cast<gc_slot_idx_t>(0);
    };

    for (const PlannedDraftNode &planned : plan.nodes) {
        if (planned.dead) {
            GCNode &record   = payload.nodes[planned.ref];
            record.kind      = GCNodeKind::Dead;
            record.inBegin   = static_cast<gc_off_t>(inputCursor);
            continue;
        }
        const DraftNodeHeader *draftHeader = draft.header(planned.draftId);
        ASSERT(draftHeader != nullptr, "Draft payload emission requires a non-null node header.");
        CAMEL_LOG_INFO_S(
            "GCGraphBuild",
            "Emit node draftId={} runtimeRef={} kind={} payloadBytes={}.",
            planned.draftId,
            planned.ref,
            static_cast<int>(draftHeader->kind),
            draft.payloadOf(planned.draftId).size_bytes());
        GCNode &record     = payload.nodes[planned.ref];
        record.kind        = draftHeader->kind;
        record.flags       = draftHeader->runtimeFlags;
        record.dataIndex   = slotOf(planned.draftId);
        record.typeId      = typeIdOf(effectiveDraftNodeType(draft, *draftHeader));
        record.inBegin     = appendInputs(planned.ref, draft.normInputsOf(planned.draftId), "norm");
        const gc_off_t withAt =
            appendInputs(planned.ref, draft.withInputsOf(planned.draftId), "with");
        // The sync predecessors, then the order predecessors, each by node number (what makes one
        // graph have one table: what a dump prints and a hash mixes is the same on every build).
        // A node that arranges itself freely takes no order edge (`dropsOrder`); a graph that is a
        // part of the draft drops the order edge whose predecessor stayed behind.
        const auto appendSorted = [&](std::span<const gc_node_ref_t> inputs, bool dropUnmapped) {
            const gc_off_t begin = static_cast<gc_off_t>(inputCursor);
            std::vector<gc_node_ref_t> preds(inputs.begin(), inputs.end());
            std::sort(preds.begin(), preds.end());
            for (gc_node_ref_t pred : preds) {
                ASSERT(
                    pred < plan.runtimeRefsByDraftId.size(),
                    "Draft side-edge emission encountered a node outside the payload plan.");
                const gc_node_ref_t runtimePred = plan.runtimeRefsByDraftId[pred];
                if (runtimePred == kInvalidNodeRef && dropUnmapped) {
                    continue;
                }
                ASSERT(runtimePred != kInvalidNodeRef, "Draft side-edge emission met a dead node.");
                payload.inputs[inputCursor++] = runtimePred;
            }
            return begin;
        };
        const gc_off_t syncAt  = appendSorted(draft.syncInputsOf(planned.draftId), false);
        const gc_off_t orderAt = planned.dropsOrder
                                     ? static_cast<gc_off_t>(inputCursor)
                                     : appendSorted(draft.orderInputsOf(planned.draftId), true);
        // Origin ids index the origin table of the source manager, a vector of records: they
        // fit 32 bits long before memory runs out (design 3.8: a 32-bit OriginId per node).
        const uint64_t origin = draft.nodeOrigin(planned.draftId);
        // The groups are told apart by offsets from the first input: a node holds at most 65535
        // inputs (graph-model R4), and a node past it is a graph the encoding cannot write. It is
        // a resource limit, reported at this node's origin as RuntimeDiag::NodeInputLimitExceeded,
        // not a runtime fault the program could catch: a try block does not turn it into an error
        // value (docs/reference/program.cn.md 3).
        if (CAMEL_UNLIKELY(inputCursor - record.inBegin > kMaxNodeInputs)) {
            throw NodeInputLimitExceeded(planned.ref, inputCursor - record.inBegin, origin);
        }
        record.withOff  = static_cast<uint16_t>(withAt - record.inBegin);
        record.syncOff  = static_cast<uint16_t>(syncAt - record.inBegin);
        record.orderOff = static_cast<uint16_t>(orderAt - record.inBegin);
        record.payload = planned.payload;
        ASSERT(origin <= std::numeric_limits<uint32_t>::max(), "Origin id beyond 32 bits.");
        payload.origins[planned.ref] = static_cast<uint32_t>(origin);
        if (payload.permissions) {
            payload.permissions[planned.ref] = draft.nodePermissions(planned.draftId);
        }
        if (payload.attrs) {
            payload.attrs[planned.ref] = draft.nodeAttrs(planned.draftId);
        }
        if (payload.regions) {
            payload.regions[planned.ref] = draft.nodeRegion(planned.draftId);
        }
        const GCNode &header = record;

        const auto payloadBytes = draft.payloadOf(planned.draftId);
        switch (kindFactsOf(draftHeader->kind).body) {
        case NodeBody::FuncRef:
            if (!payloadBytes.empty()) {
                const GraphId callee = draft.calleeIdOf(planned.draftId);
                camel::core::SymId calleeName = draft.calleeNameOf(planned.draftId);
                if (calleeName == camel::core::kEmptySym &&
                    (draftHeader->kind == GCNodeKind::Func ||
                     draftHeader->kind == GCNodeKind::Bind) &&
                    payload.refNameByTarget != nullptr) {
                    if (const auto found = payload.refNameByTarget->find(callee);
                        found != payload.refNameByTarget->end()) {
                        calleeName = found->second;
                    }
                }
                // A by-name callee is indexed in the reference table by its encoded key; a
                // by-value callee by its graph id. A callee that is in neither is a graph the
                // encoder was not told this one refers to.
                if (calleeName != camel::core::kEmptySym) {
                    const auto *nameIndex = payload.refNameIndex;
                    const auto found =
                        nameIndex
                            ? nameIndex->find(calleeName)
                            : std::unordered_map<camel::core::SymId, uint32_t>::const_iterator{};
                    if (nameIndex == nullptr || found == nameIndex->end()) {
                        throw std::runtime_error(
                            std::format(
                                "A call or bind node {} names an environment-table entry that is "
                                "not among the references of this graph.",
                                planned.ref));
                    }
                    GCFuncRef body{.ref = found->second};
                    writeBody(payload.payload, header, body);
                    break;
                }
                const auto *refIndex = payload.refIndex;
                const auto found = refIndex
                                       ? refIndex->find(callee)
                                       : std::unordered_map<GraphId, uint32_t>::const_iterator{};
                if (refIndex == nullptr || found == refIndex->end()) {
                    throw std::runtime_error(
                        std::format(
                            "A call or bind node {} names a graph that is not among the graphs "
                            "this graph refers to (its reference table).",
                            planned.ref));
                }
                // The frozen node names the callee by its index in the reference table.
                GCFuncRef body{.ref = found->second};
                writeBody(payload.payload, header, body);
            }
            break;
        case NodeBody::LoopRef: {
            // A loop is its regions: nothing of the frozen payload is a graph, so the node is its
            // fields and nothing else.
            ASSERT(
                payloadBytes.size_bytes() >= sizeof(GCLoopRef),
                "Draft LOOP payload is missing.");
            const GCLoopBody body = draft.loopGraphsOf(planned.draftId);
            writeBody(
                payload.payload,
                header,
                GCLoopRef{
                    .kind            = body.kind,
                    .iterableForm    = body.iterableForm,
                    .collectionCount = body.collectionCount,
                });
        } break;
        case NodeBody::EachRef: {
            // An EACH is its body region and its iteration space (its normal inputs): the payload
            // is how the rounds join, and nothing else.
            ASSERT(
                payloadBytes.size_bytes() >= sizeof(GCEachRef),
                "Draft EACH payload is missing.");
            GCEachRef body{};
            std::memcpy(&body, payloadBytes.data(), sizeof(body));
            writeBody(payload.payload, header, body);
        } break;
        case NodeBody::CallBody:
            writeBody(
                payload.payload,
                header,
                payloadBytes.empty() ? GCCallBody{}
                                     : *reinterpret_cast<const GCCallBody *>(payloadBytes.data()));
            break;
        case NodeBody::OperBody:
            if (!payloadBytes.empty()) {
                std::memcpy(
                    payload.payload + header.payload,
                    payloadBytes.data(),
                    payloadBytes.size_bytes());
            }
            break;
        case NodeBody::PickBody: {
            GUARD(
                payloadBytes.size_bytes() >= sizeof(GCPickBody),
                std::format(
                    "emitting a PICK node: its payload holds no GCPickBody, so the arms it owns "
                    "cannot be read (it needs {} bytes of it)",
                    sizeof(GCPickBody)));
            GCPickBody body;
            std::memcpy(&body, payloadBytes.data(), sizeof(body));
            writeBody(payload.payload, header, body);
        } break;
        default:
            break;
        }
    }

    // The sentinel record: its first input ends the last node's input run.
    payload.nodes[plan.nodes.size()] = GCNode{
        .inBegin   = static_cast<gc_off_t>(inputCursor),
    };

    for (size_t i = 0; i < draft.normPorts().size(); ++i) {
        payload.normPorts[i] = plan.runtimeRefsByDraftId[draft.normPorts()[i]];
    }
    for (size_t i = 0; i < draft.withPorts().size(); ++i) {
        payload.withPorts[i] = plan.runtimeRefsByDraftId[draft.withPorts()[i]];
    }
    for (size_t i = 0; i < draft.closureNodes().size(); ++i) {
        payload.closure[i] = plan.runtimeRefsByDraftId[draft.closureNodes()[i]];
    }

    // The regions: the node references in them follow the numbering of the nodes; one to a node
    // a rewrite erased becomes "none".
    const auto mapRegionNode = [&](gc_node_ref_t ref) {
        return ref < plan.runtimeRefsByDraftId.size() ? plan.runtimeRefsByDraftId[ref]
                                                      : kInvalidNodeRef;
    };
    for (uint32_t r = 0; r < draft.regionCount(); ++r) {
        GCRegion region = draft.region(r);
        region.owner    = mapRegionNode(region.owner);
        region.result   = mapRegionNode(region.result);
        region.callSite = mapRegionNode(region.callSite);
        // A control region the graph being built has no owner for is dead: what it held went with
        // the node that ran it. A graph of the draft's every node keeps its regions as they are.
        if (plan.subset && region.owner == kInvalidNodeRef && isControlRegionKind(region.kind)) {
            region.kind = GCRegionKind::Dead;
        }
        payload.regionTable[r] = region;
    }
    for (uint32_t i = 0; i < draft.regionPortCount(); ++i) {
        payload.regionPorts[i] = mapRegionNode(draft.regionPort(i));
    }
    // The equivalences name nodes by the numbers the nodes have in this graph.
    for (size_t i = 0; i < draft.writings().size(); ++i) {
        WritingUnion entry = draft.writings()[i];
        entry.a            = mapRegionNode(entry.a);
        entry.b            = mapRegionNode(entry.b);
        ASSERT(
            entry.a != kInvalidNodeRef && entry.b != kInvalidNodeRef,
            "An equivalence names a node the graph does not have.");
        payload.writings[i] = entry;
    }

    // A graph without an entry starts at its first node.
    const auto firstNode =
        std::find_if(plan.nodes.begin(), plan.nodes.end(), [](const PlannedDraftNode &planned) {
            return !planned.dead;
        });
    payload.entryNode  = draft.entryNode() == kInvalidNodeRef
                             ? (firstNode == plan.nodes.end() ? kInvalidNodeRef : firstNode->ref)
                             : plan.runtimeRefsByDraftId[draft.entryNode()];
    payload.exitNode   = draft.exitNode() == kInvalidNodeRef
                             ? kInvalidNodeRef
                             : plan.runtimeRefsByDraftId[draft.exitNode()];
    payload.outputNode = draft.outputNode() == kInvalidNodeRef
                             ? payload.exitNode
                             : plan.runtimeRefsByDraftId[draft.outputNode()];
    payload.returnNode = draft.returnNode() == kInvalidNodeRef
                             ? kInvalidNodeRef
                             : plan.runtimeRefsByDraftId[draft.returnNode()];
    payload.returnKind = draft.returnKind();

    for (const PlannedDraftNode &planned : plan.nodes) {
        const DraftNodeHeader *draftHeader = draft.header(planned.draftId);
        if (draftHeader == nullptr || draftHeader->kind != GCNodeKind::Pick) {
            continue;
        }
        const auto payloadBytes = draft.payloadOf(planned.draftId);
        if (payloadBytes.size_bytes() < sizeof(GCPickBody)) {
            throw std::runtime_error(
                "Draft PICK payload became truncated during runtime payload verification.");
        }
        const auto *expected = reinterpret_cast<const GCPickBody *>(payloadBytes.data());
        const auto *written  = reinterpret_cast<const GCPickBody *>(
            payload.payload + payload.nodes[planned.ref].payload);
        if (expected->armCount != written->armCount) {
            throw std::runtime_error(
                std::format(
                    "PICK payload corruption after emit: draftId={} runtimeRef={} "
                    "expectedArmCount={} writtenArmCount={}.",
                    planned.draftId,
                    planned.ref,
                    expected->armCount,
                    written->armCount));
        }
    }

    ASSERT(
        inputCursor == payload.edgeCount,
        "Draft direct payload emission did not match edge count.");
}

} // namespace

std::vector<gc_node_ref_t> draftRuntimeNodeRefs(const GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    return planDraftPayload(draft).runtimeRefsByDraftId;
}

namespace {

/// A short spelling of a list of node references, for the sentences of the delivery check.
std::string spelledRefs(std::span<const gc_node_ref_t> refs) {
    if (refs.empty()) {
        return "none";
    }
    std::string text;
    for (size_t i = 0; i < refs.size(); ++i) {
        text += i == 0 ? "" : ",";
        text += std::to_string(refs[i]);
    }
    return text;
}

} // namespace

void verifyDraftDelivery(
    const GraphTransaction &transaction, const GCGraph &graph, std::string_view name) {
    const GraphDraft &draft                       = transaction.graph();
    const std::vector<gc_node_ref_t> draftToGraph = draftRuntimeNodeRefs(transaction);

    // The sentence every refusal carries: which graph, and which edge. A graph that does not hold
    // an edge its draft holds is an edit the caller wrote and will never see, so the commit is the
    // last place that can say so -- and the one place that knows both sides.
    const auto refuse = [&](const std::string &sentence) -> void {
        throw std::runtime_error(
            std::format(
                "the graph '{}' this commit made is not the draft it encoded: {}",
                name,
                sentence));
    };
    // The node the graph holds for a draft node. A live draft node the graph has no node for is
    // already a disagreement: the commit encoded this draft itself, so every one of them is there.
    const auto graphNodeOf = [&](gc_node_ref_t id) {
        const gc_node_ref_t ref = id < draftToGraph.size() ? draftToGraph[id] : kInvalidNodeRef;
        if (ref == kInvalidNodeRef || !graph.containsNodeRef(ref) || graph.node(ref) == nullptr ||
            graph.node(ref)->kind == GCNodeKind::Dead) {
            refuse(
                std::format(
                    "draft node {} is live and the graph has no node for it (the draft's numbering "
                    "gives "
                    "it {}, and the graph holds {} node place(s) that are not dead).",
                    id,
                    ref == kInvalidNodeRef ? std::string("nothing") : std::to_string(ref),
                    static_cast<uint64_t>(graph.storedNodeCount())));
        }
        return ref;
    };
    // The draft's inputs of one kind, in the graph's numbering, in the order the draft holds them.
    const auto mappedInputs =
        [&](gc_node_ref_t id, std::span<const gc_node_ref_t> inputs, const char *kind) {
            std::vector<gc_node_ref_t> refs;
            refs.reserve(inputs.size());
            for (gc_node_ref_t input : inputs) {
                const gc_node_ref_t pred =
                    input < draftToGraph.size() ? draftToGraph[input] : kInvalidNodeRef;
                if (pred == kInvalidNodeRef) {
                    refuse(
                        std::format(
                            "the draft's {} input of node {} names draft node {}, which the graph "
                            "has no node "
                            "for; a committed graph cannot hold an edge to nothing.",
                            kind,
                            id,
                            input));
                }
                refs.push_back(pred);
            }
            return refs;
        };
    // A run of inputs the graph must hold exactly as the draft does, in the same order (the normal
    // and context data ports are runs of one list and their order is the port order).
    const auto sameRun = [&](gc_node_ref_t id,
                             gc_node_ref_t ref,
                             const char *kind,
                             std::vector<gc_node_ref_t>
                                 expected,
                             std::span<const gc_node_ref_t>
                                 actual) {
        if (expected.size() == actual.size() &&
            std::equal(expected.begin(), expected.end(), actual.begin())) {
            return;
        }
        refuse(
            std::format(
                "node {} (graph node {}) has its {} inputs as [{}] in the draft and as [{}] in the "
                "graph.",
                id,
                ref,
                kind,
                spelledRefs(expected),
                spelledRefs(actual)));
    };
    // A set of side edges (order, sync): the graph holds one array per kind, sorted by (user,
    // pred), so the order the draft wrote them in says nothing.
    const auto sameSideEdges = [&](gc_node_ref_t id,
                                   gc_node_ref_t ref,
                                   const char *kind,
                                   std::vector<gc_node_ref_t>
                                       expected,
                                   std::vector<gc_node_ref_t>
                                       actual) {
        std::sort(expected.begin(), expected.end());
        std::sort(actual.begin(), actual.end());
        for (gc_node_ref_t pred : expected) {
            if (!std::binary_search(actual.begin(), actual.end(), pred)) {
                refuse(
                    std::format(
                        "the {} edge from node {} to node {} (graph nodes {} -> {}) is in the "
                        "draft and "
                        "not in the graph: the graph's {} inputs of that node are [{}].",
                        kind,
                        pred,
                        id,
                        pred,
                        ref,
                        kind,
                        spelledRefs(actual)));
            }
        }
        for (gc_node_ref_t pred : actual) {
            if (!std::binary_search(expected.begin(), expected.end(), pred)) {
                refuse(
                    std::format(
                        "the graph holds a {} edge from node {} to node {} (graph nodes {} -> {}) "
                        "that the "
                        "draft does not: the draft's {} inputs of that node are [{}].",
                        kind,
                        pred,
                        id,
                        pred,
                        ref,
                        kind,
                        spelledRefs(expected)));
            }
        }
    };
    const auto sidePreds = [&](gc_node_ref_t ref, bool order) {
        std::vector<gc_node_ref_t> preds;
        if (order) {
            for (const gc_node_ref_t pred : graph.orderInputsOf(ref)) {
                preds.push_back(pred);
            }
        } else {
            for (const gc_node_ref_t pred : graph.syncInputsOf(ref)) {
                preds.push_back(pred);
            }
        }
        std::sort(preds.begin(), preds.end());
        return preds;
    };

    // Every edge the draft holds, in the numbering the graph gives its nodes: the four groups
    // (normal and context data ports, a sync edge, an order edge), so a graph that lost or gained
    // one anywhere is caught.
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (draft.header(id) == nullptr || !draft.alive(id)) {
            continue;
        }
        const gc_node_ref_t ref = graphNodeOf(id);
        sameRun(
            id,
            ref,
            "normal",
            mappedInputs(id, draft.normInputsOf(id), "normal"),
            graph.normInputsOf(ref));
        sameRun(
            id,
            ref,
            "context",
            mappedInputs(id, draft.withInputsOf(id), "context"),
            graph.withInputsOf(ref));
        const std::vector<gc_node_ref_t> order = sidePreds(ref, true);
        if (takesNoOrder(draft, id)) {
            if (!order.empty()) {
                refuse(
                    std::format(
                        "the graph orders node {} (graph node {}) after [{}], and a node that "
                        "arranges "
                        "itself freely carries no order edge.",
                        id,
                        ref,
                        spelledRefs(order)));
            }
        } else {
            sameSideEdges(
                id,
                ref,
                "order",
                mappedInputs(id, draft.orderInputsOf(id), "order"),
                order);
        }
        sameSideEdges(
            id,
            ref,
            "sync",
            mappedInputs(id, draft.syncInputsOf(id), "sync"),
            sidePreds(ref, false));
    }

    // And the graph's side: a node or an edge nobody wrote is as wrong as one the draft lost. The
    // input groups were compared as sets above, so what is left is a node the draft has
    // no place for.
    std::vector<gc_node_ref_t> graphToDraft(graph.nodeCount(), kInvalidNodeRef);
    for (gc_node_ref_t id = 0; id < draftToGraph.size(); ++id) {
        const gc_node_ref_t ref = draftToGraph[id];
        if (ref != kInvalidNodeRef && ref < graphToDraft.size()) {
            graphToDraft[ref] = id;
        }
    }
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            continue;
        }
        if (graphToDraft[ref] == kInvalidNodeRef) {
            refuse(
                std::format(
                    "the graph holds node {} (kind {}) that the draft has no node for.",
                    ref,
                    static_cast<int>(node->kind)));
        }
    }
}

/// The graph a direct call node of a draft names, when the draft holds it. The payload's index
/// resolves in the draft's own reference table; a node whose index that table does not hold (a
/// pass that wrote the payload and has not added the ref, or a node read against a table it was
/// not built with) has no callee this reader can see, and the chain reading answers conservative
/// for it (`node_kind.h`, `CarriesOrder::Callee`).
static const GCGraph *draftChainCallee(const GraphDraft &draft, gc_node_ref_t id) {
    const std::span<const std::byte> payload = draft.payloadOf(id);
    if (payload.size() < sizeof(GCFuncRef)) {
        return nullptr;
    }
    const uint32_t index = reinterpret_cast<const GCFuncRef *>(payload.data())->ref;
    if (index >= draft.payloadGraphs().size()) {
        return nullptr;
    }
    const Program *program = draft.program();
    return program != nullptr ? program->graph(draft.payloadGraphs()[index]) : nullptr;
}

namespace {

/// The callee resolver a draft adds to the fact-layer chain reading: the callee is the graph the
/// draft names, resolved in the program the draft holds (`draftChainCallee`, `draft.program()`). A
/// draft the front end builds has no program, and a callee the program does not hold is no callee
/// the reader can see: both answer true, the conservative reading.
camel::facts::ChainCalleeOf draftChainCalleeOf(const GraphDraft &draft) {
    return [&draft](const camel::graph::Graph &, camel::graph::NodeRef node)
               -> const camel::graph::Graph * { return draftChainCallee(draft, node); };
}

} // namespace

bool isChainStatement(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || !draft.alive(id)) {
        return false;
    }
    return camel::facts::isChainStatement(draft, id, draftChainCalleeOf(draft));
}

bool occupiesChainPlace(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || !draft.alive(id)) {
        return false;
    }
    return camel::facts::occupiesChainPlace(
        draft,
        id,
        draftChainCalleeOf(draft),
        [](const camel::graph::Graph &graph, gc_node_ref_t pred, gc_node_ref_t user) {
            return readsWaitOnWrite(static_cast<const GraphDraft &>(graph), pred, user);
        });
}

bool isBlockValue(const GraphDraft &draft, gc_node_ref_t id) {
    return camel::facts::isBlockValue(draft.view(), id, {draft.outputNode(), draft.returnNode()});
}

bool nodeMayFault(const GraphDraft &draft, gc_node_ref_t id, bool byShape) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || !draft.alive(id)) {
        return true;
    }
    if (draft.view().kindOf(id) == camel::graph::NodeKind::Oper) {
        const std::span<const std::byte> payload = draft.payloadOf(id);
        const camel::core::OperId oper =
            payload.size() >= sizeof(GCOperBody)
                ? reinterpret_cast<const GCOperBody *>(payload.data())->oper
                : camel::core::kNoOper;
        if (camel::ops::takesItsOperandAsItsType(shapeOfOperator(oper))) {
            const auto inputs             = draft.normInputsOf(id);
            const DraftNodeHeader *source = inputs.size() == 1 ? draft.header(inputs[0]) : nullptr;
            return nodeMayFault(
                header->kind,
                oper,
                header->dataType,
                source != nullptr ? source->dataType : nullptr);
        }
        bool fixed = byShape && shapesAreFixed(header->dataType);
        for (gc_node_ref_t input : draft.normInputsOf(id)) {
            const DraftNodeHeader *in = draft.header(input);
            fixed                     = fixed && in != nullptr && shapesAreFixed(in->dataType);
        }
        return nodeMayFault(header->kind, oper, nullptr, nullptr, fixed);
    }
    return nodeMayFault(header->kind, camel::core::kNoOper);
}

bool isUnanchoredPure(const GraphDraft &draft, gc_node_ref_t node) {
    const DraftNodeHeader *header = draft.header(node);
    if (header == nullptr || !draft.alive(node)) {
        return false;
    }
    if (draft.view().kindOf(node) == camel::graph::NodeKind::Oper) {
        const std::span<const std::byte> payload = draft.payloadOf(node);
        if (payload.size() < sizeof(GCOperBody) ||
            !camel::core::OperatorTable::instance().mayBeRecomputed(
                reinterpret_cast<const GCOperBody *>(payload.data())->oper)) {
            return false;
        }
    } else {
        return false;
    }
    const auto anyOf = [&](auto... groups) { return (!groups.empty() || ...); };
    return !anyOf(
        draft.orderInputsOf(node),
        draft.syncInputsOf(node),
        draft.orderUsersOf(node),
        draft.syncUsersOf(node));
}

namespace {

/// The one walk behind both faces of a graph, with the smallest shim each side needs: a draft
/// spells its edges with `syncInputsOf` and its region ports `regionPortsOf`, a frozen graph spells
/// them `syncInputsOf` and `regionPorts`, and a branch's join lives in
/// `DraftPickPayload` on one side and in `GCPickBody` on the other. Everything else -- what makes a
/// node alive, what the roots are, which inputs carry reachability -- is written once, below.
struct DraftLiveFace {
    const GraphDraft &draft;

    bool alive(gc_node_ref_t ref) const { return draft.header(ref) != nullptr && draft.alive(ref); }
    GCNodeKind kindOf(gc_node_ref_t ref) const {
        const DraftNodeHeader *header = draft.header(ref);
        return header != nullptr ? header->kind : GCNodeKind::Dead;
    }
    void roots(std::vector<gc_node_ref_t> &into) const {
        for (gc_node_ref_t ref :
             {draft.entryNode(), draft.exitNode(), draft.outputNode(), draft.returnNode()}) {
            into.push_back(ref);
        }
        for (gc_node_ref_t ref : draft.normPorts()) {
            into.push_back(ref);
        }
        for (gc_node_ref_t ref : draft.withPorts()) {
            into.push_back(ref);
        }
        for (gc_node_ref_t ref : draft.closureNodes()) {
            into.push_back(ref);
        }
    }
    /// A passive observation is kept in the graph even when nothing reads its result: whether it
    /// runs is the planner's decision, not the encoder's, and dropping it here would erase the
    /// observation from every backend. Its operands are retained with it for the same reason.
    void passiveObservations(std::vector<gc_node_ref_t> &into) const {
        for (gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
            const DraftNodeHeader *header = draft.header(ref);
            if (header == nullptr || header->kind != GCNodeKind::Oper || !draft.alive(ref)) {
                continue;
            }
            const std::span<const std::byte> payload = draft.payloadOf(ref);
            if (payload.size() < sizeof(GCOperBody)) {
                continue;
            }
            const camel::core::OperId oper =
                reinterpret_cast<const GCOperBody *>(payload.data())->oper;
            if (camel::core::OperatorTable::instance().isPassiveObservation(oper)) {
                into.push_back(ref);
            }
        }
    }
    std::span<const gc_node_ref_t> normInputsOf(gc_node_ref_t ref) const {
        return draft.normInputsOf(ref);
    }
    gc_node_ref_t decidingOwnerOf(uint32_t region) const {
        return camel::runtime::decidingOwnerOf(camel::graph::DraftGraphAdapter(draft), region);
    }

    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t ref) const {
        return draft.withInputsOf(ref);
    }
    std::span<const gc_node_ref_t> syncInputsOf(gc_node_ref_t ref) const {
        return draft.syncInputsOf(ref);
    }
    uint32_t loopRegionOf(gc_node_ref_t ref, GCRegionKind part) const {
        return draft.loopRegionOf(ref, part);
    }
    std::span<const gc_node_ref_t> regionPortsOf(uint32_t region) const {
        return draft.regionPortsOf(region);
    }
    std::vector<uint32_t> regionsOwnedBy(gc_node_ref_t ref) const {
        return draft.view().regionsOwnedBy(ref);
    }
    gc_node_ref_t regionResultOf(uint32_t region) const {
        return region < draft.regionCount() ? draft.region(region).result : kInvalidNodeRef;
    }
    uint32_t regionOf(gc_node_ref_t ref) const { return draft.nodeRegion(ref); }
    uint32_t regionCount() const { return static_cast<uint32_t>(draft.regionCount()); }
    GCRegionKind regionKindOf(uint32_t region) const {
        return region < draft.regionCount() ? draft.region(region).kind : GCRegionKind::Dead;
    }
    gc_node_ref_t regionOwnerOf(uint32_t region) const {
        return region < draft.regionCount() ? draft.region(region).owner : kInvalidNodeRef;
    }
    uint32_t regionParentOf(uint32_t region) const {
        return region < draft.regionCount() ? draft.region(region).parent : 0;
    }
};

struct FrozenLiveFace {
    const GCGraph &graph;

    bool alive(gc_node_ref_t ref) const {
        if (ref == kInvalidNodeRef || !graph.containsNodeRef(ref)) {
            return false;
        }
        const GCNode *node = graph.node(ref);
        return node != nullptr && node->kind != GCNodeKind::Dead;
    }
    GCNodeKind kindOf(gc_node_ref_t ref) const {
        const GCNode *node = graph.node(ref);
        return node != nullptr ? node->kind : GCNodeKind::Dead;
    }
    void roots(std::vector<gc_node_ref_t> &into) const {
        for (gc_node_ref_t ref :
             {graph.entryNodeRef(),
              graph.exitNodeRef(),
              graph.outputNodeRef(),
              graph.returnNodeRef()}) {
            into.push_back(ref);
        }
        for (gc_node_ref_t ref : graph.normPorts()) {
            into.push_back(ref);
        }
        for (gc_node_ref_t ref : graph.withPorts()) {
            into.push_back(ref);
        }
        for (gc_node_ref_t ref : graph.closureNodes()) {
            into.push_back(ref);
        }
    }
    /// Keep every passive observation in the encoded graph even when its result is unused; the
    /// planner decides whether it runs, and a backend still needs its operands encoded.
    void passiveObservations(std::vector<gc_node_ref_t> &into) const {
        for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
            const GCNode *node = graph.node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Oper) {
                continue;
            }
            const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
            if (body != nullptr &&
                camel::core::OperatorTable::instance().isPassiveObservation(body->oper)) {
                into.push_back(ref);
            }
        }
    }
    std::span<const gc_node_ref_t> normInputsOf(gc_node_ref_t ref) const {
        return graph.normInputsOf(ref);
    }
    gc_node_ref_t decidingOwnerOf(uint32_t region) const {
        return camel::runtime::decidingOwnerOf(camel::graph::FrozenGraphAdapter(graph), region);
    }

    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t ref) const {
        return graph.withInputsOf(ref);
    }
    /// The frozen graph carries a sync edge as an edge record that names its node; the walk wants
    /// the node, so the shim unwraps it here rather than making the walk know two spellings.
    std::vector<gc_node_ref_t> syncInputsOf(gc_node_ref_t ref) const {
        std::vector<gc_node_ref_t> inputs;
        for (const gc_node_ref_t pred : graph.syncInputsOf(ref)) {
            inputs.push_back(pred);
        }
        return inputs;
    }
    uint32_t loopRegionOf(gc_node_ref_t ref, GCRegionKind part) const {
        return graph.loopRegionOf(ref, part);
    }
    std::span<const gc_node_ref_t> regionPortsOf(uint32_t region) const {
        return graph.regionPorts(region);
    }
    std::vector<uint32_t> regionsOwnedBy(gc_node_ref_t ref) const {
        return graph.view().regionsOwnedBy(ref);
    }
    gc_node_ref_t regionResultOf(uint32_t region) const {
        if (region >= graph.regionCount()) {
            return kInvalidNodeRef;
        }
        const GCRegion *one = graph.region(region);
        return one != nullptr ? one->result : kInvalidNodeRef;
    }
    uint32_t regionOf(gc_node_ref_t ref) const { return graph.nodeRegion(ref); }
    uint32_t regionCount() const { return static_cast<uint32_t>(graph.regionCount()); }
    GCRegionKind regionKindOf(uint32_t region) const {
        if (region >= graph.regionCount()) {
            return GCRegionKind::Dead;
        }
        const GCRegion *one = graph.region(region);
        return one != nullptr ? one->kind : GCRegionKind::Dead;
    }
    gc_node_ref_t regionOwnerOf(uint32_t region) const {
        if (region >= graph.regionCount()) {
            return kInvalidNodeRef;
        }
        const GCRegion *one = graph.region(region);
        return one != nullptr ? one->owner : kInvalidNodeRef;
    }
    uint32_t regionParentOf(uint32_t region) const {
        if (region == 0 || region >= graph.regionCount()) {
            return 0;
        }
        const GCRegion *one = graph.region(region);
        return one != nullptr ? one->parent : 0;
    }
};

template <typename Face> std::vector<gc_node_ref_t> liveNodesWith(const Face &face) {
    std::unordered_set<gc_node_ref_t> visited;

    // The one reachability walk: the value and sync inputs of a node, and the region structure a
    // control node needs to have a value at all. It adds every node it can reach to `seen`; the
    // caller decides which set is walked.
    const auto addReachable = [&](const std::vector<gc_node_ref_t> &seeds,
                                  std::unordered_set<gc_node_ref_t> &seen) {
        std::vector<gc_node_ref_t> worklist;
        const auto push = [&](gc_node_ref_t ref) {
            if (ref != kInvalidNodeRef && face.alive(ref) && seen.insert(ref).second) {
                worklist.push_back(ref);
            }
        };
        for (gc_node_ref_t seed : seeds) {
            push(seed);
        }
        while (!worklist.empty()) {
            const gc_node_ref_t current = worklist.back();
            worklist.pop_back();
            for (gc_node_ref_t input : face.normInputsOf(current)) {
                push(input);
            }
            for (gc_node_ref_t input : face.withInputsOf(current)) {
                push(input);
            }
            // A sync edge carries "used" (docs/design/evaluation/evaluation.cn.md 2): the statement
            // written before this one in the same `sync` block is live exactly as a data input is.
            for (gc_node_ref_t input : face.syncInputsOf(current)) {
                push(input);
            }
            const GCNodeKind kind = face.kindOf(current);
            if (kind == GCNodeKind::Loop) {
                // The ports of its regions are part of it, whether the code reads them or not, and
                // so is each region's result. The body's and condition's results are With inputs of
                // the node, but the filter's is not: the plan reads it off the filter region, so
                // without this root the filter's nodes are dropped from the runtime graph and the
                // region is left naming a node it does not have.
                for (auto part :
                     {GCRegionKind::LoopCond, GCRegionKind::LoopFilter, GCRegionKind::LoopBody}) {
                    if (const uint32_t region = face.loopRegionOf(current, part); region != 0) {
                        for (gc_node_ref_t port : face.regionPortsOf(region)) {
                            push(port);
                        }
                        push(face.regionResultOf(region));
                    }
                }
            }
            if (kind == GCNodeKind::Each) {
                // The ports of its regions are part of it, whether the code reads them or not: the
                // rounds are the node's, and the element a round is given is the port its region
                // declares. An element the element expression never reads is still one the round
                // is handed, so the port is live even with no reader inside the region -- the
                // walk seeds a LOOP's two regions the same way, and for the same reason. Without
                // it the subset encode drops the port and writes a kInvalidNodeRef into the
                // region's port table, which the seal refuses for a control region
                // (validateRuntimeRegions, "a port the graph does not have").
                for (const auto regionId : face.regionsOwnedBy(current)) {
                    const GCRegionKind regionKind = face.regionKindOf(regionId);
                    if (regionKind == GCRegionKind::EachCond ||
                        regionKind == GCRegionKind::EachBody ||
                        regionKind == GCRegionKind::EachKey) {
                        for (gc_node_ref_t port : face.regionPortsOf(regionId)) {
                            push(port);
                        }
                    }
                }
            }
            if (kind == GCNodeKind::Join) {
                // A JOIN has no inputs of its own: its segments are what it runs, and the value a
                // segment exports is the only edge from it to the node that owns it. The subset
                // encode therefore has to seed each segment's result (and its ports) from the
                // JOIN, or the segment's nodes are outside the live set and the owner answers no
                // result at all.
                for (const uint32_t region : face.regionsOwnedBy(current)) {
                    if (region == 0) {
                        continue;
                    }
                    push(face.regionResultOf(region));
                    for (gc_node_ref_t port : face.regionPortsOf(region)) {
                        push(port);
                    }
                }
            }
        }
    };

    std::vector<gc_node_ref_t> roots;
    face.roots(roots);
    addReachable(roots, visited);

    // A passive observation is in the graph even when no value reaches it (its result is
    // unused); the planner, not the encoder, decides whether it runs. It is rooted only when the
    // region it stands in is already part of the graph: a branch the program never takes does
    // not run its observation, and encoding a node into a region whose owner is dead would leave
    // a node in a region the graph does not have. Its inputs come with it, as the region-owner
    // check below is applied to the whole closure: an operand that would be computed in a region
    // that does not run is not computed for the observation either.
    const auto regionOwnerEncoded = [&](gc_node_ref_t ref,
                                        const std::unordered_set<gc_node_ref_t> &closure) {
        uint32_t region = face.regionOf(ref);
        for (uint32_t hops = 0; region != 0; ++hops) {
            if (hops > face.regionCount()) {
                return false;
            }
            const GCRegionKind kind = face.regionKindOf(region);
            if (kind == GCRegionKind::Dead) {
                return false;
            }
            if (isControlRegionKind(kind)) {
                const gc_node_ref_t owner = face.regionOwnerOf(region);
                if (owner == kInvalidNodeRef ||
                    (!visited.contains(owner) && !closure.contains(owner))) {
                    return false;
                }
            }
            region = face.regionParentOf(region);
        }
        return region == 0;
    };
    for (bool grew = true; grew;) {
        grew = false;
        std::vector<gc_node_ref_t> passive;
        face.passiveObservations(passive);
        for (gc_node_ref_t observation : passive) {
            if (visited.contains(observation)) {
                continue;
            }
            std::unordered_set<gc_node_ref_t> closure;
            addReachable(std::vector<gc_node_ref_t>{observation}, closure);
            bool encodable = true;
            for (gc_node_ref_t node : closure) {
                if (!regionOwnerEncoded(node, closure)) {
                    encodable = false;
                    break;
                }
            }
            if (!encodable) {
                continue;
            }
            for (gc_node_ref_t node : closure) {
                if (visited.insert(node).second) {
                    grew = true;
                }
            }
        }
    }

    // What a region owes its writes is not seeded here: it is an edge laid once when the graph was
    // built (`Builder::layRegionWriteEdges`), and
    // this walk reaches it like any other sync edge.
    std::vector<gc_node_ref_t> live(visited.begin(), visited.end());
    std::sort(live.begin(), live.end());
    return live;
}

} // namespace

std::vector<gc_node_ref_t> liveNodesOf(const GraphDraft &draft) {
    return liveNodesWith(DraftLiveFace{draft});
}

std::vector<gc_node_ref_t> liveNodesOf(const GCGraph &graph) {
    return liveNodesWith(FrozenLiveFace{graph});
}

bool isUnreadClosure(const GraphDraft &draft, gc_node_ref_t node) {
    const DraftNodeHeader *header = draft.header(node);
    if (header == nullptr || !draft.alive(node) ||
        (draft.view().kindOf(node) != camel::graph::NodeKind::Func &&
         draft.view().kindOf(node) != camel::graph::NodeKind::Bind)) {
        return false;
    }
    const std::span<const gc_node_ref_t> exported = draft.closureNodes();
    if (std::find(exported.begin(), exported.end(), node) != exported.end()) {
        return false;
    }
    const auto anyOf = [&](auto... groups) { return (!groups.empty() || ...); };
    return !anyOf(
        draft.orderInputsOf(node),
        draft.syncInputsOf(node),
        draft.orderUsersOf(node),
        draft.syncUsersOf(node));
}

uint32_t aggregateArity(const GraphDraft &draft, gc_node_ref_t ref) {
    const DraftNodeHeader *header = draft.header(ref);
    if (header == nullptr || !draft.alive(ref)) {
        return 0;
    }
    const auto fill = fillPayloadOf(draft, ref);
    if (!fill || fill->fillKind != GCFillKind::Tuple) {
        return 0;
    }
    return static_cast<uint32_t>(fill->values.size());
}

uint32_t aggregateArity(const GCGraph &graph, gc_node_ref_t ref) {
    const auto fill = fillPayloadOf(graph, ref);
    if (!fill || fill->fillKind != GCFillKind::Tuple) {
        return 0;
    }
    return static_cast<uint32_t>(fill->values.size());
}

std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>>
GCGraph::intervalBoundsOf(gc_node_ref_t ref) const {
    const auto fill = fillPayloadOf(*this, ref);
    if (!fill || fill->values.size() != 2) {
        return std::nullopt;
    }
    std::optional<gc_node_ref_t> from, to;
    for (size_t i = 0; i < fill->values.size(); ++i) {
        const size_t component = static_cast<size_t>(fill->slots[i]);
        if (component == 0) {
            from = fill->values[i];
        } else if (component == 1) {
            to = fill->values[i];
        }
    }
    if (!from.has_value() || !to.has_value()) {
        return std::nullopt;
    }
    return std::pair{*from, *to};
}

AggregateTailVerdict aggregateTailVerdict(const GraphDraft &draft, gc_node_ref_t ref) {
    const uint32_t arity = aggregateArity(draft, ref);
    if (arity < 2) {
        return AggregateTailVerdict::NotAnAggregate;
    }
    // The members of an aggregate are the frame slots its construction names (a span of
    // `gc_slot_idx_t`), not its ordinary inputs: an aggregate with two members has one
    // input. So the member-to-node mapping this question needs is the inversion "which node writes
    // that slot", which no layer provides yet -- and until it does, the only honest answer is that
    // the shape cannot be judged.
    return AggregateTailVerdict::MappingMismatch;
}

AggregateTailVerdict aggregateTailVerdict(const GCGraph &graph, gc_node_ref_t ref) {
    if (aggregateArity(graph, ref) < 2) {
        return AggregateTailVerdict::NotAnAggregate;
    }
    return AggregateTailVerdict::MappingMismatch;
}

const char *aggregateTailVerdictName(AggregateTailVerdict verdict) {
    switch (verdict) {
    case AggregateTailVerdict::NotAnAggregate:
        return "not-an-aggregate";
    case AggregateTailVerdict::MappingMismatch:
        return "mapping-mismatch";
    }
    return "unknown";
}

bool carriesOrdering(const GraphDraft &draft, gc_node_ref_t node) {
    const DraftNodeHeader *header = draft.header(node);
    if (header == nullptr) {
        return false;
    }
    // Which order a kind carries, asked once in the table and not read off the kind here. A kind
    // that owns a region carries the order of what runs inside it
    // (docs/design/graph-model/model.cn.md 5.2); a gate carries the one a sync block's chain writes
    // (5.3); the operator's answer is its record's.
    switch (kindFactsOf(header->kind).carriesOrder) {
    case CarriesOrder::Never:
        return false; // a value, or not a node of a graph a pass works on
    case CarriesOrder::Always:
        return true;
    case CarriesOrder::WithRegion:
        return true;
    case CarriesOrder::Callee: {
        // A direct call carries the order where its callee says so: the declaration names an
        // effect or the callee's body holds a chain statement. A call of a freely arrangeable
        // callee is a value a pass may compute for itself, so it carries none. The callee is the
        // graph the draft names, resolved in the program the draft holds; without either, the
        // answer is true (the same reading `isChainStatement` takes above).
        return camel::facts::isChainStatement(draft, node, draftChainCalleeOf(draft));
    }
    case CarriesOrder::FactLayer: {
        // Every other node carries the order when either of two questions is answered yes: whether
        // a pass may move it (`core.arrangeable`, design principles 3.4), which is the fact's
        // answer and not a second reading of the node's kind; and whether it may be recomputed
        // ahead of time (`OperatorTable::mayBeRecomputed`), which the fact layer has no term for.
        // An operator whose result may not be recomputed has to stay where the program wrote it
        // even when it is pure and infallible, and this is the only place a node's own operator is
        // asked that question. The shapes of the types (`byShape`) do not answer it: what a pair of
        // types decides is a conversion's fault term, which the fact reads at the node
        // (`termsOfOperNode`), so a caller holding a pair asks the fact.
        const camel::core::OperId oper = draft.view().operatorOf(node);
        // A passive observation carries no order: it is not a statement of the program's chain and
        // no pass may hand a chain place to it (design principles 3.1;
        // docs/design/evaluation/resources.cn.md 3). Its run follows from what is already computed,
        // not from an order edge.
        if (oper != camel::core::kNoOper &&
            camel::core::OperatorTable::instance().isPassiveObservation(oper)) {
            return false;
        }
        if (oper != camel::core::kNoOper &&
            !camel::core::OperatorTable::instance().mayBeRecomputed(oper)) {
            return true;
        }
        return !camel::facts::nodeIsFreelyArrangeable(draft, node);
    }
    }
}

void collectStaticGraphRefsRecursive(
    const Program &program, std::vector<GraphId> &refs,
    std::vector<std::pair<GraphId, camel::core::SymId>> &namedValues, slot_t slot, Type *type,
    std::unordered_set<const Object *> &visited);

GCGraphDebugRecord *
createGraphDebugRecord(std::string mangledName, std::string name, bool nameComesFromSource) {
    auto *record                = new GCGraphDebugRecord();
    record->mangledName         = std::move(mangledName);
    record->name                = std::move(name);
    record->nameComesFromSource = nameComesFromSource;
    return record;
}

void recordDraftDebugData(
    GCGraphDebugRecord *record, const GraphDraft &draft,
    std::optional<std::span<const gc_node_ref_t>> live) {
    if (!record) {
        return;
    }
    const bool subset = live.has_value();
    std::unordered_set<gc_node_ref_t> liveSet;
    if (subset) {
        liveSet.insert(live->begin(), live->end());
    }
    const auto inGraph       = [&](gc_node_ref_t id) { return !subset || liveSet.contains(id); };
    record->implKernelUri    = draft.implKernelUri();
    record->declarationFacts = draft.declarationFacts();
    record->captureNames.assign(draft.captureNames().begin(), draft.captureNames().end());
    record->subGraphs.assign(draft.subGraphs().begin(), draft.subGraphs().end());
    record->lineageRefs.assign(draft.lineageRefs().begin(), draft.lineageRefs().end());
    record->nodeNames.clear();
    record->valueMoves.clear();
    const bool moved = !draft.valueMoves().empty();
    bool named = false;
    for (gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
        if (draft.alive(ref) && inGraph(ref) && draft.nodeName(ref) != camel::core::kEmptySym) {
            named = true;
        }
    }

    if (named || moved) {
        // The names are indexed by runtime node id, not by draft place: the commit drops dead
        // places and may number the rest differently, and a graph built from a part of the
        // draft's nodes has only that part.
        const DraftPayloadPlan plan = planDraftPayload(draft, live);
        const auto runtimeOf        = [&](gc_node_ref_t id) {
            return id < plan.runtimeRefsByDraftId.size() ? plan.runtimeRefsByDraftId[id]
                                                         : kInvalidNodeRef;
        };
        if (named) {
            record->nodeNames.assign(plan.nodes.size(), camel::core::kEmptySym);

            for (gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
                if (!draft.alive(ref) || !inGraph(ref) ||
                    draft.nodeName(ref) == camel::core::kEmptySym) {
                    continue;
                }
                const gc_node_ref_t runtime = runtimeOf(ref);

                if (runtime != kInvalidNodeRef && runtime < record->nodeNames.size()) {
                    record->nodeNames[runtime] = draft.nodeName(ref);
                }
            }
        }
        if (moved) {
            // The value that moved is named by the id it had in the draft that made this version,
            // and the node that carries it now by the id it has here: the old node is exactly what
            // the edit took out, so it has no place in this graph to be named by. A carrier that is
            // not in this graph is a move this graph cannot answer for (a graph built from a part
            // of the draft), so that move is left out rather than told as an erasure.
            record->valueMoves.reserve(draft.valueMoves().size());
            // Which carrier came in as a copy of another graph's node (an inline splice): cold
            // data's reader says so, and it is only this side of the record that can ask a region.
            std::vector<uint8_t> inCopiedBody;
            inCopiedBody.reserve(draft.valueMoves().size());
            for (const ValueMove &move : draft.valueMoves()) {
                bool copied = false;
                // A carrier may be gone by the time the version is finished (another edit moved the
                // value again, or took the node out): a node that is not in the draft has no region
                // to ask, and the erasure that follows says what became of it.
                if (move.to != kInvalidNodeRef && draft.alive(move.to)) {
                    const uint32_t region = draft.nodeRegion(move.to);
                    copied = region != 0 && draft.region(region).kind == GCRegionKind::Inline;
                }
                if (move.to != kInvalidNodeRef) {
                    const gc_node_ref_t to = runtimeOf(move.to);
                    if (to == kInvalidNodeRef) {
                        continue;
                    }
                    record->valueMoves.emplace_back(move.from, to);
                } else {
                    record->valueMoves.emplace_back(move.from, kInvalidNodeRef);
                }
                inCopiedBody.push_back(copied ? uint8_t{1} : uint8_t{0});
            }
            // The record is what a reader holding the graph follows to answer "where did this value
            // go" after the run (provenance design 3): each entry says which answer it is, a
            // carrier or the value not being computed any more. Nothing on the execution path reads
            // the record, and these lines are silent unless the reader raised the log threshold.
            size_t dropped = 0;
            for (size_t i = 0; i < record->valueMoves.size(); ++i) {
                const auto &[from, to] = record->valueMoves[i];
                const bool copied      = i < inCopiedBody.size() && inCopiedBody[i] != 0;
                if (to == kInvalidNodeRef) {
                    ++dropped;
                    CAMEL_LOG_INFO_S(
                        "Provenance",
                        "graph '{}': value {} is not computed any more.",
                        record->name,
                        from);
                } else if (copied) {
                    CAMEL_LOG_INFO_S(
                        "Provenance",
                        "graph '{}': value {} of another graph's body is carried by {}.",
                        record->name,
                        from,
                        to);
                } else {
                    CAMEL_LOG_INFO_S(
                        "Provenance",
                        "graph '{}': value {} is carried by {}.",
                        record->name,
                        from,
                        to);
                }
            }
            if (!record->valueMoves.empty()) {
                CAMEL_LOG_INFO_S(
                    "Provenance",
                    "graph '{}': {} value move(s), {} of them to no carrier.",
                    record->name,
                    record->valueMoves.size(),
                    dropped);
            }
        }
    }
}

GCGraphNativePayload
allocPayloadInArena(FixedBufferAllocator &arena, const GCGraphPayloadShape &shape) {
    GCGraphNativePayload payload{};
    payload.chunkCount = static_cast<gc_cnt_t>(nodeChunkCount(shape.nodeCount));
    payload.chunks     = static_cast<GCNodeChunk **>(arena.alloc(
        camel::core::mm::alignUp(
            sizeof(GCNodeChunk *) * std::max<size_t>(payload.chunkCount, 1),
            alignof(GCNodeChunk *)),
        alignof(GCNodeChunk *)));
    std::fill_n(payload.chunks, std::max<size_t>(payload.chunkCount, 1), nullptr);
    payload.hasPermissions   = shape.permissions;
    payload.hasAttrs         = shape.attrs;
    payload.hasRegions       = shape.regions;
    payload.regionTable      = arenaAllocArray<GCRegion>(arena, shape.regionCount);
    payload.regionCount      = shape.regionCount;
    payload.regionPorts      = arenaAllocArray<gc_node_ref_t>(arena, shape.regionPortCount);
    payload.regionPortCount  = shape.regionPortCount;
    payload.writings         = arenaAllocArray<WritingUnion>(arena, shape.writingCount);
    payload.writingCount     = shape.writingCount;
    payload.orderEdgeCount   = shape.orderEdgeCount;
    payload.syncEdgeCount    = shape.syncEdgeCount;
    payload.normPorts        = arenaAllocArray<gc_node_ref_t>(arena, shape.normPortCount);
    payload.withPorts        = arenaAllocArray<gc_node_ref_t>(arena, shape.withPortCount);
    payload.closure          = arenaAllocArray<gc_node_ref_t>(arena, shape.closureCount);
    payload.nodeCount        = shape.nodeCount;
    payload.edgeCount        = shape.edgeCount;
    payload.payloadWordCount = shape.payloadWordCount;
    payload.normPortCount    = shape.normPortCount;
    payload.withPortCount    = shape.withPortCount;
    payload.closureCount     = shape.closureCount;
    return payload;
}

/// The arrays the encoder writes into while it numbers and links the nodes, with the offsets of
/// the whole graph. buildNodeChunks cuts them into the chunks the graph keeps.
struct PayloadStaging {
    std::vector<GCNode> nodes; // nodeCount + 1 records; the last is a sentinel
    std::vector<uint32_t> origins;
    std::vector<camel::core::sem::PermissionMask> permissions;
    std::vector<uint32_t> attrs;
    std::vector<uint32_t> regions;
    std::vector<gc_node_ref_t> inputs;
    std::vector<gc_payload_word_t> payload;
};

GCGraphPayloadArena makePayloadArenaView(GCGraphNativePayload &payload, PayloadStaging &staging) {
    return GCGraphPayloadArena{
        .nodes            = staging.nodes.data(),
        .origins          = staging.origins.data(),
        .permissions      = staging.permissions.empty() ? nullptr : staging.permissions.data(),
        .attrs            = staging.attrs.empty() ? nullptr : staging.attrs.data(),
        .regions          = staging.regions.empty() ? nullptr : staging.regions.data(),
        .regionTable      = payload.regionTable,
        .regionPorts      = payload.regionPorts,
        .regionCount      = payload.regionCount,
        .regionPortCount  = payload.regionPortCount,
        .writings         = payload.writings,
        .writingCount     = payload.writingCount,
        .orderEdgeCount   = payload.orderEdgeCount,
        .syncEdgeCount    = payload.syncEdgeCount,
        .inputs           = staging.inputs.data(),
        .payload          = staging.payload.data(),
        .normPorts        = payload.normPorts,
        .withPorts        = payload.withPorts,
        .closure          = payload.closure,
        .nodeCount        = payload.nodeCount,
        .edgeCount        = payload.edgeCount,
        .payloadWordCount = payload.payloadWordCount,
        .normPortCount    = payload.normPortCount,
        .withPortCount    = payload.withPortCount,
        .closureCount     = payload.closureCount,
        .entryNode        = payload.entryNode,
        .exitNode         = payload.exitNode,
        .outputNode       = payload.outputNode,
        .returnNode       = payload.returnNode,
        .returnKind       = payload.returnKind,
    };
}

void releaseNodeChunk(GCNodeChunk *chunk) {
    if (chunk->shares.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        // A chunk's layout is computed from its counts at allocation; the length it was allocated
        // with is the length its space recorded, and the release asks the space for it.
        chunk->~GCNodeChunk();
        mm::graphSpace().freeRecorded(chunk);
    }
}

/// Whether `chunk` has exactly the content the staged nodes [first, first + count) would be cut
/// into: the same records (with their offsets in the chunk), columns, input table and payload.
bool chunkHolds(
    const GCNodeChunk &chunk, const PayloadStaging &staging, size_t first, size_t count,
    uint32_t edgeBegin, size_t edges, uint32_t payBegin, size_t words) {
    if (chunk.nodeCount != count || chunk.edgeCount != edges || chunk.payloadWordCount != words) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        GCNode record = staging.nodes[first + i];
        record.inBegin -= edgeBegin;
        if (record.hasPayload()) {
            record.payload -= payBegin;
        }
        if (std::memcmp(&record, chunk.nodes() + i, sizeof(GCNode)) != 0) {
            return false;
        }
    }
    const auto same = [](const auto *x, const auto *y, size_t n) {
        return n == 0 || std::memcmp(x, y, n * sizeof(*x)) == 0;
    };
    return same(chunk.origins, staging.origins.data() + first, count) &&
           (!chunk.permissions ||
            same(chunk.permissions, staging.permissions.data() + first, count)) &&
           (!chunk.attrs || same(chunk.attrs, staging.attrs.data() + first, count)) &&
           (!chunk.regions || same(chunk.regions, staging.regions.data() + first, count)) &&
           same(chunk.edges, staging.inputs.data() + edgeBegin, edges) &&
           same(chunk.payload, staging.payload.data() + payBegin, words);
}

/// Cuts the staged arrays into chunks of kNodeChunkNodes nodes, in the graph space. Offsets of
/// a chunk's records become offsets in that chunk's arrays.
void buildNodeChunks(
    GCGraphNativePayload &payload, const PayloadStaging &staging,
    const GCGraphPayloadShape &shape) {
    const size_t nodeCount = shape.nodeCount;
    // The payload words of the nodes from i on start at nextPayload[i]: the offsets grow with
    // the nodes that have a payload.
    std::vector<uint32_t> nextPayload(nodeCount + 1, shape.payloadWordCount);
    for (size_t i = nodeCount; i-- > 0;) {
        nextPayload[i] =
            staging.nodes[i].hasPayload() ? staging.nodes[i].payload : nextPayload[i + 1];
    }
    const auto align8 = [](size_t bytes) {
        return camel::core::mm::alignUp(bytes, alignof(gc_payload_word_t));
    };
    // The chunks of the graph the draft came from can stand for the new ones that equal them,
    // when the two graphs have the same columns.
    const GCGraphNativePayload *old = shape.base ? shape.base->nodePayload() : nullptr;
    if (old && (old->hasPermissions != shape.permissions || old->hasAttrs != shape.attrs ||
                old->hasRegions != shape.regions)) {
        old = nullptr;
    }
    size_t built = 0;
    try {
        for (; built < payload.chunkCount; ++built) {
            const size_t first       = built * kNodeChunkNodes;
            const size_t count       = std::min<size_t>(kNodeChunkNodes, nodeCount - first);
            const uint32_t edgeBegin = staging.nodes[first].inBegin;
            const uint32_t edgeEnd   = staging.nodes[first + count].inBegin;
            const uint32_t payBegin  = nextPayload[first];
            const uint32_t payEnd    = nextPayload[first + count];
            const size_t edges       = edgeEnd - edgeBegin;
            const size_t words       = payEnd - payBegin;

            if (old && built < old->chunkCount) {
                GCNodeChunk *known = old->chunks[built];
                if (chunkHolds(*known, staging, first, count, edgeBegin, edges, payBegin, words)) {
                    known->shares.fetch_add(1, std::memory_order_relaxed);
                    payload.chunks[built] = known;
                    continue;
                }
            }

            const size_t recordsAt = sizeof(GCNodeChunk);
            const size_t originsAt = align8(recordsAt + count * sizeof(GCNode));
            const size_t permsAt   = originsAt + align8(count * sizeof(uint32_t));
            const size_t attrsAt =
                permsAt +
                (shape.permissions ? align8(count * sizeof(camel::core::sem::PermissionMask)) : 0);
            const size_t regionsAt = attrsAt + (shape.attrs ? align8(count * sizeof(uint32_t)) : 0);
            const size_t edgesAt =
                regionsAt + (shape.regions ? align8(count * sizeof(uint32_t)) : 0);
            const size_t payloadAt = edgesAt + align8(edges * sizeof(gc_node_ref_t));
            const size_t bytes     = payloadAt + words * sizeof(gc_payload_word_t);
            auto *base =
                static_cast<std::byte *>(mm::graphSpace().alloc(bytes, alignof(GCNodeChunk)));
            auto *chunk             = new (base) GCNodeChunk();
            chunk->nodeCount        = static_cast<uint32_t>(count);
            chunk->edgeCount        = static_cast<uint32_t>(edges);
            chunk->payloadWordCount = static_cast<uint32_t>(words);
            chunk->origins          = reinterpret_cast<uint32_t *>(base + originsAt);
            chunk->permissions =
                shape.permissions
                    ? reinterpret_cast<camel::core::sem::PermissionMask *>(base + permsAt)
                    : nullptr;
            chunk->attrs = shape.attrs ? reinterpret_cast<uint32_t *>(base + attrsAt) : nullptr;
            chunk->regions =
                shape.regions ? reinterpret_cast<uint32_t *>(base + regionsAt) : nullptr;
            chunk->edges   = reinterpret_cast<gc_node_ref_t *>(base + edgesAt);
            chunk->payload = reinterpret_cast<gc_payload_word_t *>(base + payloadAt);

            GCNode *records = chunk->nodes();
            for (size_t i = 0; i < count; ++i) {
                GCNode record = staging.nodes[first + i];
                record.inBegin -= edgeBegin;
                if (record.hasPayload()) {
                    record.payload -= payBegin;
                }
                records[i] = record;
            }
            std::memcpy(chunk->origins, staging.origins.data() + first, count * sizeof(uint32_t));
            if (chunk->permissions) {
                std::memcpy(
                    chunk->permissions,
                    staging.permissions.data() + first,
                    count * sizeof(camel::core::sem::PermissionMask));
            }
            if (chunk->attrs) {
                std::memcpy(chunk->attrs, staging.attrs.data() + first, count * sizeof(uint32_t));
            }
            if (chunk->regions) {
                std::memcpy(
                    chunk->regions,
                    staging.regions.data() + first,
                    count * sizeof(uint32_t));
            }
            if (edges != 0) {
                std::memcpy(
                    chunk->edges,
                    staging.inputs.data() + edgeBegin,
                    edges * sizeof(gc_node_ref_t));
            }
            if (words != 0) {
                std::memcpy(
                    chunk->payload,
                    staging.payload.data() + payBegin,
                    words * sizeof(gc_payload_word_t));
            }
            payload.chunks[built] = chunk;
        }
    } catch (...) {
        for (size_t i = 0; i < built; ++i) {
            releaseNodeChunk(payload.chunks[i]);
            payload.chunks[i] = nullptr;
        }
        throw;
    }
}

void syncPayloadArenaView(GCGraphNativePayload &payload, const GCGraphPayloadArena &view) {
    payload.entryNode  = view.entryNode;
    payload.exitNode   = view.exitNode;
    payload.outputNode = view.outputNode;
    payload.returnNode = view.returnNode;
    payload.returnKind = view.returnKind;
}

::Tuple *buildStaticAreaInArena(
    FixedBufferAllocator &arena, const TupleType *staticType, std::span<const slot_t> slots) {
    if (!staticType || slots.empty()) {
        return nullptr;
    }
    ::Tuple *staticArea = ::Tuple::create(staticType->size(), arena);
    for (size_t i = 1; i < staticType->size() && i < slots.size(); ++i) {
        staticArea->set<slot_t>(i, slots[i]);
    }
    return staticArea;
}

GCGraph *GCGraphBuildAccess::create(
    GraphId id, const GCGraphDerivation &derivation, GCGraphDebugRecord *debugRecord,
    camel::core::type::FunctionType *funcType, const FrameSlotTypes &frameSlots,
    std::span<camel::core::type::Type *const> collectionFrameSlots,
    camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
    GraphId outerGraph, std::span<const GCGraphRef> refs, const GCGraphPayloadShape &payloadShape,
    const std::function<void(GCGraphPayloadArena &)> &emitPayload,
    std::span<const slot_t> staticSlots, std::function<GCGraph *(GraphId)> resolveRef) {
    const size_t bytes =
        requiredBytes(refs, payloadShape, staticSlots, frameSlots, collectionFrameSlots);
    // Throws mm::MemoryExhausted when the graph space is at its limit.
    void *mem = mm::graphSpace().alloc(bytes, alignof(GCGraph));
    return constructInPlace(
        mem,
        bytes,
        id,
        derivation,
        debugRecord,
        funcType,
        frameSlots,
        collectionFrameSlots,
        staticDataType,
        closureType,
        outerGraph,
        refs,
        payloadShape,
        emitPayload,
        staticSlots,
        std::move(resolveRef));
}

size_t GCGraphBuildAccess::requiredBytes(
    std::span<const GCGraphRef> refs, const GCGraphPayloadShape &payload,
    std::span<const slot_t> staticSlots, const FrameSlotTypes &frameSlots,
    std::span<camel::core::type::Type *const> collectionFrameSlots) {
    return planGraphArenaLayout(refs, payload, staticSlots, frameSlots, collectionFrameSlots)
        .totalBytes;
}

GCGraph *GCGraphBuildAccess::constructInPlace(
    void *memory, size_t bytes, GraphId id, const GCGraphDerivation &derivation,
    GCGraphDebugRecord *debugRecord, camel::core::type::FunctionType *funcType,
    const FrameSlotTypes &frameSlots,
    std::span<camel::core::type::Type *const> collectionFrameSlots,
    camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
    GraphId outerGraph, std::span<const GCGraphRef> refs, const GCGraphPayloadShape &payloadShape,
    const std::function<void(GCGraphPayloadArena &)> &emitPayload,
    std::span<const slot_t> staticSlots, std::function<GCGraph *(GraphId)> resolveRef) {
    EXEC_WHEN_DEBUG(
        mm::graphSpace().validateFreeList(
            std::format(
                "before constructing graph '{}'",
                debugRecord ? debugRecord->name : "<null>")));
    ASSERT(memory != nullptr, "GCGraph in-place construction requires valid memory.");
    CAMEL_LOG_INFO_S(
        "GCGraphBuild",
        "constructInPlace begin: name='{}' bytes={} refs={} staticSlots={} nodes={} "
        "payloadWords={} edges={}.",
        debugRecord ? debugRecord->name : std::string{"<null>"},
        bytes,
        refs.size(),
        staticSlots.size(),
        payloadShape.nodeCount,
        payloadShape.payloadWordCount,
        payloadShape.edgeCount);
    FixedBufferAllocator arena(memory, bytes);
    void *graphMem = arena.alloc(sizeof(GCGraph), alignof(GCGraph));
    ASSERT(graphMem == memory, "Graph arena must place GCGraph at the start of its owned block.");

    // The reference table is supplied in its final order. Each entry is either by value (a valid
    // graph id, turned into the graph it names) or by name (an encoded environment-table key and no
    // graph); both kinds are distinct references even when they name the same graph.
    const size_t refCapacity = refs.size();
    auto *refStorage         = static_cast<GCGraph **>(arena.alloc(
        camel::core::mm::alignUp(bytesForArray<GCGraph *>(refCapacity), alignof(GCGraph *)),
        alignof(GCGraph *)));
    auto *refRoleStorage     = static_cast<uint8_t *>(
        arena.alloc(camel::core::mm::alignUp(refCapacity, alignof(GCGraph *)), alignof(GCGraph *)));
    auto *refNameStorage = static_cast<camel::core::SymId *>(arena.alloc(
        camel::core::mm::alignUp(
            bytesForArray<camel::core::SymId>(refCapacity),
            alignof(GCGraph *)),
        alignof(GCGraph *)));
    std::unordered_map<GraphId, uint32_t> refIndex;
    std::unordered_map<camel::core::SymId, uint32_t> refNameIndex;
    for (size_t i = 0; i < refs.size(); ++i) {
        const GCGraphRef &entry = refs[i];
        GUARD(
            entry.byName() || isValid(entry.id),
            "a graph reference is neither a valid graph id nor a by-name reference");
        GUARD(!entry.byName() || entry.roles != 0, "a by-name graph reference has no role");
        refStorage[i] = entry.byName() ? nullptr : (resolveRef ? resolveRef(entry.id) : nullptr);
        refRoleStorage[i] = entry.roles;
        refNameStorage[i] = entry.name;
        if (entry.byName()) {
            refNameIndex.emplace(entry.name, static_cast<uint32_t>(i));
        } else {
            refIndex.emplace(entry.id, static_cast<uint32_t>(i));
        }
    }
    const size_t refCount             = refCapacity;
    ::Tuple *staticArea               = buildStaticAreaInArena(arena, staticDataType, staticSlots);
    GCGraphNativePayload ownedPayload = allocPayloadInArena(arena, payloadShape);
    PayloadStaging staging;
    staging.nodes.resize(static_cast<size_t>(payloadShape.nodeCount) + 1);
    staging.origins.resize(payloadShape.nodeCount);
    if (payloadShape.permissions) {
        staging.permissions.resize(payloadShape.nodeCount);
    }
    if (payloadShape.attrs) {
        staging.attrs.resize(payloadShape.nodeCount);
    }
    if (payloadShape.regions) {
        staging.regions.resize(payloadShape.nodeCount);
    }
    staging.inputs.resize(payloadShape.edgeCount);
    staging.payload.resize(payloadShape.payloadWordCount);
    GCGraphPayloadArena payloadArena = makePayloadArenaView(ownedPayload, staging);
    payloadArena.refs                = refs;
    payloadArena.refIndex            = &refIndex;
    payloadArena.refNameIndex        = &refNameIndex;
    // The frame layout is part of the graph (see TupleType::constructFrameLayout); the padding
    // planned for it lets it start aligned wherever the arrays before it ended.
    TupleType *runtimeDataType = nullptr;
    if (frameSlots) {
        const std::vector<camel::core::type::Type *> frame =
            frameWithTailSlots(*frameSlots, payloadShape.branchCount, collectionFrameSlots);
        const size_t layoutBytes = TupleType::frameLayoutBytes(frame);
        void *layoutMem          = arena.alloc(layoutBytes, alignof(TupleType));
        runtimeDataType          = TupleType::constructFrameLayout(layoutMem, frame);
    }
    CAMEL_LOG_INFO_S(
        "GCGraphBuild",
        "constructInPlace allocated arenas: name='{}' staticArea={} chunks={}.",
        debugRecord ? debugRecord->name : std::string{"<null>"},
        static_cast<const void *>(staticArea),
        ownedPayload.chunkCount);
    emitPayload(payloadArena);
    CAMEL_LOG_INFO_S(
        "GCGraphBuild",
        "constructInPlace payload emitted: name='{}' entry={} exit={} output={} return={}.",
        debugRecord ? debugRecord->name : std::string{"<null>"},
        payloadArena.entryNode,
        payloadArena.exitNode,
        payloadArena.outputNode,
        payloadArena.returnNode);
    syncPayloadArenaView(ownedPayload, payloadArena);
    buildNodeChunks(ownedPayload, staging, payloadShape);

    auto *graph = new (graphMem) GCGraph(
        id,
        derivation,
        debugRecord,
        funcType,
        runtimeDataType,
        staticDataType,
        closureType,
        outerGraph,
        refStorage,
        refRoleStorage,
        refNameStorage,
        static_cast<gc_cnt_t>(refCount),
        ownedPayload,
        staticArea);

    ASSERT(arena.available() == 0, "Graph arena planning did not match graph emission.");
    EXEC_WHEN_DEBUG(
        mm::graphSpace().validateFreeList(
            std::format("constructing graph '{}'", debugRecord ? debugRecord->name : "<null>")));
    CAMEL_LOG_INFO_S(
        "GCGraphBuild",
        "constructInPlace finished: name='{}' graph={}.",
        debugRecord ? debugRecord->name : std::string{"<null>"},
        static_cast<const void *>(graph));
    return graph;
}

void GCGraphBuildAccess::bindReference(GCGraph *graph, size_t index, GCGraph *target) {
    GUARD(graph != nullptr, "a reference cannot be bound on a null graph");
    GUARD(index < static_cast<size_t>(graph->refCount_), "a reference index is out of range");
    GUARD(target != nullptr, "a by-value reference cannot be bound to no graph");
    GUARD(graph->refNames_[index] == camel::core::kEmptySym, "a by-name reference holds no graph");
    graph->refs_[index] = target;
}

void GCGraphBuildAccess::discard(void *memory, bool built) {
    if (memory == nullptr) {
        return;
    }
    GCGraph *graph = static_cast<GCGraph *>(memory);
    if (!built) {
        // Nothing was constructed in the block and nothing was told of it: the space hands back
        // the memory it recorded handing out.
        mm::graphSpace().freeRecorded(graph);
        return;
    }
    delete graph->debug_;
    graph->releaseNodeChunks();
    graph->~GCGraph();
    mm::graphSpace().freeRecorded(graph);
}

namespace {

/// The frame's plan-shaped ownership tail, read from the graph's own structure because a frame is
/// created before the plan is built. A loop that hands its state over by round
/// (`loopHandsStateOverByRound`) is one candidate base; a delivering loop or a join hands its
/// region recipe captures to a frame of its own, which borrows the slots the recipe puts back.
/// A repetition's round can also run in a range frame that copies the values its round reads from
/// the parent, and those slots are borrowed from the parent rather than owned by the range; every
/// repetition therefore needs the marks, while the contract that join and stream frames already
/// rely on uses them too. The plan's own count is never larger than this candidate count; a graph
/// without either shape keeps the base frame size.
struct FrameOwnershipShape {
    uint32_t loopOwnedSlots = 0;
    bool loopBorrowedFlags  = false;
};

FrameOwnershipShape frameOwnershipShapeOf(const GCGraph &graph) {
    FrameOwnershipShape shape;
    if (graph.runtimeDataType() == nullptr) {
        return shape;
    }
    const camel::graph::GraphView &view = graph.view();
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref           = it.ref();
        const camel::graph::NodeKind kind = view.kindOf(ref);
        if (kind == camel::graph::NodeKind::Join) {
            shape.loopBorrowedFlags = true;
            continue;
        }
        if (kind != camel::graph::NodeKind::Loop && kind != camel::graph::NodeKind::Each) {
            continue;
        }
        // A repetition copies the values a round reads from the parent into a range frame and
        // marks those slots borrowed there; the marks have to fit every repetition, including one
        // over an array or a range. The loops that hand out a stream already relied on them too.
        shape.loopBorrowedFlags = true;
        if (kind != camel::graph::NodeKind::Loop) {
            continue;
        }
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->isTerminalRecord()) {
            continue;
        }
        // A draft can arrive with a LOOP whose body region is missing; the commit checks are what
        // refuse that graph. The ownership shape only sizes a frame and must not read the loop's
        // state before those checks run, so a loop without a body region adds no candidate base.
        // A committed graph never takes this path.
        bool hasBodyRegion = false;
        for (const camel::graph::RegionId id : view.regionsOwnedBy(ref)) {
            if (view.region(id).kind == camel::graph::RegionKind::LoopBody) {
                hasBodyRegion = true;
                break;
            }
        }
        if (!hasBodyRegion) {
            continue;
        }
        const LoopView loopView(view, ref);
        if (loopView.stateCount() > 0 && loopView.collectionCount() == 0) {
            ++shape.loopOwnedSlots;
        }
    }
    return shape;
}

} // namespace

GCGraph::GCGraph(
    GraphId id, const GCGraphDerivation &derivation, GCGraphDebugRecord *debugRecord,
    camel::core::type::FunctionType *funcType, camel::core::type::TupleType *runtimeDataType,
    camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
    GraphId outerGraph, GCGraph **refs, uint8_t *refRoles, camel::core::SymId *refNames,
    gc_cnt_t refCount, const GCGraphNativePayload &payload, ::Tuple *staticArea)
    : id_(id), flags_(
                   static_cast<uint8_t>(
                       (derivation.flags & ~kGraphFlagHasWritings) |
                       (payload.writingCount != 0 ? kGraphFlagHasWritings : 0))),
      debug_(debugRecord), funcType_(funcType), runtimeDataType_(runtimeDataType),
      staticDataType_(staticDataType), closureType_(closureType),
      poolOwnsCounts_(derivation.poolOwnsCounts), refs_(refs), refRoles_(refRoles),
      refNames_(refNames), refCount_(refCount), nativePayload_(payload), staticArea_(staticArea) {
    // The graph's derivation (owner and type-specialization root) is cold data in its debug
    // record, not a column of the graph or a role of its reference table.
    if (debug_ != nullptr) {
        debug_->outerGraph             = outerGraph;
        debug_->typeSpecializationRoot = derivation.typeSpecializationRoot;
    }
    // A new graph: a revision of its own (graph facts, facts.h). A commit that encoded it as
    // the copy of an unchanged graph replaces it (GCGraphBuildAccess::inheritRevision).
    static std::atomic<uint64_t> revisions{0};
    revision_ = revisions.fetch_add(1, std::memory_order_relaxed) + 1;

    // The frame's view of this graph (camel/core/frame_layout.h): a plain heap object and not a
    // value of the graph, so it stays where it is made when a collection moves the graph and a
    // frame can hold a pointer to it for a whole call. The record keeps its `graph` field
    // current; every other field is final as of here.
    const FrameOwnershipShape frameOwnership = frameOwnershipShapeOf(*this);
    // Settled before the record exists: the fast path in `hasArrayHandoff` reads the record, and
    // with no record yet the question is answered from the graph itself (call_handoff.h).
    const bool arrayHandoff                  = hasArrayHandoff(*this);
    frameLayout_                  = new FrameLayout{};
    frameLayout_->graph           = this;
    frameLayout_->runtimeDataType = runtimeDataType;
    frameLayout_->staticDataType  = staticDataType;
    frameLayout_->staticArea      = staticArea;
    frameLayout_->loopOwnedSlots             = frameOwnership.loopOwnedSlots;
    frameLayout_->loopBorrowedFlags          = frameOwnership.loopBorrowedFlags;
    frameLayout_->arrayHandoff               = arrayHandoff;
    // A frame never takes a count for a slot whose type declares none. The static area is a borrow
    // from the graph carrier, but a counted value there can still be returned out of the frame, so
    // the conservative answer asks both types: when neither has one, no frame count is possible.
    frameLayout_->hasCountedSlots =
        hasCountedSlotType(runtimeDataType) || hasCountedSlotType(staticDataType);
    frameLayout_->finalized       = runtimeDataType != nullptr;
    frameLayout_->frameSize       = frameLayout_->finalized ? frameSize() : 0;
    if (debugRecord != nullptr) {
        frameLayout_->name = debugRecord->name;
    }
}

GCGraphPayloadShape describeDraftNativePayload(
    const GraphDraft &draft, std::optional<std::span<const gc_node_ref_t>> live) {
    return describeDraftPayload(draft, planDraftPayload(draft, live));
}

void emitDraftNativePayload(
    const GraphDraft &draft, GCGraphPayloadArena &payload,
    std::optional<std::span<const gc_node_ref_t>> live) {
    emitDraftPayload(draft, planDraftPayload(draft, live), payload);
}

void validateRuntimeGraphPayload(const Program &program, const GCGraph *graph) {
    validateRuntimeGraphPayloadImpl(graph);
    // The references are sound; now what the back ends assume about branches and types.
    validateRuntimeBranchArms(program, graph);
    validateRuntimeGraphTypes(graph);
}

void validateRuntimeGraphCalls(const Program &program, const GCGraph *graph, GraphState state) {
    if (!graph || !graph->hasNodePayload()) {
        return;
    }
    validateRuntimeGraphEdges(program, graph, state);
    // Every node of this graph resolves its call in the same table: ask once.
    const EnvTable *table = program.enclosingTable(*graph);
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const GCNode *node = *it;
        if (node && node->kind == GCNodeKind::Loop) {
            // I13, I19 (docs/design/graph-model/model.cn.md 9): the node's inputs and the two
            // graphs' ports agree; the types are checked with the graph's types (I18).
            validateRuntimeLoopInterface(program, graph, it.ref());
            continue;
        }
        if (!node || node->kind != GCNodeKind::Func) {
            continue;
        }
        const camel::core::SymId namedCallee = graph->calleeNameOf(it.ref());
        // A cache body is loaded before the program's environment tables are attached; a by-name
        // call cannot be resolved yet and is validated again once the tables exist.
        if (namedCallee != camel::core::kEmptySym && program.envTables() == nullptr) {
            continue;
        }
        const auto *callee = program.calleeOf(table, *graph, it.ref());
        if (!callee || !callee->hasNodePayload()) {
            throw std::runtime_error(
                namedCallee != camel::core::kEmptySym
                    ? std::format(
                          "Runtime graph '{}' has FUNC node {} naming environment-table entry '{}' "
                          "that the program's tables do not resolve.",
                          graph->name(),
                          it.ref(),
                          camel::core::symbolText(namedCallee))
                    : std::format(
                          "Runtime graph '{}' has FUNC node {} whose callee graph is not encoded.",
                          graph->name(),
                          it.ref()));
        }
        // A FUNC node's `with` inputs are the callee's context arguments: its declared `with`
        // arguments, then its capture values (`callPortCount` order). The `with` segment is the
        // callee's whole context port group, and a CALL node is another node kind: payload
        // validation asks of it that it has a callee input, not that its arity matches
        // (`validateRuntimeGraphPayloadImpl`).
        const size_t normArgs = graph->normInputsOf(it.ref()).size();
        const size_t withArgs = graph->withInputsOf(it.ref()).size();
        const size_t calleeNormPorts = callee->normPorts().size();
        const size_t calleeWithArgs  = callPortCount(*callee) - calleeNormPorts;
        if (normArgs != calleeNormPorts || withArgs != calleeWithArgs) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has FUNC node {} passing {} arguments and {} context "
                    "arguments to '{}', which takes {} and {}.",
                    graph->name(),
                    it.ref(),
                    normArgs,
                    withArgs,
                    callee->name(),
                    calleeNormPorts,
                    calleeWithArgs));
        }
    }
    // A graph refers to other graphs only through its reference table (design 3.7, I12): the
    // graphs the function constants of its static area point to are entries of it too -- a
    // by-value entry holding the graph, or a by-name entry holding the key the graph resolves to.
    if (const TupleType *types = graph->staticDataType()) {
        const auto slots = graph->staticSlots();
        std::vector<GraphId> referenced;
        std::vector<std::pair<GraphId, camel::core::SymId>> namedValues;
        std::unordered_set<const Object *> visited;
        for (size_t i = 1; i < slots.size() && i < types->size(); ++i) {
            collectStaticGraphRefsRecursive(
                program,
                referenced,
                namedValues,
                slots[i],
                types->typeAt(i),
                visited);
        }
        const auto refs = graph->refs();
        for (GraphId ref : referenced) {
            const bool listed = std::any_of(refs.begin(), refs.end(), [&](const GCGraph *held) {
                return held != nullptr && held->id() == ref;
            });
            if (!listed) {
                const auto *named = program.graph(ref);
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has a function constant of graph '{}', which is not in "
                        "its reference table.",
                        graph->name(),
                        named ? named->name() : std::format("#{}", toValue(ref))));
            }
        }
        for (const auto &[targetId, name] : namedValues) {
            const auto names = graph->refNames();
            bool listed      = false;
            for (size_t i = 0; i < names.size(); ++i) {
                if (names[i] == name && (graph->refRoles(i) & kGraphRefStatic) != 0) {
                    listed = true;
                    break;
                }
            }
            if (!listed) {
                const auto *named = program.graph(targetId);
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has a function constant written by name '{}', which "
                        "is not a by-name static reference of its reference table.",
                        graph->name(),
                        camel::core::symbolText(name)));
            }
            // The key has to mean the graph the value names: a program with its tables resolves
            // the entry, and a key that resolves to nothing (or to another graph) is a stale
            // reference, not a name that can be guessed.
            if (program.envTables() != nullptr) {
                GCGraph *resolved = program.calleeOfName(program.enclosingTable(graph), name);
                if (resolved == nullptr || resolved->id() != targetId) {
                    const auto *expected = program.graph(targetId);
                    throw std::runtime_error(
                        std::format(
                            "Runtime graph '{}' has a function constant written by name '{}': the "
                            "key resolves to {}, and the value names graph '{}'.",
                            graph->name(),
                            camel::core::symbolText(name),
                            resolved != nullptr ? std::format("'{}'", resolved->name())
                                                : std::string("nothing"),
                            expected != nullptr ? expected->name()
                                                : std::format("#{}", toValue(targetId))));
                }
            }
        }
    }
}

const std::string &GCGraph::mangledName() const {
    static const std::string kEmpty;
    return debug_ ? debug_->mangledName : kEmpty;
}

const std::string &GCGraph::name() const {
    static const std::string kEmpty;
    return debug_ ? debug_->name : kEmpty;
}

bool GCGraph::nameComesFromSource() const {
    // A graph with no debug record has no name (above), and an absent name is no name the compiler
    // made up: true, like every name before the compiler had to make one up.
    return debug_ ? debug_->nameComesFromSource : true;
}

const std::string &GCGraph::implKernelUri() const {
    static const std::string kEmpty;
    return debug_ ? debug_->implKernelUri : kEmpty;
}

uint32_t GCGraph::declarationFacts() const { return debug_ ? debug_->declarationFacts : 0; }

namespace {

/// The graphs a declaration fact's value names, in the order its arguments were written: a graph
/// reference is the graph's id as text (`attr::graphRef`), a tuple holds several. Whether the value
/// names a function at all is what `named` answers.
void graphsNamedBy(camel::core::attr::AttrValueId id, std::vector<GraphId> &graphs, bool &named) {
    const camel::core::attr::Value value = camel::core::attr::value(id);
    if (value.kind == camel::core::attr::ValueKind::Graph) {
        named = true;
        try {
            graphs.push_back(static_cast<GraphId>(std::stoul(value.text)));
        } catch (const std::exception &) {
        }
    } else if (value.kind == camel::core::attr::ValueKind::Tuple) {
        for (const camel::core::attr::AttrValueId item : value.items) {
            graphsNamedBy(item, graphs, named);
        }
    }
}

} // namespace

std::optional<GraphId> GCGraph::declaredRule(std::string_view tagName) const {
    std::optional<GraphId> found;
    for (const camel::core::attr::Attr &fact : camel::core::attr::entries(declarationFacts())) {
        std::vector<GraphId> graphs;
        bool named = false;
        graphsNamedBy(fact.value, graphs, named);
        if (!named) {
            continue;
        }
        const std::string_view key = camel::core::attr::keyName(fact.key);
        bool matches               = key == tagName;
        if (!matches) {
            if (const auto id = camel::core::tag::findByAttrKey(fact.key)) {
                const camel::core::tag::Decl *decl = camel::core::tag::get(*id);
                matches                            = decl != nullptr && decl->ident == tagName;
            }
        }
        if (!matches) {
            continue;
        }
        if (found.has_value() || graphs.empty()) {
            return std::nullopt;
        }
        found = graphs.front();
    }
    return found;
}

std::span<const camel::core::SymId> GCGraph::captureNames() const {
    return debug_ ? std::span<const camel::core::SymId>(debug_->captureNames)
                  : std::span<const camel::core::SymId>();
}

GraphId GCGraph::outerGraphId() const {
    return debug_ != nullptr ? debug_->outerGraph : kInvalidGraphId;
}

GraphId GCGraph::typeSpecializationRoot() const {
    return debug_ != nullptr ? debug_->typeSpecializationRoot : kInvalidGraphId;
}

std::vector<GraphId> GCGraph::subGraphs() const {
    if (debug_ != nullptr && !debug_->subGraphs.empty()) {
        return debug_->subGraphs;
    }
    // The cold record is the list a loaded block rebuilds; a graph the compiler built in memory
    // has its by-value entries only in the reference table, and a reference with no role is the
    // by-value entry that is a subgraph. Reading them from the table keeps a declaration a root
    // of what the program keeps even before the graph has crossed a block.
    std::vector<GraphId> subGraphs;
    for (size_t i = 0; i < refs().size(); ++i) {
        const GCGraph *held = refs()[i];
        if (held != nullptr && refRoles(i) == 0 && isValid(held->id())) {
            subGraphs.push_back(held->id());
        }
    }
    return subGraphs;
}

GraphId GCGraph::lineage() const {
    return debug_ != nullptr && !debug_->lineageRefs.empty() ? debug_->lineageRefs.front()
                                                             : kInvalidGraphId;
}

std::vector<GraphId> GCGraph::lineageRefs() const {
    return debug_ != nullptr ? debug_->lineageRefs : std::vector<GraphId>{};
}

std::string_view GCGraph::passName() const {
    return debug_ ? std::string_view(debug_->passName) : std::string_view();
}

void GCGraph::setProvenancePass(std::string pass) {
    if (debug_ != nullptr) {
        debug_->passName = std::move(pass);
    }
}

std::span<const std::pair<gc_node_ref_t, gc_node_ref_t>> GCGraph::valueMoves() const {
    return debug_ ? std::span<const std::pair<gc_node_ref_t, gc_node_ref_t>>(debug_->valueMoves)
                  : std::span<const std::pair<gc_node_ref_t, gc_node_ref_t>>();
}

std::string_view GCGraph::nodeName(gc_node_ref_t ref) const {
    if (!debug_ || ref >= debug_->nodeNames.size()) {
        return {};
    }
    const camel::core::SymId name = debug_->nodeNames[ref];
    return name == camel::core::kEmptySym ? std::string_view() : camel::core::symbolText(name);
}

camel::core::SymId GCGraph::nodeNameSym(gc_node_ref_t ref) const {
    if (!debug_ || ref >= debug_->nodeNames.size()) {
        return camel::core::kEmptySym;
    }
    return debug_->nodeNames[ref];
}

bool GCGraph::hasNodeNames() const { return debug_ && !debug_->nodeNames.empty(); }

uint32_t GCGraph::nodeAttrs(gc_node_ref_t ref) const {
    return containsNodeRef(ref) && chunkOf(ref).attrs
               ? chunkOf(ref).attrs[ref & (kNodeChunkNodes - 1)]
               : 0;
}

camel::core::sem::PermissionMask GCGraph::nodePermissions(gc_node_ref_t ref) const {
    return containsNodeRef(ref) && chunkOf(ref).permissions
               ? chunkOf(ref).permissions[ref & (kNodeChunkNodes - 1)]
               : 0;
}

uint64_t GCGraph::nodeOrigin(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? chunkOf(ref).origins[ref & (kNodeChunkNodes - 1)] : 0;
}

camel::core::type::FunctionType *GCGraph::funcType() const { return funcType_; }

const TupleType *GCGraph::runtimeDataType() const { return runtimeDataType_; }

const TupleType *GCGraph::staticDataType() const { return staticDataType_; }

const TupleType *GCGraph::closureType() const { return closureType_; }

const TupleType *GCGraph::closureTupleType() const {
    if (closureType_ != nullptr) {
        return closureType_;
    }
    if (const TupleType *made = closureTupleCache_.load(std::memory_order_acquire)) {
        return made;
    }
    std::vector<camel::core::type::Type *> types;
    for (const gc_node_ref_t port : closureNodes()) {
        const GCNode *record = node(port);
        types.push_back(record == nullptr ? nullptr : record->dataType());
    }
    const TupleType *made = TupleType::create(std::move(types));
    closureTupleCache_.store(made, std::memory_order_release);
    return made;
}

// A graph without constants has no static area; its frame layout is the runtime data type.
bool GCGraph::hasFrameLayout() const { return runtimeDataType() != nullptr; }

size_t GCGraph::frameSize() const {
    ASSERT(hasFrameLayout(), "Runtime graph frame layout is not available.");
    return camel::core::context::ActiveFrameStore::frameBytesOf(frameLayout_);
}

bool GCGraph::isMacro() const {
    // Two statements, both facts and neither a copy:
    //   1. `#macro` on the declaration, read off the exit node it was recorded on (tag::markMacro)
    //      -- the same shape `independent` takes. It lives in the exit node's attributes, not in
    //      a field of the graph.
    //   2. the operator a call is, where that operator's own record says macro
    //      (operators declared `.macro = true`, e.g. `autodiff:grad`): a graph that is a wrapper
    //      of such a call may be evaluated ahead of time for the same reason the operator may.
    // A forwarder of a macro function value is neither: it needs the callee's graph, which the
    // node does not name (a call names its callee by operand), so it waits for the graph view's
    // callee accessor and is reported as not yet materialized meanwhile.
    if (camel::core::tag::declaresMacro(*this)) {
        return true;
    }
    const gc_node_ref_t exit = exitNodeRef();
    if (exit != kInvalidNodeRef) {
        const GCNode *n = node(exit);
        if (n != nullptr && n->kind == GCNodeKind::Oper) {
            const GCOperBody *body = nodeBodyAs<GCOperBody>(exit);
            if (body != nullptr && camel::core::OperatorTable::instance().isMacro(body->oper)) {
                return true;
            }
        }
    }
    return false;
}

bool GCNode::isTerminalRecord() const { return hasFlag(kGCNodeFlagTerminalRecord); }

bool GCGraph::isRoot() const { return !isValid(outerGraphId()); }

std::vector<GCGraph *> GCGraph::dependencies() const { return refsWithRole(kGraphRefCallee); }

std::vector<GCGraph *> GCGraph::staticGraphRefs() const { return refsWithRole(kGraphRefStatic); }

std::vector<GCGraph *> GCGraph::ruleGraphs() const { return refsWithRole(kGraphRefRule); }

std::vector<GCGraph *> GCGraph::refsWithRole(uint8_t role) const {
    std::vector<GCGraph *> graphs;
    for (gc_cnt_t i = 0; i < refCount_; ++i) {
        // A by-name entry holds no graph; the callers of this view read the graphs a graph refers
        // to by value. A FUNC node whose callee is by name is resolved through Program::calleeOf,
        // not through a role view. Role 0 names the entries that have no role: the graphs this one
        // holds as values.
        const bool match = role == 0 ? refRoles_[i] == 0 : (refRoles_[i] & role) != 0;
        if (match && refNames_[i] == camel::core::kEmptySym && refs_[i] != nullptr) {
            graphs.push_back(refs_[i]);
        }
    }
    return graphs;
}

bool GCGraph::hasStaticGraphRefs() const {
    for (gc_cnt_t i = 0; i < refCount_; ++i) {
        if (refRoles_[i] & kGraphRefStatic) {
            return true;
        }
    }
    return false;
}

bool GCGraph::declaresRule() const {
    for (size_t r = 0; r < refs().size(); ++r) {
        if (refRoles(r) & kGraphRefRule) {
            return true;
        }
    }
    return false;
}

GraphRuleSide GCGraph::ruleSide() const {
    return static_cast<GraphRuleSide>((flags_ & kGraphFlagRuleSideMask) >> kGraphFlagRuleSideShift);
}

bool GCGraph::isImplBody() const { return (flags_ & kGraphFlagImplBody) != 0; }

GraphExitBehavior GCGraph::exitBehavior() const {
    return static_cast<GraphExitBehavior>(
        (flags_ & kGraphFlagExitBehaviorMask) >> kGraphFlagExitBehaviorShift);
}

bool GCGraph::executable() const { return (flags_ & kGraphFlagHasWritings) == 0; }

bool GCGraph::madeByPass() const { return (flags_ & kGraphFlagMadeByPass) != 0; }

void GCGraph::recordMadeByPass() { flags_ = static_cast<uint8_t>(flags_ | kGraphFlagMadeByPass); }

std::span<const slot_t> GCGraph::staticSlots() const {
    return staticArea_ ? std::span<const slot_t>(staticArea_->data(), staticArea_->size())
                       : std::span<const slot_t>{};
}

std::optional<std::pair<int64_t, int64_t>> GCGraph::intervalPairValuesOf(gc_node_ref_t ref) const {
    // The pair is a value: the FILL the front end builds and the constant a pass may replace it
    // with hold the same two integers, so the loop's bounds are read from either. This reads the
    // constant: a DATA node of the static area whose type is the tuple of the two bounds.
    const GCNode *n      = node(ref);
    const auto *nodeType = n == nullptr ? nullptr : n->dataType();
    if (n == nullptr || n->kind != GCNodeKind::Data || n->dataIndex >= 0 || nodeType == nullptr ||
        nodeType->code() != TypeCode::Tuple) {
        return std::nullopt;
    }
    const auto *type = static_cast<const TupleType *>(nodeType);
    if (type->size() != 2 || type->typeAt(0) == nullptr || type->typeAt(1) == nullptr ||
        type->typeAt(0)->code() != TypeCode::Int64 || type->typeAt(1)->code() != TypeCode::Int64) {
        return std::nullopt;
    }
    const auto slots   = staticSlots();
    const size_t index = static_cast<size_t>(-static_cast<int64_t>(n->dataIndex));
    if (index == 0 || index >= slots.size() || slots[index] == NullSlot) {
        return std::nullopt;
    }
    const auto *tuple = fromSlot<::Tuple *>(slots[index]);
    if (tuple == nullptr || tuple->size() != 2) {
        return std::nullopt;
    }
    return std::pair<int64_t, int64_t>{
        fromSlot<int64_t>(tuple->get<slot_t>(0)),
        fromSlot<int64_t>(tuple->get<slot_t>(1))};
}

bool GCGraph::hasNodePayload() const { return !nativePayload_.empty(); }

const GCGraphNativePayload *GCGraph::nodePayload() const {
    return nativePayload_.empty() ? nullptr : &nativePayload_;
}

const GCNode *GCGraph::entryNode() const { return node(entryNodeRef()); }

gc_node_ref_t GCGraph::entryNodeRef() const { return nativePayload_.entryNode; }

const GCNode *GCGraph::exitNode() const { return node(exitNodeRef()); }

gc_node_ref_t GCGraph::exitNodeRef() const { return nativePayload_.exitNode; }

const GCNode *GCGraph::outputNode() const { return node(outputNodeRef()); }

gc_node_ref_t GCGraph::outputNodeRef() const { return nativePayload_.outputNode; }

const GCNode *GCGraph::returnNode() const { return node(returnNodeRef()); }

gc_node_ref_t GCGraph::returnNodeRef() const { return nativePayload_.returnNode; }

GCReturnKind GCGraph::returnKind() const { return nativePayload_.returnKind; }

gc_cnt_t GCGraph::storedNodeCount() const {
    gc_cnt_t live = 0;
    for (gc_cnt_t c = 0; c < nativePayload_.chunkCount; ++c) {
        const GCNodeChunk &chunk = *nativePayload_.chunks[c];
        for (uint32_t i = 0; i < chunk.nodeCount; ++i) {
            live += chunk.nodes()[i].kind != GCNodeKind::Dead;
        }
    }
    return live;
}

gc_node_ref_t GCGraph::nodeRef(const GCNode *nodePtr) const {
    for (gc_cnt_t c = 0; c < nativePayload_.chunkCount; ++c) {
        const GCNodeChunk &chunk = *nativePayload_.chunks[c];
        const GCNode *base       = chunk.nodes();
        if (nodePtr >= base && nodePtr < base + chunk.nodeCount) {
            return static_cast<gc_node_ref_t>(c * kNodeChunkNodes + (nodePtr - base));
        }
    }
    return kInvalidNodeRef;
}

std::span<const std::byte> GCGraph::nodePayloadBytes(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    if (n == nullptr || !n->hasPayload()) {
        return {};
    }
    // The size follows from the kind (and for a draft's operator payload from its own byte count),
    // as the encoder laid it out (draftPayloadWords): no scan for the next payload. The bytes are
    // the kind table's answer about the payload's body; a kind with none answers 0, and so does an
    // unlisted one.
    const auto *body = reinterpret_cast<const std::byte *>(chunkOf(ref).payload + n->payload);
    const size_t bytes = kindFactsOf(n->kind).bodyBytes;
    if (bytes == 0) {
        return {};
    }
    const size_t words = (bytes + kPayloadWordBytes - 1) / kPayloadWordBytes;
    return {body, words * kPayloadWordBytes};
}

uint64_t GCGraph::nodeContentHash(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    if (n == nullptr) {
        return 0;
    }
    // FNV-1a over the node: its record, the run of nodes it consumes and its payload (see the
    // declaration in graph.h).
    uint64_t hash  = 0xcbf29ce484222325ULL;
    const auto mix = [&hash](const void *data, size_t bytes) {
        const auto *read = static_cast<const uint8_t *>(data);
        for (size_t i = 0; i < bytes; ++i) {
            hash ^= read[i];
            hash *= 0x100000001b3ULL;
        }
    };
    const auto mixValue  = [&mix](const auto &value) { mix(&value, sizeof(value)); };
    const auto mixInputs = [&mixValue](std::span<const gc_node_ref_t> inputs) {
        mixValue(static_cast<uint64_t>(inputs.size()));
        for (gc_node_ref_t input : inputs) {
            mixValue(input);
        }
    };
    mixValue(n->kind);
    mixValue(n->flags);
    mixValue(n->dataIndex);
    // The type enters as its canonical id: two records that name one structure, however their
    // keys spell the names in it, are the same content (camel/core/type/intern.h).
    mixValue(camel::core::type::TypeTable::instance().canonicalIdOf(n->typeId));
    mixInputs(normInputsOf(ref));
    mixInputs(withInputsOf(ref));
    // The order predecessors: part of what the node is, so two nodes that differ only in their
    // resource order are not the same node (they live in the graph's own array, not in the run).
    const auto orderPreds = orderInputsOf(ref);
    mixValue(static_cast<uint64_t>(orderPreds.size()));
    for (gc_node_ref_t pred : orderPreds) {
        mixValue(pred);
    }
    // The sync predecessor: the statement this one is written after, which is part of what the
    // node is, exactly as the order predecessors are.
    const auto syncPreds = syncInputsOf(ref);
    mixValue(static_cast<uint64_t>(syncPreds.size()));
    for (gc_node_ref_t pred : syncPreds) {
        mixValue(pred);
    }
    // A scalar constant's value lives in the static area, outside the node's record: the node is
    // the same node only when the value it names is the same one. An object's slot holds an address
    // the collector moves, so it is not a version; a reader of an object constant says so
    // (`ReadLog::uncovered`) and is not carried.
    if (n->kind == GCNodeKind::Data && n->dataIndex < 0 && n->dataType() != nullptr) {
        switch (n->dataType()->code()) {
        case camel::core::type::TypeCode::Int32:
        case camel::core::type::TypeCode::Int64:
        case camel::core::type::TypeCode::Float32:
        case camel::core::type::TypeCode::Float64:
        case camel::core::type::TypeCode::Bool:
        case camel::core::type::TypeCode::BFloat16:
        case camel::core::type::TypeCode::Float16: {
            const auto index = static_cast<size_t>(-n->dataIndex);
            const auto slots = staticSlots();
            mixValue(static_cast<uint64_t>(index < slots.size() ? slots[index] : 0));
            break;
        }
        default:
            break;
        }
    }
    const std::span<const std::byte> payload = nodePayloadBytes(ref);
    mixValue(static_cast<uint64_t>(payload.size()));
    mix(payload.data(), payload.size());
    return hash;
}

GraphId GCGraph::calleeIdOf(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    if (!n || (n->kind != GCNodeKind::Func && n->kind != GCNodeKind::Bind) || !n->hasPayload()) {
        return kInvalidGraphId;
    }
    const uint32_t index = nodeBodyAs<GCFuncRef>(ref)->ref;
    if (index >= refCount_ || refNames_[index] != camel::core::kEmptySym ||
        refs_[index] == nullptr) {
        return kInvalidGraphId;
    }
    return refs_[index]->id();
}

const GCGraph *GCGraph::calleeGraphOf(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    if (!n || (n->kind != GCNodeKind::Func && n->kind != GCNodeKind::Bind) || !n->hasPayload()) {
        return nullptr;
    }
    const uint32_t index = nodeBodyAs<GCFuncRef>(ref)->ref;
    if (index >= refCount_ || refNames_[index] != camel::core::kEmptySym) {
        return nullptr;
    }
    return refs_[index];
}

camel::core::SymId GCGraph::calleeNameOf(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    if (!n || (n->kind != GCNodeKind::Func && n->kind != GCNodeKind::Bind) || !n->hasPayload()) {
        return camel::core::kEmptySym;
    }
    const uint32_t index = nodeBodyAs<GCFuncRef>(ref)->ref;
    return index < refCount_ ? refNames_[index] : camel::core::kEmptySym;
}

std::string GCStaticFunctionAnswer::describe() const {
    if (hasGraph()) {
        return std::format("graph={}", toValue(graph->id()));
    }
    return std::format("none reason={}", reason);
}

GCStaticFunctionTarget staticFunctionTargetOf(const ::Function &value) {
    const auto live = [](const auto *target) {
        using Target = std::remove_cv_t<std::remove_pointer_t<decltype(target)>>;
        return target != nullptr &&
                       camel::core::mm::graphSpace().isAllocated(const_cast<Target *>(target))
                   ? target
                   : nullptr;
    };
    GCStaticFunctionTarget answer;
    answer.graph = live(value.graph());
    answer.id    = answer.graph != nullptr ? answer.graph->id() : kInvalidGraphId;
    return answer;
}

GCStaticFunctionAnswer GCGraph::staticFunctionGraphOf(gc_node_ref_t ref) const {
    // One entry, and every step that can fail says so instead of falling through to a guess. The
    // static area is a table of values, not a table of ids: a slot is only ever read as the value
    // its type says it holds, and a graph id comes from that value's own record of the graph it
    // names.
    const GCNode *n = node(ref);
    if (n == nullptr) {
        return {.reason = "not-a-node"};
    }
    if (n->kind == GCNodeKind::Bind) {
        // A closure: a graph and the values it captured, bound into one function value at run
        // time. It names no graph *here* -- a name for it would be a name for a half-bound
        // function, and a transposed callee for it would have to take those captures as parameters
        // of its own.
        return {.reason = "function-closure"};
    }
    if (n->kind != GCNodeKind::Data) {
        return {.reason = "not-a-data-node"};
    }
    if (n->dataIndex >= 0 || staticArea() == nullptr) {
        return {.reason = "no-static-slot"};
    }
    const camel::core::type::Type *type = n->dataType();
    if (type == nullptr || type->code() != TypeCode::Function) {
        return {.reason = "not-a-function-type"};
    }
    auto *value = camel::core::rtdata::fromSlot<::Function *>(
        staticArea()->get<slot_t>(static_cast<size_t>(-n->dataIndex)));
    if (value == nullptr) {
        return {.reason = "no-function-value"};
    }
    const auto *callee = value->graph();
    if (callee == nullptr) {
        return {.reason = "function-names-no-graph"};
    }
    // It has to be a graph this one records as a static reference. A function value that names some
    // other graph is a value from another program: following it would run a graph this one does not
    // call, which is what a caller holding a stale value would be asking for. The value names one
    // graph version, so the entry that names it is the entry that holds that very graph; a value
    // written by name names it by its environment-table key, and the entry for it is the by-name
    // static reference with that key.
    const camel::core::SymId name = value->nameSym();
    for (size_t r = 0; r < refCount_; ++r) {
        if (name != camel::core::kEmptySym) {
            if (refNames_[r] == name && (refRoles_[r] & kGraphRefStatic) != 0) {
                return {.graph = callee};
            }
            continue;
        }
        if (refs_[r] == callee) {
            if ((refRoles_[r] & kGraphRefStatic) != 0) {
                return {.graph = callee};
            }
            break;
        }
    }
    return {.reason = "not-a-static-reference"};
}

FrameTail frameTailOf(const GCGraph &graph) {
    const camel::core::type::TupleType *frame = graph.runtimeDataType();
    if (frame == nullptr) {
        return FrameTail{};
    }
    size_t branches    = 0;
    size_t collections = 0;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *record = graph.node(ref);
        if (record == nullptr) {
            continue;
        }
        if (record->kind == GCNodeKind::Pick) {
            ++branches;
        } else if (record->kind == GCNodeKind::Loop) {
            const size_t held = graph.view().loopFormOf(ref).collectionCount;
            if (loopValueHoldsCollectionSlots(graph.view().typeOf(ref), held)) {
                collections += held;
            }
        }
    }
    return frameTailOf(frame->size(), branches, collections);
}

std::vector<camel::core::type::Type *> loopCollectionFrameSlots(const GCGraph &graph) {
    std::vector<camel::core::type::Type *> slots;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *record = graph.node(ref);
        if (record == nullptr || record->kind != GCNodeKind::Loop) {
            continue;
        }
        const size_t held                    = graph.view().loopFormOf(ref).collectionCount;
        const camel::core::type::Type *value = graph.view().typeOf(ref);
        if (!loopValueHoldsCollectionSlots(value, held)) {
            continue;
        }
        const auto *tuple       = static_cast<const camel::core::type::TupleType *>(value);
        const size_t stateCount = tuple->size() - held;
        for (size_t c = 0; c < held; ++c) {
            slots.push_back(tuple->typeAt(stateCount + c));
        }
    }
    return slots;
}

std::vector<camel::core::type::Type *> loopCollectionFrameSlots(const GraphDraft &draft) {
    std::vector<camel::core::type::Type *> slots;
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id) || draft.header(id) == nullptr ||
            draft.view().kindOf(id) != camel::graph::NodeKind::Loop) {
            continue;
        }
        // A loop still without its body region is not read as one: the encode refuses the graph
        // on its own path, with the words it gives such a graph.
        const camel::graph::GraphView &view = draft.view();
        bool hasBody                        = false;
        for (const camel::graph::RegionId region : view.regionsOwnedBy(id)) {
            if (view.region(region).kind == camel::graph::RegionKind::LoopBody) {
                hasBody = true;
                break;
            }
        }
        if (!hasBody) {
            continue;
        }
        const size_t held                    = view.loopFormOf(id).collectionCount;
        const camel::core::type::Type *value = view.typeOf(id);
        if (!loopValueHoldsCollectionSlots(value, held)) {
            continue;
        }
        const auto *tuple       = static_cast<const camel::core::type::TupleType *>(value);
        const size_t stateCount = tuple->size() - held;
        for (size_t c = 0; c < held; ++c) {
            slots.push_back(tuple->typeAt(stateCount + c));
        }
    }
    return slots;
}

std::vector<std::pair<gc_node_ref_t, gc_slot_idx_t>> GCGraph::branchChoiceSlots() const {
    std::vector<gc_node_ref_t> branches;
    for (gc_node_ref_t ref = 0; ref < nodeCount(); ++ref) {
        const GCNode *record = node(ref);
        if (record != nullptr && record->kind == GCNodeKind::Pick) {
            branches.push_back(ref);
        }
    }
    const camel::core::type::TupleType *frame = runtimeDataType();
    std::vector<std::pair<gc_node_ref_t, gc_slot_idx_t>> slots;
    if (frame == nullptr) {
        return slots;
    }
    // The branches' slots sit after the value slots, in the order of the branches (`FrameTail`).
    const FrameTail tail = frameTailOf(*this);
    ASSERT(
        tail.branchBegin + branches.size() == tail.collectionBegin,
        "The frame's branch slots and the branches the graph names disagree.");
    for (size_t k = 0; k < branches.size(); ++k) {
        slots.emplace_back(branches[k], static_cast<gc_slot_idx_t>(tail.branchBegin + k));
    }
    return slots;
}

GCUseIndex::GCUseIndex(const GCGraph &graph) {
    // Users in node order, each user once per group even when it reads the node twice: the
    // order and the uniqueness the encoder gave the stored outputs before they were dropped.
    // Two passes over the input table: count, then place (a counting sort by source).
    //
    // The four groups are the norm, with, sync and order runs of each node's inputs; the sync and
    // order runs are stored sorted by node number (docs/design/evaluation/evaluation.cn.md 2).
    const size_t count  = graph.nodeCount();
    // A control region's result is read by its owner even when the owner has no input port for it
    // (a loop filter's test, a region JOIN's segment). That read is an ordinary use of the value,
    // listed for the owner in the Normal group; `controlRegionResultAddsNormalReader` is the one
    // rule, shared with the draft's own list.
    std::vector<std::vector<gc_node_ref_t>> regionResultNormals(count);
    for (uint32_t r = 1; r < graph.regionCount(); ++r) {
        const GCRegion *region = graph.region(r);
        if (region == nullptr || !isControlRegionKind(region->kind) ||
            region->result == kInvalidNodeRef || region->owner == kInvalidNodeRef ||
            region->result >= count || region->owner >= count) {
            continue;
        }
        const auto norm  = graph.normInputsOf(region->owner);
        const auto with  = graph.withInputsOf(region->owner);
        const bool reads = std::find(norm.begin(), norm.end(), region->result) != norm.end() ||
                           std::find(with.begin(), with.end(), region->result) != with.end();
        if (!controlRegionResultAddsNormalReader(
                region->kind,
                region->result,
                region->owner,
                reads)) {
            continue;
        }
        auto &inputs = regionResultNormals[region->owner];
        if (std::find(inputs.begin(), inputs.end(), region->result) == inputs.end()) {
            inputs.push_back(region->result);
        }
    }
    const auto groupsOf = [&](gc_node_ref_t user) {
        return std::array<std::span<const gc_node_ref_t>, 4>{
            graph.normInputsOf(user),
            graph.withInputsOf(user),
            graph.syncInputsOf(user),
            graph.orderInputsOf(user)};
    };
    // A user reading one source twice in one group is listed once: it is skipped when the
    // previous entry placed for that (source, group) is the same user.
    std::vector<uint32_t> sizes(count * kGroups, 0);
    std::vector<gc_node_ref_t> lastUser(count * kGroups, kInvalidNodeRef);
    for (gc_node_ref_t user = 0; user < count; ++user) {
        const auto groups = groupsOf(user);
        for (size_t kind = 0; kind < 4; ++kind) {
            for (gc_node_ref_t input : groups[kind]) {
                const size_t at = static_cast<size_t>(input) * kGroups + kind;
                if (lastUser[at] != user) {
                    lastUser[at] = user;
                    ++sizes[at];
                }
            }
        }
        for (gc_node_ref_t input : regionResultNormals[user]) {
            const size_t at = static_cast<size_t>(input) * kGroups;
            if (lastUser[at] != user) {
                lastUser[at] = user;
                ++sizes[at];
            }
        }
    }
    begins_.resize(count * kGroups + 1);
    uint32_t total = 0;
    for (size_t at = 0; at < count * kGroups; ++at) {
        begins_[at] = total;
        total += sizes[at];
    }
    begins_[count * kGroups] = total;
    users_.resize(total);
    std::vector<uint32_t> cursor(begins_.begin(), begins_.end() - 1);
    std::fill(lastUser.begin(), lastUser.end(), kInvalidNodeRef);
    for (gc_node_ref_t user = 0; user < count; ++user) {
        const auto groups = groupsOf(user);
        for (size_t kind = 0; kind < 4; ++kind) {
            for (gc_node_ref_t input : groups[kind]) {
                const size_t at = static_cast<size_t>(input) * kGroups + kind;
                if (lastUser[at] != user) {
                    lastUser[at]         = user;
                    users_[cursor[at]++] = user;
                }
            }
        }
        for (gc_node_ref_t input : regionResultNormals[user]) {
            const size_t at = static_cast<size_t>(input) * kGroups;
            if (lastUser[at] != user) {
                lastUser[at]         = user;
                users_[cursor[at]++] = user;
            }
        }
    }
}

const GCUseIndex &GCGraph::uses() const {
    if (GCUseIndex *known = uses_.load(std::memory_order_acquire)) {
        return *known;
    }
    auto *built          = new GCUseIndex(*this);
    GCUseIndex *expected = nullptr;
    if (!uses_.compare_exchange_strong(
            expected,
            built,
            std::memory_order_acq_rel,
            std::memory_order_acquire)) {
        delete built; // another thread was first
        return *expected;
    }
    return *built;
}

std::shared_ptr<const ExecPlan> GCGraph::execPlan() const {
    // The plan is the fact `std.execPlan` of the module that reads it: the store answers, and a
    // kind that is not registered is an error about the kind rather than a plan computed here
    // (camel/runtime/exec_plan.h, `execPlanOf`). The store's answer is a share of the published
    // plan: a worker that reads the fact slot directly could lose the plan to another worker's
    // publication, so the graph hands the share on and the reader keeps it while it reads.
    return execPlanOf(*this);
}

namespace {

/// A table with `capacity` slots of both shapes. The columns are filled here rather than by their
/// default constructor: an atomic's default constructor is not required to write a value.
FactSlotTable *makeSlotTable(std::uint32_t capacity) noexcept {
    auto *table = new (std::nothrow) FactSlotTable();
    if (table == nullptr) {
        return nullptr;
    }
    table->capacity   = capacity;
    table->values     = new (std::nothrow) std::atomic<const void *>[capacity];
    table->nodeArrays = new (std::nothrow) std::atomic<FactNodeArray *>[capacity];
    if (table->values == nullptr || table->nodeArrays == nullptr) {
        delete[] table->values;
        delete[] table->nodeArrays;
        delete table;
        return nullptr;
    }
    for (std::uint32_t at = 0; at < capacity; ++at) {
        table->values[at].store(nullptr, std::memory_order_relaxed);
        table->nodeArrays[at].store(nullptr, std::memory_order_relaxed);
    }
    return table;
}

/// Frees a table and its two columns. A table's retired list is freed by its owner, one link at a
/// time, because a retired table and the current one are freed on different paths.
void freeSlotTable(FactSlotTable *table) noexcept {
    if (table == nullptr) {
        return;
    }
    delete[] table->values;
    delete[] table->nodeArrays;
    delete table;
}

FactNodeArray *makeNodeArray(gc_cnt_t nodeCount) noexcept {
    auto *array = new (std::nothrow) FactNodeArray();
    if (array == nullptr) {
        return nullptr;
    }
    array->slots = new (std::nothrow) std::atomic<const void *>[nodeCount];
    if (array->slots == nullptr) {
        delete array;
        return nullptr;
    }
    for (gc_cnt_t at = 0; at < nodeCount; ++at) {
        array->slots[at].store(nullptr, std::memory_order_relaxed);
    }
    return array;
}

void freeNodeArray(FactNodeArray *array) noexcept {
    if (array == nullptr) {
        return;
    }
    delete[] array->slots;
    delete array;
}

/// The number of slots a table made at this moment needs: one for every id up to the highest kind
/// id of this store. Ids are shared with the runtime fact store, so the count of this store's kinds
/// is not the highest id; the table is sized by the highest id.
std::uint32_t registeredKindCount() noexcept {
    const std::vector<camel::facts::KindId> kinds = camel::facts::registeredKinds();
    return kinds.empty() ? 0u : static_cast<std::uint32_t>(kinds.back() + 1);
}

} // namespace

FactSlotTable *GCGraph::slotTableFor(std::uint32_t kind) const noexcept {
    for (;;) {
        FactSlotTable *current = factSlots_.load(std::memory_order_acquire);
        if (current != nullptr && kind < current->capacity) {
            return current;
        }
        // The kinds registered at this moment, which is what the new table is sized for. `kind` is
        // one of them, so the table always has the slot the write that asked for it needs.
        const std::uint32_t was      = current == nullptr ? 0 : current->capacity;
        const std::uint32_t capacity = std::max({registeredKindCount(), kind + 1, was + 1});
        FactSlotTable *grown         = makeSlotTable(capacity);
        if (grown == nullptr) {
            return nullptr; // the slots are the fast path, never the answer
        }
        if (current != nullptr) {
            for (std::uint32_t at = 0; at < was; ++at) {
                grown->values[at].store(
                    current->values[at].load(std::memory_order_relaxed),
                    std::memory_order_relaxed);
                grown->nodeArrays[at].store(
                    current->nodeArrays[at].load(std::memory_order_relaxed),
                    std::memory_order_relaxed);
            }
        }
        FactSlotTable *expected = current;
        if (factSlots_.compare_exchange_strong(
                expected,
                grown,
                std::memory_order_acq_rel,
                std::memory_order_acquire)) {
            // The table this one replaces may already be in a reader's hands: it goes on the
            // retired list and is freed with the graph, not here.
            if (current != nullptr) {
                retireFactSlotTable(current);
            }
            return grown;
        }
        // Another writer published first. This table was never published, so nobody can hold it.
        freeSlotTable(grown);
    }
}

FactNodeArray *GCGraph::nodeFactArrayFor(std::uint32_t kind) const noexcept {
    for (;;) {
        FactSlotTable *table = slotTableFor(kind);
        if (table == nullptr) {
            return nullptr;
        }
        if (FactNodeArray *known = table->nodeArrays[kind].load(std::memory_order_acquire)) {
            return known;
        }
        // A frozen graph's node count is fixed, so one array per kind serves the graph's life.
        FactNodeArray *made = makeNodeArray(nodeCount());
        if (made == nullptr) {
            return nullptr;
        }
        FactNodeArray *expected = nullptr;
        if (table->nodeArrays[kind].compare_exchange_strong(
                expected,
                made,
                std::memory_order_acq_rel,
                std::memory_order_acquire)) {
            keepFactNodeArray(made);
            return made;
        }
        freeNodeArray(made); // another writer made it first; both are the graph's node count
    }
}

void GCGraph::retireFactSlotTable(FactSlotTable *table) const noexcept {
    FactSlotTable *head = retiredFactSlotTables_.load(std::memory_order_relaxed);
    do {
        table->next = head;
    } while (!retiredFactSlotTables_.compare_exchange_weak(
        head,
        table,
        std::memory_order_release,
        std::memory_order_relaxed));
}

void GCGraph::keepFactNodeArray(FactNodeArray *array) const noexcept {
    FactNodeArray *head = factNodeArrays_.load(std::memory_order_relaxed);
    do {
        array->next = head;
    } while (!factNodeArrays_.compare_exchange_weak(
        head,
        array,
        std::memory_order_release,
        std::memory_order_relaxed));
}

void GCGraph::setFactSlot(std::uint32_t kind, const void *value) const noexcept {
    if (value == nullptr) {
        // Clearing is no reason to make a table: a graph no fact was written into has nothing to
        // clear, and clearing a slot of one must not be what allocates it.
        const FactSlotTable *table = factSlots_.load(std::memory_order_acquire);
        if (table == nullptr || kind >= table->capacity) {
            return;
        }
        table->values[kind].store(nullptr, std::memory_order_release);
        return;
    }
    for (;;) {
        FactSlotTable *table = slotTableFor(kind);
        if (table == nullptr) {
            return; // no table could be made: the store still answers, and owns the answer
        }
        table->values[kind].store(value, std::memory_order_release);
        // A growth between the lookup and this store would have copied the slot before it: writing
        // the table that is current now is what keeps two reads of one graph from disagreeing.
        if (factSlots_.load(std::memory_order_acquire) == table) {
            return;
        }
    }
}

void GCGraph::setNodeFactSlot(
    std::uint32_t kind, gc_node_ref_t node, const void *value) const noexcept {
    if (node >= nodeCount()) {
        return;
    }
    if (value == nullptr) {
        // Same rule as `setFactSlot`: a clear never makes a table or an array.
        const FactSlotTable *table = factSlots_.load(std::memory_order_acquire);
        if (table == nullptr || kind >= table->capacity) {
            return;
        }
        const FactNodeArray *array = table->nodeArrays[kind].load(std::memory_order_acquire);
        if (array == nullptr) {
            return;
        }
        array->slots[node].store(nullptr, std::memory_order_release);
        return;
    }
    for (;;) {
        FactNodeArray *array = nodeFactArrayFor(kind);
        if (array == nullptr) {
            return;
        }
        array->slots[node].store(value, std::memory_order_release);
        const FactSlotTable *table = factSlots_.load(std::memory_order_acquire);
        if (table != nullptr && kind < table->capacity &&
            table->nodeArrays[kind].load(std::memory_order_acquire) == array) {
            return;
        }
    }
}

const void *GCGraph::factSlot(std::uint32_t kind) const noexcept {
    return factSlotIn(factSlots_.load(std::memory_order_acquire), kind);
}

const void *GCGraph::factSlotInTable(const FactSlotTable *table, std::uint32_t kind) noexcept {
    return factSlotIn(table, kind);
}

const FactSlotTable *GCGraph::factSlotTable() const noexcept {
    return factSlots_.load(std::memory_order_acquire);
}

std::uint32_t GCGraph::factSlotCapacity() const noexcept {
    const FactSlotTable *table = factSlots_.load(std::memory_order_acquire);
    return table == nullptr ? 0 : table->capacity;
}

const void *GCGraph::nodeFactSlot(std::uint32_t kind, gc_node_ref_t node) const noexcept {
    const FactSlotTable *table = factSlots_.load(std::memory_order_acquire);
    if (table == nullptr || kind >= table->capacity || node >= nodeCount()) {
        return nullptr;
    }
    const auto *array = table->nodeArrays[kind].load(std::memory_order_acquire);
    return array == nullptr ? nullptr : array->slots[node].load(std::memory_order_acquire);
}

namespace {

/// A slot is a property of a frozen graph; a draft has none, which is the answer that leaves the
/// store doing what it did before (`camel/runtime/fact_slots.h`).
const GCGraph *frozenGraphOf(const camel::graph::Graph &graph) {
    return dynamic_cast<const GCGraph *>(&graph);
}

} // namespace

const GraphDraft *draftGraphOf(const camel::graph::Graph &graph) {
    return dynamic_cast<const GraphDraft *>(&graph);
}

const Program *programOfDraft(const camel::graph::Graph &graph) {
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        return draft->program();
    }
    return nullptr;
}

namespace {

/// A call that resolves to the draft being edited names the draft, not the frozen version the
/// program last held: the facts about that call are the draft's.
const camel::graph::Graph *
substituteEditing(const GraphDraft *editing, const camel::graph::Graph *target) {
    if (target != nullptr && editing != nullptr &&
        graphIdentity(*target) == graphIdentity(*editing)) {
        return editing;
    }
    return target;
}

/// A call or a function value of a draft names its callee's draft when the owner rewriting the
/// draft also holds one for that graph: the facts about the call then answer for the version the
/// commit will deliver -- the callee's draft -- instead of the frozen version the program last
/// held, which is the same content the seal check reads off the committed graph. A target that
/// is already a draft, or that the owner holds no draft for, stays as it is.
const camel::graph::Graph *
draftOfOwner(const GraphDraft *editing, const camel::graph::Graph *target) {
    if (target == nullptr || editing == nullptr || draftGraphOf(*target) != nullptr) {
        return target;
    }
    if (const GraphDraft *draft = editing->draftOfTarget(*target)) {
        return draft;
    }
    return target;
}

} // namespace

const camel::graph::Graph *calleeForFact(
    const Program *program, const GraphDraft *editing, const camel::graph::Graph &graph,
    gc_node_ref_t node) {
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        const std::optional<camel::graph::NodeKind> kind = draft->view().kindOfNode(node);
        if (!kind ||
            (*kind != camel::graph::NodeKind::Func && *kind != camel::graph::NodeKind::Bind)) {
            return nullptr;
        }
        return draftOfOwner(draft, substituteEditing(draft, draft->calleeGraphOf(node)));
    }
    const GCGraph *frozen = dynamic_cast<const GCGraph *>(&graph);
    if (frozen != nullptr && program != nullptr) {
        return draftOfOwner(
            editing,
            substituteEditing(
                editing,
                program->calleeOf(program->enclosingTable(frozen), graph, node)));
    }
    return nullptr;
}

std::string_view calleeNameForFact(const camel::graph::Graph &graph, gc_node_ref_t node) {
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        return camel::core::symbolText(draft->calleeNameOf(node));
    }
    if (const GCGraph *frozen = frozenGraphOf(graph)) {
        return camel::core::symbolText(frozen->calleeNameOf(node));
    }
    return {};
}

const camel::graph::Graph *functionTargetForFact(
    const Program *program, const GraphDraft *editing, const camel::graph::Graph &graph,
    gc_node_ref_t node) {
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        const std::optional<camel::graph::NodeKind> kind = draft->view().kindOfNode(node);
        if (!kind ||
            (*kind != camel::graph::NodeKind::Func && *kind != camel::graph::NodeKind::Bind)) {
            return nullptr;
        }
        return draftOfOwner(draft, substituteEditing(draft, draft->calleeGraphOf(node)));
    }
    return program != nullptr
               ? draftOfOwner(
                     editing,
                     substituteEditing(editing, functionValueTarget(*program, graph, node)))
               : nullptr;
}

const camel::graph::GraphView *graphViewOf(const camel::graph::Graph &graph) {
    return &graph.view();
}

bool graphIsDraft(const camel::graph::Graph &graph) { return draftGraphOf(graph) != nullptr; }

bool graphIsCachedPlaceholder(const camel::graph::Graph &graph) {
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        return draft->isCachedPlaceholder();
    }
    return false;
}

GraphExitBehavior graphExitBehaviorOf(const camel::graph::Graph &graph) {
    if (const GCGraph *frozen = frozenGraphOf(graph)) {
        return frozen->exitBehavior();
    }
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        return draft->exitBehavior();
    }
    return GraphExitBehavior::PassOn;
}

GraphId graphIdentity(const camel::graph::Graph &graph) {
    // The two representations answer the same question, each from its own member: a graph's id is
    // the same across every version of it, which is what a fact is keyed on.
    if (const GCGraph *frozen = frozenGraphOf(graph)) {
        return frozen->id();
    }
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        return draft->id();
    }
    return kInvalidGraphId;
}

uint64_t graphRevision(const camel::graph::Graph &graph) {
    // The number the graph's own readers take for a version of its references: a fact stamped with
    // it goes stale exactly when an edit or a commit makes what it read change -- no more often and
    // no less. A graph the runtime does not hold has no revision to give.
    if (const GCGraph *frozen = frozenGraphOf(graph)) {
        return frozen->revision();
    }
    if (const GraphDraft *draft = draftGraphOf(graph)) {
        return draft->revision();
    }
    return 0;
}

uint64_t graphNodeVersion(const camel::graph::Graph &graph, gc_node_ref_t node) {
    // Only a frozen graph versions its nodes: a draft's revision stands for everything an edit may
    // have changed, and a draft's fact sets no node marks at all (facts.cpp, `GraphAccess`).
    if (const GCGraph *frozen = frozenGraphOf(graph)) {
        return frozen->nodeContentHash(node);
    }
    return 0;
}

void setFactSlotOf(
    const camel::graph::Graph &graph, std::uint32_t kind, const void *value) noexcept {
    if (const GCGraph *frozen = frozenGraphOf(graph)) {
        frozen->setFactSlot(kind, value);
    }
}

void setNodeFactSlotOf(
    const camel::graph::Graph &graph, std::uint32_t kind, std::uint32_t node,
    const void *value) noexcept {
    if (const GCGraph *frozen = frozenGraphOf(graph)) {
        frozen->setNodeFactSlot(kind, node, value);
    }
}

namespace {

/// Gives back one count a graph's pool held for a heap value. In the count mode the drop that
/// reaches zero frees the value and the chain it holds, which takes the allocator's lock; the
/// graph sweeper already runs under that lock, so that drop is queued for the thread that reached
/// the collection to run once the collection is over (`camel/core/mm/deferred.h`).
void releasePooledValueCount(void *context) noexcept {
    static_cast<Object *>(context)->releaseCount();
}

} // namespace

void GCGraph::forEachStaticValue(
    const std::function<void(camel::core::rtdata::Object *, const camel::core::type::Type *)>
        &visit) const {
    if (staticArea_ == nullptr || staticDataType_ == nullptr) {
        return;
    }
    const std::span<const slot_t> slots = staticSlots();
    const size_t count                  = std::min(slots.size(), staticDataType_->size());
    for (size_t i = 0; i < count; ++i) {
        const Type *const type = staticDataType_->typeAt(i);
        if (type == nullptr || !type->isGCTraced() || type->code() == TypeCode::Ref) {
            continue;
        }
        if (slots[i] == NullSlot) {
            continue;
        }
        if (Object *object = fromSlot<Object *>(slots[i])) {
            visit(object, type);
        }
    }
}

void GCGraph::forEachPooledConstant(
    const std::function<void(camel::core::rtdata::Object *, const camel::core::type::Type *)>
        &visit) const {
    if (!poolOwnsCounts_) {
        return;
    }
    forEachStaticValue(visit);
}

GCGraph::~GCGraph() {
    // The frame's view of this graph goes with it (camel/core/frame_layout.h): it outlived every
    // frame that read it, so nothing points at it by now.
    delete frameLayout_;
    frameLayout_ = nullptr;
    // The facts anchored on this graph end here: an address is a graph only while the graph is
    // there, and the store that was told about this one must not answer about it afterwards
    // (camel/facts/facts.h). This is also what clears the slots first, while the values they name
    // are still the store's: a slot that outlived its fact would be a dangling read (fact_slots.h).
    camel::facts::forgetGraph(this, toValue(id()));
    // The constant pool's counts are the graph's own (`GCGraphDerivation::poolOwnsCounts`): each
    // top-level static slot that holds a counted heap value gives one count back here. A value
    // nested in another is held by the value around it and goes with that value's count. A
    // compiler graph's pool holds no counts of its own and has the flag off: its constants live
    // in static storage and a value a rule made in the heap is held by the builder. Under the
    // count mode that count is the value's lifetime, so the drop is queued rather than taken:
    // this runs inside the graph sweep, with the allocator's lock held, and the drop would free
    // the value and take the same lock again.
    forEachPooledConstant([](Object *object, const Type *) {
        if (camel::core::mm::collectorMode() == camel::core::mm::CollectorMode::Count) {
            camel::core::mm::deferRelease(&releasePooledValueCount, object);
        } else {
            object->releaseCount();
        }
    });
    // The view is the graph's own (`view()`, camel/graph/graph.h): it holds a reference to this
    // graph, so it goes before the graph does. `GraphView` is complete in this file
    // (graph/gc_graph_view.h), which is why the deleting is here rather than in the header.
    delete static_cast<const camel::graph::GraphView *>(viewCache_);
    viewCache_ = nullptr;
    delete uses_.load(std::memory_order_acquire);
    // The slots are the graph's own memory: the table it reads now, every table a growth replaced
    // (a reader that loaded one before a growth still had a live table, which is why they were
    // kept), and each Node fact's dense array. The values they named are the store's, and
    // `forgetGraph` above cleared the current table before they were released.
    freeSlotTable(factSlots_.load(std::memory_order_acquire));
    for (FactSlotTable *table = retiredFactSlotTables_.load(std::memory_order_acquire);
         table != nullptr;) {
        FactSlotTable *next = table->next;
        freeSlotTable(table);
        table = next;
    }
    for (FactNodeArray *array = factNodeArrays_.load(std::memory_order_acquire);
         array != nullptr;) {
        FactNodeArray *next = array->next;
        freeNodeArray(array);
        array = next;
    }
    // The closure cache of the context owns its entries and is told when this version ends. The
    // programs they name are kept alive by the version's trace, not by the cache.
}

GraphDraft::~GraphDraft() {
    delete static_cast<const camel::graph::GraphView *>(viewCache_);
    viewCache_ = nullptr;
    // What the draft still holds of its static slots it gives back here: a draft that ends
    // without a commit carrying its slots (a rewrite that gives up, a graph the commit leaves
    // out) returns the counts it took (`GraphDraft::holdsStaticSlotCounts`).
    releaseStaticSlotCounts();
    // The facts about this draft end here, as a frozen graph's do in `~GCGraph`: the store that
    // answered about it was made for it and is dropped with it (`storeHolding`/`forgetGraph`,
    // camel/facts/facts.h), and a store left behind would answer about the next draft the allocator
    // put at this address.
    camel::facts::forgetGraph(this, toValue(id()));
}

void GCGraph::releaseNodeChunks() {
    for (gc_cnt_t c = 0; c < nativePayload_.chunkCount; ++c) {
        releaseNodeChunk(nativePayload_.chunks[c]);
    }
}

std::span<const gc_node_ref_t> GCGraph::normOutputsOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().norm(ref) : std::span<const gc_node_ref_t>();
}

std::span<const gc_node_ref_t> GCGraph::withOutputsOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().with(ref) : std::span<const gc_node_ref_t>();
}

std::span<const gc_node_ref_t> GCGraph::normPorts() const {
    const auto &payload = nativePayload_;
    if (!payload.normPorts) {
        return {};
    }
    return {payload.normPorts, payload.normPortCount};
}

std::span<const gc_node_ref_t> GCGraph::withPorts() const {
    const auto &payload = nativePayload_;
    if (!payload.withPorts) {
        return {};
    }
    return {payload.withPorts, payload.withPortCount};
}

std::span<const gc_node_ref_t> GCGraph::closureNodes() const {
    const auto &payload = nativePayload_;
    if (!payload.closure) {
        return {};
    }
    return {payload.closure, payload.closureCount};
}

std::span<const gc_node_ref_t> GCGraph::regionPorts(uint32_t id) const {
    const GCRegion *r = region(id);
    return r ? std::span<const gc_node_ref_t>(
                   nativePayload_.regionPorts + r->portBegin,
                   r->portCount)
             : std::span<const gc_node_ref_t>();
}

bool GCGraph::isAncestorOf(uint32_t ancestor, uint32_t region) const {
    for (uint32_t at = region;;) {
        if (at == ancestor) {
            return true;
        }
        const GCRegion *one = this->region(at);
        if (one == nullptr || at == 0 || one->parent == at) {
            return false;
        }
        at = one->parent;
    }
}

bool GCGraph::regionIsVisibleFrom(
    uint32_t portRegion, gc_node_ref_t port, gc_node_ref_t reader) const {
    if (isAncestorOf(portRegion, nodeRegion(reader))) {
        return true;
    }
    const GCRegion *one = region(portRegion);
    return one != nullptr && one->owner == reader && one->result == port;
}

std::span<const gc_node_ref_t> GCGraph::syncInputsOf(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    return n ? inputRun(ref, n->syncBegin(), n->orderBegin()) : std::span<const gc_node_ref_t>();
}

std::span<const gc_node_ref_t> GCGraph::orderInputsOf(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    return n ? inputRun(ref, n->orderBegin(), inputRunEnd(ref)) : std::span<const gc_node_ref_t>();
}

std::vector<gc_node_ref_t> GCGraph::waitInputsOf(gc_node_ref_t ref) const {
    std::vector<gc_node_ref_t> waits;
    for (const gc_node_ref_t pred : syncInputsOf(ref)) {
        waits.push_back(pred);
    }
    return waits;
}

std::span<const gc_node_ref_t> GCGraph::dataPortsOf(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    if (!n) {
        return {};
    }
    return inputRun(ref, n->inBegin, n->syncBegin());
}

PortRole GCGraph::portRoleOf(gc_node_ref_t ref, size_t port) const {
    const GCNode *n = node(ref);
    if (!n) {
        return PortRole::Normal;
    }
    const size_t normalPorts = static_cast<size_t>(n->withOff);
    return port < normalPorts ? PortRole::Normal : PortRole::Context;
}

gc_off_t GCGraph::inputRunEnd(gc_node_ref_t ref) const {
    const GCNodeChunk &chunk = chunkOf(ref);
    const size_t at          = ref & (kNodeChunkNodes - 1);
    return at + 1 < chunk.nodeCount ? chunk.nodes()[at + 1].inBegin
                                    : static_cast<gc_off_t>(chunk.edgeCount);
}

camel::core::LoopKind GCGraph::loopKindOf(gc_node_ref_t ref) const {
    return nodeBodyAs<GCLoopRef>(ref)->kind;
}

uint32_t GCGraph::loopCollectionCountOf(gc_node_ref_t ref) const {
    return nodeBodyAs<GCLoopRef>(ref)->collectionCount;
}

camel::core::LoopIterableForm GCGraph::loopIterableFormOf(gc_node_ref_t ref) const {
    return nodeBodyAs<GCLoopRef>(ref)->iterableForm;
}

GCLoopBody loopBodyOf(const GCGraph &graph, gc_node_ref_t ref) {
    return GCLoopBody{
        .kind            = graph.loopKindOf(ref),
        .iterableForm    = graph.loopIterableFormOf(ref),
        .collectionCount = graph.loopCollectionCountOf(ref),
    };
}

gc_cnt_t GCGraph::armCountOf(gc_node_ref_t pickRef) const {
    const GCNode *n = node(pickRef);
    return n && n->kind == GCNodeKind::Pick ? nodeBodyAs<GCPickBody>(pickRef)->armCount : 0;
}

bool GCGraph::equals(
    const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
    bool deep) const {
    (void)type;
    (void)deep;
    auto *otherGraph = dynamic_cast<const GCGraph *>(other);
    return otherGraph != nullptr && otherGraph->nativePayload_.chunks == nativePayload_.chunks &&
           otherGraph->funcType_ == funcType_;
}

camel::core::rtdata::Object *GCGraph::clone(
    camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type, bool deep) const {
    (void)type;
    (void)deep;
    void *mem = allocator.alloc(sizeof(GCGraph), alignof(GCGraph));
    if (!mem) {
        throw std::bad_alloc();
    }
    auto *graph = new (mem) GCGraph(
        id_,
        GCGraphDerivation{typeSpecializationRoot(), flags_},
        debug_,
        funcType_,
        runtimeDataType_,
        staticDataType_,
        closureType_,
        outerGraphId(),
        refs_,
        refRoles_,
        refNames_,
        refCount_,
        nativePayload_,
        staticArea_);
    graph->revision_ = revision_; // the same content: the same revision
    return graph;
}

void GCGraph::print(std::ostream &os, const camel::core::type::Type *type) const {
    (void)type;
    os << "GCGraph(name=" << name() << ", nodes=" << nodeCount() << ")";
}

void GCGraph::updateRefs(
    const camel::core::rtdata::Object::RefRelocator &relocate,
    const camel::core::type::Type *type) {
    // The graphs this one holds by value are part of its reach: a graph the program no longer
    // names still stays alive while a value (a function value, a graph value) holds the graph that
    // names it. A graph of the graph space never moves; a target the collector already freed (an
    // old value of a graph the program replaced) names nothing and is left where it is.
    for (gc_cnt_t i = 0; i < refCount_; ++i) {
        GCGraph *held = refs_[i];
        if (held == nullptr || refNames_[i] != camel::core::kEmptySym ||
            !camel::core::mm::graphSpace().isAllocated(static_cast<Object *>(held))) {
            continue;
        }
        refs_[i] = static_cast<GCGraph *>(relocate(
            static_cast<Object *>(held),
            nullptr,
            camel::core::rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "GCGraph",
                .slotName  = "refs",
                .slotIndex = i,
            }));
    }
    if (staticArea_ && staticDataType()) {
        // The values a pool holds are reached by this graph, and so are the graph-space objects
        // they name: a function value's Program, the graph it holds and its environment table (and
        // that table's entry graphs). In count mode a heap value is not traced, so the mark of a
        // graph must follow these edges here: the value the pool holds keeps the program, graph and
        // table it names alive in both modes, as long as the graph holding the value is alive
        // The walk goes through heap values (closures, tuples, arrays) without
        // marking them; only the graph-space objects they reach are relocated, and the ordinary
        // `relocate` of the static area still traces the values themselves (marked in mark-sweep
        // mode, skipped in count mode).
        std::unordered_set<const Object *> reached;
        const std::function<void(Object *, const Type *)> walk =
            [&walk, &reached, &relocate](Object *value, const Type *valueType) {
                if (value == nullptr || !reached.insert(value).second) {
                    return;
                }
                value->updateRefs(
                    [&walk, &relocate](
                        Object *ref,
                        const Type *refType,
                        const camel::core::rtdata::RefTraceInfo &info) -> Object * {
                        if (ref != nullptr && !mm::graphSpace().isAllocated(ref)) {
                            walk(ref, refType);
                        }
                        return relocate(ref, refType, info);
                    },
                    valueType);
            };
        const auto traceStatic = [&walk, &relocate](
                                     Object *ref,
                                     const Type *refType,
                                     const camel::core::rtdata::RefTraceInfo &info) -> Object * {
            if (ref != nullptr && !mm::graphSpace().isAllocated(ref)) {
                walk(ref, refType);
            }
            return relocate(ref, refType, info);
        };
        staticArea_->updateRefs(traceStatic, staticDataType());
    }
    // The closure programs of this version, one per environment table: they are the version's
    // own (made for the pair of this graph and a table), so a version that is reached keeps them
    // and the tables they rebuilt, and one that is not reached lets them go with it.
    if (ClosurePrograms *closures = closurePrograms_.load(std::memory_order_acquire)) {
        closures->trace(relocate, type, *this);
    }
}

void collectStaticGraphRefsRecursive(
    const Program &program, std::vector<GraphId> &refs,
    std::vector<std::pair<GraphId, camel::core::SymId>> &namedValues, slot_t slot, Type *type,
    std::unordered_set<const Object *> &visited) {
    if (!shouldTraverseStaticSlotType(type) || slot == NullSlot) {
        return;
    }

    Object *object = fromSlot<Object *>(slot);
    if (!object || !visited.insert(object).second) {
        return;
    }

    switch (type->code()) {
    case TypeCode::Function: {
        auto *funcObj = fromSlot<::Function *>(slot);
        if (!funcObj) {
            return;
        }
        const GCStaticFunctionTarget named = staticFunctionTargetOf(*funcObj);
        GUARD(
            isValid(named.id),
            std::format(
                "collecting the static graph references of a function value: it names graph {}, "
                "which "
                "is not a graph in this program, so the reference would point at nothing",
                static_cast<int>(named.id)));
        // A value of another program -- a pass keeps a value the caller handed it, a transform
        // builds a graph of its own while the program is compiled -- is not a reference of this
        // program: a call through it enters the graph in the program the value belongs to, so
        // this table does not carry the id and not carrying it is not a missing entry. A value
        // written by name names its graph through a by-name static entry: it is recorded with the
        // key it names, not as a by-value reference the table has no entry for.
        if (valueBelongsToProgram(program, *funcObj)) {
            if (const camel::core::SymId name = funcObj->nameSym();
                name != camel::core::kEmptySym) {
                const auto known =
                    std::find_if(namedValues.begin(), namedValues.end(), [&](const auto &entry) {
                        return entry.first == named.id && entry.second == name;
                    });
                if (known == namedValues.end()) {
                    namedValues.emplace_back(named.id, name);
                }
            } else {
                pushUnique(refs, named.id);
            }
        }

        if (::Tuple *closure = funcObj->tuple()) {
            TupleType *closureType = const_cast<TupleType *>(funcObj->tupleType());
            for (size_t i = 0; i < closureType->size(); ++i) {
                if (!shouldTraverseStaticSlotType(closureType->typeAt(i))) {
                    continue;
                }
                collectStaticGraphRefsRecursive(
                    program,
                    refs,
                    namedValues,
                    closure->get<slot_t>(i),
                    closureType->typeAt(i),
                    visited);
            }
        }
    } break;
    case TypeCode::Tuple: {
        auto *tuple     = fromSlot<::Tuple *>(slot);
        auto *tupleType = static_cast<TupleType *>(type);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            if (!shouldTraverseStaticSlotType(tupleType->typeAt(i))) {
                continue;
            }
            collectStaticGraphRefsRecursive(
                program,
                refs,
                namedValues,
                tuple->get<slot_t>(i),
                tupleType->typeAt(i),
                visited);
        }
    } break;
    case TypeCode::Array: {
        auto *array     = fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<ArrayType *>(type);
        if (!shouldTraverseStaticSlotType(arrayType->elemType())) {
            return;
        }
        // A flat read indexes the elements the array holds (`numel`), not its first extent
        // (`size`): a later extent zero leaves no element while the first stays positive.
        for (size_t i = 0; i < array->numel(); ++i) {
            collectStaticGraphRefsRecursive(
                program,
                refs,
                namedValues,
                array->get<slot_t>(i),
                arrayType->elemType(),
                visited);
        }
    } break;
    case TypeCode::Struct: {
        auto *st         = fromSlot<::Struct *>(slot);
        auto *structType = static_cast<StructType *>(type);
        for (size_t i = 0; i < structType->size(); ++i) {
            if (!shouldTraverseStaticSlotType(structType->typeAt(i))) {
                continue;
            }
            collectStaticGraphRefsRecursive(
                program,
                refs,
                namedValues,
                st->get<slot_t>(i),
                structType->typeAt(i),
                visited);
        }
    } break;
    default:
        // A Map or a Set is a container of typed slots too.
        if (const auto *coll = camel::core::type::asCollectionType(type)) {
            camel::core::rtdata::table::forEachSlot(
                fromSlot<camel::core::rtdata::Table *>(slot),
                coll,
                [&](slot_t inner, Type *innerType) {
                    collectStaticGraphRefsRecursive(
                        program,
                        refs,
                        namedValues,
                        inner,
                        innerType,
                        visited);
                });
        }
        break;
    }
}

gc_node_ref_t resolveRuntimeTailValueRef(const GCGraph *graph) {
    if (!graph) {
        return kInvalidNodeRef;
    }
    auto current = graph->returnNodeRef();
    if (current == kInvalidNodeRef) {
        current = graph->exitNodeRef();
    }
    while (current != kInvalidNodeRef) {
        const auto *node = graph->node(current);
        GUARD(node != nullptr, "Runtime tail-value lookup resolved to null.");
        if (node->kind != GCNodeKind::Gate) {
            break;
        }
        // What a gate passes on is the kernel's one reading of it
        // (`camel/runtime/graph.h#forwardedInputOf`: the first ordinary input, else the first
        // context input), and this walk asks that function rather than reading the inputs again:
        // a copy here is what would drift from the reading every other walker of a graph uses.
        if (const gc_node_ref_t forwarded = forwardedInputOf(*graph, current);
            forwarded != kInvalidNodeRef) {
            current = forwarded;
            continue;
        }
        // Below is **not** that reading, and it is not a second copy of it: a gate that forwards no
        // value still stands somewhere in the graph, and this walk asks a different question -- the
        // last *statement* the graph does, seen through forwarding gates -- so a gate with no value
        // falls back to what it waits on instead of answering "no tail". The sync predecessor
        // carries it (docs/design/graph-model/model.cn.md 5.3); `forwardedInputOf` answers
        // `kInvalidNodeRef` for this same gate, because the value it forwards and the statement it
        // waits for are two different questions.
        const auto syncInputs = graph->syncInputsOf(current);
        if (!syncInputs.empty()) {
            current = syncInputs.back();
            continue;
        }
        return kInvalidNodeRef;
    }
    return current;
}

} // namespace camel::runtime

namespace camel::graph {

std::span<const camel::runtime::gc_node_ref_t>
syncInputsStorage(const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    return graph.syncInputsOf(ref);
}

std::span<const camel::runtime::gc_node_ref_t>
orderInputsStorage(const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    return graph.orderInputsOf(ref);
}

} // namespace camel::graph

namespace camel::runtime::payload_detail {

runtime::GCFillKind fillKindOfType(const camel::core::type::Type *type) noexcept {
    if (type == nullptr) {
        return runtime::GCFillKind::Tuple;
    }
    switch (type->code()) {
    case camel::core::type::TypeCode::Struct:
        return runtime::GCFillKind::Struct;
    case camel::core::type::TypeCode::Array:
        return runtime::GCFillKind::Array;
    default:
        return runtime::GCFillKind::Tuple;
    }
}

} // namespace camel::runtime::payload_detail

namespace camel::core::context {

void FramePool::markFrameGraph(
    Frame *frame, const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
    camel::runtime::GCGraph *graph = frame->layout_ != nullptr ? frame->layout_->graph : nullptr;
    if (graph == nullptr) {
        return;
    }
    // The frame's record is what the collector is told to look at, but the value it is told about
    // is the graph itself: what comes back is the graph at its new address, and the record's own
    // copy of that address is the frame record's to keep current, not this call's.
    relocate(
        static_cast<camel::core::rtdata::Object *>(graph),
        nullptr,
        camel::core::rtdata::RefTraceInfo{
            .ownerKind = "Frame",
            .slotName  = "graph",
        });
}

} // namespace camel::core::context
