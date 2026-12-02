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
#include "camel/facts/control_regions.h"
#include "camel/facts/facts.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/fact_slots.h"
#include "camel/runtime/graph_placement.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/region_roots.h"
#include "graph/draft_view.h"
#include "graph/gc_graph_view.h"
#include "runtime/graph_build.h"

#include "camel/core/context/frame.h"
#include "camel/core/mm.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/composite.h"
#include "camel/core/type/intern.h"
#include "camel/ops/operator_record.h"
#include "camel/runtime/oper_shape.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {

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

/// Which of the four operations a node of a draft performs, whichever way it is spelled
/// (`camel/runtime/oper_shape.h`): the kind half (`shapeOfKind`) answers for a node kind, and only
/// `Construction` and `Access` have one -- a conversion and a copy are calls of `:op/cast` and
/// `:op/copy` now, and their shape is the operator's own record. Every question about a draft node
/// whose answer depends on the operation -- is it freely arrangeable, may it fault, does it take an
/// order edge, is it a chain statement -- asks this, so the two spellings cannot be answered two
/// ways.
///
/// It is declared in `camel/runtime/draft.h`, because the view a fact reads a draft through answers
/// `GraphView::shapeOf` with it, and it is defined here where the rest of the draft's questions
/// are.
camel::ops::OperShape draftOperationShape(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr) {
        return camel::ops::OperShape::None;
    }
    if (header->kind != GCNodeKind::Oper) {
        return camel::runtime::shapeOfKind(header->kind);
    }
    const std::span<const std::byte> payload = draft.payloadOf(id);
    const camel::core::OperId oper =
        payload.size() >= sizeof(GCOperBody)
            ? reinterpret_cast<const GCOperBody *>(payload.data())->oper
            : camel::core::kNoOper;
    return shapeOfOperator(oper);
}

namespace {

/// The operator a node of a draft names, `kNoOper` for a node that names none and for a kind that
/// is not an operation. It reads the payload the way `draftOperationShape` above does, so the two
/// questions whose answer depends on the operation (which shape it is, whether it may be
/// recomputed) read the payload in one place.
camel::core::OperId draftOperatorOf(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind != GCNodeKind::Oper) {
        return camel::core::kNoOper;
    }
    const std::span<const std::byte> payload = draft.payloadOf(id);
    return payload.size() >= sizeof(GCOperBody)
               ? reinterpret_cast<const GCOperBody *>(payload.data())->oper
               : camel::core::kNoOper;
}

} // namespace

bool castMayFault(const camel::core::type::Type *target, const camel::core::type::Type *source) {
    if (target == nullptr || source == nullptr) {
        return true;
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
    // The four operators the front end still builds as nodes of their own -- a conversion, a
    // copy, a construction, an access -- are asked by their shape, not by their kind: that is the
    // one seam for them (`camel/runtime/oper_shape.h`), and what each of
    // them can fail is a property of the operator, not of the record it is stored in today.
    //
    // Design principles 3.9 makes "may fault" one item of the operator record, stated by `panic`,
    // and the answer below is that item for every node that names an operator. A conversion, a
    // construction and an access are not operators at all yet: each takes a compile-time parameter
    // a record keyed by URI cannot carry (`src/stdlib/std/builtin/modules/globals.cpp`),
    // so they carry `kNoOper` and have no record to ask; this shape answer is theirs until the
    // front end builds them as ordinary OPER nodes.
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

    switch (camel::runtime::shapeOfKind(kind)) {
    case camel::ops::OperShape::Conversion:
        return castMayFault(castTarget, castSource);
    case camel::ops::OperShape::Entering:
    case camel::ops::OperShape::Refining:
        // Unreachable, and the two are not one answer: `shapeOfKind` names no kind for either --
        // both are OPER nodes, answered above, and it answers `None` for every kind but `Fill` and
        // `Accs`. The labels are here only because the switch names every shape; `false` is the
        // entering's answer, while a refinement's is the record's `panic`, which is what the OPER
        // branch above falls through to and not what this line would say.
        return false;
    case camel::ops::OperShape::Clone:
    case camel::ops::OperShape::Construction:
    case camel::ops::OperShape::Access: // reads a field of a value whose type has it
        return false;
    case camel::ops::OperShape::None:
        break;
    }

    switch (kind) {
    case GCNodeKind::Data:
    case GCNodeKind::Port:
    case GCNodeKind::Brch:
    case GCNodeKind::Join:
        return false;
    case GCNodeKind::Oper: {
        // The operator's own answer, from its record: `panic` is the one statement of it
        // (design principles 3.9), and a record nobody stated `panic` for answers that a call may
        // fail. `recordOf` is the join from the node's operator id to the record.
        const camel::ops::Record *record = camel::core::OperatorTable::instance().recordOf(oper);
        if (record == nullptr) {
            return true; // no operator, so no record: not known never to fault
        }
        // An elementwise operator fails only when its operands' shapes do not broadcast: asked
        // with every shape the type states in full, it cannot (the fact's `cannotFault` term, which
        // is the operator record's). The
        // elementwise bit is a second item and is still read from the table.
        const std::optional<camel::core::OperatorTraits> traits =
            camel::core::OperatorTable::instance().find(oper);
        return record->mayFault() && !(traits.has_value() && traits->elementwise && fixedShapes);
    }
    default:
        // A call, a function, a gate, a loop: what it runs is not in this table, and nothing
        // says it cannot fault.
        return true;
    }
}

namespace graph {

bool is_chain_statement(
    GCNodeKind kind, camel::core::OperId oper, const camel::core::type::Type *castTarget,
    const camel::core::type::Type *castSource, bool standsForRegion) {
    if (camel::runtime::shapeOfKind(kind) == camel::ops::OperShape::Conversion) {
        // A conversion is a statement exactly when running it can fail: a value check the model
        // cannot move is one the chain has to reach (design principles 3.4, 3.9).
        return nodeMayFault(kind, camel::core::kNoOper, castTarget, castSource);
    }
    switch (kind) {
    case GCNodeKind::Call:
    case GCNodeKind::Func:
        // A call runs a graph: what it does is not in the operator table, and nothing says it
        // cannot fail. Naming the callee directly changes neither its effects nor its faults.
        return true;
    case GCNodeKind::Brch:
    case GCNodeKind::Loop:
        // A branch or a loop is a statement when it carries something: it stands on the outside
        // for what runs inside it (edges.cn.md 4.6). One that carries nothing is a value the model
        // lets a pass arrange freely.
        return standsForRegion;
    case GCNodeKind::Gate:
        // A `GATE` is where a `sync` block hands its value on and where the chain's wait reaches
        // that value (edges.cn.md 5.3): the chain orders it even though the gate computes nothing.
        return true;
    case GCNodeKind::Oper: {
        // Two questions meet at an operator node, and the fact answers one of them: whether a pass
        // may move, merge or drop the call (`core.arrangeable`, design principles 3.4 -- pure, no
        // external effect, cannot fault, ends), and whether the call must run where the program
        // wrote it. The second is not the first's negation: an operator whose result may not be
        // computed ahead of time keeps its place even when it is pure and cannot fault, and the
        // table states that apart (`mayBeRecomputed`: a stated pure effect, foldable, not a macro,
        // known to end -- `operator_table.cpp`). A chain statement is either: a node an order edge
        // sits on, or a node a pass may not recompute. The second arm adds no node today -- every
        // un-recomputable operator of the tree is also un-arrangeable, because the eleven
        // unfoldable ones and the four macro ones all declare that they may fault -- so this line
        // answers as it did; it is here for the operator that is pure, cannot fault and still may
        // not be recomputed, which the fact alone would read as a value.
        return !camel::facts::operatorArrangeable(oper).all() ||
               !camel::core::OperatorTable::instance().mayBeRecomputed(oper);
    }
    default:
        // A `Data`, a `Port`, a `Join`, and the three of the four operators that cannot fail:
        // computed from what it reads, with nothing to fail and nothing to order.
        //
        // An `Each` lands here too, and that is *not* the answer it deserves: an each runs a body
        // region the way a loop does, so the statement question is the loop's (does it carry
        // something?). It is answered here, as "nothing to order", because the answer cannot be
        // reached: a write inside an each body leaves two accesses with no order between rounds,
        // and the commit refuses the graph before a pass reads this (`resources.cpp`,
        // `orderIncomplete`). Measured: a comprehension whose body prints runs its three rounds
        // under `std::nvm` and under `std::prl`, and `std::opt` is refused at the commit with
        // "conflicting effects are not ordered ... in the body of an EACH" -- so no pipeline today
        // drops or reorders that print.
        //
        // When an each with an ordered body becomes legal, this default and the two places below
        // change together, or the answer moves in one place and stays in the others: the loop's
        // `standsForRegion` arm here, `nodeStandsForItsRegion`
        // (`src/kernel/runtime/graph_edges.cpp`, which names Brch and Loop by kind), and its
        // compile-side twin (`src/compile/src/gir/builder_helpers.h`). The trigger is a pass that
        // reads an each as a statement, or a commit that accepts an unordered write in a body.
        return false;
    }
}

bool is_chain_statement(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return false;
    }
    const bool standsForRegion = nodeStandsForItsRegion(graph, ref);
    if (node->kind == GCNodeKind::Oper) {
        const auto *body               = graph.nodeBodyAs<GCOperBody>(ref);
        const camel::core::OperId oper = body == nullptr ? camel::core::kNoOper : body->oper;
        if (camel::ops::takesItsOperandAsItsType(shapeOfOperator(oper))) {
            const auto inputs    = graph.normInputsOf(ref);
            const GCNode *source = inputs.size() == 1 ? graph.node(inputs[0]) : nullptr;
            return is_chain_statement(
                node->kind,
                oper,
                node->dataType(),
                source != nullptr ? source->dataType() : nullptr,
                standsForRegion);
        }
        return is_chain_statement(node->kind, oper, nullptr, nullptr, standsForRegion);
    }
    if (camel::runtime::shapeOfKind(node->kind) == camel::ops::OperShape::Conversion) {
        const auto inputs    = graph.normInputsOf(ref);
        const GCNode *source = inputs.size() == 1 ? graph.node(inputs[0]) : nullptr;
        return is_chain_statement(
            node->kind,
            camel::core::kNoOper,
            node->dataType(),
            source != nullptr ? source->dataType() : nullptr,
            standsForRegion);
    }
    switch (node->kind) {
    case GCNodeKind::Oper: {
        const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
        return is_chain_statement(
            node->kind,
            body != nullptr ? body->oper : camel::core::kNoOper,
            nullptr,
            nullptr,
            standsForRegion);
    }
    default:
        return is_chain_statement(
            node->kind,
            camel::core::kNoOper,
            nullptr,
            nullptr,
            standsForRegion);
    }
}

gc_node_ref_t chain_exit(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Brch) {
        return ref;
    }
    const auto *body = graph.nodeBodyAs<GCBrchBody>(ref);
    if (body == nullptr || body->join == kInvalidNodeRef || graph.node(body->join) == nullptr) {
        return ref;
    }
    return body->join;
}

