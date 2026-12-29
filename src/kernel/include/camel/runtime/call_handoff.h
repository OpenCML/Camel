// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/array_handoff.h"
#include "camel/core/slot.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/resources.h"

namespace camel::runtime {

/// The explicit `with` arguments of an indirect call. The call record holds the function value
/// first; the rest are the call's declared `with` arguments. The callee's signature declares how
/// many `with` formals it takes, and only those references are handed off; the callee's captures
/// are read from the closure tuple the value holds, not passed as arguments.
struct IndirectCallWithArguments {
    size_t supplied  = 0;
    size_t handedOff = 0;
};

/// How many explicit `with` arguments an indirect call supplies and how many of them are declared
/// `with` formals. A callee without a function signature declares none.
inline IndirectCallWithArguments indirectCallWithArguments(
    const GCGraph &callerGraph, gc_node_ref_t callNode,
    const camel::core::type::FunctionType *calleeType) {
    const auto withInputs = callerGraph.withInputsOf(callNode);
    const size_t supplied = withInputs.empty() ? 0 : withInputs.size() - 1;
    const size_t declared = calleeType != nullptr ? calleeType->withTypesCount() : 0;
    return {supplied, declared < supplied ? declared : supplied};
}

/// Whether `graph` has any port at which a value from outside is handed in: a `var` parameter whose
/// type is an array, or an array capture. A direct call that has none keeps its single-argument
/// fast path; one that has any goes through the frame filler (`fillFrameForDirectInvoke`).
/// The filler adds no count of its own: a `var` argument or a capture is a second name the
/// plan already counts for the callee's formal (a call retains a copy or hands the caller's base
/// on).
inline bool hasArrayHandoff(const GCGraph &graph) {
    // The answer is a fact of the graph, settled when the graph is made (`GCGraph`), where the
    // layout record is not built yet and this computes it directly.
    if (const FrameLayout *layout = graph.frameLayout(); layout != nullptr) {
        return layout->arrayHandoff;
    }
    const auto *signature = graph.funcType();
    if (signature != nullptr && signature->varParamCount() > 0) {
        for (size_t i = 0; i < signature->normTypesCount(); ++i) {
            const auto *type = signature->normTypeAt(i);
            if (signature->normIsVarAt(i) && type != nullptr &&
                type->code() == camel::core::type::TypeCode::Array) {
                return true;
            }
        }
        for (size_t i = 0; i < signature->withTypesCount(); ++i) {
            const auto *type = signature->withTypeAt(i);
            if (signature->withIsVarAt(i) && type != nullptr &&
                type->code() == camel::core::type::TypeCode::Array) {
                return true;
            }
        }
    }
    const auto withPorts = graph.withPorts();
    for (const gc_node_ref_t ref : withPorts) {
        const auto *port = graph.node(ref);
        if (port != nullptr && port->dataType() != nullptr &&
            port->dataType()->code() == camel::core::type::TypeCode::Array) {
            return true;
        }
    }
    for (const gc_node_ref_t ref : graph.closureNodes()) {
        const auto *port = graph.node(ref);
        if (port != nullptr && port->dataType() != nullptr &&
            port->dataType()->code() == camel::core::type::TypeCode::Array) {
            return true;
        }
    }
    return false;
}

} // namespace camel::runtime