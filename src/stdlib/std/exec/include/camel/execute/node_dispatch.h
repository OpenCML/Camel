// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a node asks its back end to do, and the one switch over the node kinds that answers it.
 *
 * The node VM and the macro evaluator run the same plan nodes and keep their own calling policies.
 * Until this header each enumerated the kinds itself: the bind, shaped, branch, call, function,
 * operator and repetition arms were listed twice, and a kind added to the view had to be answered
 * in both places. The classification is stated here once (`nodeActionOf`); `dispatchNode` hands the
 * answer to the back end's policy, which keeps the policy.
 *
 * The shape is an `ExecNode` fact, not a second kind lookup. The step is the plan's: a branch head
 * or merge is a position of a PICK, and every other position is the node that runs there. A policy
 * answers every action with a `NodeOutcome`: `Continue` falls through to the rows at the node's
 * position, `TailCall` returns to the walk's loop (the node VM's tail activation, not the macro's),
 * and `Yielded` hands an element out. The macro policy never answers the latter two.
 */

#pragma once

#include "camel/execute/shaped_operators.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/utils/brpred.h"

#include <cstdint>

namespace camel::execute {

/// The action a plan position asks of the back end. `Data`, `Port` and `Gate` are nodes that only
/// carry a value through; `Join` is explicit because it runs no node instruction (a client that
/// delivers its recipe does so outside the node dispatch) and the policy keeps its refusal for one
/// that reaches here; `Unsupported` is a node the plan put at a position its back end cannot run,
/// which the policy reports with its own message.
enum class NodeAction : uint8_t {
    Bind,
    Shaped,
    BranchHead,
    BranchMerge,
    Call,
    Func,
    Oper,
    Loop,
    Each,
    Data,
    Port,
    Gate,
    Join,
    Unsupported,
};

/// What the policy did with the node. `Continue` means the node's rows at its position run as
/// before; `TailCall` means the activation was replaced and the walk's loop must start again;
/// `Yielded` stops the walk with the element the policy holds.
enum class NodeOutcome : uint8_t { Continue, TailCall, Yielded };

/// The action of a plan position. The branch positions are answered from the step; every other
/// position is answered from the node's view kind and its plan shape. A PICK that is not a branch
/// position is `Unsupported`; the policy names it. A JOIN is its own action: it runs no
/// instruction, and a client that delivers its recipe handles it outside the node dispatch.
/// The classification is defined here, not in a translation unit of its own, so a back end's walk
/// does not pay a call for every node it runs.
CAMEL_ALWAYS_INLINE NodeAction nodeActionOf(
    const camel::runtime::GCGraph &graph, const camel::runtime::ExecNode &node,
    camel::runtime::ExecStep step) {
    if (step == camel::runtime::ExecStep::BranchHead) {
        return NodeAction::BranchHead;
    }
    if (step == camel::runtime::ExecStep::BranchMerge) {
        return NodeAction::BranchMerge;
    }

    switch (graph.view().kindOf(node.ref)) {
    case camel::graph::NodeKind::Bind:
        return NodeAction::Bind;
    case camel::graph::NodeKind::Call:
        return NodeAction::Call;
    case camel::graph::NodeKind::Func:
        return NodeAction::Func;
    case camel::graph::NodeKind::Oper:
        return node.shape != camel::ops::OperShape::None ? NodeAction::Shaped : NodeAction::Oper;
    case camel::graph::NodeKind::Loop:
        return NodeAction::Loop;
    case camel::graph::NodeKind::Each:
        return NodeAction::Each;
    case camel::graph::NodeKind::Data:
        return NodeAction::Data;
    case camel::graph::NodeKind::Port:
        return NodeAction::Port;
    case camel::graph::NodeKind::Gate:
        return NodeAction::Gate;
    case camel::graph::NodeKind::Join:
        return NodeAction::Join;
    case camel::graph::NodeKind::Pick:
        // A PICK is a branch position when the step says so; otherwise the policy refuses it.
        break;
    }
    return NodeAction::Unsupported;
}

/// Runs `policy`'s arm for `action`. The switch is over the action, not over the node kind: both
/// clients call this one and keep no kind switch of their own. A DATA, PORT or GATE value returns
/// `Continue` through its policy method; a JOIN reaches the policy's own guard.
/// The dispatch is inline with the classification so the walk keeps its per-node shape.
template <typename Policy>
CAMEL_ALWAYS_INLINE NodeOutcome dispatchNode(NodeAction action, Policy &policy) {
    switch (action) {
    case NodeAction::Bind:
        return policy.onBind();
    case NodeAction::Shaped:
        return policy.onShaped();
    case NodeAction::BranchHead:
        return policy.onBranchHead();
    case NodeAction::BranchMerge:
        return policy.onBranchMerge();
    case NodeAction::Call:
        return policy.onCall();
    case NodeAction::Func:
        return policy.onFunc();
    case NodeAction::Oper:
        return policy.onOper();
    case NodeAction::Loop:
        return policy.onLoop();
    case NodeAction::Each:
        return policy.onEach();
    case NodeAction::Data:
        return policy.onData();
    case NodeAction::Port:
        return policy.onPort();
    case NodeAction::Gate:
        return policy.onGate();
    case NodeAction::Join:
        return policy.onJoin();
    case NodeAction::Unsupported:
        return policy.onUnsupported();
    }
    return NodeOutcome::Continue;
}

} // namespace camel::execute