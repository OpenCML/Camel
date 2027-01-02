// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The loop form of a tail-recursive function (`tail_loop.h`). The new graph is written with the
 * same copy `split` uses for the halves of a cut (`Half`): a region's nodes are copied from the
 * function with the parameters the loop carries seeded to the region's own ports, so the condition,
 * the step and the base case are the function's own nodes, not a second reading of them.
 */

#include "tail_loop.h"
#include "camel/graph/graph_view.h"

#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "split_internal.h"

namespace camel::transforms {

namespace {

/// One arm of the `if`: its region and the value it yields.
struct ArmOf {
    uint32_t region      = 0;
    gc_node_ref_t result = rt::kInvalidNodeRef;
    bool present         = false;
};

TailLoop notRewritten(std::string why) {
    TailLoop none;
    none.why = std::move(why);
    return none;
}

/// The plain function a `CALL` node's function input names, when that input is a static function
/// value written in the body (possibly behind a gate): a literal or a top-level function the
/// specialization bound into the copy. A value that arrives as a capture or a parameter is not
/// known here and answers null.
const ::Function *constantFunctionAt(const rt::GCGraph &graph, gc_node_ref_t at) {
    for (int steps = 0; steps < 8; ++steps) {
        const rt::GCNode *node = graph.node(at);
        if (node == nullptr) {
            return nullptr;
        }
        if (node->kind == rt::GCNodeKind::Gate) {
            const auto norm = graph.normInputsOf(at);
            if (norm.empty()) {
                return nullptr;
            }
            at = norm.front();
            continue;
        }
        if (node->kind != rt::GCNodeKind::Data) {
            return nullptr;
        }
        const std::optional<slot_t> constant = graph.view().constantOf(at);
        Type *const type                     = const_cast<Type *>(graph.view().typeOf(at));
        if (!constant.has_value() || type == nullptr || type->code() != TypeCode::Function) {
            return nullptr;
        }
        const ::Function *const value =
            camel::core::rtdata::fromSlot<const ::Function *>(*constant);
        return value != nullptr && value->graph() != nullptr ? value : nullptr;
    }
    return nullptr;
}

} // namespace

TailLoop tailLoopOf(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &function) {
    const camel::graph::GraphView &view = function.view();
    if (program == nullptr || function.funcType() == nullptr) {
        return notRewritten("");
    }
    // A function that never calls itself is not a recursion: nothing to say about it.
    std::vector<gc_node_ref_t> selfCalls;
    for (const camel::graph::NodeRef ref : view.nodes()) {
        if (view.kindOf(ref) == camel::graph::NodeKind::Func &&
            program->calleeOf(program->enclosingTable(function), function, ref) == &function) {
            selfCalls.push_back(ref);
        }
    }
    if (selfCalls.empty()) {
        return notRewritten("");
    }
    if (!function.closureNodes().empty()) {
        return notRewritten("the function reads values it captured");
    }
    // The loop form moves what the function does into regions, and a statement written beside the
    // computation would not move with it: a function with an effect is left as it is.
    if (holdsAStatement(function)) {
        return notRewritten("the function has an effect");
    }
    const gc_node_ref_t exit = valueBehindGates(function, function.exitNodeRef());
    if (exit >= function.nodeCount() || !function.view().isBranchValue(exit)) {
        return notRewritten("the result is not the Join of an `if`");
    }
    const gc_node_ref_t branch   = branchNodeOf(&function, exit);
    const gc_node_ref_t selector = branchConditionOf(&function, exit);
    if (branch == rt::kInvalidNodeRef || selector == rt::kInvalidNodeRef) {
        return notRewritten("the result is not the Join of an `if`");
    }
    std::array<ArmOf, 2> arms{};
    for (uint32_t region = 1; region < function.regionCount(); ++region) {
        const rt::GCRegion *one = function.region(region);
        if (one == nullptr || one->kind != rt::GCRegionKind::Arm || one->owner != branch) {
            continue;
        }
        if (one->index >= arms.size() || arms[one->index].present) {
            return notRewritten("the `if` has more than two arms");
        }
        arms[one->index] = ArmOf{region, one->result, true};
    }
    if (!arms[0].present || !arms[1].present || arms[0].result == rt::kInvalidNodeRef ||
        arms[1].result == rt::kInvalidNodeRef) {
        return notRewritten("the `if` has no two arms with a value each");
    }
    // The calls to the function itself: one, and it is what its arm yields.
    if (selfCalls.size() != 1) {
        return notRewritten("the function does not call itself exactly once");
    }
    const gc_node_ref_t call = selfCalls.front();
    size_t recursive         = arms.size();
    for (size_t i = 0; i < arms.size(); ++i) {
        if (function.nodeRegion(call) == arms[i].region) {
            recursive = i;
        }
    }
    if (recursive == arms.size() || valueBehindGates(function, arms[recursive].result) != call) {
        return notRewritten("the call to itself is not the value its arm yields");
    }
    const size_t base = 1 - recursive;
    // Each parameter: passed on unchanged (an invariant of the loop) or changed (a state).
    const std::span<const gc_node_ref_t> normPorts = function.normPorts();
    const std::span<const gc_node_ref_t> passed    = function.normInputsOf(call);
    if (passed.size() != normPorts.size()) {
        return notRewritten(
            "the call passes a different number of arguments than the function takes");
    }
    const std::vector<gc_node_ref_t> withPorts      = view.ports(camel::graph::PortGroup::Context);
    const std::span<const gc_node_ref_t> withPassed = function.withInputsOf(call);
    if (withPassed.size() != withPorts.size()) {
        return notRewritten("the call passes a different `with` list than the function takes");
    }
    for (size_t i = 0; i < withPorts.size(); ++i) {
        if (withPassed[i] != withPorts[i]) {
            return notRewritten("the call changes a `with` value");
        }
    }
    std::vector<size_t> states;
    for (size_t i = 0; i < normPorts.size(); ++i) {
        if (passed[i] != normPorts[i]) {
            states.push_back(i);
        }
    }
    if (states.empty()) {
        return notRewritten("the call changes no parameter");
    }

    rt::GraphDraftGroup group(context, program);
    const std::string name = "loop_of_" + std::string(function.name());
    const GraphId member   = group.reserve(name, name, function.nameComesFromSource());
    auto &draft            = group.transaction(member).edit();
    draft.setFuncType(function.funcType());
    Half root(draft, &function, program, false);
    if (!addWithPorts(root, view)) {
        return notRewritten("a `with` parameter of the function has no type");
    }
    for (size_t i = 0; i < normPorts.size(); ++i) {
        Type *type               = function.funcType()->normTypeAt(i);
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        root.portOf[i] = port;
    }
    // One copy per region, each seeded with what that region's ports stand for.
    const auto copyInto = [&](Half &half) {
        half.portOf     = root.portOf;
        half.withPortOf = root.withPortOf;
    };
    const auto carryOrigins = [&](const Half &half) {
        for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
            if (half.copyOf[ref] != rt::kInvalidNodeRef && function.node(ref) != nullptr &&
                function.nodeOrigin(ref) != 0) {
                draft.setNodeOrigin(half.copyOf[ref], function.nodeOrigin(ref));
            }
        }
    };
    SplitGraph refusal;
    const auto stop = [&](const char *where) {
        return notRewritten(
            std::string("the ") + where + " cannot be copied: " + refusal.stop.construct + " (" +
            refusal.stop.why + ")");
    };

