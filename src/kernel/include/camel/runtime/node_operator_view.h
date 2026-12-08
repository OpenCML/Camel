// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The questions "which of the four ordinary operators is this node" and "what does it say" live in
 * the kernel (`camel/runtime/node_operator.h`), because the kernel asks them of its own graphs; the
 * transforms read them under their own namespace. This file is the face they read: it sits beside
 * the questions, in the kernel's own headers, so that a kernel file reading a graph through
 * `graph/graph_view.h` reaches the same names the transforms do without going through a module --
 * what stays in `camel::transforms` is a name a reader of this face writes, not a dependency of it.
 */

#pragma once

#include "camel/graph/graph_view.h"
#include "camel/runtime/node_operator.h"

#include <vector>

namespace camel::transforms {

using camel::runtime::FillPayload;
using camel::runtime::fillPayloadOf;
using camel::runtime::MemberRead;
using camel::runtime::memberReadOf;
using camel::runtime::NodeCase;
using camel::runtime::nodeCaseOf;
using camel::runtime::NodeOperator;
using camel::runtime::nodeOperatorOf;
namespace payload_detail = camel::runtime::payload_detail;

/// The values a construction writes, in the order it writes them, read through the graph face: the
/// ordinary operands after the template. Empty for a node that is not a construction.
inline std::vector<camel::graph::NodeRef>
constructionValuesOf(const camel::graph::GraphView &view, camel::graph::NodeRef ref) {
    if (!view.contains(ref) || view.shapeOf(ref) != camel::ops::OperShape::Construction) {
        return {};
    }
    const auto norm = view.inputs(ref, camel::graph::PortGroup::Normal);
    return std::vector<camel::graph::NodeRef>(norm.begin() + (norm.empty() ? 0 : 1), norm.end());
}

} // namespace camel::transforms