bool is_chain_exit(const GCGraph &graph, gc_node_ref_t ref) {
    if (is_chain_statement(graph, ref)) {
        return true;
    }
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Join) {
        return false;
    }
    const auto *body = graph.nodeBodyAs<GCJoinBody>(ref);
    return body != nullptr && body->brch != kInvalidNodeRef &&
           is_chain_statement(graph, body->brch) && chain_exit(graph, body->brch) == ref;
}

} // namespace graph

bool isUnreadClosure(const GCGraph &graph, gc_node_ref_t ref) {
    if (ref == kInvalidNodeRef || !graph.containsNodeRef(ref)) {
        return false;
    }
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Func) {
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
        graph.ctrlInputsOf(ref),
        graph.orderPredsOf(ref),
        graph.syncPredsOf(ref),
        graph.ctrlUsersOf(ref),
        graph.orderUsersOf(ref),
        graph.syncUsersOf(ref));
}

bool nodeMayFault(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return true;
    }
    if (camel::runtime::shapeOfKind(node->kind) == camel::ops::OperShape::Conversion) {
        const auto inputs    = graph.normInputsOf(ref);
        const GCNode *source = inputs.size() == 1 ? graph.node(inputs[0]) : nullptr;
        return nodeMayFault(
            node->kind,
            camel::core::kNoOper,
            node->dataType(),
            source != nullptr ? source->dataType() : nullptr);
    }
    switch (node->kind) {
    case GCNodeKind::Oper: {
        const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
        return body == nullptr || nodeMayFault(node->kind, body->oper);
    }
    default:
        return nodeMayFault(node->kind, camel::core::kNoOper);
    }
}

gc_node_ref_t branchJoinOf(const GCGraph &graph, gc_node_ref_t brch) {
    if (brch == kInvalidNodeRef || !graph.containsNodeRef(brch)) {
        return kInvalidNodeRef;
    }
    const GCNode *node = graph.node(brch);
    if (node == nullptr || node->kind != GCNodeKind::Brch) {
        return kInvalidNodeRef;
    }
    const auto *body = graph.nodeBodyAs<GCBrchBody>(brch);
    return body != nullptr && graph.containsNodeRef(body->join) ? body->join : kInvalidNodeRef;
}

gc_node_ref_t branchJoinOf(const GraphDraft &draft, gc_node_ref_t brch) {
    const DraftNodeHeader *header = draft.header(brch);
    if (header == nullptr || !draft.alive(brch) || header->kind != GCNodeKind::Brch) {
        return kInvalidNodeRef;
    }
    const std::span<const std::byte> payload = draft.payloadOf(brch);
    if (payload.size() < sizeof(DraftBrchPayload)) {
        return kInvalidNodeRef;
    }
    return reinterpret_cast<const DraftBrchPayload *>(payload.data())->join;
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

    void free(void *ptr) override { (void)ptr; }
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
    size_t tupleBytes       = 0;
    size_t chunkDirBytes    = 0; // the directory of node chunks
    size_t regionBytes      = 0; // the region table
    size_t regionPortBytes  = 0; // the form ports of the regions
    size_t writingBytes     = 0; // the equivalences between nodes
    size_t orderEdgeBytes   = 0; // the order edges between nodes
    size_t syncEdgeBytes    = 0; // the sync edges between nodes
    size_t normPortBytes    = 0;
    size_t withPortBytes    = 0;
    size_t closureBytes     = 0;
    size_t frameLayoutBytes = 0;
    size_t totalBytes       = 0;
};

GraphArenaLayout planGraphArenaLayout(
    std::span<const GraphId> dependencies, std::span<const GraphId> subGraphs,
    std::span<const GraphId> staticGraphRefs, std::span<const GraphId> ruleGraphs,
    std::span<const GraphId> liftedFromRefs, const GCGraphPayloadShape &payload,
    std::span<const slot_t> staticSlots, const FrameSlotTypes &frameSlots) {
    const size_t refCount = dependencies.size() + subGraphs.size() + staticGraphRefs.size() +
                            ruleGraphs.size() + liftedFromRefs.size();
    GraphArenaLayout layout{
        .graphBytes = camel::core::mm::alignUp(sizeof(GCGraph), alignof(GCGraph)),
        // Room for every graph the five lists name; a graph named twice takes one entry and
        // leaves its room unused.
        .refBytes = camel::core::mm::alignUp(bytesForArray<GraphId>(refCount), alignof(GCGraph *)),
        .refRoleBytes  = camel::core::mm::alignUp(refCount, alignof(GCGraph *)),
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
        .orderEdgeBytes = camel::core::mm::alignUp(
            bytesForArray<GCGraphOrderEdge>(payload.orderEdgeCount),
            alignof(GCGraphOrderEdge)),
        .syncEdgeBytes = camel::core::mm::alignUp(
            bytesForArray<GCGraphSyncEdge>(payload.syncEdgeCount),
            alignof(GCGraphSyncEdge)),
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
        layout.graphBytes + layout.refBytes + layout.refRoleBytes + layout.tupleBytes +
        layout.chunkDirBytes + layout.regionBytes + layout.regionPortBytes + layout.writingBytes +
        layout.orderEdgeBytes + layout.syncEdgeBytes + layout.normPortBytes + layout.withPortBytes +
        layout.closureBytes;
    // The frame layout comes last. The arrays before it may end at any 4-byte boundary, so the
    // padding up to the layout's alignment is part of its share.
    if (frameSlots) {
        layout.frameLayoutBytes = camel::core::mm::alignUp(beforeFrameLayout, alignof(TupleType)) -
                                  beforeFrameLayout + TupleType::frameLayoutBytes(*frameSlots);
    }
    layout.totalBytes = beforeFrameLayout + layout.frameLayoutBytes;
    return layout;
}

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

template <typename T> T *arenaCopyArray(FixedBufferAllocator &arena, std::span<const T> items) {
    if (items.empty()) {
        return nullptr;
    }
    T *dst = arenaAllocArray<T>(arena, items.size());
    std::memcpy(dst, items.data(), sizeof(T) * items.size());
    return dst;
}

template <typename T> void pushUnique(std::vector<T> &items, T value) {
    if (std::find(items.begin(), items.end(), value) == items.end()) {
        items.push_back(value);
    }
}

bool shouldTraverseStaticSlotType(Type *type) {
    if (type == nullptr || !type->isGCTraced() || type->code() == TypeCode::Ref) {
        return false;
    }
    if (type->isComposite() && !static_cast<camel::core::type::CompositeType *>(type)->resolved()) {
        return false;
    }
    return true;
}

/// The regions of a graph are a tree rooted at the body, every node is in one of them, and the
/// nodes a region names are nodes of the graph. (Which nodes may read which is checked once
/// control regions exist.)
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
                kind != GCRegionKind::LoopBody) {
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
        if (!(node->inBegin <= node->withBegin && node->withBegin <= node->ctrlBegin &&
              node->ctrlBegin <= runsEnd && runsEnd <= chunk.edgeCount)) {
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
        switch (node->kind) {
        case GCNodeKind::Func:
        case GCNodeKind::Call:
        case GCNodeKind::Accs:
        case GCNodeKind::Fill:
        case GCNodeKind::Brch:
        case GCNodeKind::Join:
        case GCNodeKind::Oper:
        case GCNodeKind::Loop:
            if (!node->hasPayload()) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has node {} of a kind with a payload without one.",
                        graph->name(),
                        ref));
            }
            break;
        default:
            break;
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
        for (gc_node_ref_t input : graph->ctrlInputsOf(ref)) {
            validateRef(input, "ctrl-input");
        }
        if (node->kind == GCNodeKind::Func) {
            // A graph names another graph only through its reference table (I12/I13).
            const auto *body = graph->nodeBodyAs<GCFuncRef>(ref);
            if (!body || body->ref >= graph->refs().size() || !isValid(graph->refs()[body->ref]) ||
                (graph->refRoles(body->ref) & kGraphRefCallee) == 0) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has FUNC node {} without callee graph.",
                        graph->name(),
                        ref));
            }
        }
        if (node->kind == GCNodeKind::Loop) {
            // A loop is its regions: the condition and the body are two control regions of this
            // graph (design principles 3.10), so the node names no graph and there is nothing to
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
            // **sync predecessor** (docs/design/effects/edges.cn.md 5.3 -- it has no control input
            // there at all: it is a pure value-forwarding node with one data port and one sync
            // predecessor). A path that has not moved onto the sync edge may still carry the wait
            // as a control input, and the ones that have carry the sync edge instead. The wait a
            // GATE carries is either a block's chain or an edge of its own, and this refuses a gate
            // with neither. It is a structural reading, and it is written where it is read:
            // `EffectLivenessFacts` does not carry it (camel/runtime/effect_liveness.h says why --
            // four call sites filled that field in three spellings, and none of them was the
            // liveness answer).
            const bool hasWaitEdge     = !graph->ctrlInputsOf(ref).empty();
            const bool isSyncStatement = !graph->syncPredsOf(ref).empty();
            // A gate may also wait through **what it reads**: the inputs after the value are nodes
            // whose running the gate's own value depends on, so it is an order of its own and not a
            // wait that went missing (design principles 3.1: the
            // region `GATE` is `[the value the region hands out, the region's writes...]`, one node
            // per region, and it waits on nothing else).
            const bool holdsReads = graph->normInputsOf(ref).size() > 1;
            // This is an assertion, not a rule programs reach. Measured: payload validation does
            // run on the execution path (three graphs validated for a small program, five with a
            // fault-injection pass in the pipeline), but a gate whose waits are all taken away
            // never gets here -- `dceDraft` removes it first
            // (src/stdlib/std/cxx/opt/generic/generic.cpp, the dead-gate branch: no reader, and it
            // waited on something). A fault-injection pass that stripped both the control input and
            // the sync predecessor of the first gate committed and ran with no error, and that gate
            // was gone afterwards (2 gates before it, 1 after). The other way a gate is left
            // without a wait is a pass that erases the writes a region's GATE read (design
            // principles 3.1: the region GATE is `[the value, the writes...]`, so erasing them all
            // can empty the gate); that one the commit's own dissolve takes before this check sees
            // it, gate with no wait and gate with no value input alike
            // (src/kernel/runtime/draft.cpp, `dissolveUnorderedGates`; the `drop` row of
            // test/plans/feat/opt/inline_use.plan.toml is the case that found it). If this ever
            // fires, one of those two removals stopped working or the builder started writing a
            // gate that nothing waits on.
            if (!hasWaitEdge && !isSyncStatement && !holdsReads) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has GATE node {} without a wait: no sync predecessor "
                        "and no control input.",
                        graph->name(),
                        ref));
            }
            if (graph->normInputsOf(ref).empty()) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has GATE node {} without value input.",
                        graph->name(),
                        ref));
            }
        }
        if (node->kind == GCNodeKind::Brch) {
            const auto *body = graph->nodeBodyAs<GCBrchBody>(ref);
            if (!body) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has BRCH node {} without branch payload.",
                        graph->name(),
                        ref));
            }
            const auto selectorInputs = graph->normInputsOf(ref);
            if (selectorInputs.size() != 1) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has BRCH node {} with {} selector inputs.",
                        graph->name(),
                        ref,
                        selectorInputs.size()));
            }
            validateRef(body->join, "branch-join");
        }
        if (node->kind == GCNodeKind::Join) {
            const auto *body = graph->nodeBodyAs<GCJoinBody>(ref);
            if (!body) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has JOIN node {} without join payload.",
                        graph->name(),
                        ref));
            }
            if (body->brch != kInvalidNodeRef) {
                validateRef(body->brch, "join-branch");
            }
            const auto armInputs = graph->withInputsOf(ref);
            if (armInputs.size() != body->armCount) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has JOIN node {} with mismatched arm count: body={}, "
                        "inputs={}.",
                        graph->name(),
                        ref,
                        body->armCount,
                        armInputs.size()));
            }
            const auto normInputs = graph->normInputsOf(ref);
            if (normInputs.empty()) {
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has JOIN node {} without branch-index input.",
                        graph->name(),
                        ref));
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

