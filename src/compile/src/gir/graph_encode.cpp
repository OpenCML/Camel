// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * DraftGraphBuilder -> GCGraph encoding.
 *
 * Compile-time GIR lives entirely on the builder and the draft, and the frozen graph is
 * built from that draft: there is no second draft, the nodes the graph has are the draft's own
 * (the part its roots reach), and every byte of the payload comes out of the draft itself.
 * - collect the reachable compile graph tree
 * - take each compile draft's live nodes and the payload shape they make
 * - preallocate all GCGraph memory so self/cyclic references have stable addresses
 * - canonicalize static slots from compile StaticFunction objects to runtime Function objects
 * - emit final immutable GCGraph payloads in one pass
 */

#include "camel/compile/gir/encode.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/reachable.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/mm.h"
#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/conv.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/composite.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/log.h"
#include "graph/callee_graph_of.h"
#include "graph/consistency.h"
#include "graph/draft_view.h"
#include "graph/gc_graph_view.h"
#include "runtime/graph_build.h"

#include <cstdio>
#include <cstring>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::gir {

const void *compileGraphOpaque(const graph_ptr_t &graph) { return graph ? graph.get() : nullptr; }

namespace {

using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Object;
using camel::core::rtdata::toSlot;
using camel::core::type::ArrayType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::runtime::createGraphDebugRecord;
using camel::runtime::describeDraftNativePayload;
using camel::runtime::DraftBrchPayload;
using camel::runtime::emitDraftNativePayload;
using camel::runtime::GCAccsBody;
using camel::runtime::GCBrchBody;
using camel::runtime::GCCallBody;
using camel::runtime::GCFillBody;
using camel::runtime::GCGraph;
using camel::runtime::GCGraphBuildAccess;
using camel::runtime::GCGraphPayloadShape;
using camel::runtime::GCJoinBody;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::validateRuntimeGraphPayload;

bool canEncodeRuntimeStaticSlotType(Type *type) {
    if (type == nullptr || type->code() == TypeCode::Ref) {
        return false;
    }
    if (type->isComposite() && !static_cast<camel::core::type::CompositeType *>(type)->resolved()) {
        return false;
    }
    return true;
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

camel::runtime::GCFillKind classifyFillKind(Type *type) {
    GUARD(type != nullptr, "FILL node requires a target type.");
    switch (type->code()) {
    case TypeCode::Tuple:
        return camel::runtime::GCFillKind::Tuple;
    case TypeCode::Array:
        return camel::runtime::GCFillKind::Array;
    case TypeCode::Struct:
        return camel::runtime::GCFillKind::Struct;
    case TypeCode::Function:
        return camel::runtime::GCFillKind::FunctionClosure;
    default:
        throw std::runtime_error(std::format("Unsupported FILL type '{}'.", type->toString()));
        return camel::runtime::GCFillKind::Tuple;
    }
}

/// A graph a compile graph's static area names has to be a graph of the program it is encoded in,
/// except for a value a value-level transform answered while the graph was built: that graph is in
/// the transform's own program (StaticProgramFunction, compile/gir/static_function.h), already
/// encoded there, and the call goes through the value's program rather than this program's table --
/// which is why validateRuntimeGraphCalls asks the value's program before it asks the table
/// (src/runtime/graph.cpp).
void collectCompileStaticGraphRefsRecursive(
    std::vector<graph_ptr_t> &refs, slot_t slot, Type *type,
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
        // A value of a compile graph refers to that graph, which this program encodes (and which
        // is thereby a graph this program holds). A value of another program's graph is not
        // encoded here -- it was encoded in the program the transform built it in, before this
        // program ran -- and it is not a reference of this program either: the value names the
        // program that holds it, and that is where a call enters (StaticProgramFunction).
        if (!isStaticFunction(object)) {
            break;
        }
        auto *func = fromSlot<StaticFunction *>(slot);
        if (func && func->graph() && std::ranges::find(refs, func->graph()) == refs.end()) {
            refs.push_back(func->graph());
        }
        if (func && func->tuple()) {
            auto *tupleType = const_cast<TupleType *>(func->tupleType());
            for (size_t i = 0; i < tupleType->size(); ++i) {
                collectCompileStaticGraphRefsRecursive(
                    refs,
                    func->tuple()->get<slot_t>(i),
                    tupleType->typeAt(i),
                    visited);
            }
        }
    } break;
    case TypeCode::Tuple: {
        auto *tuple     = fromSlot<::Tuple *>(slot);
        auto *tupleType = static_cast<TupleType *>(type);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            collectCompileStaticGraphRefsRecursive(
                refs,
                tuple->get<slot_t>(i),
                tupleType->typeAt(i),
                visited);
        }
    } break;
    case TypeCode::Array: {
        auto *array     = fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<ArrayType *>(type);
        for (size_t i = 0; i < array->size(); ++i) {
            collectCompileStaticGraphRefsRecursive(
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
            collectCompileStaticGraphRefsRecursive(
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
                    collectCompileStaticGraphRefsRecursive(refs, inner, innerType, visited);
                });
        }
        break;
    }
}

