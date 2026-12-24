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
#include "camel/runtime/node_operator.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/type.h"

#include <optional>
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

// A projection of a known forward call carries its binding, including the
// actual operands of this invocation. Open only a call proved to return that
// binding. The normal inline splice retains its placement and ordering edges.
std::optional<rt::BindPayload>
boundResidual(rt::RuntimeGraphDraftSession &session, rt::GraphTransaction &forward, Ref value) {
    auto &draft = forward.edit();
    value       = valueBeforeGate(draft, value);
    if (value == rt::kInvalidNodeRef)
        return {};
    if (auto binding = rt::bindOf(draft, value))
        return binding;
    const auto read = rt::memberReadOf(draft, value);
    if (!read || read->kind != rt::MemberKind::TupleIndex)
        return {};
    auto aggregate = valueBeforeGate(draft, read->value);
    if (auto member = pairMember(draft, aggregate, read->place); member != rt::kInvalidNodeRef)
        return rt::bindOf(draft, valueBeforeGate(draft, member));
    if (aggregate == rt::kInvalidNodeRef || !draft.header(aggregate) ||
        draft.header(aggregate)->kind != rt::GCNodeKind::Func)
        return {};
    const auto *callee = draft.calleeGraphOf(aggregate);
    if (!callee)
        return {};
    const auto exit   = valueBeforeGate(*callee, callee->exitNodeRef());
    const auto member = pairMember(*callee, exit, read->place);
    if (member == rt::kInvalidNodeRef || !rt::bindOf(*callee, valueBeforeGate(*callee, member)))
        return {};
    const auto callRegion = draft.nodeRegion(aggregate);
    const auto *body      = callee->region(0);
    const auto inlined    = rt::inlineCallableInDraft(session, forward, aggregate);
    if (!inlined)
        return {};
    aggregate        = valueBeforeGate(draft, inlined.valueExit);
    const auto bound = pairMember(draft, aggregate, read->place);
    if (bound == rt::kInvalidNodeRef)
        return {};
    const auto binder = valueBeforeGate(draft, bound);
    if (body && body->attrs != camel::core::attr::kNoAttrs) {
        // The cloned binding belongs to this invocation's copy of the callee.
        // Its outermost copied region now stands for the old function body.
        // Preserve the body's facts there and leave the caller's region alone.
        auto region = draft.nodeRegion(binder);
        while (region != 0 && region != callRegion && draft.region(region).parent != callRegion)
            region = draft.region(region).parent;
        if (region != 0 && region != callRegion)
            draft.setRegionAttrs(region, body->attrs);
    }
    return rt::bindOf(draft, binder);
}

