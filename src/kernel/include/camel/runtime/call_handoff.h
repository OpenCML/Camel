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
/// first; the rest are arguments. The callee's signature declares how many of those are its
/// `with` formals, whose references are handed off; trailing ones are captures the closure owns.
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
/// fast path; one that has any goes through the frame filler that calls
/// `shareCallArgumentsForSecondName`.
inline bool hasArrayHandoff(const GCGraph &graph) {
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
    const auto withPorts  = graph.withPorts();
    const size_t declared = declaredWithPorts(graph);
    for (size_t i = declared; i < withPorts.size(); ++i) {
        const auto *port = graph.node(withPorts[i]);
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

inline void shareArrayPortForSecondName(
    const GCGraph &graph, camel::core::context::Frame *frame, gc_node_ref_t ref) {
    if (frame == nullptr) {
        return;
    }
    const auto *port = graph.node(ref);
    if (port == nullptr || port->dataType() == nullptr) {
        return;
    }
    const auto code = port->dataType()->code();
    if (code != camel::core::type::TypeCode::Array) {
        return;
    }
    const slot_t value = frame->get<slot_t>(port->dataIndex);
    const slot_t shared =
        camel::core::rtdata::shareArrayForSecondName(code, value, camel::core::mm::autoSpace());
    if (shared != value) {
        frame->set(port->dataIndex, shared);
    }
}

/// Give a value the call hands in a counted name in the callee frame: every `var` argument and
/// every capture. The caller still holds the value (and a closure its tuple), so an update of one
/// of these slots must find at least two counted names and copy. Values that are not arrays, and
/// arrays `shareForSecondName` leaves as they are (views, imported blocks, already shared blocks),
/// keep their word: `writableInPlace` already answers those correctly.
inline void
shareCallArgumentsForSecondName(const GCGraph &graph, camel::core::context::Frame *frame) {
    if (frame == nullptr) {
        return;
    }
    const auto *signature  = graph.funcType();
    const auto withPorts   = graph.withPorts();
    const size_t declared  = declaredWithPorts(graph);
    const bool hasCaptures = !graph.closureNodes().empty() || withPorts.size() > declared;
    if ((signature == nullptr || signature->varParamCount() == 0) && !hasCaptures) {
        return;
    }

    const auto normPorts = graph.normPorts();
    if (signature != nullptr) {
        for (size_t i = 0; i < normPorts.size() && i < signature->normTypesCount(); ++i) {
            if (signature->normIsVarAt(i)) {
                shareArrayPortForSecondName(graph, frame, normPorts[i]);
            }
        }
    }
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const bool handedOn =
            (i >= declared) ||
            (signature != nullptr && i < signature->withTypesCount() && signature->withIsVarAt(i));
        if (handedOn) {
            shareArrayPortForSecondName(graph, frame, withPorts[i]);
        }
    }
    for (const gc_node_ref_t ref : graph.closureNodes()) {
        shareArrayPortForSecondName(graph, frame, ref);
    }
}

} // namespace camel::runtime