/// Words of the payload area a node of this kind takes: its body (for ACCS, OPER and FILL the
/// bytes the draft holds), rounded up to whole words; 0 for kinds without a payload.
size_t draftPayloadWords(const DraftNodeHeader &header) {
    size_t bodyBytes = 0;
    switch (header.kind) {
    case GCNodeKind::Func:
        bodyBytes = sizeof(GCFuncRef);
        break;
    case GCNodeKind::Call:
        bodyBytes = sizeof(GCCallBody);
        break;
    case GCNodeKind::Accs:
    case GCNodeKind::Oper:
    case GCNodeKind::Fill:
        bodyBytes = std::max<size_t>(header.payloadBytes, 1);
        break;
    case GCNodeKind::Brch:
        bodyBytes = sizeof(GCBrchBody);
        break;
    case GCNodeKind::Join:
        bodyBytes = sizeof(GCJoinBody);
        break;
    case GCNodeKind::Loop:
        bodyBytes = sizeof(GCLoopRef);
        break;
    case GCNodeKind::Each:
        bodyBytes = sizeof(GCEachRef);
        break;
    default:
        return 0;
    }
    return (bodyBytes + kPayloadWordBytes - 1) / kPayloadWordBytes;
}

/// Whether the finished node `id` carries no order edge: a node that arranges itself freely says
/// nothing with one, so the payload the graph holds does not keep them. Two readers ask this -- the
/// payload plan below, which decides the edge count and the edges emitted, and the delivery check
/// (`verifyDraftDelivery`), which would otherwise report every dropped order edge as lost -- and
/// they ask it here so that they cannot answer it two ways.
bool takesNoOrder(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind == GCNodeKind::Dead) {
        return false;
    }
    // A JOIN is the exit marker of a branch and not a node the view of a graph has
    // (`draft_view.cpp`, `viewHasNode`), so the fact cannot be asked about it and this plan answers
    // for it alone, as it always did: the place it marks is the brch's, and an order edge on the
    // marker orders nothing the brch's own edges do not already order.
    if (header->kind == GCNodeKind::Join) {
        return true;
    }
    // A conversion that was ordered when it could fail keeps its place: its record says it may
    // fault (`:op/cast` is declared `panic`), which is the answer the class question gives, and a
    // pass that refines the types can make it infallible -- dropping the order is then the pass's
    // choice, not this plan's.
    if (camel::ops::takesItsOperandAsItsType(draftOperationShape(draft, id))) {
        return false;
    }
    if (!camel::facts::nodeIsFreelyArrangeable(draft, id)) {
        return false;
    }
    if (header->kind == GCNodeKind::Brch || header->kind == GCNodeKind::Loop) {
        for (uint32_t region = 1; region < draft.regionCount(); ++region) {
            if (draft.region(region).owner == id) {
                return false; // it stands for its region and carries its order
            }
        }
    }
    return true;
}

/// Every sync edge the draft has is built into the payload, whatever it ends on: the edges stay,
/// and the check side changes. An edge is built even when its end is neither a statement, a `GATE`
/// nor a node in the tail's region -- leaving it out so as not to build "a wait the seal would
/// refuse" would lose the waits
/// whose end was a block's `Join` or `Func`: edges.cn.md 1 and 4.6 say the chain's tail reaches
/// the block's value, and the value may be one of those.
///
/// So the wait is not dropped, and what the seal makes of it stays the seal's business: the check
/// side judges the ends of an edge the graph has, which is the half that the code
/// below is about.

