// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/string.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/graph.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace camel::runtime {

/// The three fields of a node record these readings ask, on the two faces that carry a payload: a
/// frozen graph (`GCGraph`) hands out a record whose `kind`, `dataType()` and `dataIndex` are
/// members, and a draft hands out `DraftNode`, which keeps the same three under `header`. Asking
/// them through these keeps every reader below written once, for both.
namespace payload_detail {

/// How many places the face numbers its nodes in: a draft counts its live nodes in `nodeCount()`
/// and its places (live and removed) in `nodeSlotCount()`, and a ref is bound by the places.
template <typename Graph> inline size_t placeCountOf(const Graph &graph) noexcept {
    if constexpr (requires { graph.nodeSlotCount(); }) {
        return static_cast<size_t>(graph.nodeSlotCount());
    } else {
        return static_cast<size_t>(graph.nodeCount());
    }
}

template <typename Node> inline runtime::GCNodeKind kindOf(const Node *node) noexcept {
    if constexpr (requires { node->kind; }) {
        return node->kind;
    } else {
        return node->header.kind;
    }
}

template <typename Node> inline camel::core::type::Type *dataTypeOf(const Node *node) noexcept {
    if constexpr (requires { node->dataType(); }) {
        return node->dataType();
    } else if constexpr (requires { node->header.dataType; }) {
        return node->header.dataType;
    } else {
        // A reader that hands out the header itself (DraftGateReader in draft.h) keeps the type
        // beside `kind` and `dataIndex`, as the header of a DraftNode does.
        return node->dataType;
    }
}

template <typename Node> inline runtime::gc_slot_idx_t dataIndexOf(const Node *node) noexcept {
    if constexpr (requires { node->dataIndex; }) {
        return node->dataIndex;
    } else {
        return node->header.dataIndex;
    }
}

/// Whether node `ref` has a payload: a frozen graph answers it of the record
/// (`GCNode::hasPayload`), a draft's record holds the count.
template <typename Graph>
inline bool hasPayloadOf(const Graph &graph, runtime::gc_node_ref_t ref) noexcept {
    if constexpr (requires { graph.hasPayload(ref); }) {
        return graph.hasPayload(ref);
    } else if constexpr (requires { graph.node(ref)->hasPayload(); }) {
        const auto *node = graph.node(ref);
        return node != nullptr && node->hasPayload();
    } else {
        const auto *node = graph.node(ref);
        return node != nullptr && node->header.payloadBytes > 0;
    }
}

/// The operator an operator node names, `kNoOper` when it names none: out of the body a frozen
/// graph points at (`nodeBodyAs`), out of the operator id a face that answers one names, or out of
/// the payload bytes a draft keeps -- the same `GCOperBody`. This is what a reader asks the
/// operator's record by; the URI beside it is a name, and no reading of a shape asks a name.
template <typename Graph>
inline camel::core::OperId operOf(const Graph &graph, runtime::gc_node_ref_t ref) noexcept {
    if constexpr (requires { graph.template nodeBodyAs<runtime::GCOperBody>(ref); }) {
        const auto *body = graph.template nodeBodyAs<runtime::GCOperBody>(ref);
        return body == nullptr ? camel::core::kNoOper : body->oper;
    } else if constexpr (requires { graph.operatorOf(ref); }) {
        return graph.operatorOf(ref);
    } else {
        const std::span<const std::byte> bytes = graph.payloadOf(ref);
        if (bytes.size() < sizeof(runtime::GCOperBody)) {
            return camel::core::kNoOper;
        }
        return reinterpret_cast<const runtime::GCOperBody *>(bytes.data())->oper;
    }
}

/// The URI of an operator node: out of the body a frozen graph points at (`nodeBodyAs`), out of the
/// URI a face that answers one names, or out of the payload bytes a draft keeps -- the same
/// `GCOperBody`. A name is what a diagnostic prints and what a rule set is keyed by; it is not what
/// a shape is read from (`operOf` above, `camel/graph/oper_shape.h`).
template <typename Graph>
inline std::string_view uriOf(const Graph &graph, runtime::gc_node_ref_t ref) noexcept {
    if constexpr (requires { graph.template nodeBodyAs<runtime::GCOperBody>(ref); }) {
        const auto *body = graph.template nodeBodyAs<runtime::GCOperBody>(ref);
        return body == nullptr ? std::string_view() : std::string_view(body->uri());
    } else if constexpr (requires { graph.operUriOf(ref); }) {
        return graph.operUriOf(ref);
    } else {
        const std::span<const std::byte> bytes = graph.payloadOf(ref);
        if (bytes.size() < sizeof(runtime::GCOperBody)) {
            return std::string_view();
        }
        return std::string_view(reinterpret_cast<const runtime::GCOperBody *>(bytes.data())->uri());
    }
}

} // namespace payload_detail