/// The graphs a compile graph refers to statically: its declared static refs plus the graphs of
/// Function values held in its static slots -- the ones that are graphs of this program. Sizing and
/// emission must agree on this list.
std::vector<graph_ptr_t> staticGraphRefsOf(const graph_ptr_t &source) {
    std::vector<graph_ptr_t> refs = source->staticGraphRefs();
    std::unordered_set<const Object *> visited;
    const auto staticTypes = source->view().staticSlotTypes();
    const auto staticSlots = source->view().staticSlots();
    for (size_t i = 1; i < staticSlots.size() && i < staticTypes.size(); ++i) {
        collectCompileStaticGraphRefsRecursive(refs, staticSlots[i], staticTypes[i], visited);
    }
    return refs;
}

struct PreparedGraph {
    graph_ptr_t source;
    /// The runtime graph's identity, taken before anything can refer to the graph.
    camel::runtime::GraphId runtimeId = camel::runtime::kInvalidGraphId;
    /// The draft nodes the runtime graph is built from, sorted: the part of the graph's own draft
    /// that its entry, exit, output, return, ports and closure nodes reach. The runtime graph is
    /// built from these and nothing is copied into a draft of its own.
    std::vector<draft_node_ref_t> liveNodes;
    std::vector<slot_t> staticSlots;
    GCGraphPayloadShape payloadShape;
    void *memory     = nullptr;
    size_t bytes     = 0;
    GCGraph *runtime = nullptr;
    bool constructed = false;
};

/// The nodes of `prepared`'s draft that its runtime graph is built from, in the form the payload
/// functions take (see describeDraftNativePayload): a graph of no node is still a subset of the
/// draft, not "every node of it".
std::optional<std::span<const draft_node_ref_t>> liveNodesOf(const PreparedGraph &prepared) {
    return std::span<const draft_node_ref_t>{prepared.liveNodes};
}

class EncodeSession {
  public:
    EncodeSession(
        graph_ptr_t rootGraph, camel::runtime::Program &program,
        camel::runtime::GraphIdAllocator *freshIds)
        : rootGraph_(std::move(rootGraph)), program_(program), freshIds_(freshIds) {}