DraftPayloadPlan planDraftPayload(
    const GraphDraft &draft, std::optional<std::span<const gc_node_ref_t>> live = std::nullopt) {
    // A caller that builds a graph from a part of the draft's nodes names them in `live`, sorted
    // (collectLiveDraftNodes). Every other node the draft still holds is not in the graph, and an
    // order edge that names one of them is dropped with it: an order edge carries no liveness of
    // its own (docs/design/effects/edges.cn.md 1.5).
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
        for (gc_node_ref_t ref : draft.ctrlInputsOf(draftId)) {
            requireAlive(draftId, ref, "ctrl-input");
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
                     draft.ctrlInputsOf(draftId).size();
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
        .permissions      = std::any_of(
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
        const DraftNodeHeader *h  = value == kInvalidNodeRef ? nullptr : draft.header(value);
        return h ? h->dataIndex : static_cast<gc_slot_idx_t>(0);
    };

    for (const PlannedDraftNode &planned : plan.nodes) {
        if (planned.dead) {
            GCNode &record   = payload.nodes[planned.ref];
            record.kind      = GCNodeKind::Dead;
            record.inBegin   = static_cast<gc_off_t>(inputCursor);
            record.withBegin = record.inBegin;
            record.ctrlBegin = record.inBegin;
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
        record.tangentArgs = draftHeader->tangentArgs;
        record.dataIndex   = slotOf(planned.draftId);
        record.typeId      = typeIdOf(effectiveDraftNodeType(draft, *draftHeader));
        record.inBegin     = appendInputs(planned.ref, draft.normInputsOf(planned.draftId), "norm");
        record.withBegin   = appendInputs(planned.ref, draft.withInputsOf(planned.draftId), "with");
        record.ctrlBegin =
            appendInputs(planned.ref, draft.ctrlInputsOf(planned.draftId), "control");
        record.payload = planned.payload;
        // Origin ids index the origin table of the source manager, a vector of records: they
        // fit 32 bits long before memory runs out (design 3.8: a 32-bit OriginId per node).
        const uint64_t origin = draft.nodeOrigin(planned.draftId);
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
        switch (draftHeader->kind) {
        case GCNodeKind::Func:
            if (!payloadBytes.empty()) {
                const GraphId callee = draft.calleeIdOf(planned.draftId);
                // The frozen node names the callee by its index in the reference table; a
                // callee that is not in it is a graph the encoder was not told this one calls.
                const auto *refIndex = payload.refIndex;
                const auto found = refIndex
                                       ? refIndex->find(callee)
                                       : std::unordered_map<GraphId, uint32_t>::const_iterator{};
                if (refIndex == nullptr || found == refIndex->end()) {
                    throw std::runtime_error(
                        std::format(
                            "FUNC node {} calls a graph that is not among the graphs this graph "
                            "calls (its reference table).",
                            planned.ref));
                }
                // The frozen node names the callee by its index in the reference table, and keeps
                // the rest of the draft's payload: which captured variables the call writes, and
                // so what its value carries the new version of (GCFuncRef::reserved).
                GCFuncRef body{.ref = found->second};
                if (payloadBytes.size_bytes() >= sizeof(body)) {
                    std::memcpy(&body, payloadBytes.data(), sizeof(body));
                    body.ref = found->second;
                }
                writeBody(payload.payload, header, body);
            }
            break;
        case GCNodeKind::Loop: {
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
        case GCNodeKind::Each: {
            // An EACH is its body region and its iteration space (its normal inputs): the payload
            // is how the rounds join, and nothing else.
            ASSERT(
                payloadBytes.size_bytes() >= sizeof(GCEachRef),
                "Draft EACH payload is missing.");
            GCEachRef body{};
            std::memcpy(&body, payloadBytes.data(), sizeof(body));
            writeBody(payload.payload, header, body);
        } break;
        case GCNodeKind::Call:
            writeBody(
                payload.payload,
                header,
                payloadBytes.empty() ? GCCallBody{}
                                     : *reinterpret_cast<const GCCallBody *>(payloadBytes.data()));
            break;
        case GCNodeKind::Accs:
        case GCNodeKind::Oper:
        case GCNodeKind::Fill:
            if (!payloadBytes.empty()) {
                std::memcpy(
                    payload.payload + header.payload,
                    payloadBytes.data(),
                    payloadBytes.size_bytes());
            }
            break;
        case GCNodeKind::Brch: {
            const auto *draftBody = reinterpret_cast<const DraftBrchPayload *>(payloadBytes.data());
            GUARD(
                draftBody != nullptr,
                std::format(
                    "emitting a BRCH node: its payload table holds no DraftBrchPayload, so the "
                    "join "
                    "and the arms it names cannot be read (it needs {} bytes of it)",
                    sizeof(DraftBrchPayload)));
            writeBody(
                payload.payload,
                header,
                GCBrchBody{
                    .join     = plan.runtimeRefsByDraftId[draftBody->join],
                    .armCount = draftBody->armCount,
                });
        } break;
        case GCNodeKind::Join: {
            GCJoinBody body = payloadBytes.empty()
                                  ? GCJoinBody{}
                                  : *reinterpret_cast<const GCJoinBody *>(payloadBytes.data());
            body.brch       = body.brch == kInvalidNodeRef ? kInvalidNodeRef
                                                           : plan.runtimeRefsByDraftId[body.brch];
            writeBody(payload.payload, header, body);
        } break;
        default:
            break;
        }
    }

    // The sentinel record: its first input ends the last node's input run.
    payload.nodes[plan.nodes.size()] = GCNode{
        .inBegin   = static_cast<gc_off_t>(inputCursor),
        .withBegin = static_cast<gc_off_t>(inputCursor),
        .ctrlBegin = static_cast<gc_off_t>(inputCursor),
    };

    // The order edges and the sync edges (docs/design/effects/edges.cn.md 1.5): neither is a port,
    // so each is written to the graph's own array, in the node order the records have, and within
    // one node by the predecessor's number (which is what makes the arrays sorted by (user, pred),
    // the order every reader and every dump of them relies on).
    const auto emitSideEdges = [&](auto *edges,
                                   gc_cnt_t count,
                                   const auto &inputsOf,
                                   bool dropUnmapped,
                                   bool dropOnFreeUser) {
        if (count == 0) {
            return;
        }
        size_t at = 0;
        std::vector<gc_node_ref_t> preds;
        for (const PlannedDraftNode &planned : plan.nodes) {
            if (planned.dead) {
                continue;
            }
            if (dropOnFreeUser && planned.dropsOrder) {
                continue; // the plan counted none of its order inputs (nodeTakesNoOrder)
            }
            // The draft appends a side edge where the rewrite that wrote it happened to stand: a
            // pass that collects what orders a node from a container of its own appends them in
            // whatever order that container gives. The graph writes them by number instead, so
            // that one graph has one array -- what a dump prints, and what a hash of it mixes, is
            // then the same on every build (`std::gir` printed two orders of the same five order
            // edges of one node, and the bytes differed).
            preds.assign(inputsOf(planned.draftId).begin(), inputsOf(planned.draftId).end());
            std::sort(preds.begin(), preds.end());
            for (gc_node_ref_t pred : preds) {
                ASSERT(
                    pred < plan.runtimeRefsByDraftId.size(),
                    "Draft side-edge emission encountered a node outside the payload plan.");
                const gc_node_ref_t runtimePred = plan.runtimeRefsByDraftId[pred];
                if (runtimePred == kInvalidNodeRef && dropUnmapped) {
                    continue;
                }
                GUARD(
                    at < count,
                    std::format(
                        "the side-edge counter says {} edges were planned, but the writer is "
                        "already at "
                        "edge {}: the graph about to be sealed does not hold what the plan emits",
                        count,
                        at));
                ASSERT(
                    runtimePred != kInvalidNodeRef,
                    "Draft side-edge emission encountered a dead node.");
                edges[at] = {planned.ref, runtimePred};
                ++at;
            }
        }
        GUARD(
            at == count,
            std::format(
                "the side-edge counter says {} edges were emitted, but the target port list "
                "planned "
                "{}: the graph about to be sealed does not describe what its builder wrote",
                at,
                count));
    };
    emitSideEdges(
        payload.orderEdges,
        payload.orderEdgeCount,
        [&](gc_node_ref_t id) { return draft.orderInputsOf(id); },
        true,
        true);
    emitSideEdges(
        payload.syncEdges,
        payload.syncEdgeCount,
        [&](gc_node_ref_t id) { return draft.syncInputsOf(id); },
        false,
        false);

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
        if (draftHeader == nullptr || draftHeader->kind != GCNodeKind::Join) {
            continue;
        }
        const auto payloadBytes = draft.payloadOf(planned.draftId);
        if (payloadBytes.size_bytes() < sizeof(GCJoinBody)) {
            throw std::runtime_error(
                "Draft JOIN payload became truncated during runtime payload verification.");
        }
        const auto *expected = reinterpret_cast<const GCJoinBody *>(payloadBytes.data());
        const auto *written  = reinterpret_cast<const GCJoinBody *>(
            payload.payload + payload.nodes[planned.ref].payload);
        if (expected->armCount != written->armCount) {
            throw std::runtime_error(
                std::format(
                    "JOIN payload corruption after emit: draftId={} runtimeRef={} "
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
    // A run of inputs the graph must hold exactly as the draft does, in the same order (the ports
    // and the control inputs are runs of one list and their order is the port order).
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
            for (const GCGraphOrderEdge &edge : graph.orderPredsOf(ref)) {
                preds.push_back(edge.pred);
            }
        } else {
            for (const GCGraphSyncEdge &edge : graph.syncPredsOf(ref)) {
                preds.push_back(edge.pred);
            }
        }
        std::sort(preds.begin(), preds.end());
        return preds;
    };

    // Every edge the draft holds, in the numbering the graph gives its nodes: the four kinds of
    // the design (a data port -- the normal run and the context one -- a control input, an order
    // edge and a sync edge), so a graph that lost or gained one anywhere is caught.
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
        sameRun(
            id,
            ref,
            "control",
            mappedInputs(id, draft.ctrlInputsOf(id), "control"),
            graph.ctrlInputsOf(ref));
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
    // runs and the side arrays were compared as sets above, so what is left is a node the draft has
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

bool isChainStatement(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || !draft.alive(id)) {
        return false;
    }
    // Region 0 is the body itself, so an owner is looked for above it -- the same reading
    // `nodeStandsForItsRegion` takes of a graph.
    bool standsForRegion = false;
    for (uint32_t region = 1; region < draft.regionCount(); ++region) {
        if (draft.region(region).owner == id) {
            standsForRegion = true;
            break;
        }
    }
    if (header->kind == GCNodeKind::Oper) {
        const std::span<const std::byte> payload = draft.payloadOf(id);
        const camel::core::OperId oper =
            payload.size() >= sizeof(GCOperBody)
                ? reinterpret_cast<const GCOperBody *>(payload.data())->oper
                : camel::core::kNoOper;
        if (camel::ops::takesItsOperandAsItsType(shapeOfOperator(oper))) {
            const auto inputs             = draft.normInputsOf(id);
            const DraftNodeHeader *source = inputs.size() == 1 ? draft.header(inputs[0]) : nullptr;
            return isChainStatement(
                header->kind,
                oper,
                header->dataType,
                source != nullptr ? source->dataType : nullptr,
                standsForRegion);
        }
        return isChainStatement(header->kind, oper, nullptr, nullptr, standsForRegion);
    }
    switch (header->kind) {
    case GCNodeKind::Oper: {
        const std::span<const std::byte> payload = draft.payloadOf(id);
        return isChainStatement(
            header->kind,
            payload.size() >= sizeof(GCOperBody)
                ? reinterpret_cast<const GCOperBody *>(payload.data())->oper
                : camel::core::kNoOper,
            nullptr,
            nullptr,
            standsForRegion);
    }
    default:
        return isChainStatement(
            header->kind,
            camel::core::kNoOper,
            nullptr,
            nullptr,
            standsForRegion);
    }
}

gc_node_ref_t chainEntryOf(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind != GCNodeKind::Join) {
        return id;
    }
    const std::span<const std::byte> payload = draft.payloadOf(id);
    if (payload.size() < sizeof(GCJoinBody)) {
        return id;
    }
    const auto *body = reinterpret_cast<const GCJoinBody *>(payload.data());
    return body->brch != kInvalidNodeRef && draft.alive(body->brch) ? body->brch : id;
}

gc_node_ref_t chainExitOf(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind != GCNodeKind::Brch) {
        return id;
    }
    const std::span<const std::byte> payload = draft.payloadOf(id);
    if (payload.size() < sizeof(DraftBrchPayload)) {
        return id;
    }
    const auto *body = reinterpret_cast<const DraftBrchPayload *>(payload.data());
    return body->join != kInvalidNodeRef && draft.alive(body->join) ? body->join : id;
}

bool isChainExit(const GraphDraft &draft, gc_node_ref_t id) {
    if (isChainStatement(draft, id)) {
        return true;
    }
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind != GCNodeKind::Join) {
        return false;
    }
    const gc_node_ref_t owner = chainEntryOf(draft, id);
    return owner != id && isChainStatement(draft, owner) && chainExitOf(draft, owner) == id;
}

bool occupiesChainPlace(const GraphDraft &draft, gc_node_ref_t id) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || !draft.alive(id)) {
        return false;
    }
    if (!draft.syncUsersOf(id).empty()) {
        return true;
    }
    return header->kind != GCNodeKind::Gate && isChainExit(draft, id) &&
           !draft.syncInputsOf(id).empty();
}

bool isBlockValue(const GraphDraft &draft, gc_node_ref_t id) {
    if (draft.exitNode() == id || draft.outputNode() == id || draft.returnNode() == id) {
        return true;
    }
    for (uint32_t region = 1; region < draft.regionCount(); ++region) {
        const GCRegion &record = draft.region(region);
        if (record.kind != GCRegionKind::Dead && record.result == id) {
            return true;
        }
    }
    return false;
}

bool nodeMayFault(const GraphDraft &draft, gc_node_ref_t id, bool byShape) {
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || !draft.alive(id)) {
        return true;
    }
    if (header->kind == GCNodeKind::Oper) {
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
    if (header->kind == GCNodeKind::Oper) {
        const std::span<const std::byte> payload = draft.payloadOf(node);
        if (payload.size() < sizeof(GCOperBody) ||
            !camel::core::OperatorTable::instance().mayBeRecomputed(
                reinterpret_cast<const GCOperBody *>(payload.data())->oper)) {
            return false;
        }
    } else if (camel::runtime::shapeOfKind(header->kind) != camel::ops::OperShape::Conversion) {
        return false;
    }
    const auto anyOf = [&](auto... groups) { return (!groups.empty() || ...); };
    return !anyOf(
        draft.ctrlInputsOf(node),
        draft.orderInputsOf(node),
        draft.syncInputsOf(node),
        draft.ctrlUsersOf(node),
        draft.orderUsersOf(node),
        draft.syncUsersOf(node));
}