/*
 * The four **ordinary operators** the compiler writes when it lowers a construct -- a conversion
 * (`:op/cast`), a copy (`:op/copy`), a construction (`:op/fill`) and a member read (`:op/access`,
 * `:op/access_key`) -- read as the operators they are.
 *
 * **Why one place.** A reader that has to know "is this node a construction" asks here, once: a
 * construction is an OPER node whose operator says it constructs, and a site that asks it in its
 * own words answers it for one form only. The sites that ask it (`jvp.cpp`, `module.cpp`,
 * `rule_expand.cpp`, `split.cpp`, `split_loop_cut.cpp`, `split_internal.h`, `transpose/walk.cpp`,
 * `transpose/walkmachinery.cpp`) ask it here:
 *
 *     if (nodeOperatorOf(graph, ref) == NodeOperator::Fill) { ... }
 *
 * The OPER arm of `nodeOperatorOf(Graph, ref)` answers from the operator record: it reads the
 * operator the node names out of `GCOperBody` and asks `camel/graph/oper_shape.h` what shape that
 * operator states. There is no table of URI text here: the four are stated once, where they are
 * registered (`declareShape`), and a reader that compared the letters of a URI held a second
 * statement of one fact that nothing kept in step with the first.
 *
 * **Two faces, one question.** The overloads below are templates over the face, because both a
 * frozen graph (`GCGraph`) and the graph a session is editing (`GraphDraft`) answer `nodeCount()`,
 * `node(ref)` and the operator a node names. The payload readers at the bottom are templated over
 * the face as well, and they read the bytes where the face keeps them: a frozen graph's payload is
 * pointed at, a draft's is copied out (`payloadOf`), and neither is reinterpreted in place.
 *
 * `GraphView` (`camel/graph/graph_view.h`) is deliberately not one of these faces: it answers a
 * node's kind, its type and its ports, and it does not hand out a payload at all.
 *
 * **A member read is asked of `memberReadOf`, and its shape is the declared one.** The declaration
 * is the authority (`__access_value__`, `builtin/operators/struct.cpp`): one ordinary operand, the
 * value, and the member -- a place or a name -- as the call's `with` argument. A reader that did
 * not see a member read does not project its cotangent, which is a wrong number rather than a
 * refusal; and a keyed read copied as a place indexed a `Struct` as a `Tuple`.
 */

/// Which of the four operators a node is, when it is one of them.
enum class NodeOperator : uint8_t {
    NotOne = 0,
    Cast,
    Copy,
    Fill,
    Access,
};

/// The case a copy walk switches a node on: the four families by their operator, every other kind
/// by its kind. `Other` is what a walk's `default:` already covered (a `Dead` place and the
/// reserved `Bind` never reach a frozen graph, and a walk that meets one has no reading for it).
enum class NodeCase : uint8_t {
    Data,
    Port,
    Pick,
    Call,
    Func,
    Oper,
    Gate,
    Loop,
    Each,
    Bind,
    Cast,
    Copy,
    Fill,
    Access,
    Other,
};

