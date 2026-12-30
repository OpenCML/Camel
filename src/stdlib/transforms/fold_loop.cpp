// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A left fold as a loop (`fold_loop.h`). The new graph is written with the same copy `split` uses
 * for the halves of a cut (`Half`), the way `tail_loop.cpp` writes the loop form of a recursion:
 * the function's own nodes are copied with the fold's node standing for the loop, so everything
 * around the fold is the function's, not a second reading of it.
 */

#include "fold_loop.h"

#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "split_internal.h"

namespace camel::transforms {

namespace {

FoldLoop notRewritten(std::string why) {
    FoldLoop none;
    none.why = std::move(why);
    return none;
}

// The library's `fold` over an array, as an instance the program made for its callback: the graph
// the call names is `prelude::fold<...>`, and the call hands it the array, the function and the
// first value.
constexpr const char *kFoldInstancePrefix = "prelude::fold<";

} // namespace

FoldLoop foldLoopOf(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &function) {
    if (program == nullptr || function.funcType() == nullptr) {
        return notRewritten("");
    }
    // The first fold the function holds.
    gc_node_ref_t fold = rt::kInvalidNodeRef;
    for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
        const rt::GCNode *node = function.node(ref);
        if (node == nullptr || node->kind != rt::GCNodeKind::Func) {
            continue;
        }
        const rt::GCGraph *named =
            program->calleeOf(program->enclosingTable(function), function, ref);
        if (named != nullptr && named->name().rfind(kFoldInstancePrefix, 0) == 0) {
            fold = ref;
            break;
        }
    }
    if (fold == rt::kInvalidNodeRef) {
        return notRewritten("");
    }
    if (!function.closureNodes().empty()) {
        return notRewritten("the function reads values it captured");
    }
    // The loop form moves the fold into a region, and a statement written beside the computation
    // would not move with it: a function with an effect is left as it is.
    if (holdsAStatement(function)) {
        return notRewritten("the function has an effect");
    }
    const std::span<const gc_node_ref_t> sequences = function.normInputsOf(fold);
    const std::span<const gc_node_ref_t> handed    = function.withInputsOf(fold);
    if (sequences.size() != 1 || handed.size() != 2) {
        return notRewritten("the fold does not take one sequence, a function and a first value");
    }
    const gc_node_ref_t sequence = sequences[0];
    const gc_node_ref_t step     = handed[0];
    const gc_node_ref_t initial  = handed[1];
    // The function the fold calls is written where the fold is: a function value constant of its
    // own, with nothing it captures.
    const rt::GCNode *stepNode = step < function.nodeCount() ? function.node(step) : nullptr;
    if (stepNode == nullptr || stepNode->kind != rt::GCNodeKind::Data) {
        return notRewritten("the fold's function is not a function value written there");
    }
    const std::span<const slot_t> slots = function.staticSlots();
    const std::ptrdiff_t at             = -static_cast<std::ptrdiff_t>(stepNode->dataIndex);
    if (at <= 0 || static_cast<size_t>(at) >= slots.size()) {
        return notRewritten("the fold's function is not a function value written there");
    }
    const auto *stepFunction = camel::core::rtdata::fromSlot<const ::Function *>(slots[at]);
    if (stepFunction == nullptr ||
        (stepFunction->tuple() != nullptr && stepFunction->tuple()->size() != 0)) {
        return notRewritten("the fold's function captures values");
    }
    const GraphId calleeId =
        stepFunction->graph() != nullptr ? stepFunction->graph()->id() : GraphId::Invalid;
    const rt::GCGraph *callee = rt::isValid(calleeId) ? program->graph(calleeId) : nullptr;
    if (callee == nullptr || !callee->closureNodes().empty() || callee->normPorts().size() != 2 ||
        !callee->view().ports(camel::graph::PortGroup::Context).empty()) {
        return notRewritten("the fold's function does not take an accumulator and an element");
    }
    if (holdsAStatement(*callee)) {
        return notRewritten("the fold's function has an effect");
    }
    Type *stateType    = function.node(fold)->dataType();
    Type *sequenceType = function.node(sequence)->dataType();
    if (stateType == nullptr || sequenceType == nullptr ||
        sequenceType->code() != camel::core::type::TypeCode::Array) {
        return notRewritten("the fold's sequence is not an array");
    }
    Type *elementType = tt::as_ptr<ArrayType>(sequenceType)->elemType();
    if (elementType == nullptr) {
        return notRewritten("the fold's sequence has no element type");
    }

    const camel::graph::GraphView &view            = function.view();
    const std::span<const gc_node_ref_t> normPorts = function.normPorts();
    rt::GraphDraftGroup group(context, program);
    const std::string name = "fold_of_" + std::string(function.name());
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
    SplitGraph refusal;
    const auto stop = [&](const char *where) {
        return notRewritten(
            std::string("the ") + where + " cannot be copied: " + refusal.stop.construct + " (" +
            refusal.stop.why + ")");
    };

