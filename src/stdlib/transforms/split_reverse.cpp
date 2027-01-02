// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "readings.h"
#include "split.h"
#include "transpose.h"
#include "transpose_operator.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/mm/gen.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/graph_session.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/utils/type.h"

#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace camel::transforms {
using camel::core::context::Context;
using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
namespace rt = camel::runtime;

/// Both cuts bind runtime residuals in the forward graph. The reverse cut binds
/// the transposed member and consequently takes a cotangent at its second result.
FunctionType *reverseCutType(FunctionType *forward, FunctionType *backward) {
    auto *pullback = transposeSignature(backward);
    if (pullback == nullptr)
        return nullptr;
    auto *pair = tt::as_ptr<TupleType>(forward->exitType());
    return forward->withExitType(TupleType::create({pair->typeAt(0), pullback}));
}

namespace {
using Ref = rt::gc_node_ref_t;

template <class Reader> Ref pairMember(const Reader &reader, Ref pair, size_t place) {
    const auto fill = rt::fillPayloadOf(reader, pair);
    if (fill && fill->fillKind == rt::GCFillKind::Tuple) {
        for (size_t i = 0; i < fill->size(); ++i)
            if (static_cast<size_t>(fill->slotOf(i)) == place)
                return fill->values[i];
    }
    return rt::kInvalidNodeRef;
}

template <class Reader> Ref valueBeforeGate(const Reader &reader, Ref ref) {
    while (ref != rt::kInvalidNodeRef && reader.node(ref) &&
           rt::payload_detail::kindOf(reader.node(ref)) == rt::GCNodeKind::Gate &&
           !reader.normInputsOf(ref).empty())
        ref = reader.normInputsOf(ref).front();
    return ref;
}

/// A graph whose new version the staging holds open: the splice reads the callee in the version
/// being built, not in the graph the forward half's program already holds.
struct OpenVersion {
    const rt::GCGraph *graph                = nullptr;
    const rt::GraphTransaction *transaction = nullptr;
};

// A projection of a known forward call carries its binding, including the
// actual operands of this invocation. Open only a call proved to return that
// binding. The normal inline splice retains its placement and ordering edges.
std::optional<rt::BindPayload>
boundResidual(rt::GraphTransaction &forward, std::span<const OpenVersion> open, Ref value) {
    const auto &view = forward.graph();
    value            = valueBeforeGate(view, value);
    if (value == rt::kInvalidNodeRef)
        return {};
    if (auto binding = rt::bindOf(view, value))
        return binding;
    const auto read = rt::memberReadOf(view, value);
    if (!read || read->kind != rt::MemberKind::TupleIndex)
        return {};
    auto aggregate = valueBeforeGate(view, read->value);
    if (auto member = pairMember(view, aggregate, read->place); member != rt::kInvalidNodeRef)
        return rt::bindOf(view, valueBeforeGate(view, member));
    if (aggregate == rt::kInvalidNodeRef || !view.header(aggregate) ||
        view.header(aggregate)->kind != rt::GCNodeKind::Func)
        return {};
    const auto *callee = view.calleeGraphOf(aggregate);
    if (!callee)
        return {};
    const auto exit   = valueBeforeGate(*callee, callee->exitNodeRef());
    const auto member = pairMember(*callee, exit, read->place);
    if (member == rt::kInvalidNodeRef || !rt::bindOf(*callee, valueBeforeGate(*callee, member)))
        return {};
    const auto callRegion                         = view.nodeRegion(aggregate);
    const auto *body      = callee->region(0);
    const rt::GraphTransaction *calleeTransaction = nullptr;
    // The session is made over a copy of the program, so the callee a draft resolves is a graph of
    // that copy: the open version is the one with the same identity, not the same object.
    for (const OpenVersion &version : open)
        if (version.graph != nullptr && callee != nullptr && version.graph->id() == callee->id())
            calleeTransaction = version.transaction;
    const auto inlined = rt::inlineCallableInDraft(forward, aggregate, calleeTransaction);
    if (!inlined)
        return {};
    aggregate        = valueBeforeGate(view, inlined.valueExit);
    const auto bound = pairMember(view, aggregate, read->place);
    if (bound == rt::kInvalidNodeRef)
        return {};
    const auto binder = valueBeforeGate(view, bound);
    if (body && body->attrs != camel::core::attr::kNoAttrs) {
        // The cloned binding belongs to this invocation's copy of the callee.
        // Its outermost copied region now stands for the old function body.
        // Preserve the body's facts there and leave the caller's region alone.
        auto region = view.nodeRegion(binder);
        while (region != 0 && region != callRegion && view.region(region).parent != callRegion)
            region = view.region(region).parent;
        if (region != 0 && region != callRegion)
            forward.edit().setRegionAttrs(region, body->attrs);
    }
    return rt::bindOf(view, binder);
}

// Each stage owns a fresh transposed graph. An indirect call whose callee is
// a captured linear function normally transposes that function at runtime.
// When its binding is known here, carry the staged pullback in another port.
// The old capture remains available to every other user, including aliases.
Ref stagePullback(
    Context &ctx, const rt::Program *source, rt::GraphBuildSession &session,
    rt::GraphTransaction &forward, std::span<const OpenVersion> open, rt::BindPayload bound,
    bool required, std::unordered_set<rt::GraphId> &active) {
    auto *linear = source->graph(bound.target);
    if (!linear || !active.insert(bound.target).second)
        return rt::kInvalidNodeRef;
    // The pullback is a transpose this pass makes for itself and carries no rule set value: the
    // family is the one the transpose host was registered with, which is the same one a call
    // written through `reinterp` names by the type of the value it carries.
    auto transposed = buildTransposeGraph(
        ctx.shared_from_this(),
        nullptr,
        source,
        linear,
        readings(),
        transposeRuleFamily(),
        true);
    if (!transposed.graph) {
        active.erase(bound.target);
        if (required)
            throwTransposeRefusal(transposed.refusal);
        return rt::kInvalidNodeRef;
    }
    // The transpose is a graph the transform made for this call: the graphs it names are brought
    // into the session, and the staged capture ports are written in a new version of it.
    session.adopt(*transposed.program);
    rt::GraphTransaction &reverse = session.open(*transposed.graph);
    auto &edit                    = reverse.edit();
    const auto transposeOp        = transposeOperator();
    const auto ports              = transposed.graph->closureNodes();
    for (size_t slot = 0; slot < ports.size(); ++slot) {
        std::vector<Ref> uses;
        for (const auto use : edit.normUsersOf(ports[slot]))
            if (edit.header(use)->kind == rt::GCNodeKind::Oper &&
                transposeOp != camel::core::kNoOper &&
                rt::payload_detail::operOf(edit, use) == transposeOp &&
                edit.normInputsOf(use).size() == 1)
                uses.push_back(use);
        if (uses.empty())
            continue;
        const auto captured = boundResidual(forward, open, bound.captures.at(slot));
        if (!captured)
            continue;
        const auto staged =
            stagePullback(ctx, source, session, forward, open, *captured, false, active);
        if (staged == rt::kInvalidNodeRef)
            continue;
        auto *type      = const_cast<Type *>(forward.graph().header(staged)->dataType);
        const auto port = edit.addPortNode(type, edit.allocateRuntimeSlot(type));
        edit.appendClosureNode(port);
        bound.captures.push_back(staged);
        for (const auto use : uses)
            reverse.replace(use, port);
    }
    active.erase(bound.target);
    return forward.edit().addBindNode(reverse.id(), transposed.graph->funcType(), bound.captures);
}

/// The calls a forward half makes to itself.
template <class Reader> std::vector<Ref> selfCallsOf(const Reader &graph, rt::GraphId self) {
    std::vector<Ref> calls;
    for (size_t ref = 0; ref < graph.nodeSlotCount(); ++ref) {
        const auto *header = graph.header(static_cast<Ref>(ref));
        if (header && header->kind == rt::GCNodeKind::Func &&
            graph.calleeIdOf(static_cast<Ref>(ref)) == self)
            calls.push_back(static_cast<Ref>(ref));
    }
    return calls;
}

/// The forward half as the cut made it, as a graph of its own: the same body, answering
/// `(value, lin)` with `lin` the linear half closed over the residuals, and calling itself. A
/// recursive forward half keeps one residual per level, and the backward half of a level reads
/// the linear half of the level below it and transposes that one when it runs, so the calls
/// inside the body must answer the linear half and not its transposition. The half the caller
/// sees answers the transposition, and calls this graph from inside.
rt::GraphId cloneForwardAsLinear(
    rt::GraphBuildSession &session, const rt::GCGraph &forward, const std::vector<Ref> &selfCalls) {
    const std::string name = std::string(forward.name()) + "__linear";
    const rt::GraphId made                 = session.declare(name, forward.funcType());
    rt::GraphTransaction &transaction      = session.create(made);
    auto &edit                             = transaction.edit();
    const rt::DraftGraphCloneResult cloned = rt::cloneRuntimeGraphWhole(transaction, &forward);
    for (const Ref call : selfCalls) {
        const Ref clonedCall = cloned.sourceToCloned[call];
        edit.setCalleeGraph(clonedCall, made);
        edit.addDependency(made);
    }
    return made;
}

} // namespace