/// The same question in the form a copy walk's `switch` needs. The kind is the view's
/// (`camel/graph/node_kind_table.h`) and not the record's byte: the two name the same ten, so this
/// is a rename.
inline NodeCase nodeCaseOf(camel::graph::NodeKind kind) noexcept {
    switch (kind) {
    case camel::graph::NodeKind::Data:
        return NodeCase::Data;
    case camel::graph::NodeKind::Port:
        return NodeCase::Port;
    case camel::graph::NodeKind::Pick:
        return NodeCase::Pick;
    case camel::graph::NodeKind::Call:
        return NodeCase::Call;
    case camel::graph::NodeKind::Func:
        return NodeCase::Func;
    case camel::graph::NodeKind::Oper:
        return NodeCase::Oper;
    case camel::graph::NodeKind::Gate:
        return NodeCase::Gate;
    case camel::graph::NodeKind::Loop:
        return NodeCase::Loop;
    case camel::graph::NodeKind::Each:
        return NodeCase::Each;
    case camel::graph::NodeKind::Bind:
        return NodeCase::Bind;
    default:
        return NodeCase::Other;
    }
}

/// Which of the four operators a shape stands for, `NotOne` for an operator that is not one of
/// them. The record's vocabulary (`camel/core/oper_shape.h`) and this file's name the same four, so
/// this is a rename and not a second reading of the fact.
///
/// `Conversion`, `Entering` and `Refining` are three case labels on one body, not a family: the
/// record states three shapes (a conversion is interpreted against the safety table of its pair, an
/// entering cannot fail, a refinement checks the shape of the extent its call carries), and what
/// this function answers is the *lowering* a back end runs, which for all three is the cast's --
/// one ordinary operand, its value taken as the node's type. A reader that needs to know which of
/// the three it has asks `shapeOfOperator` itself, or `takesItsOperandAsItsType` for "any of them".
inline NodeOperator nodeOperatorOf(camel::ops::OperShape shape) noexcept {
    switch (shape) {
    case camel::ops::OperShape::Conversion:
    case camel::ops::OperShape::Entering:
    case camel::ops::OperShape::Refining:
        return NodeOperator::Cast;
    case camel::ops::OperShape::Clone:
        return NodeOperator::Copy;
    case camel::ops::OperShape::Construction:
        return NodeOperator::Fill;
    case camel::ops::OperShape::Access:
        return NodeOperator::Access;
    case camel::ops::OperShape::LastElement:
        break; // a read of one position: no lowering of its own, and not one of the four
    case camel::ops::OperShape::LengthOnly:
        break; // a read of the length: likewise no lowering, and not one of the four
    case camel::ops::OperShape::Emptiness:
        break; // a read of the emptiness: likewise no lowering, and not one of the four
    case camel::ops::OperShape::None:
        break;
    }
    return NodeOperator::NotOne;
}

/// Which of the four operators node `ref` of `graph` is. A ref that is not a node is `NotOne`.
///
/// `Graph` is a frozen graph or a draft: both answer `nodeCount()` and a record for `node(ref)`,
/// and the three fields these readings ask of that record are `kind`, `dataType` and `dataIndex` in
/// both (a draft keeps them under `header`, see `payload_detail`).
template <typename Graph>
inline NodeOperator nodeOperatorOf(const Graph &graph, runtime::gc_node_ref_t ref) noexcept {
    if (ref >= payload_detail::placeCountOf(graph)) {
        return NodeOperator::NotOne;
    }
    const auto *node = graph.node(ref);
    if (node == nullptr) {
        return NodeOperator::NotOne;
    }
    if (graph.view().kindOfNode(ref) != camel::graph::NodeKind::Oper) {
        return NodeOperator::NotOne;
    }
    // An OPER node is one of the four by what its **operator record** says, and by nothing else:
    // the shape is stated once, where the operator is registered (`declareShape`), and a reader
    // that decoded the letters of the URI instead held a second statement of one fact. The record
    // asks nothing of the URI text, so an operator whose name happens to spell one of the four is
    // read as what it is, and one the front end hands over as an ordinary call is read as the
    // operation it performs.
    return nodeOperatorOf(camel::runtime::shapeOfOperator(payload_detail::operOf(graph, ref)));
}