    void run() {
        GUARD(rootGraph_ != nullptr, "Cannot encode a null compile graph.");
        const auto reachable = collectReachableGraphs(rootGraph_);
        CAMEL_LOG_INFO_S("GIREncode", "Encoding {} reachable compile graphs.", reachable.size());
        prepared_.reserve(reachable.size());
        for (const auto &graph : reachable) {
            prepared_.push_back(prepareGraph(graph));
        }
        for (auto &prepared : prepared_) {
            preparedBySource_.emplace(prepared.source.get(), &prepared);
            if (runtime::isValid(prepared.source->graphId())) {
                preparedById_.emplace(prepared.source->graphId(), &prepared);
            }
        }
        try {
            preallocateRuntimeGraphs();
            for (auto &prepared : prepared_) {
                program_.bind(prepared.runtimeId, prepared.runtime);
            }
            program_.setRoot(resolvePreparedGraph(rootGraph_)->runtime);
            for (auto &prepared : prepared_) {
                patchPreparedFuncPayloads(prepared);
            }
            for (auto &prepared : prepared_) {
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Finalize runtime graph '{}'.",
                    prepared.source->name());
                finalizeRuntimeGraph(prepared);
                prepared.constructed = true;
            }
            for (auto &prepared : prepared_) {
                camel::runtime::validateRuntimeGraphCalls(program_, prepared.runtime);
            }
            // One graph, read twice through the view (kernel/graph/graph_view.h) -- once as the
            // draft it was built as and once as the frozen graph it was encoded to -- and the two
            // answers have to be the same answer. This is not a reading and not a switch: the face
            // is either a face or a second model of the graph, so a graph whose two readings
            // disagree is refused. It is asked of every graph of every program, which is the widest
            // form the claim can take -- a program that compiles has had it asked and answered.
            //
            // The callee of a FUNC node is named by value, which is a `Graph *`, and the one table
            // that holds those graphs is the program's: that is why the resolver casts what
            // `Program::graph` answers (callee_graph_of.h says the same thing beside the type).
            const camel::graph::CalleeGraphOf calleeGraphOf =
                [this](camel::runtime::GraphId id) -> const camel::graph::Graph * {
                return program_.graph(id);
            };
            for (auto &prepared : prepared_) {
                if (prepared.runtime == nullptr) {
                    continue;
                }
                const auto transaction =
                    camel::runtime::GraphTransaction::borrow(prepared.source->view());
                const camel::graph::DraftGraphAdapter draftView(
                    *transaction,
                    prepared.liveNodes,
                    calleeGraphOf);
                const camel::graph::FrozenGraphAdapter frozenView(*prepared.runtime, calleeGraphOf);
                // The one rule that makes the two readings differ on purpose, named to the check
                // rather than read out of it: the encoder writes no order edge into a node that
                // arranges itself freely (`nodeTakesNoOrder`, camel/runtime/graph.h), while the
                // draft keeps the edge it was built with (consistency.h says the same).
                const auto &frozenGraph = *prepared.runtime;
                const camel::graph::OrderDropped orderDropped =
                    [&frozenGraph](camel::graph::NodeRef ref) {
                        return camel::runtime::nodeTakesNoOrder(
                            frozenGraph,
                            static_cast<camel::runtime::gc_node_ref_t>(ref));
                    };
                const std::string difference =
                    camel::graph::firstDifference(draftView, frozenView, orderDropped);
                GUARD(
                    difference.empty(),
                    std::format(
                        "Graph '{}' does not read the same from its draft and from the encoding "
                        "built from it: {}. draft {}, frozen {}.",
                        prepared.source->name(),
                        difference,
                        camel::graph::describe(draftView),
                        camel::graph::describe(frozenView)));
            }
        } catch (...) {
            // The program was bound to graphs before they were built; a failure (the graph space
            // at its limit) must not leave it holding memory that is no graph.
            abandon();
            throw;
        }
    }

    /// Undoes what a failed run bound: the program holds nothing, the memory of a graph that was
    /// never built goes back to its space, and the graphs that were built are left to the
    /// collector (nothing binds them).
    void abandon() noexcept {
        std::vector<GCGraph *> raw;
        for (auto &prepared : prepared_) {
            if (prepared.runtime != nullptr && !prepared.constructed) {
                raw.push_back(prepared.runtime);
            }
        }
        program_.abandonConstruction(raw);
        for (auto &prepared : prepared_) {
            if (prepared.memory != nullptr && !prepared.constructed) {
                camel::core::mm::graphSpace().free(prepared.memory);
                prepared.memory  = nullptr;
                prepared.runtime = nullptr;
            }
        }
    }

  private:
    /// The prepared graph of `graph` when it is part of the encoded set; nullptr otherwise.
    PreparedGraph *findPreparedGraph(const graph_ptr_t &graph) {
        if (auto it = preparedBySource_.find(graph.get()); it != preparedBySource_.end()) {
            return it->second;
        }
        if (runtime::isValid(graph->graphId())) {
            if (auto it = preparedById_.find(graph->graphId()); it != preparedById_.end()) {
                return it->second;
            }
        }
        return nullptr;
    }

    PreparedGraph *resolvePreparedGraph(const graph_ptr_t &graph) {
        GUARD(graph != nullptr, "Cannot resolve a null compile graph.");
        if (auto it = preparedBySource_.find(graph.get()); it != preparedBySource_.end()) {
            return it->second;
        }
        if (runtime::isValid(graph->graphId())) {
            if (auto it = preparedById_.find(graph->graphId()); it != preparedById_.end()) {
                return it->second;
            }
        }
        for (auto &prepared : prepared_) {
            if (prepared.source && prepared.source->name() == graph->name()) {
                CAMEL_LOG_WARN_S(
                    "GIREncode",
                    "Compile graph identity fallback matched by name only: requested='{}' "
                    "id={}.",
                    graph->name(),
                    runtime::toValue(graph->graphId()));
                return &prepared;
            }
        }
        GUARD(
            false,
            std::format(
                "Compile graph '{}' (id={}) is not part of the prepared encode set.",
                graph->name(),
                runtime::toValue(graph->graphId())));
        return nullptr;
    }

    PreparedGraph prepareGraph(const graph_ptr_t &graph) {
        PreparedGraph prepared;
        prepared.source = graph;
        CAMEL_LOG_INFO_S("GIREncode", "Prepare compile graph '{}'.", graph->name());
        // The graph the encoder is handed is the graph the front end or a rewrite built. Its
        // runtime counterpart is built from the draft's own nodes, with nothing copied into a
        // draft of its own: the macro flag, the `#impl` kernel, the declaration's facts, the
        // captures and the signature the frozen graph keeps are the draft's own, and the graph is
        // built from them where it is built (finalizeRuntimeGraph).
        prepared.runtimeId = freshIds_ ? freshIds_->allocate() : graph->graphId();
        // Every compiled graph has a frame layout, one without slots included.
        if (!graph->view().hasFrameLayout()) {
            graph->edit().setRuntimeSlotTypes({});
        }
        const auto sourceStaticSlots = graph->view().staticSlots();
        prepared.staticSlots.assign(sourceStaticSlots.begin(), sourceStaticSlots.end());

        // The front-end freeze dissolves a GATE that waits on nothing and has a value user: it is
        // plain forwarding, and both places a graph is submitted dissolve it.
        // The runtime commit already does it (src/runtime/draft_session.cpp,
        // dissolveUnorderedGates); this is the freeze's half, so validateRuntimeGraphPayload below
        // never sees such a gate. Whether an effect was dropped beside it is reportDroppedEffects'
        // to say, not this structural check's. A gate that still waits -- on the sync chain's tail
        // or on a control input -- is not this case and keeps its node. Neither is a gate left with
        // no value input, but for the opposite reason: it forwards nothing to dissolve into, so the
        // same walk erases it (src/kernel/runtime/draft.cpp, the no-value-input arm) -- the front
        // end never writes one, and only a pass that erased a region's writes can leave one.
        graph->edit().normalizeChainPlaces();
        graph->edit().dissolveUnorderedGates();

        // The runtime graph is the part of the draft that its roots reach; the draft keeps the
        // rest (a rewrite need not have erased a node nothing reads) and the graph does not name
        // it.
        prepared.liveNodes = camel::runtime::liveNodesOf(graph->transaction().graph());
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Prepare compile graph '{}' reachable nodes={}.",
            graph->name(),
            prepared.liveNodes.size());
        for (draft_node_ref_t sourceId : prepared.liveNodes) {
            const auto *header = graph->view().header(sourceId);
            GUARD(header != nullptr, "Live compile draft node cannot have a null header.");
            if (header->kind == GCNodeKind::Dref) {
                throw std::runtime_error(
                    std::format(
                        "Compile graph '{}' still contains a live DREF node at draft ref {}.",
                        graph->name(),
                        sourceId));
            }
        }
        // The record of each operator's call, from the inputs this graph has now. A pass
        // output is the compiler's own product -- the rewrites a pass makes go through the same
        // editing API a program's edit does -- so the compiler blesses the record here, at the
        // freeze, and the record a program's edit is judged against is the one the compiler
        // last wrote. Without this, a rewrite that legitimately re-pointed an operator's input
        // (`var` read to value, an extent refined) would be refused by the commit's own check.
        graph->transaction().edit().refreshOperRecords();

        prepared.payloadShape = describeDraftNativePayload(graph->view(), liveNodesOf(prepared));
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Prepared compile graph '{}' with {} draft nodes.",
            graph->name(),
            prepared.payloadShape.nodeCount);
        return prepared;
    }

    void preallocateRuntimeGraphs() {
        for (auto &prepared : prepared_) {
            const auto &deps                          = prepared.source->dependencyGraphs();
            const auto &subs                          = prepared.source->subGraphs();
            const std::vector<graph_ptr_t> staticRefs = staticGraphRefsOf(prepared.source);
            const std::vector<graph_ptr_t> ruleRefs   = prepared.source->ruleGraphs();
            std::vector<camel::runtime::GraphId> depPtrs(
                deps.size(),
                camel::runtime::kInvalidGraphId);
            std::vector<camel::runtime::GraphId> subPtrs(
                subs.size(),
                camel::runtime::kInvalidGraphId);
            std::vector<camel::runtime::GraphId> staticGraphPtrs(
                staticRefs.size(),
                camel::runtime::kInvalidGraphId);
            std::vector<camel::runtime::GraphId> ruleGraphPtrs(
                ruleRefs.size(),
                camel::runtime::kInvalidGraphId);
            prepared.bytes = GCGraphBuildAccess::requiredBytes(
                depPtrs,
                subPtrs,
                staticGraphPtrs,
                ruleGraphPtrs,
                // A graph compiled from the IR is not lifted from another: the lift is a runtime
                // operator's own build (draft.cpp passes the list), and the compile-time one lifts
                // into a program of its own (the `jvp_instantiate.cpp` that was under
                // `modules/transforms/`, since deleted), so nothing to reserve here.
                {},
                prepared.payloadShape,
                prepared.staticSlots,
                prepared.source->view().frameSlotTypes());
            try {
                prepared.memory =
                    camel::core::mm::graphSpace().alloc(prepared.bytes, alignof(GCGraph));
            } catch (const camel::core::mm::MemoryExhausted &e) {
                throw e.during(
                    std::format("encoding graph '{}'", prepared.source->name()),
                    prepared.source->view().firstNodeOrigin());
            }
            prepared.runtime = reinterpret_cast<GCGraph *>(prepared.memory);
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Preallocated runtime graph '{}' bytes={}.",
                prepared.source->name(),
                prepared.bytes);
        }
    }

    void patchPreparedFuncPayloads(PreparedGraph &prepared) {
        // A FUNC node of the graph names its callee by the callee's runtime GraphId; the draft it
        // is built from names the callee by the compile graph it was made from (DraftGraphBuilder's
        // function targets), so the callee is written into the draft's own payload here, before
        // the graph is built from it. The draft is the graph under construction; nothing is copied.
        for (draft_node_ref_t sourceId : prepared.liveNodes) {
            const auto *header = prepared.source->view().header(sourceId);
            GUARD(header != nullptr, "Live source draft node cannot have a null header.");
            if (header->kind == GCNodeKind::Func) {
                prepared.source->edit().setCalleeGraph(
                    sourceId,
                    resolvePreparedGraph(prepared.source->funcTarget(sourceId))->runtimeId);
            }
        }
    }

    slot_t canonicalizeStaticSlot(
        slot_t slot, Type *type, const graph_ptr_t &sourceGraph,
        std::unordered_map<const Object *, Object *> &objectCache) {
        if (!shouldTraverseStaticSlotType(type) || slot == NullSlot) {
            return slot;
        }

        Object *object = fromSlot<Object *>(slot);
        if (!object) {
            return slot;
        }
        if (auto it = objectCache.find(object); it != objectCache.end()) {
            return toSlot<Object *>(it->second);
        }

        switch (type->code()) {
        case TypeCode::Function: {
            if (isStaticProgramFunction(object)) {
                // A function value whose graph is not a compile graph of this program: the
                // transform built it in a program of its own and encoded it there, so the value
                // names that program and the graph in it -- exactly what a run-time lift answers,
                // and what keeps the graph alive (the manager roots a reserved program only until
                // it settles; this value is what reaches it afterwards). A reference table entry
                // would name a graph of *this* program, so there is none: the call enters the
                // value's own program (src/runtime/graph.cpp, validateRuntimeGraphCalls).
                auto *programFunc = static_cast<StaticProgramFunction *>(object);
                auto *runtimeFunc = ::Function::create(
                    programFunc->program(),
                    programFunc->graphId(),
                    programFunc->tupleType(),
                    camel::core::mm::autoSpace());
                objectCache.emplace(object, runtimeFunc);
                return toSlot<Object *>(runtimeFunc);
            }
            auto *funcObj = fromSlot<StaticFunction *>(slot);
            GUARD(funcObj != nullptr, "Compile static function slot payload is null.");
            auto *runtimeFunc = ::Function::create(
                &program_,
                resolvePreparedGraph(funcObj->graph())->runtimeId,
                funcObj->tupleType(),
                camel::core::mm::autoSpace());
            objectCache.emplace(object, runtimeFunc);
            if (::Tuple *closure = funcObj->tuple()) {
                ::Tuple *runtimeClosure             = runtimeFunc->tuple();
                const TupleType *runtimeClosureType = runtimeFunc->tupleType();
                for (size_t i = 0; i < runtimeClosureType->size(); ++i) {
                    runtimeClosure->set<slot_t>(
                        i,
                        canonicalizeStaticSlot(
                            closure->get<slot_t>(i),
                            runtimeClosureType->typeAt(i),
                            funcObj->graph(),
                            objectCache),
                        runtimeClosureType);
                }
            }
            return toSlot<Object *>(runtimeFunc);
        }
        case TypeCode::Tuple: {
            auto *tuple     = fromSlot<::Tuple *>(slot);
            auto *tupleType = static_cast<TupleType *>(type);
            auto *cloned    = ::Tuple::create(tupleType->size(), camel::core::mm::autoSpace());
            objectCache.emplace(object, cloned);
            for (size_t i = 0; i < tupleType->size(); ++i) {
                cloned->set<slot_t>(
                    i,
                    canonicalizeStaticSlot(
                        tuple->get<slot_t>(i),
                        tupleType->typeAt(i),
                        sourceGraph,
                        objectCache),
                    tupleType);
            }
            return toSlot<Object *>(cloned);
        }
        case TypeCode::Array: {
            auto *array     = fromSlot<::Array *>(slot);
            auto *arrayType = static_cast<ArrayType *>(type);
            // As in draft_session's cloneStaticSlot: the copy is of the whole value's shape, which
            // is part of the value (design principles 5.4), and holds every element.
            auto *cloned =
                ::Array::create(camel::core::mm::autoSpace(), arrayType, array->shapeSpan());
            objectCache.emplace(object, cloned);
            for (size_t i = 0; i < array->numel(); ++i) {
                cloned->set<slot_t>(
                    i,
                    canonicalizeStaticSlot(
                        array->get<slot_t>(i),
                        arrayType->elemType(),
                        sourceGraph,
                        objectCache),
                    arrayType);
            }
            return toSlot<Object *>(cloned);
        }
        case TypeCode::Struct: {
            auto *st         = fromSlot<::Struct *>(slot);
            auto *structType = static_cast<StructType *>(type);
            auto *cloned     = ::Struct::create(structType->size(), camel::core::mm::autoSpace());
            objectCache.emplace(object, cloned);
            for (size_t i = 0; i < structType->size(); ++i) {
                cloned->set<slot_t>(
                    i,
                    canonicalizeStaticSlot(
                        st->get<slot_t>(i),
                        structType->typeAt(i),
                        sourceGraph,
                        objectCache),
                    structType);
            }
            return toSlot<Object *>(cloned);
        }
        default: {
            // A Map or a Set: its keys and values are canonicalized like the elements of an
            // array, so that nothing in the runtime copy points into the compile-time data.
            if (const auto *coll = camel::core::type::asCollectionType(type)) {
                namespace rtdata = camel::core::rtdata;
                auto *table      = fromSlot<rtdata::Table *>(slot);
                Object *cloned   = rtdata::table::withSlots(
                    table,
                    coll,
                    camel::core::mm::autoSpace(),
                    [&](slot_t inner, Type *innerType) {
                        return canonicalizeStaticSlot(inner, innerType, sourceGraph, objectCache);
                    });
                if (cloned == object) {
                    cloned = object->clone(camel::core::mm::autoSpace(), type, false);
                }
                objectCache.emplace(object, cloned);
                return toSlot<Object *>(cloned);
            }
            Object *cloned = object->clone(camel::core::mm::autoSpace(), type, false);
            objectCache.emplace(object, cloned);
            return toSlot<Object *>(cloned);
        }
        }
    }

    void finalizeRuntimeGraph(PreparedGraph &prepared) {
        auto *source = prepared.source.get();
        GUARD(source != nullptr, "Prepared graph finalization requires a source graph.");
        for (draft_node_ref_t nodeId : prepared.liveNodes) {
            const auto *header = source->view().header(nodeId);
            GUARD(header != nullptr, "A live draft node of the graph being built has a header.");
            const auto payload = source->view().payloadOf(nodeId);
            if (header->kind == GCNodeKind::Func) {
                if (!camel::runtime::isValid(source->view().calleeIdOf(nodeId))) {
                    throw std::runtime_error(
                        std::format(
                            "Prepared FUNC node {} in graph '{}' carries a null callee "
                            "placeholder.",
                            nodeId,
                            source->name()));
                }
            }
            if (header->kind == GCNodeKind::Join) {
                if (payload.size_bytes() < sizeof(GCJoinBody)) {
                    throw std::runtime_error(
                        std::format(
                            "Prepared JOIN node {} in graph '{}' has truncated payload ({} bytes).",
                            nodeId,
                            source->name(),
                            payload.size_bytes()));
                }
                const auto *body = reinterpret_cast<const GCJoinBody *>(payload.data());
                if (body->armCount != source->view().withInputsOf(nodeId).size()) {
                    throw std::runtime_error(
                        std::format(
                            "Prepared JOIN node {} in graph '{}' has mismatched arm count: "
                            "body={}, inputs={}.",
                            nodeId,
                            source->name(),
                            body->armCount,
                            source->view().withInputsOf(nodeId).size()));
                }
            }
        }
        auto *debugRecord = createGraphDebugRecord(source->name(), source->name());
        recordDraftDebugData(debugRecord, source->view(), liveNodesOf(prepared));

        const auto &deps = source->dependencyGraphs();
        const auto &subs = source->subGraphs();
        std::vector<camel::runtime::GraphId> depPtrs;
        std::vector<camel::runtime::GraphId> subPtrs;
        depPtrs.reserve(deps.size());
        subPtrs.reserve(subs.size());
        for (const auto &dep : deps) {
            depPtrs.push_back(resolvePreparedGraph(dep)->runtimeId);
        }
        for (const auto &sub : subs) {
            subPtrs.push_back(resolvePreparedGraph(sub)->runtimeId);
        }
        std::vector<Type *> runtimeStaticTypes(
            source->view().staticSlotTypes().begin(),
            source->view().staticSlotTypes().end());
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Graph '{}' static-slot counts: values={}, types={}.",
            source->name(),
            prepared.staticSlots.size(),
            runtimeStaticTypes.size());
        std::unordered_map<const Object *, Object *> objectCache;
        for (size_t i = 1; i < prepared.staticSlots.size() && i < runtimeStaticTypes.size(); ++i) {
            Type *slotType = runtimeStaticTypes[i];
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Canonicalize static slot {} for graph '{}' type={}.",
                i,
                source->name(),
                slotType ? slotType->toString() : std::string{"<null>"});
            const bool canEncode      = canEncodeRuntimeStaticSlotType(slotType);
            const bool shouldTraverse = shouldTraverseStaticSlotType(slotType);
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Static slot {} for graph '{}' encode={} traverse={}.",
                i,
                source->name(),
                canEncode,
                shouldTraverse);
            if (!canEncode) {
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Static slot {} for graph '{}' stays runtime-null because its type is "
                    "compile-only.",
                    i,
                    source->name());
                prepared.staticSlots[i] = NullSlot;
                runtimeStaticTypes[i]   = Type::Void();
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Static slot {} for graph '{}' nulling completed.",
                    i,
                    source->name());
                continue;
            }
            if (shouldTraverse) {
                prepared.staticSlots[i] = canonicalizeStaticSlot(
                    prepared.staticSlots[i],
                    slotType,
                    prepared.source,
                    objectCache);
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Canonicalized static slot {} for graph '{}' completed.",
                    i,
                    source->name());
            }
        }
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Static-slot canonicalization finished for graph '{}'.",
            source->name());
        std::vector<graph_ptr_t> compileStaticRefs = staticGraphRefsOf(prepared.source);
        std::vector<camel::runtime::GraphId> staticGraphRefs;
        staticGraphRefs.reserve(compileStaticRefs.size());
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Static graph-ref remap begins for graph '{}' count={}.",
            source->name(),
            compileStaticRefs.size());
        for (const auto &graph : compileStaticRefs) {
            staticGraphRefs.push_back(resolvePreparedGraph(graph)->runtimeId);
        }
        std::vector<graph_ptr_t> compileRuleRefs = prepared.source->ruleGraphs();
        std::vector<camel::runtime::GraphId> ruleGraphs;
        ruleGraphs.reserve(compileRuleRefs.size());
        for (const auto &graph : compileRuleRefs) {
            ruleGraphs.push_back(resolvePreparedGraph(graph)->runtimeId);
        }
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Static graph-ref remap finished for graph '{}'.",
            source->name());

        TupleType *staticDataType = nullptr;
        if (!runtimeStaticTypes.empty()) {
            std::vector<Type *> types(runtimeStaticTypes.begin(), runtimeStaticTypes.end());
            for (Type *&type : types) {
                if (type == nullptr) {
                    type = Type::Void();
                }
            }
            staticDataType = TupleType::layout(types);
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Static runtime tuple type built for graph '{}'.",
                source->name());
        }
        camel::runtime::GraphId runtimeOuterGraph = camel::runtime::kInvalidGraphId;
        if (const auto &outer = source->outerGraph(); outer != nullptr) {
            // A graph encoded without the graph it is written in (a function of a library
            // encoded on its own, camel/runtime/definitions.h) has no outer graph at runtime.
            auto *outerPrepared = findPreparedGraph(outer);
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Resolve outer graph for '{}': outer='{}' prepared={}.",
                source->name(),
                outer->name(),
                outerPrepared != nullptr);
            runtimeOuterGraph = outerPrepared != nullptr ? outerPrepared->runtimeId
                                                         : camel::runtime::kInvalidGraphId;
        }
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Construct runtime graph '{}' in place: bytes={}, nodes={}, payloadWords={}, edges={}.",
            source->name(),
            prepared.bytes,
            prepared.payloadShape.nodeCount,
            prepared.payloadShape.payloadWordCount,
            prepared.payloadShape.edgeCount);
        prepared.runtime = GCGraphBuildAccess::constructInPlace(
            prepared.memory,
            prepared.bytes,
            prepared.runtimeId,
            camel::runtime::GCGraphDerivation{
                camel::runtime::kInvalidGraphId,
                source->view().flags()},
            debugRecord,
            source->view().funcType(),
            source->view().frameSlotTypes(),
            staticDataType,
            source->view().closureType(),
            runtimeOuterGraph,
            depPtrs,
            subPtrs,
            staticGraphRefs,
            ruleGraphs,
            // No compile-time graph is lifted from another (see preallocateRuntimeGraphs).
            {},
            prepared.payloadShape,
            [&](camel::runtime::GCGraphPayloadArena &arena) {
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Emit runtime payload for graph '{}': nodeCount={}, payloadWords={}, "
                    "edgeCount={}.",
                    source->name(),
                    arena.nodeCount,
                    arena.payloadWordCount,
                    arena.edgeCount);
                emitDraftNativePayload(source->view(), arena, liveNodesOf(prepared));
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Emit runtime payload finished for graph '{}'.",
                    source->name());
            },
            prepared.staticSlots);
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Constructed runtime graph '{}', validating payload.",
            source->name());
        validateRuntimeGraphPayload(program_, prepared.runtime);
    }

    graph_ptr_t rootGraph_;
    // program-holder-exempt: borrow-or-foreign-type -- a reference to the program the encoder
    // was handed; its caller owns it for the encode.
    camel::runtime::Program &program_;
    camel::runtime::GraphIdAllocator *freshIds_;
    std::vector<PreparedGraph> prepared_;
    std::unordered_map<DraftGraphBuilder *, PreparedGraph *> preparedBySource_;
    std::unordered_map<runtime::GraphId, PreparedGraph *> preparedById_;
};

} // namespace

void encodeToRuntimeProgram(
    const graph_ptr_t &rootGraph, camel::runtime::Program &program,
    camel::runtime::GraphIdAllocator *freshIds) {
    EncodeSession(rootGraph, program, freshIds).run();
    CAMEL_LOG_INFO_S(
        "GIREncode",
        "Encoded runtime root '{}' with {} runtime graphs.",
        program.root() ? program.root()->name() : std::string{"<null>"},
        program.size());
}

} // namespace camel::compile::gir