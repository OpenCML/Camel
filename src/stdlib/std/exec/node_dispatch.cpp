// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/node_dispatch.h"

#include "camel/graph/graph_view.h"

namespace camel::execute {

NodeAction nodeActionOf(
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
        return node.shape != OperShape::None ? NodeAction::Shaped : NodeAction::Oper;
    case camel::graph::NodeKind::Loop:
        return NodeAction::Loop;
    case camel::graph::NodeKind::Each:
        return NodeAction::Each;
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Gate:
        return NodeAction::Value;
    case camel::graph::NodeKind::Pick:
        break;
    }
    return NodeAction::Unsupported;
}

} // namespace camel::execute