namespace {

/// The one walk behind both faces of a graph, with the smallest shim each side needs: a draft
/// spells its edges with `syncInputsOf` and its region ports `regionPortsOf`, a frozen graph spells
/// them `syncPredsOf` (edges, each naming its node) and `regionPorts`, and a branch's join lives in
/// `DraftBrchPayload` on one side and in `GCBrchBody` on the other. Everything else -- what makes a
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
    std::span<const gc_node_ref_t> normInputsOf(gc_node_ref_t ref) const {
        return draft.normInputsOf(ref);
    }
    gc_node_ref_t decidingOwnerOf(uint32_t region) const {
        return camel::runtime::decidingOwnerOf(camel::graph::DraftGraphAdapter(draft), region);
    }

    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t ref) const {
        return draft.withInputsOf(ref);
    }
    std::span<const gc_node_ref_t> ctrlInputsOf(gc_node_ref_t ref) const {
        return draft.ctrlInputsOf(ref);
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
    gc_node_ref_t joinOf(gc_node_ref_t ref) const {
        const auto *payload =
            reinterpret_cast<const DraftBrchPayload *>(draft.payloadOf(ref).data());
        return payload != nullptr ? payload->join : kInvalidNodeRef;
    }
    gc_node_ref_t brchOf(gc_node_ref_t ref) const {
        const auto *payload = reinterpret_cast<const GCJoinBody *>(draft.payloadOf(ref).data());
        return payload != nullptr ? payload->brch : kInvalidNodeRef;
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
    std::span<const gc_node_ref_t> normInputsOf(gc_node_ref_t ref) const {
        return graph.normInputsOf(ref);
    }
    gc_node_ref_t decidingOwnerOf(uint32_t region) const {
        return camel::runtime::decidingOwnerOf(camel::graph::FrozenGraphAdapter(graph), region);
    }

    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t ref) const {
        return graph.withInputsOf(ref);
    }
    std::span<const gc_node_ref_t> ctrlInputsOf(gc_node_ref_t ref) const {
        return graph.ctrlInputsOf(ref);
    }
    /// The frozen graph carries a sync edge as an edge record that names its node; the walk wants
    /// the node, so the shim unwraps it here rather than making the walk know two spellings.
    std::vector<gc_node_ref_t> syncInputsOf(gc_node_ref_t ref) const {
        std::vector<gc_node_ref_t> inputs;
        for (const GCGraphSyncEdge &edge : graph.syncPredsOf(ref)) {
            inputs.push_back(edge.pred);
        }
        return inputs;
    }
    uint32_t loopRegionOf(gc_node_ref_t ref, GCRegionKind part) const {
        return graph.loopRegionOf(ref, part);
    }
    std::span<const gc_node_ref_t> regionPortsOf(uint32_t region) const {
        return graph.regionPorts(region);
    }
    gc_node_ref_t joinOf(gc_node_ref_t ref) const {
        const auto *body = graph.nodeBodyAs<GCBrchBody>(ref);
        return body != nullptr ? body->join : kInvalidNodeRef;
    }
    gc_node_ref_t brchOf(gc_node_ref_t ref) const {
        const auto *body = graph.nodeBodyAs<GCJoinBody>(ref);
        return body != nullptr ? body->brch : kInvalidNodeRef;
    }
};

