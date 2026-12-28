// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator semantics of one OPER node of a frozen graph (docs/design/operators/record.cn.md,
 * sections 1 and 5): what the node's operator declares, instantiated with what the graph knows
 * at the node.
 *
 * The facts are the types of the node's inputs (a tensor type with its shape) and the values
 * of the inputs that are constants: a static DATA node, also reached through GATEs (an
 * inlined call's argument). A constant whose object is not a plain scalar counts only when
 * every user of it is a pure operator (nothing can have written it in place). A back end that
 * specializes a graph to the shapes of a call asks again on the specialized graph and gets the
 * instance for those shapes.
 */

#pragma once

#include "camel/core/operator_semantics.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph.h"

#include <functional>
#include <iosfwd>
#include <optional>
#include <vector>

namespace camel::runtime {

/// The arguments of the OPER node `node` as its kernel reads them. The graph keeps a
/// with-argument on its own edge; an operator registered with `withAfterNorm`
/// (OperatorTraits) has a kernel that takes the ordinary arguments and then the with-arguments as
/// one list, and for it `norm` is that list and `with` is empty. For every other operator the two
/// are the node's own. A reader that hands arguments to a kernel, a derivative rule, a lowering
/// or an index instance reads them here, not off the node's edge lists.
///
/// The shape is the face's (`camel::graph::KernelArguments`): `GraphView::kernelArgumentsOf`
/// answers the same thing off the view, and one definition is what keeps the two answers from
/// ordering a kernel's arguments differently.
using KernelArguments = camel::graph::KernelArguments;
KernelArguments kernelArgumentsOf(const GCGraph &graph, gc_node_ref_t node);
/// The same for a node of a graph being rewritten.
KernelArguments kernelArgumentsOf(const class GraphDraft &draft, gc_node_ref_t node);

/// The index semantics of the OPER node `node` of `graph`, or nullopt when the node is not an
/// OPER, its operator declares none, or the facts at the node do not fix it (sem::instantiate).
std::optional<camel::core::sem::IndexedInstance>
instanceOf(const GCGraph &graph, gc_node_ref_t node);

/// The same question asked of a view: what a facts computation has in its hands, since a store
/// hands its computations a view and not a representation (`camel/facts/facts.h`, `GraphAccess`).
/// One body answers both -- this overload reads the node through the view, and the one above
/// converts.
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
 * instance combines by, with the permissions the program granted the node
 * (GCGraph::nodePermissions). nullopt when the node has no instance or its instance does not
 * reduce. A consumer with a default relaxation (design principles 8.3) passes its
 * policy; the default asks for nothing the program did not write.
 */
std::optional<camel::core::sem::ReorderFreedom> reorderFreedomOf(
    const GCGraph &graph, gc_node_ref_t node,
    const camel::core::sem::NumericPolicy &policy =
        camel::core::sem::NumericPolicy::explicitOnly());

/// The same for a view, and for the same reason: the permissions come from the view's own answer
/// (`effectivePermissionsOf`) and the reading from the view, so this is the body the overload above
/// converts to.
std::optional<camel::core::sem::ReorderFreedom> reorderFreedomOf(
    const camel::graph::GraphView &view, camel::graph::NodeRef node,
    const camel::core::sem::NumericPolicy &policy =
        camel::core::sem::NumericPolicy::explicitOnly());

/**
 * `camel inspect --instances`: one line `INSTANCE {json}` per OPER node, of every graph
 * reachable from `root`, whose operator declares index semantics: {"graph", "node", "uri",
 * "key", "instance": the text form as a list of lines (sem::toString), or null when the facts
 * at the node give no instance, "permissions" (the node's, when it has any), "freedom" (what
 * reorderFreedomOf allows, when the instance reduces)}.
 */
void dumpOperatorInstances(const Program &program, std::ostream &os);

} // namespace camel::runtime
