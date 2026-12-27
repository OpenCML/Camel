// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A loop whose condition is a runtime comparison over a counter delivers its state sequence as a
// stream; a program that only ever asks that stream for its last value (or a default when the loop
// made no round) is asking for the loop's final state. Hand the state out directly: the loop node
// becomes the value of its state tuple, and the reader calls between it and the caller go away.
// The rounds still compute on the device; only the stream bookkeeping around them is removed.

#include "tiles/internal/terminal_lift.h"

#include "camel/core/mm/gen.h"
#include "camel/core/oper_shape.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/sequence_use.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/text.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_edit.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/resources.h"
#include "tiles/device.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/regions.h"

#include <cstdint>
#include <span>
#include <vector>

namespace camel::tiles {
namespace {

namespace rt = runtime;
namespace ty = core::type;
using GNode  = rt::gc_node_ref_t;
using Kind   = rt::GCNodeKind;
using Use    = camel::core::SequenceUse;

GNode behind(const rt::GCGraph &graph, GNode value) { return rt::valueBehindGates(graph, value); }

const rt::GCGraph *calleeOf(const rt::ResourceOwner &owner, const rt::GCGraph &graph, GNode node) {
    if (graph.node(node) == nullptr || graph.node(node)->kind != Kind::Func || !owner.callee)
        return nullptr;
    return dynamic_cast<const rt::GCGraph *>(owner.callee(graph, node));
}

core::OperId operOf(const rt::GCGraph &graph, GNode node) {
    return graph.nodeBodyAs<rt::GCOperBody>(node)->oper;
}

/// A For loop over the sequence `param` that builds an array of its elements in the order the
/// sequence delivered them: the only state starts empty and each round appends the round's
/// element to it. Such a loop is a reading of the sequence, not a computation over its elements.
bool collectingLoop(const rt::GCGraph &graph, GNode loop, GNode param, const char **why = nullptr) {
    const auto fail = [&](const char *reason) {
        if (why != nullptr)
            *why = reason;
        return false;
    };
    if (loop == rt::kInvalidNodeRef || param == rt::kInvalidNodeRef)
        return fail("null");
    if (graph.node(loop) == nullptr || graph.node(loop)->kind != Kind::Loop)
        return fail("not-loop");
    const rt::LoopView view(graph, loop);
    if (view.kind() != core::LoopKind::For)
        return fail("not-for");
    if (view.stateCount() != 1)
        return fail("states");
    if (view.collectionCount() == 0)
        return fail("collections");
    const auto iterable = view.iterable();
    if (!iterable || behind(graph, *iterable) != param)
        return fail("iterable");
    auto *stateType       = view.stateType(0);
    const auto *paramType = graph.node(param)->dataType();
    if (stateType == nullptr || stateType->code() != ty::TypeCode::Array || paramType == nullptr ||
        paramType->code() != ty::TypeCode::Stream)
        return fail("types");
    const auto *stream      = static_cast<const ty::StreamType *>(paramType);
    const auto *elementType = static_cast<const ty::ArrayType *>(stateType)->elemType();
    if (elementType == nullptr || stream->elemType() == nullptr ||
        !elementType->equals(stream->elemType()))
        return fail("element");
    const auto initial = graph.view().constantOf(view.initialState(0));
    const auto *array =
        initial ? core::rtdata::fromSlot<::Array *>(*initial) : static_cast<::Array *>(nullptr);
    if (array == nullptr || array->size() != 0)
        return fail("initial");
    const auto element = view.bodyElementParam();
    if (!element)
        return fail("element-param");
    const auto bodyResult = behind(graph, view.nextState());
    const auto payload    = rt::fillPayloadOf(graph, bodyResult);
    if (!payload || payload->size() < 2)
        return fail("payload");
    const auto updated = behind(graph, payload->values.front());
    if (updated == rt::kInvalidNodeRef || graph.node(updated) == nullptr ||
        graph.node(updated)->kind != Kind::Oper)
        return fail("updated");
    if (!touchesNothing(operOf(graph, updated)))
        return fail("effect");
    if (!graph.node(updated)->dataType()->equals(stateType))
        return fail("updated-type");
    const GNode state = behind(graph, view.bodyStateParam(0));
    const GNode round = behind(graph, *element);
    bool sawState = false, sawElement = false;
    for (auto input : graph.normInputsOf(updated)) {
        sawState   = sawState || behind(graph, input) == state;
        sawElement = sawElement || behind(graph, input) == round;
    }
    for (auto input : graph.withInputsOf(updated)) {
        sawState   = sawState || behind(graph, input) == state;
        sawElement = sawElement || behind(graph, input) == round;
    }
    if (!sawState || !sawElement)
        return fail("inputs");
    return true;
}

/// Whether the value `ref` reads as the sequence `param` with its elements unchanged: the value
/// itself, a type-preserving conversion of one, a collecting loop over it read out of its state, or
/// a call of a function that does one of those.
bool viewOfParam(
    const rt::ResourceOwner &owner, const rt::GCGraph &graph, GNode ref, GNode param, int depth) {
    ref = behind(graph, ref);
    if (ref == param)
        return true;
    if (ref == rt::kInvalidNodeRef || depth > 24 || graph.node(ref) == nullptr)
        return false;
    if (graph.node(ref)->kind == Kind::Oper) {
        if (const auto read = transforms::memberReadOf(graph, ref)) {
            if (read->kind != rt::MemberKind::TupleIndex || read->place != 0)
                return false;
            return collectingLoop(graph, behind(graph, read->value), param);
        }
        if (camel::ops::takesItsOperandAsItsType(rt::shapeOfOperator(operOf(graph, ref)))) {
            const auto norm = graph.normInputsOf(ref);
            return !norm.empty() && viewOfParam(owner, graph, norm.front(), param, depth + 1);
        }
        return false;
    }
    if (graph.node(ref)->kind == Kind::Func) {
        const auto *callee = calleeOf(owner, graph, ref);
        if (!callee || callee->normPorts().size() != 1 || !callee->withPorts().empty()) {
            return false;
        }
        const auto norm = graph.normInputsOf(ref);
        if (norm.empty() || !viewOfParam(owner, graph, norm.front(), param, depth + 1))
            return false;
        const auto exit = behind(*callee, callee->exitNodeRef());
        if (const auto read = transforms::memberReadOf(*callee, exit)) {
            const char *why = "ok";
            const bool ok   = read->kind == rt::MemberKind::TupleIndex && read->place == 0 &&
                              collectingLoop(
                                  *callee,
                                  behind(*callee, read->value),
                                  callee->normPorts().front(),
                                  &why);
            return ok;
        }
        return false;
    }
    return false;
}

bool dependsOn(const rt::GCGraph &graph, GNode ref, GNode param, int depth) {
    ref = behind(graph, ref);
    if (ref == param)
        return true;
    if (ref == rt::kInvalidNodeRef || depth > 32 || graph.node(ref) == nullptr)
        return false;
    for (auto input : graph.normInputsOf(ref))
        if (dependsOn(graph, input, param, depth + 1))
            return true;
    for (auto input : graph.withInputsOf(ref))
        if (dependsOn(graph, input, param, depth + 1))
            return true;
    return false;
}

/// Whether `ref` reads the state a loop over the sequence `param` ended at: the loop walks `param`,
/// keeps each round's element as its one state, starts from `callerDefault` and hands its value out
/// as the state it reached (`viewOfParam` recognizes the loop value itself); the read of it is
/// `access(ending(loop), 0)`. With that loop the reader answers the last element, or the default it
/// started from when the loop made no round: `last_or` written as a loop over the stream.
bool singlePassLastOr(
    const rt::ResourceOwner &owner, const rt::GCGraph &graph, GNode ref, GNode param,
    GNode callerDefault) {
    if (callerDefault == rt::kInvalidNodeRef || graph.node(ref) == nullptr ||
        graph.node(ref)->kind != Kind::Oper ||
        rt::shapeOfOperator(operOf(graph, ref)) != camel::ops::OperShape::Access)
        return false;
    const auto norm   = graph.normInputsOf(ref);
    const auto member = graph.withInputsOf(ref);
    if (norm.size() != 1 || member.size() != 1 || graph.node(norm.front()) == nullptr ||
        graph.node(norm.front())->kind != Kind::Oper)
        return false;
    const auto &table = camel::core::OperatorTable::instance();
    const auto ending = table.lookup(camel::core::kEndingOperatorUri);
    if (!ending.has_value() || operOf(graph, norm.front()) != *ending)
        return false;
    const auto ended = graph.normInputsOf(norm.front());
    if (ended.size() != 1 || graph.node(ended.front()) == nullptr ||
        graph.node(ended.front())->kind != Kind::Loop)
        return false;
    const rt::LoopView view(graph, ended.front());
    if (view.kind() != core::LoopKind::For || view.stateCount() != 1 || view.collectionCount() != 0)
        return false;
    const auto iterable = view.iterable();
    const auto element  = view.bodyElementParam();
    if (!iterable || !element || !viewOfParam(owner, graph, *iterable, param, 0))
        return false;
    return behind(graph, view.nextState()) == behind(graph, *element) &&
           behind(graph, view.initialState(0)) == callerDefault;
}

/// Which question the exit value asks of the sequence `param`, read from the graph and not from a
/// name: a sequence-use operator over a view of the sequence, a conversion that keeps its operand's
/// type, a call of a function that asks the same question of its own sequence parameter, an `if`
/// whose condition is a count and whose one arm answers the last value while the other answers the
/// given default, or the state a single-pass `last_or` loop over the sequence reached.
Use answerOf(
    const rt::ResourceOwner &owner, const rt::GCGraph &graph, GNode ref, GNode param,
    GNode callerDefault, int depth) {
    ref = behind(graph, ref);
    if (ref == rt::kInvalidNodeRef || ref == param || depth > 24 || graph.node(ref) == nullptr)
        return Use::None;
    if (singlePassLastOr(owner, graph, ref, param, callerDefault))
        return Use::LastOr;
    const auto norm = graph.normInputsOf(ref);
    if (graph.node(ref)->kind == Kind::Oper) {
        const auto oper = operOf(graph, ref);
        const Use use   = camel::core::OperatorTable::instance().sequenceUseOf(oper);
        if (use != Use::None && !norm.empty() && viewOfParam(owner, graph, norm.front(), param, 0))
            return use;
        if (camel::ops::takesItsOperandAsItsType(rt::shapeOfOperator(oper)))
            return norm.empty()
                       ? Use::None
                       : answerOf(owner, graph, norm.front(), param, callerDefault, depth + 1);
        return Use::None;
    }
    if (graph.node(ref)->kind == Kind::Func) {
        const auto *callee = calleeOf(owner, graph, ref);
        if (!callee || callee->normPorts().empty() || callee->withPorts().size() > 1)
            return Use::None;
        if (norm.empty() || !viewOfParam(owner, graph, norm.front(), param, 0))
            return Use::None;
        GNode defaultNode = rt::kInvalidNodeRef;
        if (callee->withPorts().size() == 1) {
            const auto with = graph.withInputsOf(ref);
            if (with.size() != 1 || behind(graph, with.front()) != callerDefault)
                return Use::None;
            defaultNode = callee->withPorts().front();
        }
        return answerOf(
            owner,
            *callee,
            callee->exitNodeRef(),
            callee->normPorts().front(),
            defaultNode,
            depth + 1);
    }
    if (graph.node(ref)->kind == Kind::Pick) {
        if (norm.empty()) {
            return Use::None;
        }
        if (answerOf(owner, graph, norm.front(), param, callerDefault, depth + 1) != Use::Count)
            return Use::None;
        const auto arms = graph.view().armResultsOf(ref);
        if (arms.size() != 2)
            return Use::None;
        const Use first  = answerOf(owner, graph, arms[0], param, callerDefault, depth + 1);
        const Use second = answerOf(owner, graph, arms[1], param, callerDefault, depth + 1);
        const bool firstIndependent  = !dependsOn(graph, arms[0], param, 0);
        const bool secondIndependent = !dependsOn(graph, arms[1], param, 0);
        const auto isDefault         = [&](GNode arm) {
            return callerDefault != rt::kInvalidNodeRef && behind(graph, arm) == callerDefault;
        };
        if (first == Use::Last && secondIndependent && isDefault(arms[1]))
            return Use::LastOr;
        if (second == Use::Last && firstIndependent && isDefault(arms[0]))
            return Use::LastOr;
        return Use::None;
    }
    return Use::None;
}

/// Whether every live node of the graph is on the way from the exit value: a reader that also does
/// something else with its parameter or its result is not only the terminal question it appears to
/// be, and is left alone.
bool answersOnlyTheExit(const rt::GCGraph &graph, GNode exitValue) {
    if (exitValue == rt::kInvalidNodeRef || exitValue >= graph.nodeCount())
        return false;
    std::vector<uint8_t> seen(graph.nodeCount(), 0);
    std::vector<GNode> stack{exitValue};
    while (!stack.empty()) {
        const GNode id = stack.back();
        stack.pop_back();
        if (id >= graph.nodeCount() || id == rt::kInvalidNodeRef || seen[id])
            continue;
        seen[id] = 1;
        for (auto input : graph.normInputsOf(id))
            if (input != rt::kInvalidNodeRef)
                stack.push_back(input);
        for (auto input : graph.withInputsOf(id))
            if (input != rt::kInvalidNodeRef)
                stack.push_back(input);
        // A loop's regions are part of the loop (`liveNodesOf` seeds their ports and results the
        // same way), so a reader whose loop carries a state the current round does not read yet is
        // still only the terminal question it appears to be.
        const camel::graph::NodeKind kind = graph.view().kindOf(id);
        if (kind == camel::graph::NodeKind::Loop || kind == camel::graph::NodeKind::Each ||
            kind == camel::graph::NodeKind::Join) {
            for (const uint32_t region : graph.view().regionsOwnedBy(id)) {
                if (region == 0)
                    continue;
                for (const GNode port : graph.view().regionParameters(region))
                    if (port != rt::kInvalidNodeRef)
                        stack.push_back(port);
                const GNode result = graph.view().region(region).result;
                if (result != rt::kInvalidNodeRef)
                    stack.push_back(result);
            }
        }
    }
    const GNode special[] = {graph.exitNodeRef(), graph.outputNodeRef(), graph.returnNodeRef()};
    for (auto id : rt::liveNodesOf(graph)) {
        if (id == special[0] || id == special[1] || id == special[2])
            continue;
        if (id >= graph.nodeCount() || !seen[id])
            return false;
    }
    return true;
}

/// Whether `ref` is the loop's initial state value (a tuple of the states when the loop holds
/// several).
bool initialStateOf(const rt::GCGraph &graph, const rt::LoopView &view, GNode ref) {
    ref = behind(graph, ref);
    if (view.stateCount() == 1)
        return ref == behind(graph, view.initialState(0));
    const auto payload = rt::fillPayloadOf(graph, ref);
    if (!payload || payload->size() != view.stateCount())
        return false;
    for (size_t i = 0; i < view.stateCount(); ++i)
        if (behind(graph, payload->values[i]) != behind(graph, view.initialState(i)))
            return false;
    return true;
}

/// Whether `use` is a call of a helper that answers only the last value of the stream the loop
/// delivers (or the given default when the loop made no round), and whether the default the call
/// passes is the loop's own initial state.
bool terminalReader(
    const rt::ResourceOwner &owner, const rt::GCGraph &graph, GNode use, GNode loop,
    const rt::LoopView &view, const char **why = nullptr) {
    const auto fail = [&](const char *reason) {
        if (why != nullptr)
            *why = reason;
        return false;
    };
    if (graph.node(use) == nullptr || graph.node(use)->kind != Kind::Func)
        return fail("use-kind");
    const auto *reader = calleeOf(owner, graph, use);
    if (!reader || reader == rt::ownerRoot(owner))
        return fail("no-reader");
    if (reader->normPorts().size() != 1 || reader->withPorts().size() != 1)
        return fail("reader-ports");
    const auto *portType = reader->node(reader->normPorts().front())->dataType();
    if (portType == nullptr || portType->code() != ty::TypeCode::Stream)
        return fail("port-type");
    const auto *loopType = graph.node(loop)->dataType();
    if (loopType == nullptr || loopType->code() != ty::TypeCode::Stream ||
        !static_cast<const ty::StreamType *>(portType)->elemType()->equals(
            static_cast<const ty::StreamType *>(loopType)->elemType())) {
        return fail("port-not-loop");
    }
    if (!graph.node(use)->dataType()->equals(
            static_cast<const ty::StreamType *>(portType)->elemType()))
        return fail("use-type");
    const auto norm = graph.normInputsOf(use);
    if (norm.size() != 1 || norm.front() != loop)
        return fail("use-norm");
    const auto with = graph.withInputsOf(use);
    if (with.size() != 1 || !initialStateOf(graph, view, with.front()))
        return fail("use-initial");
    const auto answer = answerOf(
        owner,
        *reader,
        reader->exitNodeRef(),
        reader->normPorts().front(),
        reader->withPorts().front(),
        0);
    if (answer != Use::LastOr) {
        if (why != nullptr)
            *why = answer == Use::Last    ? "answer-last"
                   : answer == Use::Count ? "answer-count"
                   : answer == Use::None  ? "answer-none"
                                          : "answer-other";
        return false;
    }
    if (!answersOnlyTheExit(*reader, behind(*reader, reader->exitNodeRef())))
        return fail("reader-others");
    return true;
}

} // namespace

const runtime::Program *
liftTerminalLoops(core::context::Context &context, const runtime::Program *program) {
    if (program == nullptr)
        return program;
    const auto owner = runtime::frozenResourceOwner(*program);
    const GpuScopes scopes(owner);
    core::mm::NoCollectionScope noCollection;
    rt::RuntimeGraphDraftSession session(context.shared_from_this(), program);
    bool changed    = false;
    const auto data = camel::graph::EdgeKind::Data;
    const auto wait = camel::graph::EdgeKind::Wait;
    for (auto *graph : session.collectReachableRuntimeGraphs()) {
        struct Plan {
            GNode loop;
            std::vector<GNode> readers;
        };
        std::vector<Plan> plans;
        for (GNode loop = 0; loop < graph->nodeCount(); ++loop) {
            if (graph->node(loop)->kind != Kind::Loop || !scopes.covers(*graph, loop))
                continue;
            const auto *nodeType = graph->node(loop)->dataType();
            if (nodeType == nullptr || nodeType->code() != ty::TypeCode::Stream)
                continue;
            const rt::LoopView view(*graph, loop);
            if (view.stateCount() == 0 || view.collectionCount() != 0)
                continue;
            const auto *delivered = static_cast<const ty::StreamType *>(nodeType)->elemType();
            if (delivered == nullptr)
                continue;
            if (view.stateCount() == 1) {
                if (!delivered->equals(view.stateType(0)))
                    continue;
            } else {
                if (delivered->code() != ty::TypeCode::Tuple)
                    continue;
                const auto *tuple = static_cast<const ty::TupleType *>(delivered);
                if (tuple->size() != view.stateCount())
                    continue;
                bool sameStates = true;
                for (size_t i = 0; i < view.stateCount(); ++i)
                    sameStates = sameStates && tuple->typeAt(i)->equals(view.stateType(i));
                if (!sameStates)
                    continue;
            }
            const auto uses = graph->view().successors(loop, data);
            if (uses.empty()) {
                continue;
            }
            std::vector<GNode> readers;
            bool ok = true;
            for (auto use : uses) {
                const char *why = "ok";
                if (!terminalReader(owner, *graph, use, loop, view, &why)) {
                    ok = false;
                    break;
                }
                readers.push_back(use);
            }
            if (!ok)
                continue;
            plans.push_back({loop, std::move(readers)});
        }
        if (plans.empty())
            continue;
        auto &txn   = session.edit(graph);
        auto &draft = txn.edit();
        for (const auto &plan : plans) {
            auto *type = const_cast<ty::Type *>(graph->node(plan.readers.front())->dataType());
            draft.setNodeDataType(plan.loop, type);
            for (auto reader : plan.readers) {
                for (auto pred : draft.view().predecessors(reader, wait))
                    if (pred != plan.loop)
                        (void)draft.appendOrderDependency(plan.loop, pred);
                draft.takeStatementPlace(reader, plan.loop);
                draft.replaceCompletionRefs(reader, plan.loop);
                rt::replaceValueUsesOnto(txn, reader, plan.loop);
                draft.eraseNode(reader);
            }
        }
        changed = true;
    }
    return changed ? session.commit() : program;
}

} // namespace camel::tiles
