// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `FrozenGraphAdapter`: the answers of `GraphView` over a frozen graph. The header
 * (`gc_graph_view.h`) carries the mapping table and the reasons; this file is the mapping.
 *
 * Three answers are not a field of the stored graph and are computed here, each one a reading of
 * what the frozen graph already stores and nothing more:
 *
 *  - the body is a region of the view (region 0) and the frozen table holds it only when the graph
 *    has another region besides it, so `regionCount` answers at least one and `region(0)` answers
 *    the body's record when the table is empty;
 *  - a region's form ports are one query here (`regionParameters`) and a slice of the graph's
 *    region-port array plus two fields of the region record there;
 *  - the nodes of a region are one query here and the region column of the nodes there, so
 *    `regionNodes` walks the column (a graph stores the region *of* a node, not the nodes of a
 *    region: the view answers a vector for that reason, and says so).
 *
 * A CAST and a COPY became calls of `:op/cast` and `:op/copy` (plan 2.3, step 1) and are stored
 * OPER records here, so `operatorOf` answers their operator like any other node's. The two kinds
 * that are still kinds -- a FILL and an ACCS -- answer `NodeKind::Oper` and `kNoOper` from
 * `operatorOf` (they carry no operator identity, which `graph_view.h` says at length), and the
 * two kinds the view does not have -- a draft's placeholder and a removed node -- are not
 * nodes here at all: `contains` is false and the id is a gap between two numbers.
 */

#include "camel/graph/gc_graph_view.h"
#include "camel/graph/oper_shape.h"
#include "graph/node_kind_table.h"
#include "graph/region_kind_table.h"

#include "camel/core/tags.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <utility>
#include <vector>

// The graph's face, defined here rather than in the adapter's namespace: a member of
// `camel::runtime::GCGraph` is defined where no namespace encloses it wrongly. See
// camel/graph/graph.h, and camel/runtime/graph.h for the member this keeps.
const camel::graph::GraphView &camel::runtime::GCGraph::view() const {
    if (viewCache_ == nullptr) {
        viewCache_ = new camel::graph::FrozenGraphAdapter(*this);
    }
    return *static_cast<const camel::graph::GraphView *>(viewCache_);
}
namespace camel::graph {
namespace {

using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::GCNodeKind;

/// A node of the frozen graph that the view has: the draft's placeholder and a removed place are
/// not nodes of the view (the file comment).
bool viewHasNode(const GCNode *node) {
    if (node == nullptr) {
        return false;
    }
    return node->kind != GCNodeKind::Dead;
}

/// Whether the graph holds a node record at `ref`: the question `inputs`, `users` and
/// `predecessors` ask. It is **not** `contains` (see graph_view.h): a dead place holds a record
/// and no kind, and its ports are a fact about the graph's edges that a reader standing on the
/// numbering still needs.
bool holdsRecord(const GCGraph &graph, NodeRef ref) {
    return ref < static_cast<NodeRef>(graph.nodeCount()) &&
           graph.node(static_cast<camel::runtime::gc_node_ref_t>(ref)) != nullptr;
}

/// The payload body of `ref` copied out of its bytes; false when the node has none or the payload
/// is smaller than `Body`. Copied rather than read in place: a payload body may hold pointers
/// (`GCOperBody`), and one read out of a span is read the same way a draft's is.
template <typename Body> bool payloadBodyOf(const GCGraph &graph, std::uint32_t ref, Body &out) {
    const std::span<const std::byte> bytes = graph.nodePayloadBytes(ref);
    if (bytes.size() < sizeof(Body)) {
        return false;
    }
    std::memcpy(&out, bytes.data(), sizeof(Body));
    return true;
}

} // namespace

NodeKind FrozenGraphAdapter::viewKind(camel::runtime::GCNodeKind stored) {
    // The correspondence is the table's (`node_kind_table.h`), stated once for both adapters.
    return viewKindOf(stored);
}

camel::core::type::FunctionType *FrozenGraphAdapter::funcType() const { return graph_.funcType(); }

std::vector<NodeRef> FrozenGraphAdapter::ports(PortGroup group) const {
    std::span<const camel::runtime::gc_node_ref_t> ports;
    switch (group) {
    case PortGroup::Normal:
        ports = graph_.normPorts();
        break;
    case PortGroup::Context:
        ports = graph_.withPorts();
        break;
    case PortGroup::Capture:
        ports = graph_.closureNodes();
        break;
    default:
        return {};
    }
    return std::vector<NodeRef>(ports.begin(), ports.end());
}

NodeRef FrozenGraphAdapter::exit() const {
    // The place the graph names, if it holds a node there -- the same rule as `regionOf`: the
    // answer is the graph's, and the graph may name a place the view has no node at.
    const camel::runtime::gc_node_ref_t ref = graph_.exitNodeRef();
    if (ref == camel::runtime::kInvalidNodeRef || ref >= nodeSlotCount() ||
        graph_.node(ref) == nullptr) {
        return kNoNode;
    }
    return static_cast<NodeRef>(ref);
}

std::size_t FrozenGraphAdapter::captureCount() const { return graph_.captureNames().size(); }

NodeRef FrozenGraphAdapter::returnValue() const {
    if (graph_.returnKind() == camel::runtime::GCReturnKind::None) {
        return kNoNode;
    }
    const camel::runtime::gc_node_ref_t ref = graph_.returnNodeRef();
    if (ref == camel::runtime::kInvalidNodeRef || ref >= nodeSlotCount() ||
        graph_.node(ref) == nullptr) {
        return kNoNode;
    }
    return static_cast<NodeRef>(ref);
}

std::string_view FrozenGraphAdapter::name() const { return graph_.name(); }

bool FrozenGraphAdapter::nameComesFromSource() const { return graph_.nameComesFromSource(); }

std::uint32_t FrozenGraphAdapter::nodeSlotCount() const {
    return static_cast<std::uint32_t>(graph_.nodeCount());
}

bool FrozenGraphAdapter::contains(NodeRef ref) const {
    if (ref >= nodeSlotCount()) {
        return false;
    }
    return viewHasNode(graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref)));
}