    std::vector<Type *> stateTypes;
    for (size_t k : states) {
        stateTypes.push_back(function.funcType()->normTypeAt(k));
    }
    Type *loopType = states.size() == 1 ? stateTypes.front()
                                        : static_cast<Type *>(TupleType::create(stateTypes));
    rt::GCLoopBody loopBody{};
    loopBody.kind            = camel::core::LoopKind::While;
    loopBody.iterableForm    = camel::core::LoopIterableForm::Array;
    loopBody.collectionCount = 0;
    const gc_node_ref_t loop = draft.addLoopNode(loopBody, loopType);

    // The condition region: keeps going while the function would recurse.
    const uint32_t condRegion = draft.addRegion(rt::GCRegionKind::LoopCond, 0, loop, 0);
    draft.setInsertRegion(condRegion);
    Half condHalf(draft, &function, program, false);
    copyInto(condHalf);
    condHalf.branchHook    = plainBranchHook(draft, condHalf, &function, program);
    condHalf.inlineCallees = true;
    std::vector<gc_node_ref_t> condPorts;
    for (size_t k : states) {
        Type *type               = function.funcType()->normTypeAt(k);
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        condPorts.push_back(port);
        condHalf.seed(normPorts[k], port);
    }
    if (!condHalf.copyHalf(selector, refusal)) {
        draft.setInsertRegion(0);
        return stop("condition");
    }
    gc_node_ref_t keepGoing = condHalf.copyOf[selector];
    if (recursive == 1) {
        // The `if` takes the first arm when its condition holds, so a function that recurses in the
        // second arm keeps going while the condition does not.
        const gc_node_ref_t negated =
            draft.addOperNode(Type::Bool(), nullptr, camel::core::uri::Not);
        draft.setNormInputs(negated, std::span<const gc_node_ref_t>(&keepGoing, 1));
        keepGoing = negated;
    }
    draft.setInsertRegion(0);
    draft.setRegionPorts(condRegion, condPorts);
    draft.setRegionResult(condRegion, keepGoing);
    carryOrigins(condHalf);