StagedSplit stageSplitPullback(Context &ctx, const SplitGraph &built) {
    rt::GraphBuildSession session(ctx.shared_from_this(), built.program);
    rt::GraphTransaction &transaction = session.open(*built.forward);
    // A forward half that calls itself answers the linear half to those calls.
    if (const auto selfCalls = selfCallsOf(transaction.graph(), built.forward->id());
        !selfCalls.empty()) {
        rt::GraphBuildSession linearSession(ctx.shared_from_this(), built.program);
        const auto linear = cloneForwardAsLinear(linearSession, *built.forward, selfCalls);
        linearSession.commit();
        // The linear half is a graph the pass made for this call: it reaches the forward half's
        // program with the closure it names.
        session.adopt(*linearSession.program());
        for (const Ref call : selfCalls) {
            transaction.edit().setCalleeGraph(call, linear);
            transaction.edit().addDependency(linear);
        }
    }
    auto *forwardType = reverseCutType(built.forward->funcType(), built.backward->funcType());
    auto *pairType    = forwardType->exitType();
    auto &edit        = transaction.edit();
    const auto &view  = transaction.graph();
    const auto retype = [&](rt::gc_node_ref_t id, Type *type) {
        edit.setNodeDataType(id, type);
        edit.setNodeDataIndex(id, edit.allocateRuntimeSlot(type));
    };
    auto pair = view.exitNode();
    while (view.header(pair)->kind == rt::GCNodeKind::Gate) {
        retype(pair, pairType);
        pair = view.normInputsOf(pair).front();
    }
    const auto shape = rt::fillPayloadOf(view, pair);
    if (!shape || shape->size() != 2)
        throw std::logic_error("split forward does not return a value and a binding");
    const auto lin     = shape->values[1];
    const auto binding = rt::bindOf(view, lin);
    if (!binding || binding->target != built.backward->id())
        throw std::logic_error("split forward does not bind its linear member");
    std::unordered_set<rt::GraphId> active;
    const std::vector<OpenVersion> open{{built.forward, &transaction}};
    auto pullback =
        stagePullback(ctx, built.program, session, transaction, open, *binding, true, active);
    transaction.replace(lin, pullback);
    retype(pair, pairType);
    auto *empty = ::Tuple::create(2, camel::core::mm::autoSpace());
    auto inputs = std::vector<rt::gc_node_ref_t>(
        view.normInputsOf(pair).begin(),
        view.normInputsOf(pair).end());
    inputs[0] =
        transaction.constant(rt::At{.region = 0}, camel::core::rtdata::toSlot(empty), pairType);
    edit.setNormInputs(pair, inputs);
    edit.setFuncType(forwardType);
    // The stage inlines the callees its captures name into the forward half, and an inline leaves
    // behind what a rewrite leaves: a gate that waits on nothing (an order-only gate the inlined
    // graph carried) and an order edge whose ends sit in different control regions. A commit of a
    // rewritten draft closes those before encoding (src/kernel/runtime/draft_session.cpp,
    // closeDrafts); the session commits the graphs as it built them, so the stage closes what it
    // wrote before committing. A member the stage did not touch is the graph it was opened from.
    for (const rt::GraphId id : session.ruleGroup().ids()) {
        auto &draft = session.ruleGroup().transaction(id).edit();
        if (draft.mutations() == 0) {
            continue;
        }
        if (draft.writings().empty()) {
            (void)draft.normalizeChainPlaces();
        }
        (void)draft.dissolveUnorderedGates();
        (void)draft.rehomeOrderEdges();
    }
    session.commit();
    StagedSplit made;
    made.forward = session.graph(transaction.id());
    made.program = rt::ProgramHold(ctx, session.program());
    return made;
}
} // namespace camel::transforms
