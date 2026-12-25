// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// The two value questions a graph owner resolves before a resource walk: which value a chain of
/// gates forwards, and which function a static function value names. Both read the graph's view,
/// so the frozen walk and the program-to-owner boundary share one answer.

#include "camel/core/rtdata/func.h"
#include "camel/core/type/base.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph.h"

#include <optional>

namespace camel::runtime::resource_detail {

/// The value a chain of gates forwards, read through the graph's view.
inline gc_node_ref_t
valueBehindGatesOfView(const camel::graph::GraphView &view, gc_node_ref_t ref) {
    while (ref != kInvalidNodeRef && view.contains(ref)) {
        if (view.kindOf(ref) != camel::graph::NodeKind::Gate) {
            return ref;
        }
        const auto norm = view.inputs(ref, camel::graph::PortGroup::Normal);
        if (!norm.empty()) {
            ref = norm.front();
            continue;
        }
        const auto with = view.inputs(ref, camel::graph::PortGroup::Context);
        if (!with.empty()) {
            ref = with.front();
            continue;
        }
        return kInvalidNodeRef;
    }
    return kInvalidNodeRef;
}

/// The Function constant `ref` holds, seen through GATEs: a static DATA node.
inline const ::Function *staticFunctionOf(const camel::graph::Graph &graph, gc_node_ref_t ref) {
    const camel::graph::GraphView &view = graph.view();
    ref                                 = valueBehindGatesOfView(view, ref);
    if (ref == kInvalidNodeRef || view.kindOf(ref) != camel::graph::NodeKind::Data) {
        return nullptr;
    }
    const auto *type = view.typeOf(ref);
    if (type == nullptr || type->code() != core::type::TypeCode::Function) {
        return nullptr;
    }
    const std::optional<::slot_t> constant = view.constantOf(ref);
    if (!constant.has_value()) {
        return nullptr;
    }
    return core::rtdata::fromSlot<::Function *>(*constant);
}

} // namespace camel::runtime::resource_detail