    // The body region: the call's arguments for the parameters that change.
    const uint32_t bodyRegion = draft.addRegion(rt::GCRegionKind::LoopBody, 0, loop, 1);
    draft.setInsertRegion(bodyRegion);
    Half bodyHalf(draft, &function, program, false);
    copyInto(bodyHalf);
    bodyHalf.branchHook    = plainBranchHook(draft, bodyHalf, &function, program);
    bodyHalf.inlineCallees = true;
    std::vector<gc_node_ref_t> bodyPorts;
    for (size_t k : states) {
        Type *type               = function.funcType()->normTypeAt(k);
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        bodyPorts.push_back(port);
        bodyHalf.seed(normPorts[k], port);
    }
    std::vector<gc_node_ref_t> next;
    for (size_t k : states) {
        if (!bodyHalf.copyHalf(passed[k], refusal)) {
            draft.setInsertRegion(0);
            return stop("step");
        }
        next.push_back(bodyHalf.copyOf[passed[k]]);
    }
    const gc_node_ref_t bodyResult =
        states.size() == 1
            ? next.front()
            : fillTuple(draft, loopType, std::span<const gc_node_ref_t>(next.data(), next.size()));
    draft.setInsertRegion(0);
    draft.setRegionPorts(bodyRegion, bodyPorts);
    draft.setRegionResult(bodyRegion, bodyResult);
    carryOrigins(bodyHalf);

    // The loop: it starts from the parameters, runs while the function would recurse, and its
    // value is the state the function stops at.
    std::vector<gc_node_ref_t> starts;
    for (size_t k : states) {
        starts.push_back(root.portOf[k]);
    }
    draft.setNormInputs(loop, std::span<const gc_node_ref_t>(starts.data(), starts.size()));
    const gc_node_ref_t round =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    const std::array<gc_node_ref_t, 3> loopWith{bodyResult, keepGoing, round};
    draft.setWithInputs(loop, std::span<const gc_node_ref_t>(loopWith.data(), loopWith.size()));