NodeKind FrozenGraphAdapter::kindOf(NodeRef ref) const {
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    return viewKind(node == nullptr ? GCNodeKind::Dead : node->kind);
}

std::optional<NodeKind> FrozenGraphAdapter::kindOfNode(NodeRef ref) const {
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    if (!viewHasNode(node)) {
        return std::nullopt;
    }
    return viewKind(node->kind);
}

const camel::core::type::Type *FrozenGraphAdapter::typeOf(NodeRef ref) const {
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    // The record's type is the node's one type, and it is complete: the encoder folds the type a
    // node's value has wherever it sits -- beside the record, at its static slot, at its runtime
    // slot -- into `record.typeId` when it writes the graph (`effectiveDraftNodeType`, then
    // `typeIdOf`, runtime/graph.cpp). So there is no second branch to write here, and the readers
    // that used to write one (`onnx/passes/export.cpp`, `tiles/src/region_extract.cpp`) have
    // dropped theirs. `test::view_types` walks every node of every graph of a program and reports
    // how many were found with a static slot and no type; the invariant above says none can be.
    return node == nullptr ? nullptr : node->dataType();
}

std::optional<::slot_t> FrozenGraphAdapter::constantOf(NodeRef ref) const {
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    if (node == nullptr || node->kind != GCNodeKind::Data || node->dataIndex >= 0) {
        return std::nullopt;
    }
    const auto index  = static_cast<std::size_t>(-node->dataIndex);
    const auto &slots = graph_.staticSlots();
    if (index >= slots.size()) {
        return std::nullopt;
    }
    return slots[index];
}

