// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Reading a node's inputs by port group (`camel/runtime/node_kind_table.h` declares the groups).
 *
 *     const auto callee = portsOf(graph, call, PortGroupId::Callee);  // one input, or none
 *     const auto args   = portsOf(draft, call, PortGroupId::Args);
 *
 * works the same on a frozen graph and on a draft. The answer is a span of the node's stored
 * input run, so nothing is copied and the order of a group is the order of the run. A group the
 * node's kind does not declare, or that is absent under its form, is an empty span.
 *
 * A reader that already holds the two runs (a plan builder walking a table of its own) asks
 * `portsIn`, which does the same arithmetic without going back to the graph.
 */

#pragma once

#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_kind_table.h"

#include <span>

namespace camel::runtime {

/// The group `group` of a node of `kind` whose runs are `norm` and `with`.
inline std::span<const gc_node_ref_t> portsIn(
    GCNodeKind kind,
    PortGroupId group,
    std::span<const gc_node_ref_t> norm,
    std::span<const gc_node_ref_t> with,
    PortShape shape = {}) {
    const PortRange range = portRangeOf(kind, group, norm.size(), with.size(), shape);
    if (!range.present) {
        return {};
    }
    const std::span<const gc_node_ref_t> run = range.run == PortRun::Normal ? norm : with;
    return run.subspan(range.first, range.count);
}

/// What a node's groups depend on, read from its payload: only a LOOP has conditional groups.
inline PortShape portShapeOf(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Loop) {
        return {};
    }
    return PortShape::ofLoop(loopBodyOf(graph, ref).kind);
}

inline PortShape portShapeOf(const GraphDraft &draft, gc_node_ref_t ref) {
    const DraftNode *node = draft.node(ref);
    if (node == nullptr || node->header.kind != GCNodeKind::Loop) {
        return {};
    }
    return PortShape::ofLoop(draft.loopGraphsOf(ref).kind);
}

/// The group `group` of node `ref` of a frozen graph.
inline std::span<const gc_node_ref_t> portsOf(
    const GCGraph &graph, gc_node_ref_t ref, PortGroupId group) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return {};
    }
    return portsIn(
        node->kind, group, graph.normInputsOf(ref), graph.withInputsOf(ref), portShapeOf(graph, ref));
}

/// The group `group` of node `ref` of a draft.
inline std::span<const gc_node_ref_t> portsOf(
    const GraphDraft &draft, gc_node_ref_t ref, PortGroupId group) {
    const DraftNode *node = draft.node(ref);
    if (node == nullptr) {
        return {};
    }
    return portsIn(
        node->header.kind,
        group,
        draft.normInputsOf(ref),
        draft.withInputsOf(ref),
        portShapeOf(draft, ref));
}

} // namespace camel::runtime
