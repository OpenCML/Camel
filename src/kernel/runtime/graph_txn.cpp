// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/graph_txn.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/core/loop_kind.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_replace.h"
#include "camel/runtime/program.h"
#include "camel/utils/type.h"

#include <array>

namespace camel::runtime {

std::unique_ptr<GraphTransaction>
GraphTransaction::open(GraphId id, camel::core::type::FunctionType *funcType) {
    auto graph = std::make_unique<GraphDraft>();
    graph->setFuncType(funcType);
    graph->setId(id);
    // A rewrite's draft holds one count for each counted value its static slots hold
    // (`GraphDraft::holdsStaticSlotCounts`); the compiler's draft, which creates its graphs
    // through `createCompileGraph`, holds none.
    graph->holdStaticSlotCounts(true);
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(std::move(graph)));
}

std::unique_ptr<GraphTransaction>
GraphTransaction::decode(const Program &program, const GCGraph *graph) {
    auto draft = GraphDraft::decode(program, graph);
    draft->holdStaticSlotCounts(true);
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(std::move(draft)));
}

std::unique_ptr<GraphTransaction> GraphTransaction::borrow(GraphDraft &draft) {
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(draft));
}

At GraphTransaction::at(gc_node_ref_t node) const {
    const GraphDraft &draft = graph();
    return At{.region = draft.nodeRegion(node), .origin = draft.nodeOrigin(node)};
}

gc_node_ref_t GraphTransaction::loop(
    const At &at, gc_node_ref_t sequence, gc_node_ref_t initial,
    const std::function<gc_node_ref_t(const LoopRound &round)> &round) {
    GraphDraft &draft                           = edit();
    const DraftNodeHeader *const sequenceHeader = draft.header(sequence);
    const DraftNodeHeader *const initialHeader  = draft.header(initial);
    if (sequenceHeader == nullptr || initialHeader == nullptr ||
        sequenceHeader->dataType == nullptr || initialHeader->dataType == nullptr ||
        sequenceHeader->dataType->code() != camel::core::type::TypeCode::Array) {
        return kInvalidNodeRef;
    }
    camel::core::type::Type *const elementType =
        tt::as_ptr<camel::core::type::ArrayType>(sequenceHeader->dataType)->elemType();
    camel::core::type::Type *const stateType = initialHeader->dataType;
    if (elementType == nullptr || stateType == nullptr) {
        return kInvalidNodeRef;
    }
    GCLoopBody loopBody{};
    loopBody.kind            = camel::core::LoopKind::For;
    loopBody.iterableForm    = camel::core::LoopIterableForm::Array;
    loopBody.collectionCount = 0;
    const uint32_t outer     = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t loop = draft.addLoopNode(loopBody, stateType);
    if (at.origin != 0) {
        draft.setNodeOrigin(loop, at.origin);
    }
    const uint32_t bodyRegion = draft.addRegion(GCRegionKind::LoopBody, at.region, loop, 1);
    draft.setInsertRegion(bodyRegion);
    const gc_node_ref_t elementPort =
        draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
    const gc_node_ref_t statePort =
        draft.addPortNode(stateType, draft.allocateRuntimeSlot(stateType));
    const std::array<gc_node_ref_t, 2> bodyPorts{elementPort, statePort};
    draft.setRegionPorts(bodyRegion, bodyPorts);
    const LoopRound body{
        .at      = At{.region = bodyRegion, .origin = at.origin},
        .element = elementPort,
        .state   = statePort};
    const gc_node_ref_t result = round(body);
    draft.setInsertRegion(at.region);
    if (result == kInvalidNodeRef || !draft.alive(result)) {
        draft.setInsertRegion(outer);
        return kInvalidNodeRef;
    }
    draft.setRegionResult(bodyRegion, result);
    const gc_node_ref_t roundPort = draft.addPortNode(
        camel::core::type::Type::Int64(),
        draft.allocateRuntimeSlot(camel::core::type::Type::Int64()));
    const std::array<gc_node_ref_t, 2> starts{sequence, initial};
    draft.setNormInputs(loop, starts);
    const std::array<gc_node_ref_t, 2> loopWith{result, roundPort};
    draft.setWithInputs(loop, loopWith);
    draft.setInsertRegion(outer);
    return loop;
}