    // What the loop starts from: the sequence and the first value, as the function computes them.
    if (!root.copyHalf(sequence, refusal)) {
        return stop("sequence");
    }
    if (!root.copyHalf(initial, refusal)) {
        return stop("first value");
    }

    rt::GCLoopBody loopBody{};
    loopBody.kind            = camel::core::LoopKind::For;
    loopBody.iterableForm    = camel::core::LoopIterableForm::Array;
    loopBody.collectionCount = 0;
    const gc_node_ref_t loop = draft.addLoopNode(loopBody, stateType);

    // The body region: the round's element and the state in, `f(state, element)` out.
    const uint32_t bodyRegion = draft.addRegion(rt::GCRegionKind::LoopBody, 0, loop, 1);
    draft.setInsertRegion(bodyRegion);
    const gc_node_ref_t elementPort =
        draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
    const gc_node_ref_t statePort =
        draft.addPortNode(stateType, draft.allocateRuntimeSlot(stateType));
    // `f(state, element)` is the function's own body, copied into the round with its two parameters
    // standing for the round's ports, so the round is plain nodes and not a call the cut would have
    // to make a half of.
    Half roundHalf(draft, callee, program, false);
    roundHalf.seed(callee->normPorts()[0], statePort);
    roundHalf.seed(callee->normPorts()[1], elementPort);
    const gc_node_ref_t stepExit = valueBehindGates(*callee, callee->exitNodeRef());
    if (!roundHalf.copyHalf(stepExit, refusal)) {
        draft.setInsertRegion(0);
        return stop("fold's function");
    }
    const gc_node_ref_t call = roundHalf.copyOf[stepExit];
    draft.setInsertRegion(0);
    const std::array<gc_node_ref_t, 2> bodyPorts{elementPort, statePort};
    draft.setRegionPorts(bodyRegion, std::span<const gc_node_ref_t>(bodyPorts.data(), 2));
    draft.setRegionResult(bodyRegion, call);

    // The loop: it walks the sequence from the first value, and its value is the state it ends in.
    const std::array<gc_node_ref_t, 2> starts{root.copyOf[sequence], root.copyOf[initial]};
    draft.setNormInputs(loop, std::span<const gc_node_ref_t>(starts.data(), starts.size()));
    const gc_node_ref_t round =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    const std::array<gc_node_ref_t, 2> loopWith{call, round};
    draft.setWithInputs(loop, std::span<const gc_node_ref_t>(loopWith.data(), loopWith.size()));
    if (function.nodeOrigin(fold) != 0) {
        draft.setNodeOrigin(loop, function.nodeOrigin(fold));
    }

    // Everything around the fold is the function's own, reading the loop where it read the fold.
    root.seed(fold, loop);
    // What the fold waited for (the order an inline wrote on it, behind a node that may fault) is
    // what the loop waits for, so a fault ahead of the fold is still reported ahead of the loop.
    // Those nodes are copies in the same block as the loop, and a node a data edge does not reach
    // is copied for the edge.
    const StatementPreds waits = statementPredsOf(function, fold);
    for (const std::vector<gc_node_ref_t> *list : {&waits.order, &waits.sync}) {
        for (const gc_node_ref_t pred : *list) {
            if (root.copyOf[pred] == rt::kInvalidNodeRef && !root.copyHalf(pred, refusal)) {
                return stop("statement the fold waits for");
            }
        }
    }
    const auto copiesOf = [&root](const std::vector<gc_node_ref_t> &preds) {
        std::vector<gc_node_ref_t> copies;
        for (const gc_node_ref_t pred : preds) {
            copies.push_back(root.copyOf[pred]);
        }
        return copies;
    };
    if (!waits.order.empty()) {
        draft.setOrderInputs(loop, copiesOf(waits.order));
    }
    if (!waits.sync.empty()) {
        draft.setSyncInputs(loop, copiesOf(waits.sync));
    }
    const gc_node_ref_t exit = valueBehindGates(function, function.exitNodeRef());
    if (!root.copyHalf(exit, refusal)) {
        return stop("rest of the function");
    }
    const gc_node_ref_t answer = root.copyOf[exit];
    for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
        if (root.copyOf[ref] != rt::kInvalidNodeRef && function.node(ref) != nullptr &&
            function.nodeOrigin(ref) != 0 && ref != fold) {
            draft.setNodeOrigin(root.copyOf[ref], function.nodeOrigin(ref));
        }
    }
    draft.setExitNode(answer);
    draft.setOutputNode(answer);
    draft.setReturnNode(answer, rt::GCReturnKind::Self);
    group.encode();
    FoldLoop made;
    made.graph   = const_cast<rt::GCGraph *>(group.encoded(member));
    made.program = rt::ProgramHold(*context, group.program());
    return made;
}

} // namespace camel::transforms