std::optional<std::uint32_t> FrozenGraphAdapter::staticIndexOf(NodeRef ref) const {
    // The graph's own half of `dataIndex`: a negative one is the static area's index, and the
    // value at it is what `constantOf` answers. A non-negative one is the execution plan's slot
    // (section 13) and is not this face's.
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    if (node == nullptr || node->kind != GCNodeKind::Data || node->dataIndex >= 0) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(-node->dataIndex);
}

std::uint32_t FrozenGraphAdapter::staticSlotCount() const {
    return static_cast<std::uint32_t>(graph_.staticSlots().size());
}

std::uint64_t FrozenGraphAdapter::originOf(NodeRef ref) const {
    return graph_.nodeOrigin(static_cast<camel::runtime::gc_node_ref_t>(ref));
}

camel::core::attr::AttrSetId FrozenGraphAdapter::attrsOf(NodeRef ref) const {
    // A place the graph holds no record at carries nothing: the frozen graph's columns are indexed
    // by node, and asking one about a gap would read another node's entry or past the end.
    if (!holdsRecord(graph_, ref)) {
        return camel::core::attr::kNoAttrs;
    }
    return static_cast<camel::core::attr::AttrSetId>(
        graph_.nodeAttrs(static_cast<camel::runtime::gc_node_ref_t>(ref)));
}

camel::core::sem::PermissionMask FrozenGraphAdapter::permissionsOf(NodeRef ref) const {
    if (!holdsRecord(graph_, ref)) {
        return camel::core::sem::kNoPermissions;
    }
    return graph_.nodePermissions(static_cast<camel::runtime::gc_node_ref_t>(ref));
}

camel::core::sem::PermissionMask FrozenGraphAdapter::effectivePermissionsOf(
    NodeRef ref, const camel::core::sem::NumericPolicy &policy) const {
    return camel::core::tag::permissionsInEffect(attrsOf(ref), permissionsOf(ref), policy);
}

std::span<const NodeRef> FrozenGraphAdapter::inputs(NodeRef ref, PortGroup group) const {
    const camel::runtime::gc_node_ref_t node = static_cast<camel::runtime::gc_node_ref_t>(ref);
    if (!holdsRecord(graph_, ref)) {
        return {};
    }
    switch (group) {
    case PortGroup::Normal:
        return graph_.normInputsOf(node);
    case PortGroup::Context:
        return graph_.withInputsOf(node);
    default:
        // A capture is a port of the *graph*, not of one of its nodes: it is answered by
        // `ports(PortGroup::Capture)` (the field, above).
        return {};
    }
}

std::span<const NodeRef> FrozenGraphAdapter::users(NodeRef ref, PortGroup group) const {
    const camel::runtime::gc_node_ref_t node = static_cast<camel::runtime::gc_node_ref_t>(ref);
    if (!holdsRecord(graph_, ref)) {
        return {};
    }
    switch (group) {
    case PortGroup::Normal:
        return graph_.uses().norm(node);
    case PortGroup::Context:
        return graph_.uses().with(node);
    default:
        return {};
    }
}

NodeRef FrozenGraphAdapter::chainPrevOf(NodeRef ref) const {
    if (!holdsRecord(graph_, ref)) {
        return kNoNode;
    }
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    return node == nullptr ? kNoNode : static_cast<NodeRef>(node->chainPrev());
}

std::vector<NodeRef> FrozenGraphAdapter::predecessors(NodeRef ref, EdgeKind kind) const {
    const camel::runtime::gc_node_ref_t node = static_cast<camel::runtime::gc_node_ref_t>(ref);
    std::vector<NodeRef> preds;
    if (!holdsRecord(graph_, ref)) {
        return preds;
    }
    switch (kind) {
    case EdgeKind::Data: {
        // Both ports of the node, in port order: the ordinary group first, then the context ones,
        // which is the order the input table keeps them in.
        for (const camel::runtime::gc_node_ref_t in : graph_.normInputsOf(node)) {
            preds.push_back(in);
        }
        for (const camel::runtime::gc_node_ref_t in : graph_.withInputsOf(node)) {
            preds.push_back(in);
        }
        break;
    }
    case EdgeKind::Sync:
        for (const camel::runtime::gc_node_ref_t pred : syncInputsStorage(graph_, node)) {
            preds.push_back(pred);
        }
        break;
    case EdgeKind::Order:
        for (const camel::runtime::gc_node_ref_t pred : orderInputsStorage(graph_, node)) {
            preds.push_back(pred);
        }
        break;
    case EdgeKind::Wait:
        // The control inputs are gone, so a wait is the sync predecessors: the graph already
        // answers that list (GCGraph::waitInputsOf), and the view does not spell it again
        // (graph_view.h, the wait paragraph).
        return graph_.waitInputsOf(node);
    }
    return preds;
}

