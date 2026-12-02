// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Small accessors over the draft nodes the GIR builder works on, shared by the source files
 * the builder is split into (builder.cpp, program.cpp, captures.cpp). Internal to the
 * builder: nothing outside src/compile/gir includes this header.
 */

#pragma once

#include "camel/compile/gct.h"
#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/types.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft.h"
#include "camel/utils/assert.h"

#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace camel::compile::gir {

using compile_graph_ptr_t = std::shared_ptr<DraftGraphBuilder>;

/// The name a call writes for its callee: the `DREF` under a generic application (`TAPP`) or a
/// `with` application (`WITH`). Empty when the callee is an expression (a function value).
/// The shapes of a `match type` case that a type has besides struct and tuple: the shape bits of
/// `GCT::typeCaseBit` for an array, a function, a `T?`, a `T!`, a map and a set (an ordinary tuple
/// and a struct are told apart by the callers, which also walk their fields). A type that has one
/// is still a leaf for `#leaf`.
inline uint16_t extraTypeShapes(const camel::core::type::Type *type) {
    using camel::core::type::TypeCode;
    using Kind = GCT::TypeCaseKind;
    if (type == nullptr) {
        return 0;
    }
    switch (type->code()) {
    case TypeCode::Array:
        return GCT::typeCaseBit(Kind::Array);
    case TypeCode::Function:
        return GCT::typeCaseBit(Kind::Func);
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
        if (tuple->isNullable()) {
            return GCT::typeCaseBit(Kind::Nullable);
        }
        return tuple->isFallible() ? GCT::typeCaseBit(Kind::Fallible) : 0;
    }
    default:
        break;
    }
    if (const auto *collection = camel::core::type::asCollectionType(type)) {
        return GCT::typeCaseBit(collection->isMap() ? Kind::Map : Kind::Set);
    }
    return 0;
}

inline std::string writtenCalleeName(const GCT::node_ptr_t &callee) {
    GCT::node_ptr_t node = callee;
    while (node != nullptr) {
        if (node->type() == GCT::NodeKind::WITH || node->type() == GCT::NodeKind::TAPP) {
            node = node->at(0);
            continue;
        }
        return node->type() == GCT::NodeKind::DREF ? node->name() : std::string{};
    }
    return {};
}

/// The name a `LINK` writes for its callee; empty for an expression.
inline std::string writtenCallName(const GCT::node_ptr_t &call) {
    return call != nullptr && call->type() == GCT::NodeKind::LINK ? writtenCalleeName(call->at(0))
                                                                  : std::string{};
}

inline runtime::DraftEdgeKind toDraftEdgeKind(LinkType type) {
    switch (type) {
    case LinkType::Norm:
    case LinkType::With:
        return runtime::DraftEdgeKind::Data;
    case LinkType::Ctrl:
        return runtime::DraftEdgeKind::Ctrl;
    case LinkType::Order:
        return runtime::DraftEdgeKind::Order;
    case LinkType::Sync:
        return runtime::DraftEdgeKind::Sync;
    }
    throw std::runtime_error("Unknown link type.");
    return runtime::DraftEdgeKind::Data;
}

/// The role of the port a link makes: `with` is the context role, everything else the ordinary
/// one (the capture role is the callee's capture table's, not a `LinkType`).
inline runtime::PortRole toPortRole(LinkType type) {
    return type == LinkType::With ? runtime::PortRole::Context : runtime::PortRole::Normal;
}

/// The draft a handle names, once the handle is known to name it. An address says where a draft
/// lives, not which draft it is: the allocator hands a destroyed draft's memory to the next one, so
/// a handle whose draft is gone would otherwise read that other graph's node at the same id and
/// hand back a plausible value of the wrong graph. The registration says which draft was registered
/// at the address and which epoch it was made with, and it is asked *instead* of the draft: a
/// handle outlives the draft it names, so the bytes at its address are not this call's to read --
/// not even the epoch that decides the question. A handle the registration does not name is refused
/// here rather than answered with a draft nobody owns.
inline runtime::GraphDraft *nodeDraftOf(node_handle_t node) {
    GUARD(node != nullptr, "Draft node is null.");
    DraftGraphBuilder *owner = DraftGraphBuilder::fromRef(node);
    GUARD(
        owner != nullptr,
        std::format(
            "A draft node names the draft it was made in, and every draft is made with an epoch of "
            "its own: this handle was made in epoch {} at {}, and no draft of that epoch is "
            "registered at that address, so the handle outlived its graph.",
            node.epoch,
            static_cast<const void *>(node.draft)));
    return &owner->view();
}

/// Whether a handle still names the draft it was made in. `nodeDraftOf` guards this question and
/// answers it by aborting; a caller that walks a table of handles the builder keeps across bodies
/// (`variables_`, the stores a body made, the captures it took) has to ask it first, because a body
/// a pass has measured is let go and the allocator hands its memory to the next draft. The answer
/// comes from the registration, which wrote the address and the epoch down while the draft was
/// alive: asking the draft whether it is the one the handle names would read the very memory whose
/// ownership is the question, and a released draft's leftover bytes answer "yes".
inline bool nodeIsCurrent(node_handle_t node) {
    return node != nullptr && node.draft != nullptr && DraftGraphBuilder::fromRef(node) != nullptr;
}

inline runtime::GCNodeKind nodeKindOf(node_handle_t node) {
    GUARD(node != nullptr, "Draft node is null.");
    return nodeDraftOf(node)->header(node.id)->kind;
}

