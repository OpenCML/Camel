// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * DraftGraphAdapter: `GraphView` over the graph a session is building or editing (`GraphDraft`,
 * camel/runtime/draft.h), reached through the `GraphTransaction` that owns it.
 *
 * The draft side of the two adapters a graph is read through. It keeps the encoder's id table,
 * `kept`: that table is the only way a draft's ids and a graph's ids can be the same answer.
 *
 * Who reads through it: the draft side of the encoder's self-check, the encoder's own `kept` table
 * as the view's numbering, and `lib/test/graph_faces.cpp`.
 *
 * It answers about a graph that is still being changed, so the one thing it must not do is hand
 * back a span into a buffer an edit can move. Where the frozen adapter answers a span into the
 * graph, this one answers a span into the node's own tail, which only an edit of *that node* moves.
 *
 * The mapping is the frozen adapter's table read off the draft's fields; the differences are these,
 * and they are the representation's, not the view's:
 *
 *   DraftNodeHeader::kind                    kindOf            (same four-kind folding)
 *   DraftNodeHeader::dataType                typeOf
 *   DraftNodeHeader::runtimeFlags            nothing: a macro is the record of the callee or of
 *                                            the operator (2.2), a constant is `constantOf`
 *   DraftNodeHeader::origin                  originOf
 *   DraftNodeHeader::region                  regionOf
 *   DraftNodeView::normInputs/withInputs     inputs(ref, Normal) / inputs(ref, Context)
 *   (there is no control-input group)        nothing: "this node belongs to that arm" is the region
 *                                            the node is in, and "this one runs after that one" is
 * a wait, which predecessors(ref, Wait) answers normUsersOf / withUsersOf                users(ref,
 * Normal) / users(ref, Context) (both input groups at once)              predecessors(ref, Data) /
 * successors(ref, Data) DraftNodeView::syncInputs                predecessors(ref, Sync)
 *   DraftNodeView::orderInputs               predecessors(ref, Order)
 *   DraftNodeView::syncUsers/orderUsers      successors(ref, Sync) / successors(ref, Order)
 *   DraftNodeView::waitInputs/waitUsers      predecessors(ref, Wait) / successors(ref, Wait)
 *   DraftNodeHeader::attrs                   attrsOf
 *   DraftNodeHeader::permissions             permissionsOf, and effectivePermissionsOf for the
 *                                            permission in effect under a policy (`#strict`)
 *   GraphDraft::region / nodeRegion          region / regionOf
 *   regionPort(i) + GCRegion.portBegin/Count regionParameters
 *   armRegionOf / loopRegionOf               regionsOwnedBy
 *   payloadGraphs (by index) + `kept`        calleeOf, as the graph that id names (by value)
 *   GCOperBody in the payload tail           operatorOf         (same four kinds: gc_graph_view.h)
 *   LOOP payload                             loopFormOf
 *   entryNode / exitNode                     exit
 *   closureNodes                             ports(Capture)
 *   closureType                              nothing: the captures' types are ports(Capture)
 *   staticSlots                              constantOf and staticIndexOf, per DATA node, and
 *                                            staticSlotCount for how many there are
 *   DraftNodeHeader::dataIndex               staticIndexOf for its negative half (the static
 *                                            area's index, which is content); nothing for its
 *                                            non-negative one, which is the execution plan's slot
 *                                            (section 13)
 *   (nothing: a draft has no name)           name, empty -- the name is `encode`'s argument
 *
 * `kept`, when it is given, is the same id table the encoder builds (`liveDraftNodes`): `kept[i]`
 * is the draft's node the runtime graph's node `i` is built from. A draft read beside the graph it
 * was encoded to must use it, because encoding drops the front end's placeholders and numbers what
 * is left from zero; a draft read on its own answers its own ids, which is what a lift reading a
 * draft it just built wants.
 */

#pragma once

#include "camel/graph/callee_graph_of.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph_txn.h"

#include <optional>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace camel::graph {

static_assert(
    std::is_same_v<NodeRef, camel::runtime::gc_node_ref_t>,
    "The view's NodeRef is the draft's gc_node_ref_t, which is the frozen graph's.");

class DraftGraphAdapter final : public GraphView {
  public:
    /// The face of a draft read on its own: its own ids, no table.
    /// `calleeGraphOf` is how a callee referred to by value is named (`callee_graph_of.h`): the
    /// draft stores a `GraphId` and its owner holds the graph. Without it the adapter answers
    /// every other question and refuses a callee, rather than answering that a node calls nothing.
    explicit DraftGraphAdapter(
        const camel::runtime::GraphTransaction &transaction, CalleeGraphOf calleeGraphOf = {})
        : graph_(&transaction.graph()), calleeGraphOf_(std::move(calleeGraphOf)) {}

    /// The face of a draft its owner holds directly -- a builder mid-construction has the draft and
    /// no transaction, and a transaction is only the handle to it. The two forms answer the same
    /// draft; a caller that has a transaction passes it, so the handle it holds and the graph this
    /// reads cannot be two different ones.
    explicit DraftGraphAdapter(
        const camel::runtime::GraphDraft &draft, CalleeGraphOf calleeGraphOf = {})
        : graph_(&draft), calleeGraphOf_(std::move(calleeGraphOf)) {}

    /// The face of a draft read beside the graph it was encoded to, through the encoder's id table.
    DraftGraphAdapter(
        const camel::runtime::GraphTransaction &transaction, std::span<const NodeRef> kept,
        CalleeGraphOf calleeGraphOf = {})
        : graph_(&transaction.graph()), kept_(kept), calleeGraphOf_(std::move(calleeGraphOf)) {
        if (!kept_.empty()) {
            viewOf_.assign(graph_->nodeSlotCount(), kNoNode);
            for (std::size_t view = 0; view < kept_.size(); ++view) {
                if (kept_[view] < viewOf_.size()) {
                    viewOf_[kept_[view]] = static_cast<NodeRef>(view);
                }
            }
        }
    }

    camel::core::type::FunctionType *funcType() const override;
    std::vector<NodeRef> ports(PortGroup group) const override;
    std::size_t captureCount() const override;
    NodeRef exit() const override;
    NodeRef returnValue() const override;
    std::string_view name() const override;
    bool nameComesFromSource() const override;

    std::uint32_t nodeSlotCount() const override;
    bool contains(NodeRef ref) const override;
    NodeKind kindOf(NodeRef ref) const override;
    std::optional<NodeKind> kindOfNode(NodeRef ref) const override;
    const camel::core::type::Type *typeOf(NodeRef ref) const override;
    std::optional<::slot_t> constantOf(NodeRef ref) const override;
    std::optional<std::uint32_t> staticIndexOf(NodeRef ref) const override;
    std::uint32_t staticSlotCount() const override;
    std::uint64_t originOf(NodeRef ref) const override;
    camel::core::attr::AttrSetId attrsOf(NodeRef ref) const override;
    camel::core::sem::PermissionMask permissionsOf(NodeRef ref) const override;
    camel::core::sem::PermissionMask effectivePermissionsOf(
        NodeRef ref, const camel::core::sem::NumericPolicy &policy) const override;

    std::span<const NodeRef> inputs(NodeRef ref, PortGroup group) const override;
    std::span<const NodeRef> users(NodeRef ref, PortGroup group) const override;
    std::vector<NodeRef> predecessors(NodeRef ref, EdgeKind kind) const override;
    std::vector<NodeRef> successors(NodeRef ref, EdgeKind kind) const override;
    std::span<const Edge> edges(EdgeKind kind) const override;

    std::uint32_t regionCount() const override;
    RegionRecord region(RegionId id) const override;
    std::span<const NodeRef> regionParameters(RegionId id) const override;
    std::vector<NodeRef> regionNodes(RegionId id) const override;
    RegionId regionOf(NodeRef ref) const override;
    bool isAncestorOf(RegionId ancestor, RegionId region) const override;
    std::vector<RegionId> regionsOwnedBy(NodeRef ref) const override;

    NodeRef branchValueOf(NodeRef pick) const override;
    NodeRef branchOf(NodeRef ref) const override;
    bool isBranchValue(NodeRef ref) const override;

    CalleeRef calleeOf(NodeRef ref) const override;
    const Graph *calleeGraphOf(NodeRef ref) const override;
    camel::core::OperId operatorOf(NodeRef ref) const override;
    camel::ops::OperShape shapeOf(NodeRef ref) const override;
    LoopForm loopFormOf(NodeRef ref) const override;

  private:
    /// The whole table of one edge kind, built once per kind (`edges`): a draft stores its edges on
    /// the node, so a table is a walk of the nodes. Kept for the same reason `translated_` is --
    /// the projection cannot be handed out where it lies -- and it decides nothing.
    const std::vector<Edge> &tableOf(EdgeKind kind) const;
    /// True when the draft holds a live node at the view's `ref`, whether or not the view has a
    /// *node* there: `regionOf` / `exit` answer for places rather than for nodes. `contains` is
    /// this and the kind.
    bool holdsPlace(NodeRef ref) const;
    /// The draft's node the view's node `ref` is: `ref` itself when no table was given, else
    /// `kept_[ref]`, and `kNoNode` when the table says the runtime graph has no such node (a
    /// placeholder, or one outside the reachable set).
    NodeRef sourceOf(NodeRef ref) const;
    /// One of the draft's ids as the view's: the view id `viewOf_` holds it at, or `kNoNode` when
    /// the node it names is not one the runtime graph has. Only meaningful with a table.
    NodeRef viewIdOf(NodeRef draftId) const;
    /// A list of the draft's ids translated the way `inputs` translates one.
    std::vector<NodeRef> viewIdsOf(std::span<const NodeRef> draftIds) const;
    /// One entry of a side array (a sync or an order edge), translated and left out when the table
    /// cannot name it: see the definition.
    void pushMapped(std::vector<NodeRef> &into, NodeRef draftId) const;
    /// A translated list, kept in a buffer this adapter owns, one per `slot`: the view's ids are
    /// the encoder's numbering and the draft's are its own, so a list read through a table cannot
    /// be handed out where it lies. `slot` names the *question* -- one slot per (node, group) of
    /// `inputs`, per (node, group) of `users`, per region of `regionParameters` -- so an answer
    /// stays valid until the same question is asked again, and answers to different questions
    /// never share a buffer. Only used when a table was given: without one, `inputs` and `users`
    /// answer the draft's own span and nothing is copied.
    std::span<const NodeRef> translated(std::uint64_t slot, std::span<const NodeRef> list) const;

    static NodeKind viewKind(camel::runtime::GCNodeKind stored);

    /// The draft this adapter reads: whoever built the adapter keeps it alive (a transaction owns
    /// its draft, and a borrowed draft outlives the handle to it).
    const camel::runtime::GraphDraft *graph_;
    std::span<const NodeRef> kept_;
    /// The draft's node ids as the view's, one cell per draft node slot
    /// (`camel/runtime/draft.h#GraphDraft::nodeSlotCount`): the view id `kept_` holds the draft's
    /// node at, or `kNoNode` when the table does not name it. Filled once from the table, so
    /// translating an id is a lookup and no walk of `kept_`.
    std::vector<NodeRef> viewOf_;
    CalleeGraphOf calleeGraphOf_;
    mutable std::unordered_map<std::uint64_t, std::vector<NodeRef>> translated_;
    mutable std::unordered_map<std::uint8_t, std::vector<Edge>> tables_;
};

/// The draft's side array of one edge kind, untranslated (a sync or an order edge names the node's
/// own id): what `predecessors` answers for `Sync` and `Order`. Named for the same reason as the
/// frozen form: the adapter reads the draft it was built over, and no other reader spells the
/// accessor.
std::span<const NodeRef> syncInputsStorage(const camel::runtime::GraphDraft &draft, NodeRef ref);
std::span<const NodeRef> orderInputsStorage(const camel::runtime::GraphDraft &draft, NodeRef ref);

} // namespace camel::graph