    // After the loop: the other arm's value, with the parameters read as the state the loop ended
    // in.
    Half afterHalf(draft, &function, program, false);
    copyInto(afterHalf);
    afterHalf.branchHook    = plainBranchHook(draft, afterHalf, &function, program);
    afterHalf.inlineCallees = true;
    for (size_t at = 0; at < states.size(); ++at) {
        gc_node_ref_t ended = loop;
        if (states.size() > 1) {
            ended = draft.addMemberReadNode(stateTypes[at], static_cast<uint32_t>(at));
            draft.setNormInputs(ended, std::span<const gc_node_ref_t>(&loop, 1));
        }
        afterHalf.seed(normPorts[states[at]], ended);
    }
    if (!afterHalf.copyHalf(arms[base].result, refusal)) {
        return stop("base case");
    }
    const gc_node_ref_t answer = afterHalf.copyOf[arms[base].result];
    carryOrigins(afterHalf);
    draft.setExitNode(answer);
    draft.setOutputNode(answer);
    draft.setReturnNode(answer, rt::GCReturnKind::Self);
    group.encode();
    TailLoop made;
    made.graph      = const_cast<rt::GCGraph *>(group.encoded(member));
    made.program    = rt::ProgramHold(*context, group.program());
    made.states     = states.size();
    made.invariants = normPorts.size() - states.size();
    return made;
}

/// Whether `ref` is inside a repetition's region (a loop round, or a branch arm of one): the
/// places whose cut cannot carry a call and whose helper calls `inlinedLoopHelpersOf` splices.
bool insideRepetitionRegion(const rt::GCGraph &function, gc_node_ref_t ref) {
    for (uint32_t region = function.nodeRegion(ref); region != 0;) {
        const rt::GCRegion *part = function.region(region);
        if (part == nullptr) {
            return false;
        }
        if (rt::isRepetitionRegionKind(part->kind)) {
            return true;
        }
        region = part->parent;
    }
    return false;
}

/// A copy of `function` with its helper calls inlined, for a body that holds a loop: the loop and
/// its regions are copied whole (`cloneRuntimeGraphWhole`) and each call in a repetition region
/// whose callee is a plain function -- direct, or through a written function value -- is replaced
/// by the helper's copied body in the call's own region (`Half::inlineCall`). Unlike a branch arm,
/// a loop round is a region of its own whose graph cannot carry a call into the cut, so the call
/// has to be gone from the round before the lift reads it. A call outside every repetition keeps
/// its place: the cut reads a straight-line call as it is (`myfold`'s `last_or` after its loop).
TailLoop inlinedLoopHelpersOf(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &function) {
    rt::RuntimeGraphDraftSession session(context, program, const_cast<rt::GCGraph *>(&function));
    rt::GraphDraftGroup group(context, program);
    const std::string name            = function.name();
    const GraphId member              = group.reserve(name, name, function.nameComesFromSource());
    rt::GraphTransaction &transaction = group.transaction(member);
    const rt::DraftGraphCloneResult cloned = rt::cloneRuntimeGraphWhole(transaction, &function);
    if (cloned.exitNode == rt::kInvalidNodeRef) {
        return notRewritten("");
    }
    auto &draft = transaction.edit();
    draft.setFuncType(function.funcType());
    draft.setDeclarationFacts(function.declarationFacts());
    bool inlinedAny = false;
    for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
        const rt::GCNode *face = function.node(ref);
        if (face == nullptr ||
            (face->kind != rt::GCNodeKind::Func && face->kind != rt::GCNodeKind::Call) ||
            ref >= cloned.sourceToCloned.size()) {
            continue;
        }
        const gc_node_ref_t call = cloned.sourceToCloned[ref];
        if (call == rt::kInvalidNodeRef || !draft.alive(call)) {
            continue;
        }
        if (!insideRepetitionRegion(function, ref)) {
            continue;
        }
        // A call through a function value the body holds as a static function is the same
        // arithmetic as a direct call of that function: resolve its code and copy it in. A
        // function value that is a runtime parameter is left for the cut to refuse by name.
        const rt::GCGraph *calleeGraph = nullptr;
        if (face->kind == rt::GCNodeKind::Call) {
            const auto with = function.withInputsOf(ref);
            if (with.empty()) {
                continue;
            }
            const ::Function *const known = constantFunctionAt(function, with.front());
            if (known == nullptr || known->graph() == nullptr) {
                continue;
            }
            calleeGraph = program->graph(known->graph()->id());
            if (calleeGraph == nullptr) {
                calleeGraph = known->graph();
            }
        }
        const auto actuals = draft.normInputsOf(call);
        std::vector<gc_node_ref_t> inputs(actuals.begin(), actuals.end());
        Half splice(draft, &function, program, false);
        splice.inlineCallees = true;
        draft.setInsertRegion(draft.nodeRegion(call));
        if (!splice.inlineCall(ref, inputs, calleeGraph) ||
            splice.copyOf[ref] == rt::kInvalidNodeRef) {
            draft.setInsertRegion(0);
            continue;
        }
        const gc_node_ref_t result = splice.copyOf[ref];
        draft.setInsertRegion(0);
        draft.replaceAllValueUses(call, result);
        draft.eraseNode(call);
        inlinedAny = true;
    }
    if (!inlinedAny) {
        return notRewritten("");
    }
    group.adopt(session.work());
    group.encode();
    TailLoop made;
    made.graph   = const_cast<rt::GCGraph *>(group.encoded(member));
    made.program = rt::ProgramHold(*context, group.program());
    return made;
}