std::vector<NodeRef> FrozenGraphAdapter::successors(NodeRef ref, EdgeKind kind) const {
    const camel::runtime::gc_node_ref_t node = static_cast<camel::runtime::gc_node_ref_t>(ref);
    std::vector<NodeRef> users;
    if (!holdsRecord(graph_, ref)) {
        return users;
    }
    switch (kind) {
    case EdgeKind::Data:
        for (const camel::runtime::gc_node_ref_t user : graph_.uses().norm(node)) {
            users.push_back(user);
        }
        for (const camel::runtime::gc_node_ref_t user : graph_.uses().with(node)) {
            users.push_back(user);
        }
        break;
    case EdgeKind::Sync:
        for (const camel::runtime::gc_node_ref_t user : graph_.uses().sync(node)) {
            users.push_back(user);
        }
        break;
    case EdgeKind::Order:
        for (const camel::runtime::gc_node_ref_t user : graph_.uses().order(node)) {
            users.push_back(user);
        }
        break;
    case EdgeKind::Wait:
        return graph_.waitUsersOf(node);
    }
    return users;
}

const std::vector<Edge> &FrozenGraphAdapter::tableOf(EdgeKind kind) const {
    const auto found = tables_.find(static_cast<std::uint8_t>(kind));
    if (found != tables_.end()) {
        return found->second;
    }
    std::vector<Edge> table;
    switch (kind) {
    case EdgeKind::Sync:
        for (camel::runtime::gc_node_ref_t edgeUser = 0; edgeUser < graph_.nodeCount();
             ++edgeUser) {
            for (const camel::runtime::gc_node_ref_t edgePred :
                 syncInputsStorage(graph_, edgeUser)) {
                table.push_back({static_cast<NodeRef>(edgePred), static_cast<NodeRef>(edgeUser)});
            }
        }
        break;
    case EdgeKind::Order:
        for (camel::runtime::gc_node_ref_t edgeUser = 0; edgeUser < graph_.nodeCount();
             ++edgeUser) {
            for (const camel::runtime::gc_node_ref_t edgePred :
                 orderInputsStorage(graph_, edgeUser)) {
                table.push_back({static_cast<NodeRef>(edgePred), static_cast<NodeRef>(edgeUser)});
            }
        }
        break;
    case EdgeKind::Data:
    case EdgeKind::Wait:
        // No stored table: these edges live in the nodes' input runs (and, for a wait, in the sync
        // array beside them), so the whole table is a walk. The same pairs `predecessors` answers,
        // node by node, in node order.
        for (NodeRef ref = 0; ref < nodeSlotCount(); ++ref) {
            if (!holdsRecord(graph_, ref)) {
                continue;
            }
            for (const NodeRef pred : predecessors(ref, kind)) {
                table.push_back({pred, ref});
            }
        }
        break;
    }
    return tables_.emplace(static_cast<std::uint8_t>(kind), std::move(table)).first->second;
}

std::span<const Edge> FrozenGraphAdapter::edges(EdgeKind kind) const { return tableOf(kind); }

std::uint32_t FrozenGraphAdapter::regionCount() const {
    // The view's region 0 is the body, and the frozen table holds the body's record only when the
    // graph has another region: a graph whose only region is its body answers 0 there and one
    // region here (`region(0)` answers the body's record).
    return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(graph_.regionCount()));
}