inline camel::core::type::Type *nodeTypeOf(node_handle_t node) {
    GUARD(node != nullptr, "Draft node is null.");
    runtime::GraphDraft *draft             = nodeDraftOf(node);
    const runtime::DraftNodeHeader *header = draft->header(node.id);
    // The draft above is this handle's and it is alive -- `nodeDraftOf` answered that -- so a
    // handle with no node is one whose node was released while its draft went on: the type is not
    // "not yet known", it is gone. Following the missing header to `dataType` is how this used to
    // end (SIGSEGV, with no word about the node), and a signal answers nothing: this reads the
    // node, the draft, its epoch, that draft's size and the region the builder is inserting into,
    // which is what tells "a handle read after the body it named was let go" (`nodeIsCurrent`,
    // above) from "a handle that never belonged here".
    GUARD(
        header != nullptr,
        std::format(
            "The draft is alive and the node is not: node {} of the draft at {} (epoch {}) names "
            "no "
            "draft node, so it has no type. That draft holds {} node(s) and the builder inserts "
            "into "
            "region {}. A handle kept across a body a pass has measured must be asked whether it "
            "is "
            "still current ('nodeIsCurrent') before it is read.",
            static_cast<unsigned>(node.id),
            static_cast<const void *>(node.draft),
            node.epoch,
            draft->nodeCount(),
            draft->insertRegion()));
    return header->dataType;
}

inline const runtime::DraftNodeHeader *nodeHeaderOf(node_handle_t node) {
    GUARD(node != nullptr, "Draft node is null.");
    return nodeDraftOf(node)->header(node.id);
}

inline DraftGraphBuilder *nodeGraphOf(node_handle_t node) {
    // nodeDraftOf states the identity of the handle first, so that a handle that outlived its graph
    // is reported as that and not as a graph that has no builder.
    (void)nodeDraftOf(node);
    auto *builder = DraftGraphBuilder::fromRef(node);
    GUARD(builder != nullptr, "Draft node is not owned by a compile graph builder.");
    return builder;
}

/// The transaction the node's graph is built in: the owner of what `nodeDraftOf` points at, and the
/// identity two nodes of one graph agree on (the storage's address says where it happens to live).
inline runtime::GraphTransaction *nodeTransactionOf(node_handle_t node) {
    return &nodeGraphOf(node)->transaction();
}

inline draft_node_ref_t nodeIdOf(node_handle_t node) {
    GUARD(node != nullptr, "Draft node is null.");
    return node.id;
}

inline std::span<const draft_node_ref_t> normInputsOf(node_handle_t node) {
    return nodeDraftOf(node)->normInputsOf(node.id);
}

inline std::span<const draft_node_ref_t> withInputsOf(node_handle_t node) {
    return nodeDraftOf(node)->withInputsOf(node.id);
}

inline std::span<const draft_node_ref_t> ctrlInputsOf(node_handle_t node) {
    return nodeDraftOf(node)->ctrlInputsOf(node.id);
}

/// The statement this one is written directly after in the same `sync` block, if any
/// (docs/design/effects/edges.cn.md 1.5).
inline std::span<const draft_node_ref_t> syncInputsOf(node_handle_t node) {
    return nodeDraftOf(node)->syncInputsOf(node.id);
}

inline std::span<const draft_node_ref_t> normUsersOf(node_handle_t node) {
    return nodeDraftOf(node)->normUsersOf(node.id);
}

inline std::span<const draft_node_ref_t> withUsersOf(node_handle_t node) {
    return nodeDraftOf(node)->withUsersOf(node.id);
}

inline std::span<const draft_node_ref_t> ctrlUsersOf(node_handle_t node) {
    return nodeDraftOf(node)->ctrlUsersOf(node.id);
}

inline bool nodeIsKind(node_handle_t node, runtime::GCNodeKind kind) {
    return node != nullptr && nodeKindOf(node) == kind;
}

/// Whether a node is a builder placeholder for a name not settled yet. Such a node exists only
/// while a graph is built; the freeze refuses a live one.
inline bool isDrefNode(node_handle_t node) {
    return node != nullptr && nodeGraphOf(node)->hasDrefTarget(node);
}

inline bool isMacroGraph(const compile_graph_ptr_t &graph) {
    return graph && graph->view().isMacroGraph();
}

inline bool sameGraph(node_handle_t lhs, const compile_graph_ptr_t &graph) {
    return lhs != nullptr && nodeGraphOf(lhs) == graph.get();
}

inline void linkNodes(LinkType type, node_handle_t from, node_handle_t to) {
    GUARD(from != nullptr && to != nullptr, "Cannot link null draft nodes.");
    GUARD(
        nodeGraphOf(from) == nodeGraphOf(to),
        "Compile-time link must stay within one graph: an edge belongs to the graph that owns "
        "both of its ends, and a link into another graph outlives the graph it was built in");
    nodeGraphOf(from)->link(toDraftEdgeKind(type), from, to, toPortRole(type));
}

inline void tryRemoveCtrlLink(node_handle_t from, node_handle_t to) {
    // if from has already linked to to by a ctrl link, remove it first
    // sometimes we may need to change a ctrl link (linked before) to a data link
    // because data link has higher priority than ctrl link
    // and we don't want to have duplicate links
    if (!from || !to || nodeGraphOf(from) != nodeGraphOf(to)) {
        return;
    }
    (void)nodeGraphOf(from)->unlink(runtime::DraftEdgeKind::Ctrl, from, to);
}

inline bool linkCheek(node_handle_t from, node_handle_t to) {
    // prevent linking a node to itself
    if (!from || !to || from == to) {
        return false;
    }
    return true;
}

} // namespace camel::compile::gir