/// Which case node `ref` is. A ref that is not a node is `Other`, the case a walk's `default:`
/// already answered.
inline NodeCase nodeCaseOf(const runtime::GCGraph &graph, runtime::gc_node_ref_t ref) noexcept {
    switch (nodeOperatorOf(graph, ref)) {
    case NodeOperator::Cast:
        return NodeCase::Cast;
    case NodeOperator::Copy:
        return NodeCase::Copy;
    case NodeOperator::Fill:
        return NodeCase::Fill;
    case NodeOperator::Access:
        return NodeCase::Access;
    case NodeOperator::NotOne:
        break;
    }
    if (ref >= payload_detail::placeCountOf(graph)) {
        return NodeCase::Other;
    }
    const std::optional<camel::graph::NodeKind> kind = graph.view().kindOfNode(ref);
    return kind ? nodeCaseOf(*kind) : NodeCase::Other;
}

/// What a construction says: which kind of aggregate it builds, the values it writes, and the slot
/// each value fills. The two forms state it in different places and this answers both -- a FILL
/// node from its body and its with-inputs, a `fill` call from its ordinary operands (the template
/// first, then the values, which are already in the target type's layout order).
struct FillPayload {
    runtime::GCFillKind fillKind = runtime::GCFillKind::Tuple;
    /// The template the aggregate is cloned from: a constant of the target type, the first
    /// ordinary operand.
    runtime::gc_node_ref_t tmpl = runtime::kInvalidNodeRef;
    /// The values the construction writes, in the order the node writes them.
    std::vector<runtime::gc_node_ref_t> values;
    /// The slot the k-th value fills: `0 .. n-1` unless the call states the components in its
    /// `with` arguments (one `int` constant per value); a value the table does not list leaves the
    /// rest of the aggregate as the template has it.
    std::vector<runtime::gc_slot_idx_t> slots;

    /// The slot of the k-th value; a value the table does not reach fills its own place.
    runtime::gc_slot_idx_t slotOf(size_t k) const noexcept {
        return k < slots.size() ? slots[k] : static_cast<runtime::gc_slot_idx_t>(k);
    }
    size_t size() const noexcept { return values.size(); }
};

namespace payload_detail {

/// The constant a DATA node stands for (`-dataIndex` in the static area, the numbering
/// `GCGraph::staticSlots` and both read faces share), or nullptr when `ref` is no constant. A
/// place and a name are both constants the program wrote, and reading one at a time other than
/// export time is what makes a construction or a member read say what it does.
template <typename Graph>
const ::slot_t *constantOf(const Graph &graph, runtime::gc_node_ref_t ref) {
    const auto *node = graph.node(ref);
    if (node == nullptr || payload_detail::kindOf(node) != runtime::GCNodeKind::Data ||
        payload_detail::dataIndexOf(node) >= 0) {
        return nullptr;
    }
    const auto slots = graph.staticSlots();
    const size_t at = static_cast<size_t>(-static_cast<int64_t>(payload_detail::dataIndexOf(node)));
    return at < slots.size() ? &slots[at] : nullptr;
}

/// Which construction a value of this type is: the kind a call's operands do not state and a FILL
/// body does.
runtime::GCFillKind fillKindOfType(const camel::core::type::Type *type) noexcept;

} // namespace payload_detail

/// The component the k-th value of the construction `ref` fills: the `with` constant the call
/// states for it, or k when the call states none (the values fill components 0 .. n-1). The one
/// place that knows how a construction encodes its slots; nothing allocates. nullopt when the call
/// states a slot list that is not one constant per value.
template <typename Graph>
inline std::optional<runtime::gc_slot_idx_t>
constructionSlotAt(const Graph &graph, runtime::gc_node_ref_t ref, size_t k) {
    const auto with = graph.withInputsOf(ref);
    if (with.empty()) {
        return static_cast<runtime::gc_slot_idx_t>(k);
    }
    if (k >= with.size()) {
        return std::nullopt;
    }
    const ::slot_t *constant = payload_detail::constantOf(graph, with[k]);
    if (constant == nullptr) {
        return std::nullopt;
    }
    const int64_t at = camel::core::rtdata::fromSlot<int64_t>(*constant);
    if (at < 0) {
        return std::nullopt;
    }
    return static_cast<runtime::gc_slot_idx_t>(at);
}

