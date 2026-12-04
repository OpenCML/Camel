// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Carry an already-demanded resident input through an immutable recursive argument.

#include "tiles/internal/resident_capture.h"

#include "camel/core/mm/gen.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "tiles/internal/graph_values.h"
#include "tiles/internal/placement.h"
#include "camel/passes/opt/inline.h"
#include "camel/runtime/draft_session.h"
#include "graph/graph_view.h"
#include "tiles/device.h"
#include "tiles/internal/closure_targets.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <vector>

namespace camel::tiles {
namespace {
namespace rt = runtime;
using Node   = rt::gc_node_ref_t;
using Kind   = rt::GCNodeKind;
using Group  = camel::graph::PortGroup;

// A call that merely orders its predecessor need not demand it. Follow only inputs whose
// value is required on this path, stopping before another conditional activation.
bool demands(const rt::GCGraph &graph, Node user, Node sought) {
    if (graph.nodeRegion(user) != graph.nodeRegion(sought))
        return false;
    std::vector<bool> seen(graph.nodeCount());
    std::vector<Node> pending{user};
    while (!pending.empty()) {
        auto node = pending.back();
        pending.pop_back();
        if (node == sought)
            return true;
        if (seen[node] || graph.nodeRegion(node) != graph.nodeRegion(user))
            continue;
        seen[node]      = true;
        const auto kind = graph.node(node)->kind;
        if (kind == Kind::Brch || kind == Kind::Loop || kind == Kind::Each)
            continue;
        for (const auto inputs :
             {graph.normInputsOf(node), graph.withInputsOf(node), graph.syncInputsOf(node)})
            pending.insert(pending.end(), inputs.begin(), inputs.end());
    }
    return false;
}

// A BIND with no possible invocation cannot observe the input. Reject any other
// capture: a called closure could make a host read through that input on a later trip.
std::optional<std::pair<Node, size_t>> consumer(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &graph,
    Node parameter, Node except = rt::kInvalidNodeRef) {
    for (auto user : graph.view().users(parameter, Group::Context)) {
        if (graph.node(user)->kind != Kind::Bind)
            return {};
        const auto *target = program.graph(graph.calleeIdOf(user));
        if (!target || !targets.uninvoked(*target))
            return {};
    }
    std::optional<std::pair<Node, size_t>> result;
    for (auto user : graph.view().users(parameter, Group::Normal)) {
        if (user == except)
            continue;
        const auto inputs = graph.normInputsOf(user);
        const auto match  = std::ranges::find(inputs, parameter);
        if (result || match == inputs.end() || std::ranges::count(inputs, parameter) != 1)
            return {};
        result = {user, static_cast<size_t>(match - inputs.begin())};
    }
    return result;
}

struct Use {
    const rt::GCGraph *graph;
    Node node;
    size_t ordinal;
};

std::vector<Use> pathToRetain(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &owner,
    Node parameter, Node recur, core::OperId retain) {
    const rt::GCGraph *graph = &owner;
    std::set<const rt::GCGraph *> visited;
    std::vector<Use> path;
    while (visited.insert(graph).second) {
        const bool outer = graph == &owner;
        const auto use =
            consumer(program, targets, *graph, parameter, outer ? recur : rt::kInvalidNodeRef);
        if (!use)
            return {};
        const auto [node, ordinal] = *use;
        if (!demands(*graph, outer ? recur : graph->returnNodeRef(), node))
            return {};
        path.push_back({graph, node, ordinal});
        if (graph->node(node)->kind == Kind::Oper &&
            graph->nodeBodyAs<rt::GCOperBody>(node)->oper == retain)
            return path;
        // A captured constant function can become a direct call only once its owner
        // has been inlined. The splice still has to resolve that actual carrier.
        const auto *callee = targets.at(*graph, node);
        if (!callee || ordinal >= callee->normPorts().size() || targets.escapes(*callee) ||
            targets.callers(*callee).size() != 1)
            return {};
        graph     = callee;
        parameter = graph->normPorts()[ordinal];
    }
    return {};
}

// The inliner may gate a formal behind an earlier fault or effect. Read through that
// gate to identify its value; the retain in the splice still consumes the gate itself.
bool carriesArgument(const rt::GraphDraft &draft, Node value, Node argument) {
    while (value != argument && value != rt::kInvalidNodeRef &&
           draft.header(value)->kind == Kind::Gate)
        value = rt::forwardedInputOf(draft, value);
    return value == argument;
}

bool exposeRetain(
    rt::RuntimeGraphDraftSession &session, rt::GraphTransaction &txn, const std::vector<Use> &path,
    Node parameter, Node recur, size_t ordinal) {
    auto &draft = txn.edit();
    auto node   = path.front().node;
    for (size_t i = 1; i < path.size(); ++i) {
        if (draft.header(node)->kind == Kind::Call) {
            const auto callee = draft.withInputsOf(node).front();
            if (!rt::devirtualizeStaticCallInDraft(session, txn, node))
                return false;
            // A sole function constant used as the former callee would otherwise keep
            // the whole unspliced function DAG in the program through its data slot.
            if (draft.header(callee)->kind == Kind::Data && draft.normUsersOf(callee).empty() &&
                draft.withUsersOf(callee).empty() && draft.syncUsersOf(callee).empty() &&
                draft.orderUsersOf(callee).empty())
                draft.eraseNode(callee);
        }
        const auto start = draft.nodeSlotCount();
        if (!passes::opt::inlineCallInOrder(session, txn, node))
            return false;
        const auto &expected = path[i];
        node                 = rt::kInvalidNodeRef;
        for (Node copy = static_cast<Node>(start); copy < draft.nodeSlotCount(); ++copy) {
            if (!draft.alive(copy) ||
                draft.header(copy)->kind != expected.graph->node(expected.node)->kind)
                continue;
            if (draft.header(copy)->kind == Kind::Oper &&
                draft.view().operatorOf(copy) != expected.graph->view().operatorOf(expected.node))
                continue;
            const auto args = draft.normInputsOf(copy);
            if (expected.ordinal >= args.size() ||
                !carriesArgument(draft, args[expected.ordinal], parameter) ||
                draft.nodeOrigin(copy) != expected.graph->nodeOrigin(expected.node))
                continue;
            if (node != rt::kInvalidNodeRef)
                return false;
            node = copy;
        }
        if (node == rt::kInvalidNodeRef)
            return false;
    }
    auto args = draft.normInputsOf(recur);
    std::vector<Node> carried(args.begin(), args.end());
    carried[ordinal] = node;
    draft.setNormInputs(recur, carried);
    return true;
}
} // namespace

const runtime::Program *carryRecursiveResidentInputs(
    core::context::Context &context, const runtime::Program *program, core::OperId retain) {
    if (!program || !program->root())
        return program;
    core::mm::NoCollectionScope noCollection;
    rt::RuntimeGraphDraftSession session(context.shared_from_this(), program);
    std::optional<ClosureTargets> targets;
    bool changed = false;
    for (auto *graph : session.collectReachableRuntimeGraphs())
        for (auto recur : rt::liveNodesOf(*graph)) {
            if (graph->node(recur)->kind != Kind::Func || program->calleeOf(*graph, recur) != graph)
                continue;
            const auto parameters = graph->normPorts();
            const auto arguments  = graph->normInputsOf(recur);
            if (parameters.size() != arguments.size())
                continue;
            for (size_t i = 0; i < parameters.size(); ++i) {
                const auto parameter = parameters[i];
                if (arguments[i] != parameter ||
                    !deviceArrayType(graph->node(parameter)->dataType()) ||
                    std::ranges::count(arguments, parameter) != 1)
                    continue;
                if (!targets)
                    targets.emplace(
                        *program,
                        *program->root(),
                        ClosureTargetScope::GraphDependencies);
                const auto path =
                    pathToRetain(*program, *targets, *graph, parameter, recur, retain);
                if (path.empty() || mayWriteCapturedObjects(*program, *targets, *graph))
                    continue;
                // A partial splice is private to this transaction. On refusal, return the
                // input program with its original calls and observations intact.
                if (!exposeRetain(session, session.edit(graph), path, parameter, recur, i))
                    return program;
                changed = true;
                break;
            }
        }
    return changed ? session.commit() : program;
}

namespace {
using Type = core::type::Type;
using StructType = core::type::StructType;
using TupleType = core::type::TupleType;

struct CarriedField {
    size_t member;
    Node retained;
    std::vector<Node> projections;
};

struct CarriedAggregate {
    Node source;
    std::vector<CarriedField> fields;
};

struct CarriedArray {
    Node source;
    Node retained;
    size_t argument;
};

struct LoopCarry {
    Node call;
    const rt::GCGraph *callee;
    std::vector<CarriedAggregate> inputs;
    std::vector<CarriedArray> arrays;
    std::vector<Node> scalarRetains;
};

bool immutableLoopInput(const rt::GCGraph &graph, Node source) {
    const auto *signature = graph.funcType();
    const auto formals = graph.normPorts();
    const auto position = std::ranges::find(formals, source);
    return signature && position != formals.end() &&
           !signature->normIsVarAt(static_cast<size_t>(position - formals.begin()));
}

bool writesLoopInputs(
    const rt::Program &program, const rt::GCGraph &graph, const rt::LoopView &loop) {
    using namespace core::sem;
    for (const auto ref : loop.regionNodes())
        for (const auto &access : rt::resourcesOf(program, graph, ref).accesses) {
            const auto cls = access.resource.cls;
            if (writes(access.mode) &&
                (cls == ResourceClass::Variable || cls == ResourceClass::Object ||
                 cls == ResourceClass::Foreign || cls == ResourceClass::Handle ||
                 cls == ResourceClass::Unknown))
                return true;
        }
    return false;
}

std::optional<LoopCarry> carryForCall(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &graph,
    const rt::LoopView &loop, Node call, std::span<const Node> external, core::OperId retain) {
    if (graph.node(call)->kind != Kind::Func || graph.nodeRegion(call) != loop.bodyRegion() ||
        placementOf(graph.view(), call).fact == "cpu" || !graph.withInputsOf(call).empty() ||
        !demands(graph, loop.bodyResult(), call))
        return {};
    const auto *callee = program.calleeOf(graph, call);
    if (!callee || callee == &graph || targets.at(graph, call) != callee || targets.escapes(*callee))
        return {};
    const auto calls = targets.callers(*callee);
    if (calls.size() != 1 || calls.front().graph != &graph || calls.front().call != call)
        return {};
    const auto returned = callee->returnNodeRef();
    if (returned == rt::kInvalidNodeRef || returned != callee->exitNodeRef() ||
        returned != callee->outputNodeRef() || callee->nodeRegion(returned) != 0 ||
        mayWriteCapturedObjects(program, targets, *callee))
        return {};
    // A private widened function cannot leave a function value with its old signature.
    for (auto *owner : rt::collectReachableGraphs(program, program.root()))
        for (auto id : rt::liveNodesOf(*owner))
            if ((owner->node(id)->kind == Kind::Data &&
                 owner->staticFunctionGraphOf(id).graph == callee->id()) ||
                (owner->node(id)->kind == Kind::Bind && owner->calleeIdOf(id) == callee->id()))
                return {};

    const auto &view = graph.view();
    const auto arguments = graph.normInputsOf(call);
    const auto parameters = callee->normPorts();
    if (arguments.size() != parameters.size())
        return {};
    const auto demandedRetain = [&](const rt::GCGraph &owner, Node parameter) -> std::optional<Node> {
        const auto use = consumer(program, targets, owner, parameter);
        if (!use || use->second != 0 || owner.node(use->first)->kind != Kind::Oper ||
            owner.nodeRegion(use->first) != 0 || !owner.withInputsOf(use->first).empty() ||
            owner.nodeBodyAs<rt::GCOperBody>(use->first)->oper != retain ||
            !demands(owner, returned, use->first))
            return {};
        return use->first;
    };
    const auto *signature = callee->funcType();
    const bool scalarCache = signature && !signature->isOpen() && !signature->hasRest() &&
                             !signature->hasWithRest() && !signature->hasConstas() &&
                             !signature->varParamCount() && !signature->withTypesCount() &&
                             signature->normTypesCount() == parameters.size() &&
                             callee->closureNodes().empty();
    LoopCarry result{.call = call, .callee = callee};
    for (size_t i = 0; i < arguments.size(); ++i) {
        const auto arg = arguments[i];
        auto *argType = graph.node(arg)->dataType();
        if ((deviceArrayType(argType) || deviceScalarDType(argType)) &&
            std::ranges::find(external, arg) != external.end()) {
            const auto origin = rt::originOf(program, graph, arg);
            if (callee->funcType()->normIsVarAt(i) ||
                (origin.kind == rt::ValueOrigin::Kind::Port && !immutableLoopInput(graph, origin.node)))
                return {};
            // The loop already depends on this exact external SSA value. Keeping
            // it in the initial state does not move its producer into or out of an arm.
            if (const auto retained = demandedRetain(*callee, parameters[i])) {
                auto *retainedType = callee->node(*retained)->dataType();
                if (deviceArrayType(argType) && retainedType == argType)
                    result.arrays.push_back({arg, *retained, i});
                if (scalarCache && deviceScalarDType(argType))
                    if (const auto *device = asDeviceType(retainedType);
                        device && device->hostType() == argType)
                        result.scalarRetains.push_back(*retained);
            }
            continue;
        }
        const auto member = rt::memberReadOf(graph, arg);
        if (!member || member->kind != rt::MemberKind::StructKey ||
            std::ranges::find(external, member->value) == external.end())
            continue;
        auto *sourceType = graph.node(member->value)->dataType();
        if (sourceType->code() != core::type::TypeCode::Struct)
            continue;
        const auto field = static_cast<StructType *>(sourceType)->findField(member->key);
        if (!field)
            continue;
        auto *fieldType = static_cast<StructType *>(sourceType)->typeAt(*field);
        if (!deviceArrayType(fieldType))
            continue;
        if (!immutableLoopInput(graph, member->value) || callee->funcType()->normIsVarAt(i) ||
            graph.nodeRegion(arg) != loop.bodyRegion() ||
            view.users(arg, Group::Normal).size() != 1 ||
            std::ranges::count(arguments, arg) != 1 ||
            !view.users(arg, Group::Context).empty() ||
            !view.predecessors(arg, camel::graph::EdgeKind::Wait).empty())
            return {};
        const auto retained = demandedRetain(*callee, parameters[i]);
        if (!retained || callee->node(*retained)->dataType() != fieldType)
            continue;
        auto input = std::ranges::find(result.inputs, member->value, &CarriedAggregate::source);
        if (input == result.inputs.end()) {
            result.inputs.push_back({member->value, {}});
            input = std::prev(result.inputs.end());
        }
        auto fieldInput = std::ranges::find(input->fields, *field, &CarriedField::member);
        if (fieldInput == input->fields.end()) {
            input->fields.push_back({*field, *retained, {arg}});
        } else {
            // Two private projections of the same immutable field can share either
            // existing retain. Neither original retain is removed from its activation.
            fieldInput->projections.push_back(arg);
        }
    }
    if (result.inputs.empty() && result.arrays.empty() && result.scalarRetains.empty())
        return {};
    return result;
}

std::optional<LoopCarry> loopCarryOf(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &graph,
    const rt::LoopView &loop, core::OperId retain) {
    if (loop.kind() != core::LoopKind::While || !loop.stateCount() || loop.collectionCount() ||
        writesLoopInputs(program, graph, loop))
        return {};
    for (auto region = graph.nodeRegion(loop.node()); region; region = graph.region(region)->parent) {
        const auto kind = graph.region(region)->kind;
        if (kind == rt::GCRegionKind::EachBody || kind == rt::GCRegionKind::EachCond)
            return {};
    }
    const auto external = loop.externalInputs();
    for (const auto call : loop.regionNodes())
        if (auto carry = carryForCall(program, targets, graph, loop, call, external, retain))
            return carry;
    return {};
}

Node loopCarryField(rt::GraphDraft &draft, Type *type, size_t field) {
    return draft.addMemberReadNode(type, static_cast<uint32_t>(field), draft.allocateRuntimeSlot(type));
}

void retypeLoopCarryNode(rt::GraphDraft &draft, Node node, Type *type) {
    draft.setNodeDataType(node, type);
    draft.setNodeDataIndex(node, draft.allocateRuntimeSlot(type));
}

void applyLoopCarry(
    rt::RuntimeGraphDraftSession &session, rt::GCGraph &graph,
    const rt::LoopView &loop, const LoopCarry &carry) {
    auto &callee = session.edit(const_cast<rt::GCGraph *>(carry.callee)).edit();
    rt::GraphDraft::NamedEdit calleeEdit(callee, rt::EditKind::Outline);
    auto &draft = session.edit(&graph).edit();
    rt::GraphDraft::NamedEdit loopEdit(draft, rt::EditKind::Outline);

    // All exports are already demanded by the callee's return in this activation.
    std::vector<Node> captured{carry.callee->returnNodeRef()};
    for (const auto &input : carry.inputs)
        for (const auto &field : input.fields)
            captured.push_back(field.retained);
    for (const auto &array : carry.arrays)
        captured.push_back(array.retained);
    captured.insert(captured.end(), carry.scalarRetains.begin(), carry.scalarRetains.end());
    const auto packet = packGraphTuple(callee, captured);
    auto *callType = callee.header(packet)->dataType;
    std::vector<TupleType *> cacheTypes;
    const auto *signature = carry.callee->funcType();
    if (carry.scalarRetains.empty()) {
        callee.setFuncType(signature->withExitType(callType));
    } else {
        core::type::FunctionTypeFactory widened;
        widened.setExitType(callType);
        widened.setResources(signature->resources());
        widened.setHasCompileInfo(signature->hasArgNames());
        for (size_t i = 0; i < signature->normTypesCount(); ++i)
            widened.addNormArg(
                signature->hasArgNames() ? std::string(signature->argNameAt(i)) : std::string{},
                signature->normTypeAt(i), signature->normIsVarAt(i));
        for (const auto retained : carry.scalarRetains) {
            auto *type = TupleType::nullable(carry.callee->node(retained)->dataType());
            cacheTypes.push_back(type);
            const auto cache = callee.addPortNode(type, callee.allocateRuntimeSlot(type));
            callee.appendNormPort(cache);
            callee.setWithInputs(retained, std::span(&cache, 1));
            widened.addNormArg("__resident_scalar_" + std::to_string(cacheTypes.size()), type, false);
        }
        callee.setFuncType(widened.build());
    }
    callee.setReturnNode(packet, carry.callee->returnKind());
    callee.setOutputNode(packet);
    callee.setExitNode(packet);

    const auto addStatePort = [&](uint32_t region, Type *type) {
        const auto existing = draft.regionPortsOf(region);
        std::vector<Node> ports(existing.begin(), existing.end());
        draft.setInsertRegion(region);
        const auto port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        ports.push_back(port);
        draft.setRegionPorts(region, ports);
        return port;
    };
    draft.setInsertRegion(loop.bodyRegion());
    auto *originalCallType = graph.node(carry.call)->dataType();
    const auto callResult = loopCarryField(draft, originalCallType, 0);
    draft.setNodeOrigin(callResult, graph.nodeOrigin(carry.call));
    draft.replaceAllValueUses(carry.call, callResult);
    retypeLoopCarryNode(draft, carry.call, callType);
    draft.setNormInputs(callResult, std::span(&carry.call, 1));

    // Keep the old body's value dependency, including a GATE's synchronous predecessors.
    const auto previousBody = loop.bodyResult() == carry.call ? callResult : loop.bodyResult();
    std::vector<Node> following;
    for (size_t i = 0; i < loop.stateCount(); ++i) {
        if (!loop.nextStateIsTuple()) {
            following.push_back(previousBody);
            continue;
        }
        const auto field = loopCarryField(draft, loop.stateType(i), loop.bodyStateResultIndex(i));
        draft.setNormInputs(field, std::span(&previousBody, 1));
        following.push_back(field);
    }
    size_t exportIndex = 1;
    const auto node = loop.node();
    const auto previousNorm = graph.normInputsOf(node);
    std::vector<Node> starts(previousNorm.begin(), previousNorm.end());
    for (const auto &input : carry.inputs) {
        auto *type = graph.node(input.source)->dataType();
        starts.push_back(input.source);
        addStatePort(loop.condRegion(), type);
        const auto bodyInput = addStatePort(loop.bodyRegion(), type);
        std::vector<Node> values;
        std::vector<rt::gc_slot_idx_t> slots;
        for (const auto &field : input.fields) {
            for (const auto projection : field.projections)
                draft.setNormInputs(projection, std::span(&bodyInput, 1));
            auto *fieldType = carry.callee->node(field.retained)->dataType();
            const auto placed = loopCarryField(draft, fieldType, exportIndex++);
            draft.setNormInputs(placed, std::span(&carry.call, 1));
            slots.push_back(static_cast<rt::gc_slot_idx_t>(field.member));
            values.push_back(placed);
        }
        // Unselected fields still use the previous aggregate. The only initial value
        // is the original host aggregate; there is no projection or transfer at entry.
        following.push_back(draft.addConstruction(
            type, bodyInput, values, slots, draft.allocateRuntimeSlot(type)));
    }
    if (!carry.arrays.empty() || !carry.scalarRetains.empty()) {
        const auto arguments = draft.normInputsOf(carry.call);
        std::vector<Node> changed(arguments.begin(), arguments.end());
        for (const auto &array : carry.arrays) {
            auto *type = graph.node(array.source)->dataType();
            starts.push_back(array.source);
            addStatePort(loop.condRegion(), type);
            changed[array.argument] = addStatePort(loop.bodyRegion(), type);
            const auto placed = loopCarryField(draft, type, exportIndex++);
            draft.setNormInputs(placed, std::span(&carry.call, 1));
            following.push_back(placed);
        }
        for (size_t i = 0; i < carry.scalarRetains.size(); ++i) {
            auto *type = cacheTypes[i];
            starts.push_back(draft.materializeStaticValue(NullSlot, type));
            addStatePort(loop.condRegion(), type);
            changed.push_back(addStatePort(loop.bodyRegion(), type));
            const auto placed = loopCarryField(draft, type->payloadType(), exportIndex++);
            draft.setNormInputs(placed, std::span(&carry.call, 1));
            following.push_back(packGraphAggregate(draft, type, std::span(&placed, 1)));
        }
        draft.setNormInputs(carry.call, changed);
    }
    const auto bodyResult = packGraphTuple(draft, following);
    auto *loopType = draft.header(bodyResult)->dataType;
    draft.setRegionResult(loop.bodyRegion(), bodyResult);
    const auto previousWith = graph.withInputsOf(node);
    std::vector<Node> with(previousWith.begin(), previousWith.end());
    with.front() = bodyResult;
    draft.setWithInputs(node, with);
    draft.setNormInputs(node, starts);

    // Restore the original value layout at the old uses, before connecting the new projections.
    draft.setInsertRegion(graph.nodeRegion(node));
    std::vector<Node> ended;
    for (size_t i = 0; i < loop.stateCount(); ++i)
        ended.push_back(loopCarryField(draft, loop.stateType(i), loop.stateValueIndex(i)));
    const auto originalResult = loop.valueIsTuple()
                                    ? packGraphAggregate(draft, loop.valueType(), ended)
                                    : ended.front();
    draft.setNodeOrigin(originalResult, graph.nodeOrigin(node));
    draft.replaceAllValueUses(node, originalResult);
    draft.replaceCompletionRefs(node, originalResult);
    retypeLoopCarryNode(draft, node, loopType);
    for (const auto field : ended)
        draft.setNormInputs(field, std::span(&node, 1));
}

const rt::Program *carryOneWhile(
    core::context::Context &context, const rt::Program &program, core::OperId retain) {
    const ClosureTargets targets(program, *program.root(), ClosureTargetScope::GraphDependencies);
    rt::RuntimeGraphDraftSession session(context.shared_from_this(), &program);
    for (auto *graph : session.collectReachableRuntimeGraphs())
        for (const auto node : rt::liveNodesOf(*graph)) {
            if (graph->node(node)->kind != Kind::Loop)
                continue;
            const rt::LoopView loop(*graph, node);
            if (const auto carry = loopCarryOf(program, targets, *graph, loop, retain)) {
                applyLoopCarry(session, *graph, loop, *carry);
                return session.commit();
            }
        }
    return nullptr;
}
} // namespace

const rt::Program *carryWhileResidentInputs(
    core::context::Context &context, const rt::Program *program, core::OperId retain) {
    if (!program || !program->root())
        return program;
    core::mm::NoCollectionScope noCollection;
    size_t available = 0;
    for (auto *graph : rt::collectReachableGraphs(*program, program->root()))
        for (const auto node : rt::liveNodesOf(*graph))
            if (graph->node(node)->kind == Kind::Oper &&
                graph->nodeBodyAs<rt::GCOperBody>(node)->oper == retain)
                ++available;
    // Each rewrite carries at least one existing retain and rebinds its unique
    // caller's operand to an internal loop port, so that retain cannot be selected
    // again. Recompute the proof after each commit, where node ids and types change.
    rt::ProgramHold current(context, program);
    for (size_t i = 0; i < available; ++i) {
        const auto *next = carryOneWhile(context, *current, retain);
        if (!next)
            break;
        current = rt::ProgramHold(context, next);
    }
    return current.get();
}
} // namespace camel::tiles