template <typename Face> std::vector<gc_node_ref_t> liveNodesWith(const Face &face) {
    std::unordered_set<gc_node_ref_t> visited;
    std::vector<gc_node_ref_t> worklist;
    auto pushRoot = [&](gc_node_ref_t ref) {
        if (ref != kInvalidNodeRef && face.alive(ref) && visited.insert(ref).second) {
            worklist.push_back(ref);
        }
    };

    std::vector<gc_node_ref_t> roots;
    face.roots(roots);
    for (gc_node_ref_t root : roots) {
        pushRoot(root);
    }

    const auto reach = [&] {
        while (!worklist.empty()) {
            const gc_node_ref_t current = worklist.back();
            worklist.pop_back();
            for (gc_node_ref_t input : face.normInputsOf(current)) {
                pushRoot(input);
            }
            for (gc_node_ref_t input : face.withInputsOf(current)) {
                pushRoot(input);
            }
            for (gc_node_ref_t input : face.ctrlInputsOf(current)) {
                pushRoot(input);
            }
            // A sync edge carries "used" (docs/design/effects/edges.cn.md 1.5): the statement
            // written before this one in the same `sync` block is live exactly as a data input is.
            for (gc_node_ref_t input : face.syncInputsOf(current)) {
                pushRoot(input);
            }
            const GCNodeKind kind = face.kindOf(current);
            if (kind == GCNodeKind::Loop) {
                // The ports of its regions are part of it, whether the code reads them or not.
                for (auto part : {GCRegionKind::LoopCond, GCRegionKind::LoopBody}) {
                    if (const uint32_t region = face.loopRegionOf(current, part); region != 0) {
                        for (gc_node_ref_t port : face.regionPortsOf(region)) {
                            pushRoot(port);
                        }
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
                for (auto part : {GCRegionKind::EachCond, GCRegionKind::EachBody}) {
                    if (const uint32_t region = face.loopRegionOf(current, part); region != 0) {
                        for (gc_node_ref_t port : face.regionPortsOf(region)) {
                            pushRoot(port);
                        }
                    }
                }
            }
            if (kind == GCNodeKind::Brch) {
                pushRoot(face.joinOf(current));
            } else if (kind == GCNodeKind::Join) {
                pushRoot(face.brchOf(current));
            }
        }
    };
    reach();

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
    if (header == nullptr || !draft.alive(node) || header->kind != GCNodeKind::Func) {
        return false;
    }
    const std::span<const gc_node_ref_t> exported = draft.closureNodes();
    if (std::find(exported.begin(), exported.end(), node) != exported.end()) {
        return false;
    }
    const auto anyOf = [&](auto... groups) { return (!groups.empty() || ...); };
    return !anyOf(
        draft.ctrlInputsOf(node),
        draft.orderInputsOf(node),
        draft.syncInputsOf(node),
        draft.ctrlUsersOf(node),
        draft.orderUsersOf(node),
        draft.syncUsersOf(node));
}

uint32_t aggregateArity(const GraphDraft &draft, gc_node_ref_t ref) {
    const DraftNodeHeader *header = draft.header(ref);
    if (header == nullptr || !draft.alive(ref) || header->kind != GCNodeKind::Fill) {
        return 0;
    }
    const auto payload = draft.payloadOf(ref);
    if (payload.size() < sizeof(GCFillBody)) {
        return 0;
    }
    const auto *body = reinterpret_cast<const GCFillBody *>(payload.data());
    if (body->fillKind != GCFillKind::Tuple) {
        return 0;
    }
    return body->slotCount;
}

uint32_t aggregateArity(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Fill) {
        return 0;
    }
    const auto *body = graph.nodeBodyAs<GCFillBody>(ref);
    if (body == nullptr || body->fillKind != GCFillKind::Tuple) {
        return 0;
    }
    return body->slotCount;
}

AggregateTailVerdict aggregateTailVerdict(const GraphDraft &draft, gc_node_ref_t ref) {
    const uint32_t arity = aggregateArity(draft, ref);
    if (arity < 2) {
        return AggregateTailVerdict::NotAnAggregate;
    }
    // The members of an aggregate are the frame slots its payload names (`GCFillBody::slots` is a
    // span of `gc_slot_idx_t`), not its ordinary inputs: an aggregate with two members has one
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
    switch (header->kind) {
    case GCNodeKind::Func:
    case GCNodeKind::Call:
    case GCNodeKind::Join:
    case GCNodeKind::Brch:
    case GCNodeKind::Loop:
        return true;
    case GCNodeKind::Gate:
        // Either kind of wait is what makes a gate more than plain forwarding: the sync edge is
        // what the chain of a `sync` block writes, and the control input is the other kind of wait
        // such a gate was written with.
        return !draft.ctrlInputsOf(node).empty() || !draft.syncInputsOf(node).empty();
    case GCNodeKind::Dead:
    case GCNodeKind::Bind:
        return false; // not nodes of a graph a pass works on
    default: {
        // Every other node carries the order when either of two questions is answered yes: whether
        // a pass may move it (`core.arrangeable`, design principles 3.4), which is the fact's
        // answer and not a second reading of the node's kind; and whether it may be recomputed
        // ahead of time (`OperatorTable::mayBeRecomputed`), which the fact layer has no term for.
        // An operator whose result may not be recomputed has to stay where the program wrote it
        // even when it is pure and infallible, and this is the only place a node's own operator is
        // asked that question. A caller that used to ask with the shapes of the types (`byShape`)
        // cannot any more: what a pair of types decides is a conversion's fault term, which the
        // fact reads at the node (`termsOfOperNode`), so a caller holding a pair asks the fact.
        const camel::core::OperId oper = draftOperatorOf(draft, node);
        if (oper != camel::core::kNoOper &&
            !camel::core::OperatorTable::instance().mayBeRecomputed(oper)) {
            return true;
        }
        return !camel::facts::nodeIsFreelyArrangeable(draft, node);
    }
    }
}

void collectStaticGraphRefsRecursive(
    const Program &program, std::vector<GraphId> &refs, slot_t slot, Type *type,
    std::unordered_set<const Object *> &visited);

GCGraphDebugRecord *createGraphDebugRecord(std::string mangledName, std::string name) {
    auto *record        = new GCGraphDebugRecord();
    record->mangledName = std::move(mangledName);
    record->name        = std::move(name);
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
    record->nodeNames.clear();
    bool named = false;
    for (gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
        if (draft.alive(ref) && inGraph(ref) && draft.nodeName(ref) != camel::core::kEmptySym) {
            named = true;
        }
    }

    if (named) {
        // The names are indexed by runtime node id, not by draft place: the commit drops dead
        // places and may number the rest differently, and a graph built from a part of the
        // draft's nodes has only that part.
        const DraftPayloadPlan plan = planDraftPayload(draft, live);
        record->nodeNames.assign(plan.nodes.size(), camel::core::kEmptySym);

        for (gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
            if (!draft.alive(ref) || !inGraph(ref) ||
                draft.nodeName(ref) == camel::core::kEmptySym) {
                continue;
            }
            const gc_node_ref_t runtime = ref < plan.runtimeRefsByDraftId.size()
                                              ? plan.runtimeRefsByDraftId[ref]
                                              : kInvalidNodeRef;

            if (runtime != kInvalidNodeRef && runtime < record->nodeNames.size()) {
                record->nodeNames[runtime] = draft.nodeName(ref);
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
    payload.orderEdges       = arenaAllocArray<GCGraphOrderEdge>(arena, shape.orderEdgeCount);
    payload.orderEdgeCount   = shape.orderEdgeCount;
    payload.syncEdges        = arenaAllocArray<GCGraphSyncEdge>(arena, shape.syncEdgeCount);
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
        .orderEdges       = payload.orderEdges,
        .orderEdgeCount   = payload.orderEdgeCount,
        .syncEdges        = payload.syncEdges,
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
        chunk->~GCNodeChunk();
        mm::graphSpace().free(chunk);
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
        record.withBegin -= edgeBegin;
        record.ctrlBegin -= edgeBegin;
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
                record.withBegin -= edgeBegin;
                record.ctrlBegin -= edgeBegin;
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
    camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
    GraphId outerGraph, std::span<const GraphId> dependencies, std::span<const GraphId> subGraphs,
    std::span<const GraphId> staticGraphRefs, std::span<const GraphId> ruleGraphs,
    std::span<const GraphId> liftedFromRefs, const GCGraphPayloadShape &payloadShape,
    const std::function<void(GCGraphPayloadArena &)> &emitPayload,
    std::span<const slot_t> staticSlots) {
    const size_t bytes = requiredBytes(
        dependencies,
        subGraphs,
        staticGraphRefs,
        ruleGraphs,
        liftedFromRefs,
        payloadShape,
        staticSlots,
        frameSlots);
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
        staticDataType,
        closureType,
        outerGraph,
        dependencies,
        subGraphs,
        staticGraphRefs,
        ruleGraphs,
        liftedFromRefs,
        payloadShape,
        emitPayload,
        staticSlots);
}

size_t GCGraphBuildAccess::requiredBytes(
    std::span<const GraphId> dependencies, std::span<const GraphId> subGraphs,
    std::span<const GraphId> staticGraphRefs, std::span<const GraphId> ruleGraphs,
    std::span<const GraphId> liftedFromRefs, const GCGraphPayloadShape &payload,
    std::span<const slot_t> staticSlots, const FrameSlotTypes &frameSlots) {
    return planGraphArenaLayout(
               dependencies,
               subGraphs,
               staticGraphRefs,
               ruleGraphs,
               liftedFromRefs,
               payload,
               staticSlots,
               frameSlots)
        .totalBytes;
}

GCGraph *GCGraphBuildAccess::constructInPlace(
    void *memory, size_t bytes, GraphId id, const GCGraphDerivation &derivation,
    GCGraphDebugRecord *debugRecord, camel::core::type::FunctionType *funcType,
    const FrameSlotTypes &frameSlots, camel::core::type::TupleType *staticDataType,
    camel::core::type::TupleType *closureType, GraphId outerGraph,
    std::span<const GraphId> dependencies, std::span<const GraphId> subGraphs,
    std::span<const GraphId> staticGraphRefs, std::span<const GraphId> ruleGraphs,
    std::span<const GraphId> liftedFromRefs, const GCGraphPayloadShape &payloadShape,
    const std::function<void(GCGraphPayloadArena &)> &emitPayload,
    std::span<const slot_t> staticSlots) {
    EXEC_WHEN_DEBUG(
        mm::graphSpace().validateFreeList(
            std::format(
                "before constructing graph '{}'",
                debugRecord ? debugRecord->name : "<null>")));
    ASSERT(memory != nullptr, "GCGraph in-place construction requires valid memory.");
    CAMEL_LOG_INFO_S(
        "GCGraphBuild",
        "constructInPlace begin: name='{}' bytes={} deps={} subs={} staticRefs={} ruleRefs={} "
        "liftedFromRefs={} staticSlots={} nodes={} payloadWords={} edges={}.",
        debugRecord ? debugRecord->name : std::string{"<null>"},
        bytes,
        dependencies.size(),
        subGraphs.size(),
        staticGraphRefs.size(),
        ruleGraphs.size(),
        liftedFromRefs.size(),
        staticSlots.size(),
        payloadShape.nodeCount,
        payloadShape.payloadWordCount,
        payloadShape.edgeCount);
    FixedBufferAllocator arena(memory, bytes);
    void *graphMem = arena.alloc(sizeof(GCGraph), alignof(GCGraph));
    ASSERT(graphMem == memory, "Graph arena must place GCGraph at the start of its owned block.");

    // The reference table: the five lists merged, each graph once, with the roles it has in
    // them (callees first, in their order, then nested graphs, then constants' graphs, then the
    // graphs a declaration tag names, then the graph a lift took its body from).
    const size_t refCapacity = dependencies.size() + subGraphs.size() + staticGraphRefs.size() +
                               ruleGraphs.size() + liftedFromRefs.size();
    auto *refStorage         = static_cast<GraphId *>(arena.alloc(
        camel::core::mm::alignUp(bytesForArray<GraphId>(refCapacity), alignof(GCGraph *)),
        alignof(GCGraph *)));
    auto *refRoleStorage     = static_cast<uint8_t *>(
        arena.alloc(camel::core::mm::alignUp(refCapacity, alignof(GCGraph *)), alignof(GCGraph *)));
    std::unordered_map<GraphId, uint32_t> refIndex;
    size_t refCount    = 0;
    const auto addRefs = [&](std::span<const GraphId> graphs, uint8_t role) {
        for (GraphId ref : graphs) {
            if (!isValid(ref)) {
                continue;
            }
            const auto [it, added] = refIndex.emplace(ref, static_cast<uint32_t>(refCount));
            if (added) {
                refStorage[refCount]     = ref;
                refRoleStorage[refCount] = 0;
                ++refCount;
            }
            refRoleStorage[it->second] |= role;
        }
    };
    // A graph made from another keeps the order of that graph's table for the graphs it still
    // refers to, so that payloads which index the table (FUNC, LOOP) stay the same and the
    // node chunks that hold them can be shared.
    if (payloadShape.base) {
        std::unordered_set<GraphId> named;
        for (const auto list :
             {dependencies, subGraphs, staticGraphRefs, ruleGraphs, liftedFromRefs}) {
            named.insert(list.begin(), list.end());
        }
        for (GraphId ref : payloadShape.base->refs()) {
            if (isValid(ref) && named.contains(ref)) {
                const auto [it, added] = refIndex.emplace(ref, static_cast<uint32_t>(refCount));
                if (added) {
                    refStorage[refCount]     = ref;
                    refRoleStorage[refCount] = 0;
                    ++refCount;
                }
            }
        }
    }
    addRefs(dependencies, kGraphRefCallee);
    addRefs(subGraphs, kGraphRefNested);
    addRefs(staticGraphRefs, kGraphRefStatic);
    addRefs(ruleGraphs, kGraphRefRule);
    addRefs(liftedFromRefs, kGraphRefLiftedFrom);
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
    payloadArena.refs                = std::span<const GraphId>(refStorage, refCount);
    payloadArena.refIndex            = &refIndex;
    // The frame layout is part of the graph (see TupleType::constructFrameLayout); the padding
    // planned for it lets it start aligned wherever the arrays before it ended.
    TupleType *runtimeDataType = nullptr;
    if (frameSlots) {
        const size_t layoutBytes = TupleType::frameLayoutBytes(*frameSlots);
        void *layoutMem          = arena.alloc(layoutBytes, alignof(TupleType));
        runtimeDataType          = TupleType::constructFrameLayout(layoutMem, *frameSlots);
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
        static_cast<gc_cnt_t>(refCount),
        ownedPayload,
        staticArea);

    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        const GCNode *node = graph->node(ref);
        if (node->kind == GCNodeKind::Join) {
            const auto *body     = graph->nodeBodyAs<GCJoinBody>(ref);
            const auto armInputs = graph->withInputsOf(ref);
            if (body->armCount != armInputs.size()) {
                throw std::runtime_error(
                    std::format(
                        "Constructed graph '{}' has corrupted JOIN node {} immediately after "
                        "construction: armCount={} inputs={}.",
                        graph->name(),
                        ref,
                        body->armCount,
                        armInputs.size()));
            }
        }
    }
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

GCGraph::GCGraph(
    GraphId id, const GCGraphDerivation &derivation, GCGraphDebugRecord *debugRecord,
    camel::core::type::FunctionType *funcType, camel::core::type::TupleType *runtimeDataType,
    camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
    GraphId outerGraph, GraphId *refs, uint8_t *refRoles, gc_cnt_t refCount,
    const GCGraphNativePayload &payload, ::Tuple *staticArea)
    : id_(id), typeSpecializationRoot_(derivation.typeSpecializationRoot),
      flags_(
          static_cast<uint8_t>(
              (derivation.flags & ~kGraphFlagHasWritings) |
              (payload.writingCount != 0 ? kGraphFlagHasWritings : 0))),
      debug_(debugRecord), funcType_(funcType), runtimeDataType_(runtimeDataType),
      staticDataType_(staticDataType), closureType_(closureType), outerGraphId_(outerGraph),
      refs_(refs), refRoles_(refRoles), refCount_(refCount), nativePayload_(payload),
      staticArea_(staticArea) {
    // A new graph: a revision of its own (graph facts, facts.h). A commit that encoded it as
    // the copy of an unchanged graph replaces it (GCGraphBuildAccess::inheritRevision).
    static std::atomic<uint64_t> revisions{0};
    revision_ = revisions.fetch_add(1, std::memory_order_relaxed) + 1;

    // The frame's view of this graph (camel/runtime/frame_layout.h): a plain heap object and not a
    // value of the graph, so it stays where it is made when a collection moves the graph and a
    // frame can hold a pointer to it for a whole call. `onMoved` is what keeps its `graph` field
    // current; every other field is final as of here.
    frameLayout_                  = new FrameLayout{};
    nativeBytesLedger().fetch_add(sizeof(FrameLayout), std::memory_order_relaxed);
    frameLayout_->graph           = this;
    frameLayout_->runtimeDataType = runtimeDataType;
    frameLayout_->staticDataType  = staticDataType;
    frameLayout_->staticArea      = staticArea;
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
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const GCNode *node = *it;
        if (node && node->kind == GCNodeKind::Loop) {
            // I13, I19 (docs/design/op-semantics 11.2): the node's inputs and the two graphs'
            // ports agree; the types are checked with the graph's types (I18).
            validateRuntimeLoopInterface(program, graph, it.ref());
            continue;
        }
        if (!node || node->kind != GCNodeKind::Func) {
            continue;
        }
        const auto *callee = program.calleeOf(*graph, it.ref());
        if (!callee || !callee->hasNodePayload()) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has FUNC node {} whose callee graph is not encoded.",
                    graph->name(),
                    it.ref()));
        }
        // The two `with`-segment layouts, stated once so the next reader does not take the
        // difference for a defect. A FUNC node names its callee statically, so its `with` segment
        // holds exactly the callee's closure arguments and its size is `withPorts()`; a CALL node
        // carries the callee *value* itself at slot 0, so its `with` segment is `1 + withPorts()`
        // -- which is the one FastVM subtracts (`populateIndirectCallFrame`:
        // `wargs.size() - 1 == withPorts().size()`, and `fillFrameForIndirectCall` reads the
        // explicit arguments from `withInputs[i + 1]`). The check below is about FUNC only: a CALL
        // is another node kind, and payload validation asks of it that it has a callee input, not
        // that its arity matches (`validateRuntimeGraphPayloadImpl`).
        const size_t normArgs = graph->normInputsOf(it.ref()).size();
        const size_t withArgs = graph->withInputsOf(it.ref()).size();
        if (normArgs != callee->normPorts().size() || withArgs != callee->withPorts().size()) {
            throw std::runtime_error(
                std::format(
                    "Runtime graph '{}' has FUNC node {} passing {} arguments and {} 'with' "
                    "arguments to '{}', which takes {} and {}.",
                    graph->name(),
                    it.ref(),
                    normArgs,
                    withArgs,
                    callee->name(),
                    callee->normPorts().size(),
                    callee->withPorts().size()));
        }
    }
    // A graph refers to other graphs only through its reference table (design 3.7, I12): the
    // graphs the function constants of its static area point to are entries of it too.
    if (const TupleType *types = graph->staticDataType()) {
        const auto slots = graph->staticSlots();
        std::vector<GraphId> referenced;
        std::unordered_set<const Object *> visited;
        for (size_t i = 1; i < slots.size() && i < types->size(); ++i) {
            collectStaticGraphRefsRecursive(
                program,
                referenced,
                slots[i],
                types->typeAt(i),
                visited);
        }
        const auto refs = graph->refs();
        for (GraphId ref : referenced) {
            if (std::find(refs.begin(), refs.end(), ref) == refs.end()) {
                const auto *named = program.graph(ref);
                throw std::runtime_error(
                    std::format(
                        "Runtime graph '{}' has a function constant of graph '{}', which is not in "
                        "its reference table.",
                        graph->name(),
                        named ? named->name() : std::format("#{}", toValue(ref))));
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
            if (const auto id = camel::core::tag::find(std::string(key))) {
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

uint32_t funcWriteMaskOf(const GCGraph &graph, gc_node_ref_t ref) {
    if (!graph.hasNodePayload() || !graph.containsNodeRef(ref)) {
        return 0;
    }
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Func || !node->hasPayload()) {
        return 0;
    }
    return graph.nodeBodyAs<GCFuncRef>(ref)->reserved;
}

camel::core::type::Type *callValueTypeOf(const GCGraph &callee, uint32_t writtenCaptures) {
    camel::core::type::FunctionType *calleeType = callee.funcType();
    camel::core::type::Type *exit = calleeType != nullptr ? calleeType->exitType() : nullptr;
    if (writtenCaptures == 0) {
        return exit;
    }
    const bool hasExit = exit != nullptr && exit->code() != camel::core::type::TypeCode::Void;
    // The capture ports are the with-ports after the declared ones, in the order the captures
    // were made: bit k of the mask is the k-th of them.
    const size_t declaredWith = calleeType != nullptr ? calleeType->withTypesCount() : size_t{0};
    const std::span<const gc_node_ref_t> withPorts = callee.withPorts();
    std::vector<camel::core::type::Type *> parts;
    if (hasExit) {
        parts.push_back(exit);
    }
    for (size_t k = 0; k < 32; ++k) {
        if ((writtenCaptures & (uint32_t{1} << k)) == 0) {
            continue;
        }
        const size_t port     = declaredWith + k;
        const GCNode *capture = port < withPorts.size() ? callee.node(withPorts[port]) : nullptr;
        if (capture != nullptr && capture->dataType() != nullptr) {
            parts.push_back(capture->dataType());
        }
    }
    if (parts.size() == 1) {
        return parts.front();
    }
    if (parts.empty()) {
        return exit;
    }
    return camel::core::type::TupleType::create(parts);
}

const TupleType *GCGraph::runtimeDataType() const { return runtimeDataType_; }

const TupleType *GCGraph::staticDataType() const { return staticDataType_; }

const TupleType *GCGraph::closureType() const { return closureType_; }

// A graph without constants has no static area; its frame layout is the runtime data type.
bool GCGraph::hasFrameLayout() const { return runtimeDataType() != nullptr; }

size_t GCGraph::frameSize() const {
    ASSERT(hasFrameLayout(), "Runtime graph frame layout is not available.");
    return sizeof(camel::core::context::Frame) + sizeof(slot_t) * runtimeDataType()->size();
}

bool GCGraph::isMacro() const {
    // Two statements, both facts and neither a copy:
    //   1. `#macro` on the declaration, read off the exit node it was recorded on (tag::markMacro)
    //      -- the same shape `independent` takes. The compiler no longer keeps a flag for it.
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

bool GCGraph::isRoot() const { return !isValid(outerGraphId_); }

std::vector<GraphId> GCGraph::refsWithRole(uint8_t role) const {
    std::vector<GraphId> graphs;
    for (gc_cnt_t i = 0; i < refCount_; ++i) {
        if ((refRoles_[i] & role) != 0) {
            graphs.push_back(refs_[i]);
        }
    }
    return graphs;
}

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
    // The size follows from the kind (and for a FILL from its slot count), as the encoder
    // laid it out (draftPayloadWords): no scan for the next payload.
    const auto *body = reinterpret_cast<const std::byte *>(chunkOf(ref).payload + n->payload);
    size_t bytes     = 0;
    switch (n->kind) {
    case GCNodeKind::Func:
        bytes = sizeof(GCFuncRef);
        break;
    case GCNodeKind::Call:
        bytes = sizeof(GCCallBody);
        break;
    case GCNodeKind::Accs:
        bytes = sizeof(GCAccsBody);
        break;
    case GCNodeKind::Oper:
        bytes = sizeof(GCOperBody);
        break;
    case GCNodeKind::Fill:
        bytes = sizeof(GCFillBody) +
                sizeof(gc_slot_idx_t) * reinterpret_cast<const GCFillBody *>(body)->slotCount;
        break;
    case GCNodeKind::Brch:
        bytes = sizeof(GCBrchBody);
        break;
    case GCNodeKind::Join:
        bytes = sizeof(GCJoinBody);
        break;
    case GCNodeKind::Loop:
        bytes = sizeof(GCLoopRef);
        break;
    case GCNodeKind::Each:
        // An EACH's payload is one word (how its rounds join): `graph.h` states the record and
        // `draftPayloadWords` lays it out for the encoder. It has to be here for the same reason
        // the other kinds are -- this is where the frozen graph answers how many bytes of a node
        // are its payload, and `default:` answers "none". Without it a decoded or cloned EACH lost
        // the two bytes the plan reads (`GraphDraft::decode` -> payloadBytesForSourceNode -> this),
        // and the spliced EACH reached the runtime with a payload it never had: the plan then took
        // the array form of a range and `loop_frame.h` refused the iteration space.
        bytes = sizeof(GCEachRef);
        break;
    default:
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
    const auto mixInputs = [&mix, &mixValue](std::span<const gc_node_ref_t> inputs) {
        mixValue(static_cast<uint64_t>(inputs.size()));
        for (gc_node_ref_t input : inputs) {
            mixValue(input);
        }
    };
    mixValue(n->kind);
    mixValue(n->flags);
    mixValue(n->tangentArgs);
    mixValue(n->dataIndex);
    // The type enters as its canonical id: two records that name one structure, however their
    // keys spell the names in it, are the same content (camel/core/type/intern.h).
    mixValue(camel::core::type::TypeTable::instance().canonicalIdOf(n->typeId));
    mixInputs(normInputsOf(ref));
    mixInputs(withInputsOf(ref));
    mixInputs(ctrlInputsOf(ref));
    // The order predecessors: part of what the node is, so two nodes that differ only in their
    // resource order are not the same node (they live in the graph's own array, not in the run).
    const auto orderEdges = orderPredsOf(ref);
    mixValue(static_cast<uint64_t>(orderEdges.size()));
    for (const GCGraphOrderEdge &edge : orderEdges) {
        mixValue(edge.pred);
    }
    // The sync predecessor: the statement this one is written after, which is part of what the
    // node is, exactly as the order predecessors are.
    const auto syncEdges = syncPredsOf(ref);
    mixValue(static_cast<uint64_t>(syncEdges.size()));
    for (const GCGraphSyncEdge &edge : syncEdges) {
        mixValue(edge.pred);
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
    if (!n || n->kind != GCNodeKind::Func || !n->hasPayload()) {
        return kInvalidGraphId;
    }
    const uint32_t index = nodeBodyAs<GCFuncRef>(ref)->ref;
    return index < refCount_ ? refs_[index] : kInvalidGraphId;
}

uint16_t GCGraph::callTangentArgsOf(gc_node_ref_t ref) const {
    const GCNode *n = node(ref);
    return n != nullptr && n->kind == GCNodeKind::Func ? n->tangentArgs : 0;
}

bool GCGraph::isTangentArgument(gc_node_ref_t ref, size_t index) const {
    if (index >= kTangentArgumentBits) {
        return false;
    }
    const uint16_t mask = callTangentArgsOf(ref);
    return (mask & static_cast<uint16_t>(uint16_t{1} << index)) != 0;
}

std::string GCStaticFunctionAnswer::describe() const {
    if (hasGraph()) {
        return std::format("graph={}", toValue(graph));
    }
    return std::format("none reason={}", reason);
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
    if (n->kind == GCNodeKind::Fill && n->hasPayload() &&
        nodeBodyAs<GCFillBody>(ref)->fillKind == GCFillKind::FunctionClosure) {
        // A closure being assembled: a static function and the values it captured, filled into one
        // value at run time. It names no graph *here*, because the graph is one input of the fill
        // and the captured values are the others -- a name for it would be a name for a half-built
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
    // call, which is what a caller holding a stale value would be asking for.
    const GraphId id = callee->id();
    for (size_t r = 0; r < refCount_; ++r) {
        if (refs_[r] == id) {
            if ((refRoles_[r] & kGraphRefStatic) != 0) {
                return {.graph = id};
            }
            break;
        }
    }
    return {.reason = "not-a-static-reference"};
}

gc_node_ref_t GCGraph::matchedJoinOutputOf(gc_node_ref_t ref) const {
    const auto outputs = withOutputsOf(ref);
    if (outputs.size() != 1) {
        return kInvalidNodeRef;
    }
    const gc_node_ref_t candidate = outputs.front();
    const GCNode *joinNode        = node(candidate);
    if (!joinNode || joinNode->kind != GCNodeKind::Join) {
        return kInvalidNodeRef;
    }
    return candidate;
}

GCUseIndex::GCUseIndex(const GCGraph &graph) {
    // Users in node order, each user once per group even when it reads the node twice: the
    // order and the uniqueness the encoder gave the stored outputs before they were dropped.
    // Two passes over the input table: count, then place (a counting sort by source).
    //
    // The last two groups are the side arrays, which are not in the input table: the sync edges
    // (the fourth) and the order edges (the fifth). Both are stored sorted by (user, pred), so
    // they are read in the same user order and placed the same way (docs/design/effects/
    // edges.cn.md 1.5).
    const size_t count  = graph.nodeCount();
    const auto groupsOf = [&](gc_node_ref_t user) {
        return std::array<std::span<const gc_node_ref_t>, 3>{
            graph.normInputsOf(user),
            graph.withInputsOf(user),
            graph.ctrlInputsOf(user)};
    };
    // A user reading one source twice in one group is listed once: it is skipped when the
    // previous entry placed for that (source, group) is the same user.
    std::vector<uint32_t> sizes(count * kGroups, 0);
    std::vector<gc_node_ref_t> lastUser(count * kGroups, kInvalidNodeRef);
    for (gc_node_ref_t user = 0; user < count; ++user) {
        const auto groups = groupsOf(user);
        for (size_t kind = 0; kind < 3; ++kind) {
            for (gc_node_ref_t input : groups[kind]) {
                const size_t at = static_cast<size_t>(input) * kGroups + kind;
                if (lastUser[at] != user) {
                    lastUser[at] = user;
                    ++sizes[at];
                }
            }
        }
    }
    // The side arrays, each edge placed under its predecessor: the sync users in the fourth group,
    // the order users in the fifth. Both are stored sorted by (user, pred), so one walk of each
    // places them in the same user order the input runs have, and a user is skipped once its entry
    // for that source is placed.
    const auto countSide = [&](const auto &edges, size_t kind) {
        for (const auto &edge : edges) {
            if (!graph.containsNodeRef(edge.pred) || !graph.containsNodeRef(edge.user)) {
                continue;
            }
            const size_t at = static_cast<size_t>(edge.pred) * kGroups + kind;
            if (lastUser[at] != edge.user) {
                lastUser[at] = edge.user;
                ++sizes[at];
            }
        }
    };
    countSide(graph.syncEdges(), 3);
    countSide(graph.orderEdges(), 4);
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
        for (size_t kind = 0; kind < 3; ++kind) {
            for (gc_node_ref_t input : groups[kind]) {
                const size_t at = static_cast<size_t>(input) * kGroups + kind;
                if (lastUser[at] != user) {
                    lastUser[at]         = user;
                    users_[cursor[at]++] = user;
                }
            }
        }
    }
    const auto placeSide = [&](const auto &edges, size_t kind) {
        for (const auto &edge : edges) {
            if (!graph.containsNodeRef(edge.pred) || !graph.containsNodeRef(edge.user)) {
                continue;
            }
            const size_t at = static_cast<size_t>(edge.pred) * kGroups + kind;
            if (lastUser[at] != edge.user) {
                lastUser[at]         = edge.user;
                users_[cursor[at]++] = edge.user;
            }
        }
    };
    placeSide(graph.syncEdges(), 3);
    placeSide(graph.orderEdges(), 4);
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
    nativeBytesLedger().fetch_add(built->nativeBytes(), std::memory_order_relaxed);
    return *built;
}

const ExecPlan &GCGraph::execPlan() const {
    // The plan is the fact `std.execPlan` of the module that reads it: the store answers, and a
    // kind that is not registered is an error about the kind rather than a plan computed here
    // (camel/runtime/exec_plan.h, `execPlanOf`). What the graph keeps itself is the slot the
    // store published the plan into, so the ask every call and every operator makes is one
    // indexed load: a frozen graph does not change, so a plan in its slot cannot be stale, and a
    // cleared slot means "ask the store" (which computes it and publishes it here).
    const camel::facts::KindId kind = execPlanKind();
    if (const void *published = factSlot(kind)) {
        return *static_cast<const ExecPlan *>(published);
    }
    return *execPlanOf(*this);
}

namespace {

/// A table with `capacity` slots of both shapes. The columns are filled here rather than by their
/// default constructor: an atomic's default constructor is not required to write a value.
/// What a slot table and its two columns take.
size_t slotTableBytes(std::uint32_t capacity) noexcept {
    return sizeof(FactSlotTable) +
           capacity * (sizeof(std::atomic<const void *>) + sizeof(std::atomic<FactNodeArray *>));
}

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
    nativeBytesLedger().fetch_add(slotTableBytes(capacity), std::memory_order_relaxed);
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
    nativeBytesLedger().fetch_sub(slotTableBytes(table->capacity), std::memory_order_relaxed);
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
    array->count = nodeCount;
    nativeBytesLedger().fetch_add(
        sizeof(FactNodeArray) + size_t(nodeCount) * sizeof(std::atomic<const void *>),
        std::memory_order_relaxed);
    return array;
}

void freeNodeArray(FactNodeArray *array) noexcept {
    if (array == nullptr) {
        return;
    }
    nativeBytesLedger().fetch_sub(
        sizeof(FactNodeArray) + size_t(array->count) * sizeof(std::atomic<const void *>),
        std::memory_order_relaxed);
    delete[] array->slots;
    delete array;
}

/// How many kinds are registered: the number of slots a table made at this moment has. The kinds
/// are append-only, so a KindId a writer can name is always below this.
std::uint32_t registeredKindCount() noexcept {
    return static_cast<std::uint32_t>(camel::facts::registeredKinds().size());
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

namespace {

/// A slot is a property of a frozen graph; a draft has none, which is the answer that leaves the
/// store doing what it did before (`camel/runtime/fact_slots.h`).
const GCGraph *frozenGraphOf(const camel::graph::Graph &graph) {
    return dynamic_cast<const GCGraph *>(&graph);
}

/// The draft a `const graph::Graph *` names, or null: the other half of `frozenGraphOf`, and the
/// one place the two representations are told apart (`camel/runtime/graph.h`).
const GraphDraft *draftGraphOf(const camel::graph::Graph &graph) {
    return dynamic_cast<const GraphDraft *>(&graph);
}

} // namespace

bool graphIsDraft(const camel::graph::Graph &graph) { return draftGraphOf(graph) != nullptr; }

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

GCGraph::~GCGraph() {
    // The frame's view of this graph goes with it (camel/runtime/frame_layout.h): it outlived every
    // frame that read it, so nothing points at it by now.
    if (frameLayout_ != nullptr) {
        nativeBytesLedger().fetch_sub(sizeof(FrameLayout), std::memory_order_relaxed);
    }
    delete frameLayout_;
    frameLayout_ = nullptr;
    // The facts anchored on this graph end here: an address is a graph only while the graph is
    // there, and the store that was told about this one must not answer about it afterwards
    // (camel/facts/facts.h). This is also what clears the slots first, while the values they name
    // are still the store's: a slot that outlived its fact would be a dangling read (fact_slots.h).
    camel::facts::forgetGraph(this, toValue(id()));
    // The view is the graph's own (`view()`, camel/graph/graph.h): it holds a reference to this
    // graph, so it goes before the graph does. `GraphView` is complete in this file
    // (graph/gc_graph_view.h), which is why the deleting is here rather than in the header.
    delete static_cast<const camel::graph::GraphView *>(viewCache_);
    viewCache_ = nullptr;
    if (const GCUseIndex *index = uses_.load(std::memory_order_acquire)) {
        nativeBytesLedger().fetch_sub(index->nativeBytes(), std::memory_order_relaxed);
        delete index;
    }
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

std::span<const gc_node_ref_t> GCGraph::ctrlOutputsOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().ctrl(ref) : std::span<const gc_node_ref_t>();
}

// The draft's five names for the same lists (camel/runtime/draft.h): a frozen graph reads them
// where the table already is, so a pass asks it the question it asks of its own draft.
std::span<const gc_node_ref_t> GCGraph::normUsersOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().norm(ref) : std::span<const gc_node_ref_t>();
}

std::span<const gc_node_ref_t> GCGraph::withUsersOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().with(ref) : std::span<const gc_node_ref_t>();
}

std::span<const gc_node_ref_t> GCGraph::ctrlUsersOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().ctrl(ref) : std::span<const gc_node_ref_t>();
}

std::span<const gc_node_ref_t> GCGraph::syncUsersOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().sync(ref) : std::span<const gc_node_ref_t>();
}

std::span<const gc_node_ref_t> GCGraph::orderUsersOf(gc_node_ref_t ref) const {
    return containsNodeRef(ref) ? uses().order(ref) : std::span<const gc_node_ref_t>();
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

gc_cnt_t GCGraph::armCountOf(gc_node_ref_t brchRef) const {
    const GCNode *n = node(brchRef);
    return n && n->kind == GCNodeKind::Brch ? nodeBodyAs<GCBrchBody>(brchRef)->armCount : 0;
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
        GCGraphDerivation{typeSpecializationRoot_, flags_},
        debug_,
        funcType_,
        runtimeDataType_,
        staticDataType_,
        closureType_,
        outerGraphId_,
        refs_,
        refRoles_,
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
    (void)type;
    if (staticArea_ && staticDataType()) {
        staticArea_->updateRefs(relocate, staticDataType());
    }
}

void collectStaticGraphRefsRecursive(
    const Program &program, std::vector<GraphId> &refs, slot_t slot, Type *type,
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
        const GraphId target = funcObj->graphId();
        GUARD(
            isValid(target),
            std::format(
                "collecting the static graph references of a function value: it names graph {}, "
                "which "
                "is not a graph in this program, so the reference would point at nothing",
                static_cast<int>(target)));
        // A value of another program's graph -- a transform builds a graph of its own while the
        // program is compiled, and the value names that program (StaticProgramFunction,
        // compile/gir/static_function.h) -- is not a reference of this program: a call through it
        // enters the graph in the program the value names, so this table does not carry the id and
        // not carrying it is not a missing entry.
        if (funcObj->program() == &program) {
            pushUnique(refs, target);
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
        for (size_t i = 0; i < array->size(); ++i) {
            collectStaticGraphRefsRecursive(
                program,
                refs,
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
                    collectStaticGraphRefsRecursive(program, refs, inner, innerType, visited);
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
        // carries it (docs/design/effects/edges.cn.md 5.3); `forwardedInputOf` answers
        // `kInvalidNodeRef` for this same gate, because the value it forwards and the statement it
        // waits for are two different questions.
        const auto syncInputs = graph->syncPredsOf(current);
        if (!syncInputs.empty()) {
            current = syncInputs.back().pred;
            continue;
        }
        // A legacy picture: a graph encoded before a GATE's wait was a sync predecessor carries
        // that wait as a control input and has no sync edge to follow, so the control kind is read
        // here and nowhere else. The fallback can go when no stored picture and no cached program
        // predates the sync form -- the same condition that lets the encoder stop writing the kind,
        // which is the `control` row of the table in docs/technical/gir-interchange.md, "Ordering
        // edges in the two versions": version 1 (default) and version 2 (`canonical=true`) both
        // write the control waits today, so the fallback ends with the version that stops.
        const auto ctrlInputs = graph->ctrlInputsOf(current);
        if (!ctrlInputs.empty()) {
            current = ctrlInputs.back();
            continue;
        }
        return kInvalidNodeRef;
    }
    return current;
}

} // namespace camel::runtime