/// The construction `ref` is, or nullopt when it is not one. Answers a FILL node and a `:op/fill`
/// call alike: the kind from the body, or from the type the call's value has.
template <typename Graph>
std::optional<FillPayload> fillPayloadOf(const Graph &graph, runtime::gc_node_ref_t ref) {
    const auto *node = graph.node(ref);
    if (node == nullptr) {
        return std::nullopt;
    }
    FillPayload payload;
    if (nodeOperatorOf(graph, ref) != NodeOperator::Fill) {
        return std::nullopt;
    }
    const auto norm = graph.normInputsOf(ref);
    if (norm.empty()) {
        return std::nullopt;
    }
    payload.fillKind = payload_detail::fillKindOfType(payload_detail::dataTypeOf(node));
    payload.tmpl     = norm.front();
    payload.values.assign(norm.begin() + 1, norm.end());
    payload.slots.resize(payload.values.size());
    for (size_t i = 0; i < payload.slots.size(); ++i) {
        payload.slots[i] = static_cast<runtime::gc_slot_idx_t>(i);
    }
    // The components the values fill: one `int` constant per value when the call states them.
    if (const auto with = graph.withInputsOf(ref);
        !with.empty() && with.size() != payload.values.size()) {
        return std::nullopt;
    }
    for (size_t i = 0; i < payload.slots.size(); ++i) {
        const auto slot = constructionSlotAt(graph, ref, i);
        if (!slot.has_value()) {
            return std::nullopt;
        }
        payload.slots[i] = *slot;
    }
    return payload;
}

/// What a bind says: the graph it names and the values it closes that graph over, in the order of
/// the target's closure tuple (capture k fills slot k of the function value's closure).
struct BindPayload {
    runtime::GraphId target = runtime::kInvalidGraphId;
    std::vector<runtime::gc_node_ref_t> captures;
};

/// The bind `ref` is, or nullopt when it is not one. A template over the face for the reason
/// `fillPayloadOf` is one: a frozen graph and a draft both answer `node`, `calleeIdOf` and
/// `withInputsOf`.
template <typename Graph>
std::optional<BindPayload> bindOf(const Graph &graph, runtime::gc_node_ref_t ref) {
    const auto *node = graph.node(ref);
    if (node == nullptr || payload_detail::kindOf(node) != runtime::GCNodeKind::Bind) {
        return std::nullopt;
    }
    BindPayload bound;
    bound.target        = graph.calleeIdOf(ref);
    const auto captures = graph.withInputsOf(ref);
    bound.captures.assign(captures.begin(), captures.end());
    return bound;
}

/// A member read's answer, in the form a walk asks it: which member of which value. A member read
/// is a call of `:op/access` (by place) or `:op/access_key` (by key), the member carried as the
/// call's `with` argument (`lib/std/prelude.cml`).
struct MemberRead {
    runtime::MemberKind kind     = runtime::MemberKind::TupleIndex;
    runtime::gc_node_ref_t value = runtime::kInvalidNodeRef; // the aggregate the member is read of
    uint32_t place               = 0;                        // TupleIndex: which member
    std::string key;                                         // StructKey: which member, by name
};

