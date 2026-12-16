// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/graph.h"

namespace camel::runtime {

/// A stream construct a derivative may not read: a stream-delivering loop, EACH or other value,
/// or a loop/EACH whose iteration space is a stream. `construct` names the shape in the words a
/// refusal prints; `node` is the first such node in the graph's node order (stream-delivering
/// constructs before iteration spaces), so a caller can point at it when it has an origin.
struct StreamConstruct {
    gc_node_ref_t node            = kInvalidNodeRef;
    const char *construct         = "";
    camel::core::type::Type *type = nullptr;

    bool found() const { return node != kInvalidNodeRef; }
};

/// Whether a value is a stream or a tuple holding one. A loop with state hands on the state and
/// the sequence, so its stream is a component of a tuple rather than the value itself.
inline bool holdsStreamValue(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == camel::core::type::TypeCode::Stream) {
        return true;
    }
    if (type->code() != camel::core::type::TypeCode::Tuple) {
        return false;
    }
    for (const camel::core::type::Type *part :
         static_cast<const camel::core::type::TupleType *>(type)->types()) {
        if (part != nullptr && part->code() == camel::core::type::TypeCode::Stream) {
            return true;
        }
    }
    return false;
}

inline const char *streamDeliveringConstruct(camel::core::type::Type *type) {
    if (type == nullptr) {
        return "a stream value";
    }
    if (type->code() == camel::core::type::TypeCode::Stream) {
        return "a stream value";
    }
    if (type->code() == camel::core::type::TypeCode::Tuple) {
        for (const camel::core::type::Type *part :
             static_cast<const camel::core::type::TupleType *>(type)->types()) {
            if (part != nullptr && part->code() == camel::core::type::TypeCode::Stream) {
                return "a stream-delivering value";
            }
        }
    }
    return "a stream value";
}

/// The first stream construct left in a graph, or a default value when there is none. The check
/// asks what a derivative cannot read unchanged: a stream delivered by a node (a loop, an EACH, a
/// call or a loader), and a loop or EACH whose iteration space is a stream. It looks for the
/// delivering form first so that a producer and its consumer are named by the producer.
inline StreamConstruct firstStreamConstruct(const GCGraph &graph) {
    StreamConstruct found;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            continue;
        }
        if (!holdsStreamValue(node->dataType())) {
            continue;
        }
        found.node = ref;
        found.type = node->dataType();
        if (node->kind == GCNodeKind::Loop) {
            found.construct = "a stream-delivering loop";
        } else if (node->kind == GCNodeKind::Each) {
            found.construct = "a stream-delivering EACH";
        } else {
            found.construct = streamDeliveringConstruct(node->dataType());
        }
        return found;
    }
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            continue;
        }
        for (gc_node_ref_t input : graph.normInputsOf(ref)) {
            const GCNode *inputNode = graph.node(input);
            if (inputNode == nullptr || !holdsStreamValue(inputNode->dataType())) {
                continue;
            }
            found.node = ref;
            found.type = inputNode->dataType();
            if (node->kind == GCNodeKind::Loop) {
                found.construct = "a stream iteration space";
            } else if (node->kind == GCNodeKind::Each) {
                found.construct = "an EACH over a stream";
            } else {
                found.construct = "a stream value";
            }
            return found;
        }
    }
    return found;
}

} // namespace camel::runtime