RegionRecord FrozenGraphAdapter::region(RegionId id) const {
    RegionRecord record;
    const camel::runtime::GCRegion *stored = graph_.region(id);
    if (stored == nullptr) {
        // Region 0 when the table holds nothing but the body, and every id the graph does not have.
        return record;
    }
    // The store's kind and the view's are two enumerations; the correspondence is the table's
    // (`region_kind_table.h`), stated once for both adapters.
    record.kind  = regionKindOf(stored->kind);
    record.owner = stored->owner == camel::runtime::kInvalidNodeRef
                       ? kNoNode
                       : static_cast<NodeRef>(stored->owner);
    record.index = stored->index;
    // The body is in nothing; every other region is in at least the body, so the representation's
    // "0" is a real parent for everything but region 0 itself.
    record.parent = id == 0 ? kNoRegion : static_cast<RegionId>(stored->parent);
    record.result = stored->result == camel::runtime::kInvalidNodeRef
                        ? kNoNode
                        : static_cast<NodeRef>(stored->result);
    // Whether the exit yields one value or a run of elements is the stored record's own field.
    record.exit = static_cast<RegionExit>(stored->exit);
    // The region's tag set is a field of the record the graph keeps, so it is copied with the rest.
    record.attrs = static_cast<camel::core::attr::AttrSetId>(stored->attrs);
    return record;
}

std::span<const NodeRef> FrozenGraphAdapter::regionParameters(RegionId id) const {
    return graph_.regionPorts(id);
}

std::vector<NodeRef> FrozenGraphAdapter::regionNodes(RegionId id) const {
    std::vector<NodeRef> nodes;
    for (NodeRef ref = 0; ref < nodeSlotCount(); ++ref) {
        if (contains(ref) && regionOf(ref) == id) {
            nodes.push_back(ref);
        }
    }
    return nodes;
}

RegionId FrozenGraphAdapter::regionOf(NodeRef ref) const {
    // Any place the graph holds a node at, not only a node of the view: the graph's own region
    // table says where a place runs even when it is not a node here.
    const auto stored = static_cast<camel::runtime::gc_node_ref_t>(ref);
    if (ref >= nodeSlotCount() || graph_.node(stored) == nullptr) {
        return kNoRegion;
    }
    return static_cast<RegionId>(graph_.nodeRegion(stored));
}

bool FrozenGraphAdapter::isAncestorOf(RegionId ancestor, RegionId region) const {
    if (ancestor == kNoRegion || region == kNoRegion) {
        return false;
    }
    return graph_.isAncestorOf(
        static_cast<std::uint32_t>(ancestor),
        static_cast<std::uint32_t>(region));
}

NodeRef FrozenGraphAdapter::branchValueOf(NodeRef pick) const {
    return isBranchValue(pick) ? pick : kNoNode;
}

NodeRef FrozenGraphAdapter::branchOf(NodeRef ref) const {
    return isBranchValue(ref) ? ref : kNoNode;
}

bool FrozenGraphAdapter::isBranchValue(NodeRef ref) const {
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    return node != nullptr && node->kind == GCNodeKind::Pick;
}

std::vector<RegionId> FrozenGraphAdapter::regionsOwnedBy(NodeRef ref) const {
    // One implementation for both representations: the region list says who owns a region, and the
    // table says which kinds of region a node of each kind owns (node_kind_table.h).
    return camel::graph::regionsOwnedBy(*this, ref);
}