// Each stage owns a fresh transposed graph. An indirect call whose callee is
// a captured linear function normally transposes that function at runtime.
// When its binding is known here, carry the staged pullback in another port.
// The old capture remains available to every other user, including aliases.
Ref stagePullback(
    Context &ctx, const rt::Program *source, rt::RuntimeGraphDraftSession &session,
    rt::GraphTransaction &forward, rt::BindPayload bound, bool required,
    std::unordered_set<rt::GraphId> &active) {
    auto *linear = source->graph(bound.target);
    if (!linear || !active.insert(bound.target).second)
        return rt::kInvalidNodeRef;
    // The pullback is a transpose this pass makes for itself and carries no rule set value: the
    // family is the one the transpose host was registered with, which is the same one a call
    // written through `reinterp` names by the type of the value it carries.
    auto transposed = buildTransposeGraph(
        ctx.shared_from_this(),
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
    {
        // The transpose is a graph the transform made for this call: the value its graph and the
        // table of the function it was made for reach is the whole program taken in, so the
        // drafts can name the graphs the transpose calls.
        camel::core::mm::NoCollectionScope noCollection;
        static const camel::core::type::TupleType *noClosure =
            camel::core::type::TupleType::create();
        const camel::runtime::EnvTable *table = source->tableForGraph(linear);
        if (table == nullptr) {
            table = camel::runtime::tableReachedByGraph(*source, linear);
        }
        if (table == nullptr) {
            table = transposed.program->tableForGraph(transposed.graph);
        }
        if (table == nullptr) {
            table = camel::runtime::tableReachedByGraph(*transposed.program, transposed.graph);
        }
        ::Function *base = ::Function::create(
            transposed.program.get(),
            transposed.graph,
            noClosure,
            camel::core::mm::autoSpace(),
            table);
        session.adoptProgram(*base);
    }
    auto &reverse          = session.edit(transposed.graph).edit();
    const auto transposeOp = transposeOperator();
    const auto ports       = transposed.graph->closureNodes();
    std::vector<Type *> captureTypes;
    for (const auto port : ports)
        captureTypes.push_back(const_cast<Type *>(transposed.graph->node(port)->dataType()));
    for (size_t slot = 0; slot < ports.size(); ++slot) {
        std::vector<Ref> uses;
        for (const auto use : reverse.normUsersOf(ports[slot]))
            if (reverse.header(use)->kind == rt::GCNodeKind::Oper &&
                transposeOp != camel::core::kNoOper &&
                rt::payload_detail::operOf(reverse, use) == transposeOp &&
                reverse.normInputsOf(use).size() == 1)
                uses.push_back(use);
        if (uses.empty())
            continue;
        const auto captured = boundResidual(session, forward, bound.captures.at(slot));
        if (!captured)
            continue;
        const auto staged = stagePullback(ctx, source, session, forward, *captured, false, active);
        if (staged == rt::kInvalidNodeRef)
            continue;
        auto *type      = const_cast<Type *>(forward.edit().header(staged)->dataType);
        const auto port = reverse.addPortNode(type, reverse.allocateRuntimeSlot(type));
        reverse.appendClosureNode(port);
        captureTypes.push_back(type);
        bound.captures.push_back(staged);
        for (const auto use : uses) {
            reverse.replaceAllValueUses(use, port);
            reverse.eraseNode(use);
        }
    }
    if (captureTypes.size() != ports.size())
        reverse.setClosureType(TupleType::create(captureTypes));
    active.erase(bound.target);
    return forward.edit().addBindNode(
        transposed.graph->id(),
        transposed.graph->funcType(),
        bound.captures);
}

/// The calls a forward half makes to itself.
std::vector<Ref> selfCallsOf(rt::GraphDraft &draft, rt::GraphId self) {
    std::vector<Ref> calls;
    for (size_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
        const auto *header = draft.header(static_cast<Ref>(ref));
        if (header && header->kind == rt::GCNodeKind::Func &&
            draft.calleeIdOf(static_cast<Ref>(ref)) == self)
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
    rt::GraphDraftGroup &group, const rt::GCGraph &forward, const std::vector<Ref> &selfCalls) {
    const std::string name = std::string(forward.name()) + "__linear";
    const rt::GraphId made = group.reserve(name, name, forward.nameComesFromSource());
    auto &transaction      = group.transaction(made);
    auto &draft            = transaction.edit();
    draft.setFuncType(forward.funcType());
    const rt::DraftGraphCloneResult cloned = rt::cloneRuntimeGraphWhole(transaction, &forward);
    for (const Ref call : selfCalls) {
        const Ref clonedCall = cloned.sourceToCloned[call];
        draft.setCalleeGraph(clonedCall, made);
        draft.addDependency(made);
    }
    return made;
}

} // namespace

rt::ProgramHold stageSplitPullback(Context &ctx, const SplitGraph &built) {
    rt::RuntimeGraphDraftSession session(ctx.shared_from_this(), built.program, built.forward);
    auto &transaction = session.edit(built.forward);
    auto &draft       = transaction.edit();
    // A forward half that calls itself answers the linear half to those calls.
    std::optional<rt::GraphDraftGroup> linearGroup;
    if (const auto selfCalls = selfCallsOf(draft, built.forward->id()); !selfCalls.empty()) {
        linearGroup.emplace(ctx.shared_from_this(), built.program);
        const auto linear = cloneForwardAsLinear(*linearGroup, *built.forward, selfCalls);
        linearGroup->encode();
        {
            // The linear half is a graph the pass made for this call: the value its graph and the
            // table of the forward half reach is the whole program taken in.
            camel::core::mm::NoCollectionScope noCollection;
            static const camel::core::type::TupleType *noClosure =
                camel::core::type::TupleType::create();
            const camel::runtime::EnvTable *table = built.program->tableForGraph(built.forward);
            if (table == nullptr) {
                table = camel::runtime::tableReachedByGraph(*built.program, built.forward);
            }
            if (table == nullptr) {
                table = linearGroup->program()->tableForGraph(linearGroup->encoded(linear));
            }
            if (table == nullptr) {
                table = camel::runtime::tableReachedByGraph(
                    *linearGroup->program(),
                    linearGroup->encoded(linear));
            }
            ::Function *base = ::Function::create(
                linearGroup->program(),
                linearGroup->encoded(linear),
                noClosure,
                camel::core::mm::autoSpace(),
                table);
            session.adoptProgram(*base);
        }
        for (const Ref call : selfCalls) {
            draft.setCalleeGraph(call, linear);
            draft.addDependency(linear);
        }
    }
    auto *forwardType = reverseCutType(built.forward->funcType(), built.backward->funcType());
    auto *pairType    = forwardType->exitType();
    const auto retype = [&](rt::gc_node_ref_t id, Type *type) {
        draft.setNodeDataType(id, type);
        draft.setNodeDataIndex(id, draft.allocateRuntimeSlot(type));
    };
    auto pair = draft.exitNode();
    while (draft.header(pair)->kind == rt::GCNodeKind::Gate) {
        retype(pair, pairType);
        pair = draft.normInputsOf(pair).front();
    }
    const auto shape = rt::fillPayloadOf(draft, pair);
    if (!shape || shape->size() != 2)
        throw std::logic_error("split forward does not return a value and a binding");
    const auto lin     = shape->values[1];
    const auto binding = rt::bindOf(draft, lin);
    if (!binding || binding->target != built.backward->id())
        throw std::logic_error("split forward does not bind its linear member");
    std::unordered_set<rt::GraphId> active;
    auto pullback = stagePullback(ctx, built.program, session, transaction, *binding, true, active);
    draft.replaceAllValueUses(lin, pullback);
    draft.eraseNode(lin);
    retype(pair, pairType);
    auto *empty = ::Tuple::create(2, camel::core::mm::autoSpace());
    auto inputs = std::vector<rt::gc_node_ref_t>(
        draft.normInputsOf(pair).begin(),
        draft.normInputsOf(pair).end());
    inputs[0] = draft.materializeStaticValue(camel::core::rtdata::toSlot(empty), pairType);
    draft.setNormInputs(pair, inputs);
    draft.setFuncType(forwardType);
    return rt::ProgramHold(ctx, session.commit());
}
} // namespace camel::transforms