gc_node_ref_t GraphTransaction::call(
    const At &at, GraphId callee, std::span<const gc_node_ref_t> args,
    std::span<const gc_node_ref_t> with) {
    GraphDraft &draft                = edit();
    const Program *const program     = draft.program();
    const GCGraph *const calleeGraph = program != nullptr ? program->graph(callee) : nullptr;
    if (calleeGraph == nullptr || calleeGraph->funcType() == nullptr ||
        !calleeGraph->closureNodes().empty() || args.size() != calleeGraph->normPorts().size() ||
        with.size() != calleeGraph->view().ports(camel::graph::PortGroup::Context).size()) {
        return kInvalidNodeRef;
    }
    camel::core::type::Type *const resultType = calleeGraph->funcType()->loweredExitType();
    if (resultType == nullptr) {
        return kInvalidNodeRef;
    }
    for (gc_node_ref_t arg : args) {
        if (!draft.alive(arg)) {
            return kInvalidNodeRef;
        }
    }
    for (gc_node_ref_t captured : with) {
        if (!draft.alive(captured)) {
            return kInvalidNodeRef;
        }
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t call = draft.addFuncNode(callee, resultType);
    if (at.origin != 0) {
        draft.setNodeOrigin(call, at.origin);
    }
    draft.setNormInputs(call, args);
    if (!with.empty()) {
        draft.setWithInputs(call, with);
    }
    draft.setInsertRegion(outer);
    return call;
}

bool GraphTransaction::replace(gc_node_ref_t from, gc_node_ref_t to) {
    GraphDraft &draft = edit();
    if (!draft.alive(from) || !draft.alive(to) || from == to || reaches(*this, from, to)) {
        return false;
    }
    if (!isReplaceable(*this, from)) {
        // The graph's name for the value is a reader of it: a value node that is the exit hands on
        // itself, and an exit GATE hands on its first normal input. The anchor stays in the graph;
        // the replacement takes the name and the reads.
        gc_node_ref_t handed                = kInvalidNodeRef;
        const DraftNodeHeader *const anchor = draft.header(from);
        if (anchor != nullptr && anchor->kind == GCNodeKind::Gate) {
            const std::span<const gc_node_ref_t> forwarded = draft.normInputsOf(from);
            if (!forwarded.empty()) {
                handed = forwarded.front();
            }
        } else {
            handed = from;
        }
        if (handed == kInvalidNodeRef) {
            return false;
        }
        const GraphDraft::NamedEdit named(draft, EditKind::Replace, draft.nodeOrigin(from));
        if (handed == from) {
            if (draft.exitNode() == from) {
                draft.setExitNode(to);
            }
            if (draft.outputNode() == from) {
                draft.setOutputNode(to);
            }
            if (draft.returnNode() == from) {
                draft.setReturnNode(to, draft.returnKind());
            }
        }
        draft.replaceAllValueUses(handed, to);
        return true;
    }
    // A named edit of the table (docs/design/evaluation/effect-facts.cn.md 4), whose answer to the
    // effect and the order checks is a theorem about `replace` itself: the nodes this touches are
    // therefore not the low-level changes that would make the commit answer for them.
    const GraphDraft::NamedEdit named(draft, EditKind::Replace, draft.nodeOrigin(from));
    replaceNode(*this, from, to);
    return true;
}

bool GraphTransaction::erase(gc_node_ref_t node) {
    GraphDraft &draft = edit();
    if (!draft.alive(node) || !isReplaceable(*this, node) || !draft.normUsersOf(node).empty() ||
        !draft.withUsersOf(node).empty()) {
        return false;
    }
    // A named edit: what `erase` re-sequences is the erase's, not a low-level change of the graph.
    const GraphDraft::NamedEdit named(draft, EditKind::Erase, draft.nodeOrigin(node));
    replaceNode(*this, node, kInvalidNodeRef);
    return true;
}

gc_node_ref_t GraphTransaction::inlineCall(gc_node_ref_t call) {
    GraphDraft &draft                   = edit();
    const DraftNodeHeader *const header = draft.header(call);
    if (header == nullptr || header->kind != GCNodeKind::Func) {
        return kInvalidNodeRef;
    }
    const GCGraph *const calleeGraph = draft.calleeGraphOf(call);
    if (calleeGraph == nullptr || calleeGraph->id() == draft.id() ||
        calleeGraph->exitBehavior() == GraphExitBehavior::FaultsBecomeErrors) {
        return kInvalidNodeRef;
    }
    const GraphDraft::NamedEdit named(draft, EditKind::Inline, draft.nodeOrigin(call));
    const DraftInlineResult inlined = inlineCallableInDraft(*this, call, nullptr);
    if (!inlined) {
        named.dismiss();
        return kInvalidNodeRef;
    }
    return inlined.valueExit;
}
} // namespace camel::runtime