TailLoop inlinedHelpersOf(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &function) {
    if (program == nullptr || function.funcType() == nullptr || !function.closureNodes().empty()) {
        return notRewritten("");
    }
    // A body with a branch has an arm that cannot hold a call, and a loop round is a region whose
    // cut cannot carry one either: a straight-line body keeps its calls, which the cut of the body
    // reads as they are. The branch body copies the function through `Half`; the loop body is
    // copied whole and the calls are spliced into their own regions.
    bool hasBranch         = false;
    bool hasLoop           = false;
    bool hasCall           = false;
    bool hasRepetitionCall = false;
    for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
        const rt::GCNode *face = function.node(ref);
        if (face == nullptr) {
            continue;
        }
        if (waitsOnAStatement(function, ref)) {
            return notRewritten("");
        }
        hasBranch = hasBranch || function.view().isBranchValue(ref);
        hasLoop   = hasLoop || face->kind == rt::GCNodeKind::Loop;
        const bool call =
            face->kind == rt::GCNodeKind::Call ||
            (face->kind == rt::GCNodeKind::Func &&
             program->calleeOf(program->enclosingTable(function), function, ref) != &function);
        hasCall           = hasCall || call;
        hasRepetitionCall = hasRepetitionCall || (call && insideRepetitionRegion(function, ref));
    }
    if (!hasCall) {
        return notRewritten("");
    }
    if (hasLoop) {
        if (!hasRepetitionCall) {
            return notRewritten("");
        }
        return inlinedLoopHelpersOf(context, program, function);
    }
    if (!hasBranch) {
        return notRewritten("");
    }
    const camel::graph::GraphView &view = function.view();
    rt::GraphDraftGroup group(context, program);
    const std::string name = function.name();
    const GraphId member   = group.reserve(name, name, function.nameComesFromSource());
    auto &draft            = group.transaction(member).edit();
    draft.setFuncType(function.funcType());
    Half root(draft, &function, program, false);
    if (!addWithPorts(root, view)) {
        return notRewritten("");
    }
    const std::span<const gc_node_ref_t> normPorts = function.normPorts();
    for (size_t i = 0; i < normPorts.size(); ++i) {
        Type *type               = function.funcType()->normTypeAt(i);
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        root.portOf[i] = port;
    }
    root.branchHook    = plainBranchHook(draft, root, &function, program);
    root.inlineCallees = true;
    SplitGraph refusal;
    const gc_node_ref_t exit = valueBehindGates(function, function.exitNodeRef());
    if (exit >= function.nodeCount() || !root.copyHalf(exit, refusal) ||
        root.copyOf[exit] == rt::kInvalidNodeRef || root.inlined == 0) {
        return notRewritten("");
    }
    const gc_node_ref_t answer = root.copyOf[exit];
    draft.setExitNode(answer);
    draft.setOutputNode(answer);
    draft.setReturnNode(answer, rt::GCReturnKind::Self);
    group.encode();
    TailLoop made;
    made.graph   = const_cast<rt::GCGraph *>(group.encoded(member));
    made.program = rt::ProgramHold(*context, group.program());
    return made;
}

} // namespace camel::transforms
