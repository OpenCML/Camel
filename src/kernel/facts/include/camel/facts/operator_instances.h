// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator semantics of one OPER node, asked of the graph's face: the index instance its
 * operator declares at that node and the reorder freedom of its reduction. A facts computation
 * holds a view and not a representation (`camel/facts/facts.h`, `GraphAccess`), so these are the
 * readers it calls; the frozen-graph overloads (`camel/runtime/operator_instance.h`) are thin
 * shells over the same bodies, so the facts and the guard read one implementation.
 */

#pragma once

#include "camel/core/operator_semantics.h"
#include "camel/graph/graph_view.h"

#include <functional>
#include <optional>

namespace camel::runtime {

/// The index semantics of the OPER node `node` of `view`, or nullopt when the node is not an OPER,
/// its operator declares none, or the facts at the node do not fix it (sem::instantiate).
///
/// `reads`, when given, is told every node whose type, kind or constant the answer was read from
/// (the node's inputs, and the nodes a gate chain passes through to a constant), and `readsUsers`
/// when the answer also depended on who uses a constant -- a read no node's own version covers.
struct InstanceReads {
    std::function<void(camel::graph::NodeRef)> node;
    std::function<void()> users;
};
std::optional<camel::core::sem::IndexedInstance> instanceOf(
    const camel::graph::GraphView &view, camel::graph::NodeRef node,
    const InstanceReads &reads = {});

/**
 * What a back end may do with the reduction of the OPER node `node` (design 7.3): the law its
 * instance combines by, with the permissions the program granted the node (the view's answer for
 * the node). nullopt when the node has no instance or its instance does not reduce. A consumer
 * with a default relaxation (design principles 8.3) passes its policy; the default asks for
 * nothing the program did not write.
 *
 * This is the view's reading: the permissions and the instance both come from the view, which is
 * why the frozen-graph overload (`camel/runtime/operator_instance.h`) converts to it.
 */
std::optional<camel::core::sem::ReorderFreedom> reorderFreedomOf(
    const camel::graph::GraphView &view, camel::graph::NodeRef node,
    const camel::core::sem::NumericPolicy &policy =
        camel::core::sem::NumericPolicy::explicitOnly());

} // namespace camel::runtime