/// The member read `ref` is, or nothing when it is not one -- or is not the shape its declaration
/// states. A node like that is reported by name where it runs (the kernel's own reading of its
/// operands), so this answers "not a read" here instead of a second opinion about it.
///
/// The declaration is the authority (`__access_value__`, `builtin/operators/struct.cpp`): one
/// ordinary operand, the value, and the member -- a place or a name -- as the call's `with`
/// argument (`norm.size() == 1`, `with.size() == 1`). A reader that took the member from the
/// ordinary operands was reading a shape nobody declared.
///
/// A template over the reader for the reason `fillPayloadOf` is one: the faces this directory reads
/// answer `node`, `normInputsOf` and `withInputsOf`, and the payload is asked of `payload_detail`.
template <typename Reader>
inline std::optional<MemberRead> memberReadOf(const Reader &graph, runtime::gc_node_ref_t ref) {
    const auto *const record = graph.node(ref);
    if (record == nullptr || payload_detail::kindOf(record) != runtime::GCNodeKind::Oper ||
        !payload_detail::hasPayloadOf(graph, ref)) {
        return std::nullopt;
    }
    const camel::core::OperId oper = payload_detail::operOf(graph, ref);
    const auto &known              = camel::core::constructedOperators();
    const bool byKey               = oper == known.accessKey;
    if (!byKey && oper != known.access) {
        return std::nullopt;
    }
    const auto norm   = graph.normInputsOf(ref);
    const auto member = graph.withInputsOf(ref);
    if (norm.size() != 1 || member.size() != 1) {
        return std::nullopt;
    }
    const ::slot_t *constant = payload_detail::constantOf(graph, member.front());
    if (constant == nullptr) {
        return std::nullopt;
    }
    MemberRead read{
        .kind  = byKey ? runtime::MemberKind::StructKey : runtime::MemberKind::TupleIndex,
        .value = norm.front()};
    if (byKey) {
        const auto *text = camel::core::rtdata::fromSlot<::String *>(*constant);
        if (text == nullptr) {
            return std::nullopt;
        }
        read.key = text->toString();
    } else {
        const int64_t place = camel::core::rtdata::fromSlot<int64_t>(*constant);
        if (place < 0) {
            return std::nullopt;
        }
        read.place = static_cast<uint32_t>(place);
    }
    return read;
}

/// The same reading over `GraphView`, which answers a node's kind, operator, inputs and constant
/// without handing out the record those are stored in.
inline std::optional<MemberRead>
memberReadOf(const camel::graph::GraphView &view, runtime::gc_node_ref_t ref) {
    if (!view.contains(ref) || view.kindOf(ref) != camel::graph::NodeKind::Oper ||
        !view.isOperRecord(ref)) {
        return std::nullopt;
    }
    const camel::core::OperId oper = view.operatorOf(ref);
    const auto &known              = camel::core::constructedOperators();
    const bool byKey               = oper == known.accessKey;
    if (!byKey && oper != known.access) {
        return std::nullopt;
    }
    const auto norm   = view.inputs(ref, camel::graph::PortGroup::Normal);
    const auto member = view.inputs(ref, camel::graph::PortGroup::Context);
    if (norm.size() != 1 || member.size() != 1) {
        return std::nullopt;
    }
    const std::optional<::slot_t> constant = view.constantOf(member.front());
    if (!constant.has_value()) {
        return std::nullopt;
    }
    MemberRead read{
        .kind  = byKey ? runtime::MemberKind::StructKey : runtime::MemberKind::TupleIndex,
        .value = norm.front()};
    if (byKey) {
        const auto *text = camel::core::rtdata::fromSlot<::String *>(*constant);
        if (text == nullptr) {
            return std::nullopt;
        }
        read.key = text->toString();
    } else {
        const int64_t place = camel::core::rtdata::fromSlot<int64_t>(*constant);
        if (place < 0) {
            return std::nullopt;
        }
        read.place = static_cast<uint32_t>(place);
    }
    return read;
}

/// The shape a frame-running back end runs **inline**, by its own fast path, instead of through the
/// operator's implementation: an OPER node that is a construction or
/// a member read **in the shape its declaration states** (`fillPayloadOf`, `memberReadOf`) -- a
/// call of one of those operators whose operands are laid out otherwise runs as the operator it
/// names. None for every other node. Asked once when a plan is built (`ExecNode::shape`), so
/// running a node asks nothing.
inline OperShape inlineShapeOf(const GCGraph &graph, gc_node_ref_t ref) noexcept {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return OperShape::None;
    }
    if (node->kind != GCNodeKind::Oper) {
        return OperShape::None;
    }
    switch (shapeOfOperation(graph, ref)) {
    case OperShape::Access:
        return memberReadOf(graph, ref).has_value() ? OperShape::Access : OperShape::None;
    case OperShape::Construction:
        return fillPayloadOf(graph, ref).has_value() ? OperShape::Construction : OperShape::None;
    default:
        return OperShape::None;
    }
}

} // namespace camel::runtime