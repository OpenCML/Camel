// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/graph/oper_shape.h"

#include "camel/runtime/graph.h"

namespace camel::runtime {

OperShape shapeOfOperation(const GCGraph &graph, gc_node_ref_t ref) noexcept {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return OperShape::None;
    }
    if (node->kind != GCNodeKind::Oper || !node->hasPayload()) {
        return OperShape::None;
    }
    const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
    return body == nullptr ? OperShape::None : shapeOfOperator(body->oper);
}

} // namespace camel::runtime