CalleeRef FrozenGraphAdapter::calleeOf(NodeRef ref) const {
    CalleeRef callee;
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    if (node == nullptr || node->kind != GCNodeKind::Func) {
        return callee;
    }
    const auto nodeRef = static_cast<camel::runtime::gc_node_ref_t>(ref);
    if (const camel::core::SymId name = graph_.calleeNameOf(nodeRef);
        name != camel::core::kEmptySym) {
        callee.kind = CalleeRef::Kind::Name;
        callee.name = name;
        return callee;
    }
    const camel::runtime::GraphId id = graph_.calleeIdOf(nodeRef);
    if (id == camel::runtime::kInvalidGraphId) {
        // A FUNC node that names no callee yet: the view's `Kind::None`, which says the same.
        return callee;
    }
    GUARD(
        static_cast<bool>(calleeGraphOf_),
        std::format(
            "The node {} names the callee graph {}, and this adapter was built without a way to "
            "name a graph by value. `FrozenGraphAdapter(graph, calleeGraphOf)` is the form that "
            "answers a callee (callee_graph_of.h): answering `Kind::None` here would say the node "
            "calls nothing, which is not what the graph stores.",
            ref,
            camel::runtime::toValue(id)));
    callee.kind  = CalleeRef::Kind::Value;
    callee.graph = calleeGraphOf_(id);
    if (callee.graph == nullptr) {
        // The owner does not hold that graph: it names no graph this adapter can hand out.
        callee.kind = CalleeRef::Kind::None;
    }
    return callee;
}

const Graph *FrozenGraphAdapter::calleeGraphOf(NodeRef ref) const {
    // A frozen graph names a callee by value from the version its reference table holds; it has
    // no table to turn a by-name reference into a graph -- that table is the program's
    // (`CalleeRef` above). A by-name reference, and a node that names no callee, answer nullptr,
    // and a reader that holds the program asks `Program::calleeOf` for the name.
    return graph_.calleeGraphOf(static_cast<camel::runtime::gc_node_ref_t>(ref));
}

camel::core::OperId FrozenGraphAdapter::operatorOf(NodeRef ref) const {
    const GCNode *node = graph_.node(static_cast<camel::runtime::gc_node_ref_t>(ref));
    // `kNoOper` for a kind that names no operator record: every non-OPER node, and the four kinds
    // this view folds into `NodeKind::Oper`. A CAST and a COPY keep no payload at all and a FILL
    // and an ACCS keep their own kind and a place, in both representations, so there is no operator
    // on one of them to answer -- and answering the operator that replaces it would be the guess
    // the face is not allowed to make (graph_view.h says why, and what a caller asks instead). The
    // old face answered an empty URI for them for the same reason (`operUriOf` asks a stored OPER).
    if (node == nullptr || node->kind != GCNodeKind::Oper) {
        return camel::core::kNoOper;
    }
    camel::runtime::GCOperBody body{};
    if (!payloadBodyOf(graph_, static_cast<camel::runtime::gc_node_ref_t>(ref), body)) {
        return camel::core::kNoOper;
    }
    return body.oper;
}

camel::ops::OperShape FrozenGraphAdapter::shapeOf(NodeRef ref) const {
    // The shape of the operation, read through the one function that answers it for a frozen graph
    // (`camel/graph/oper_shape.h`), so the view and a reader holding the graph itself cannot give
    // two answers. A FILL and an ACCS answer `Construction` and `Access` here -- they are the two
    // kinds whose operation the kind states in full -- and a node whose operation is not written
    // down yet (an OPER whose payload is not there, a kind that is none of the four) answers
    // `None`.
    return camel::runtime::shapeOfOperation(
        graph_,
        static_cast<camel::runtime::gc_node_ref_t>(ref));
}

LoopForm FrozenGraphAdapter::loopFormOf(NodeRef ref) const {
    LoopForm form;
    const camel::runtime::gc_node_ref_t node = static_cast<camel::runtime::gc_node_ref_t>(ref);
    const GCNode *stored                     = graph_.node(node);
    if (stored == nullptr || stored->kind != GCNodeKind::Loop) {
        return form;
    }
    form.kind            = graph_.loopKindOf(node);
    form.iterableForm    = graph_.loopIterableFormOf(node);
    form.collectionCount = graph_.loopCollectionCountOf(node);
    return form;
}

} // namespace camel::graph
