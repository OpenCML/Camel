// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Compile-time host around the editable draft.
 *
 * The old Graph/Node layer should disappear over time. This builder is the
 * destination host for compile-time services that must remain outside the
 * shared editable graph core.
 */

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/core/context/context.h"
#include "camel/core/graph_id.h"
#include "camel/core/operator_table.h"

#include "camel/core/rtdata/conv.h"
#include "camel/core/source/manager.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/func.h"
#include "camel/facts/facts.h"
#include "camel/runtime/graph.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace camel::compile::gir {

using camel::core::rtdata::Object;
using camel::core::rtdata::toSlot;

namespace {

// First block of a graph's arena. The arena holds the graph's constant objects and function
// values; a block of 256 KB for each graph that has one filled the 16 MB meta space with 62
// graphs (62 functions that each return a string literal could not be compiled).
constexpr size_t kInitialArenaBlockBytes = 1024;

/// What the registry remembers about a draft that has a builder: who owns it, and the epoch the
/// draft was made with. The epoch is kept here, put in while the draft was alive, and never asked
/// of the draft again -- a handle outlives the draft it names, so answering a handle by reading
/// that draft reads memory that may already have been released and handed to another draft.
struct DraftRegistration {
    DraftGraphBuilder *builder = nullptr;
    uint64_t epoch             = 0;
};

/// The registry the builder on this thread is using. A pointer only: the registry itself lives in
/// the context, and the Builder that pushed it puts the previous one back when it is destroyed.
thread_local DraftOwners *activeDraftOwners = nullptr;

} // namespace

/// A draft in the registry is only an identity, never a type: what the table answers is which
/// builder a handle's address belongs to, and the address is all it is asked. The key keeps its
/// own type -- `const runtime::GraphDraft *` -- so a pointer of another type cannot be handed to
/// the table, and that check stays in the compiler rather than in a convention about addresses.
struct DraftOwners::State {
    mutable std::mutex mutex;
    std::unordered_map<const runtime::GraphDraft *, DraftRegistration> owners;
    // The fact store of the program whose drafts are being made (Builder::openDraftFacts). Weak:
    // the program's builder state owns the store, and the registry outlives every program built on
    // the context, so a cleared or expired slot is the ordinary state between programs.
    std::weak_ptr<camel::facts::Store> draftFacts;
};

DraftOwners::DraftOwners() : state_(std::make_unique<State>()) {}

DraftOwners::~DraftOwners() = default;

void DraftOwners::add(
    const runtime::GraphDraft *draft, DraftGraphBuilder *builder, uint64_t epoch) {
    std::lock_guard lock(state_->mutex);
    state_->owners[draft] = DraftRegistration{builder, epoch};
}

void DraftOwners::remove(const runtime::GraphDraft *draft) {
    std::lock_guard lock(state_->mutex);
    state_->owners.erase(draft);
}

DraftGraphBuilder *DraftOwners::find(const runtime::DraftNodeRef &node) const {
    if (node.draft == nullptr) {
        return nullptr;
    }
    // The registration answers, and it is asked without reading the draft. Two things can be there:
    // nothing, because the draft was released with its builder, or a later draft that the allocator
    // put at the same address and that is registered itself. Both are decided from what a builder
    // wrote down while it was alive -- the address and the epoch its draft was made with -- and
    // never from the draft the handle names: a handle outlives that draft, so nothing at the
    // address is this call's to read, not even for the epoch.
    std::lock_guard lock(state_->mutex);
    auto it = state_->owners.find(node.draft);
    if (it == state_->owners.end() || it->second.epoch != node.epoch) {
        return nullptr;
    }
    return it->second.builder;
}

DraftGraphBuilder *DraftOwners::find(const runtime::GraphDraft *draft) const {
    if (draft == nullptr) {
        return nullptr;
    }
    // The caller holds this draft, so its address names it; the entry is still checked against
    // the epoch the draft carries so a stale registration cannot answer.
    std::lock_guard lock(state_->mutex);
    auto it = state_->owners.find(draft);
    if (it == state_->owners.end() || it->second.epoch != draft->epoch()) {
        return nullptr;
    }
    return it->second.builder;
}

DraftGraphBuilder *DraftOwners::find(const camel::graph::Graph &graph) const {
    // A frozen graph has no builder: the registry holds drafts only. The cast is the test the
    // graph interface leaves to the owner of the two representations.
    const auto *draft = dynamic_cast<const runtime::GraphDraft *>(&graph);
    return draft != nullptr ? find(draft) : nullptr;
}

void DraftOwners::setDraftFacts(std::shared_ptr<camel::facts::Store> store) {
    std::lock_guard lock(state_->mutex);
    state_->draftFacts = std::move(store);
}

std::shared_ptr<camel::facts::Store> DraftOwners::draftFacts() const {
    std::lock_guard lock(state_->mutex);
    return state_->draftFacts.lock();
}

DraftOwnersScope::DraftOwnersScope(DraftOwners &owners) : previous_(activeDraftOwners) {
    activeDraftOwners = &owners;
}

DraftOwnersScope::~DraftOwnersScope() { activeDraftOwners = previous_; }

DraftOwners &currentDraftOwners() {
    GUARD(
        activeDraftOwners != nullptr,
        "A draft lookup needs the builder whose graph registry is current; no builder is active on "
        "this thread.");
    return *activeDraftOwners;
}

DraftOwners *draftOwnersOf(const camel::core::context::Context &context) {
    return static_cast<DraftOwners *>(context.draftOwners().get());
}

DraftOwners &ensureDraftOwners(camel::core::context::Context &context) {
    auto &slot = context.draftOwners();
    if (!slot) {
        slot = std::make_shared<DraftOwners>();
    }
    return *static_cast<DraftOwners *>(slot.get());
}

DraftGraphBuilder::DraftGraphBuilder(
    std::shared_ptr<runtime::GraphTransaction> transaction, camel::source::SourceContext &sources,
    DraftOwners &owners)
    : arena_(std::make_shared<GraphArena>(kInitialArenaBlockBytes)),
      transaction_(std::move(transaction)), sources_(sources), owners_(&owners) {
    GUARD(transaction_ != nullptr, "A compile graph is built in a transaction.");
    // The front end places every node itself, so a read across the border of an arm is left for
    // the validator to report rather than moving the reader into the arm.
    draft().setInheritsRegions(false);
    // The epoch goes into the registration: it is read here, while the draft is this builder's, and
    // it is the only place a later lookup reads it from.
    owners_->add(&draft(), this, draft().epoch());
    // A draft of a program being built is announced to the program's fact store, when one is open:
    // the facts layer reads the draft's facts through that store -- the builder's, whose `callee`
    // and `functionTarget` hooks resolve a call through the drafts' owners -- instead of making a
    // store of its own for the draft. A draft has one store, and it was told before this
    // constructor returns, so no reader can ask its facts before the announcement.
    if (std::shared_ptr<camel::facts::Store> facts = owners_->draftFacts(); facts != nullptr) {
        camel::facts::holdGraph(
            *facts,
            draft(),
            std::uint64_t(camel::runtime::toValue(camel::runtime::graphIdentity(draft()))));
    }
}

DraftGraphBuilder::~DraftGraphBuilder() { owners_->remove(&draft()); }

DraftGraphBuilder *
DraftGraphBuilder::fromRef(const runtime::DraftNodeRef &node, const DraftOwners &owners) {
    return owners.find(node);
}

void DraftGraphBuilder::setFuncType(camel::core::type::FunctionType *funcType) {
    draft().setFuncType(funcType);
}

void DraftGraphBuilder::setExitType(camel::core::type::Type *exitType) {
    camel::core::type::FunctionType *funcType = draft().funcType();
    GUARD(funcType != nullptr, "A graph under construction has a function type.");
    // An open signature is filled where it stands: it is the function's identity while the body is
    // built, and a recursive function refers to its own type before this result is known. The draft
    // owns that write because the journal has to record the *content* it replaces -- the pointer
    // does not move, so a record of the pointer would put nothing back.
    if (funcType->isOpen()) {
        draft().setOpenExitType(exitType);
    } else {
        draft().setFuncType(funcType->withExitType(exitType));
    }
}

void DraftGraphBuilder::setResources(const camel::core::sem::ResourceSignature &resources) {
    camel::core::type::FunctionType *funcType = draft().funcType();
    GUARD(funcType != nullptr, "A graph under construction has a function type.");
    if (funcType->isOpen()) {
        // The declaration's own signature, which no other function shares: what a function
        // promises about resources is part of its type, so it is written where the type is -- and
        // through the draft, which records what the signature held before the write so that a
        // rollback can put it back.
        draft().setOpenResources(resources);
    } else {
        draft().setFuncType(funcType->withResources(resources));
    }
}

std::vector<std::string_view> DraftGraphBuilder::captureNames() const {
    std::vector<std::string_view> names;
    names.reserve(draft().captureNames().size());
    for (camel::core::SymId name : draft().captureNames()) {
        names.push_back(camel::core::symbolText(name));
    }
    return names;
}

slot_t DraftGraphBuilder::makeStaticSlot(
    const camel::core::data::data_ptr_t &data, camel::core::mm::IAllocator &allocator) {
    GUARD(data != nullptr, "Static data cannot be null.");
    // A `null` of a nullable type: the constant carries the `T?` it is the null of, and its slot
    // is the null slot of that type whatever the type is. It is not read as a value of the type --
    // `T?` is traced, and there is no traced object behind a null -- so the paths below are not
    // taken for it (camel/core/data/base.h, `isNull`).
    if (data->isNull()) {
        return NullSlot;
    }
    if (data->type()->isGCTraced()) {
        Object *obj = makeGCRefFromGCTracedData(data, allocator);
        return toSlot<Object *>(obj);
    }
    if (data->type()->isPrimitive()) {
        return makeSlotFromPrimitiveData(data);
    }
    GUARD(
        false,
        std::format(
            "Unsupported static data type '{}' for slot conversion.",
            data->type()->toString()));
    return NullSlot;
}

runtime::gc_slot_idx_t DraftGraphBuilder::addRuntimeSlot(camel::core::type::Type *type) {
    return draft().allocateRuntimeSlot(type);
}

runtime::DraftNodeRef DraftGraphBuilder::addStaticDataNode(
    const camel::core::data::data_ptr_t &data, camel::core::type::Type *runtimeType) {
    auto *nodeType    = runtimeType ? runtimeType : data->type();
    const slot_t slot = makeStaticSlot(data, arena_->allocator());
    return ref(draft().materializeStaticValue(slot, nodeType));
}

runtime::DraftNodeRef
DraftGraphBuilder::addPortNode(camel::core::type::Type *type, std::string name, bool isWith) {
    const auto slotIndex            = addRuntimeSlot(type);
    const runtime::gc_node_ref_t id = draft().addPortNode(type, slotIndex);
    const auto node                 = ref(id);
    registerNodePortName(node, std::move(name));
    if (isWith) {
        draft().appendWithPort(id);
    } else {
        draft().appendNormPort(id);
    }
    return node;
}

runtime::DraftNodeRef
DraftGraphBuilder::addOperNode(camel::core::type::Type *type, std::string_view uri) {
    return ref(draft().addOperNode(type, nullptr, uri));
}

runtime::DraftNodeRef
DraftGraphBuilder::addOperNode(camel::core::type::Type *type, camel::core::OperId oper) {
    return ref(draft().addOperNode(type, nullptr, oper));
}

runtime::DraftNodeRef DraftGraphBuilder::addConstruction(
    camel::core::type::Type *type, runtime::DraftNodeRef tmpl,
    std::span<const runtime::DraftNodeRef> values, std::span<const runtime::gc_slot_idx_t> slots) {
    std::vector<runtime::gc_node_ref_t> ids;
    ids.reserve(values.size());
    for (const runtime::DraftNodeRef value : values) {
        ids.push_back(value.id);
    }
    const runtime::DraftNodeRef made = ref(draft().addConstruction(type, tmpl.id, ids, slots));
    refreshOperRecord(made);
    return made;
}

runtime::DraftNodeRef DraftGraphBuilder::addBindNode(
    const FuncTarget &target, camel::core::type::Type *type,
    std::span<const runtime::DraftNodeRef> captures) {
    GUARD(target != nullptr, "DraftGraphBuilder bind target cannot be null.");
    std::vector<runtime::gc_node_ref_t> ids;
    ids.reserve(captures.size());
    for (const runtime::DraftNodeRef capture : captures) {
        ids.push_back(capture.id);
    }
    const auto node = ref(draft().addBindNode(runtime::kInvalidGraphId, type, ids));
    registerFuncTarget(node, target);
    return node;
}

runtime::DraftNodeRef
DraftGraphBuilder::addMemberReadNode(camel::core::type::Type *type, uint32_t tupleIndex) {
    return ref(draft().addMemberReadNode(type, tupleIndex));
}

runtime::DraftNodeRef
DraftGraphBuilder::addMemberReadNode(camel::core::type::Type *type, std::string key) {
    return ref(draft().addMemberReadNode(type, key));
}

runtime::DraftNodeRef
DraftGraphBuilder::addPickNode(camel::core::type::Type *type, runtime::gc_cnt_t armCount) {
    return ref(draft().addPickNode(type, armCount));
}

runtime::DraftNodeRef
DraftGraphBuilder::addCallNode(camel::core::type::Type *type, const runtime::GCCallBody &body) {
    return ref(draft().addCallNode(type, body));
}

runtime::DraftNodeRef
DraftGraphBuilder::addFuncNode(const FuncTarget &target, runtime::gc_slot_idx_t dataIndex) {
    GUARD(target != nullptr, "DraftGraphBuilder function target cannot be null.");
    return addFuncNode(target, target->funcType()->loweredExitType(), dataIndex);
}

runtime::DraftNodeRef DraftGraphBuilder::addFuncNode(
    const FuncTarget &target, camel::core::type::Type *type, runtime::gc_slot_idx_t dataIndex) {
    GUARD(target != nullptr, "DraftGraphBuilder function target cannot be null.");
    const runtime::gc_node_ref_t id =
        draft().addFuncNode(runtime::kInvalidGraphId, type, 0, dataIndex);
    const auto node = ref(id);
    registerFuncTarget(node, target);
    return node;
}

runtime::DraftNodeRef
DraftGraphBuilder::addRegionLoopNode(camel::core::LoopKind kind, camel::core::type::Type *type) {
    return ref(draft().addLoopNode(runtime::GCLoopBody{.kind = kind}, type));
}

runtime::DraftNodeRef DraftGraphBuilder::addRegionEachNode(
    runtime::EachJoin join, uint8_t spaceForm, camel::core::type::Type *type) {
    return ref(
        draft().addEachNode(runtime::GCEachBody{.join = join, .spaceForm = spaceForm}, type));
}

runtime::DraftNodeRef DraftGraphBuilder::addRegionJoinNode(camel::core::type::Type *type) {
    return ref(draft().addJoinNode(type));
}

runtime::DraftNodeRef
DraftGraphBuilder::addRegionPortNode(camel::core::type::Type *type, std::string name) {
    const auto slotIndex            = addRuntimeSlot(type);
    const runtime::gc_node_ref_t id = draft().addPortNode(type, slotIndex);
    const auto node                 = ref(id);
    if (!name.empty()) {
        registerNodePortName(node, std::move(name));
    }
    return node;
}

runtime::DraftNodeRef
DraftGraphBuilder::addOperNode(const oper_idx_ptr_t &op, runtime::gc_slot_idx_t dataIndex) {
    return addOperNode(op, dataIndex, camel::core::type::kNoTypeId);
}

runtime::DraftNodeRef DraftGraphBuilder::addOperNode(
    const oper_idx_ptr_t &op, runtime::gc_slot_idx_t dataIndex,
    camel::core::type::TypeId signature) {
    GUARD(op != nullptr, "DraftGraphBuilder operator target cannot be null.");
    const runtime::gc_node_ref_t id =
        draft().addOperNode(op->funcType()->exitType(), nullptr, op->oper(), dataIndex, signature);
    const auto node = ref(id);
    registerOperTarget(node, op);
    return node;
}

void DraftGraphBuilder::retargetOperNode(
    runtime::DraftNodeRef node, const oper_group_ptr_t &group, const oper_idx_ptr_t &op) {
    GUARD(node != nullptr, "DraftGraphBuilder cannot retarget a null node reference.");
    const runtime::DraftNodeHeader *header = draft().header(node.id);
    GUARD(header != nullptr, std::format("no node {} in this draft to retarget", node.id));
    GUARD(header->kind == runtime::GCNodeKind::Oper, "Not an OPER node.");
    GUARD(op != nullptr, "DraftGraphBuilder operator target cannot be null.");
    // The write and its check are one call: `group` is the group this overload was selected from,
    // and the node's operands may have been retyped since (a loop state widened to an array, a
    // variant's arm given a copy) -- a record the group would not select again is a record that
    // runs an implementation written for other arguments.
    draft().setOperRecord(node.id, group, op->oper());
    registerOperTarget(node, op);
    // The operator changed; the record of the call is the inputs' types, which `refreshOperRecord`
    // writes (an OPER node keeps its inputs when it is retargeted).
    refreshOperRecord(node);
}

void DraftGraphBuilder::refreshOperRecord(runtime::DraftNodeRef node) {
    if (node != nullptr) {
        draft().refreshOperRecord(node.id);
    }
}

runtime::DraftNodeRef DraftGraphBuilder::addGateNode(camel::core::type::Type *type) {
    return ref(draft().addGateNode(type));
}

runtime::DraftNodeRef DraftGraphBuilder::addDrefNode(DrefTarget target) {
    // The placeholder is a void Data node the builder marks in drefTargets_; it is never part of a
    // frozen graph (isDrefNode, and the check at the freeze).
    const runtime::gc_node_ref_t id = draft().addNode(
        runtime::DraftNodeInit{
            .dataIndex = 0,
            .dataType  = camel::core::type::Type::Void(),
            .kind      = runtime::GCNodeKind::Data,
        });
    const auto node                 = ref(id);
    registerDrefTarget(node, std::move(target));
    return node;
}

void DraftGraphBuilder::link(
    runtime::DraftEdgeKind kind, runtime::DraftNodeRef from, runtime::DraftNodeRef to,
    runtime::PortRole role) {
    draft().appendInput(kind, to.id, from.id, role);
    refreshOperRecord(to);
}

bool DraftGraphBuilder::unlink(
    runtime::DraftEdgeKind kind, runtime::DraftNodeRef from, runtime::DraftNodeRef to,
    runtime::PortRole role) {
    const bool removed = draft().unlinkInput(kind, to.id, from.id, role);
    if (removed) {
        refreshOperRecord(to);
    }
    return removed;
}

void DraftGraphBuilder::addDependencyGraph(const graph_ptr_t &graph) {
    if (graph && std::find(dependencyGraphs_.begin(), dependencyGraphs_.end(), graph) ==
                     dependencyGraphs_.end()) {
        dependencyGraphs_.push_back(graph);
    }
}

void DraftGraphBuilder::addSubGraph(const graph_ptr_t &graph) {
    if (graph && std::find(subGraphs_.begin(), subGraphs_.end(), graph) == subGraphs_.end()) {
        subGraphs_.push_back(graph);
    }
}

void DraftGraphBuilder::eraseSubGraph(const graph_ptr_t &graph) {
    if (!graph) {
        return;
    }
    std::erase(subGraphs_, graph);
}

void DraftGraphBuilder::addRuleGraphRef(const graph_ptr_t &graph) {
    if (graph &&
        std::find(ruleGraphRefs_.begin(), ruleGraphRefs_.end(), graph) == ruleGraphRefs_.end()) {
        ruleGraphRefs_.push_back(graph);
        // The draft keeps its own table of graph references: a graph built from it while the
        // passes run (std::macro evaluates a gradient) must name its rule too, not only the
        // program the graphs are encoded into at the end.
        draft().addRuleGraphRef(graph->graphId());
    }
}

const std::string &DraftGraphBuilder::nodePortName(runtime::DraftNodeRef node) const {
    auto it = nodePortNames_.find(node.id);
    GUARD(it != nodePortNames_.end(), "DraftGraphBuilder node port name not found.");
    return it->second;
}

const DraftGraphBuilder::FuncTarget &
DraftGraphBuilder::funcTarget(runtime::DraftNodeRef node) const {
    auto it = funcTargets_.find(node.id);
    GUARD(it != funcTargets_.end(), "DraftGraphBuilder function target not found.");
    return it->second;
}

const DraftGraphBuilder::DrefTarget &
DraftGraphBuilder::drefTarget(runtime::DraftNodeRef node) const {
    auto it = drefTargets_.find(node.id);
    GUARD(it != drefTargets_.end(), "DraftGraphBuilder DREF target not found.");
    return it->second;
}

const oper_idx_ptr_t *DraftGraphBuilder::operTarget(runtime::DraftNodeRef node) const {
    auto it = operTargets_.find(node.id);
    // No entry is an answer, not a broken graph: see the header. A call a pass wrote by naming its
    // operator's URI was never resolved by this builder, and the node's payload still names it.
    return it == operTargets_.end() ? nullptr : &it->second;
}

void DraftGraphBuilder::registerNodePortName(runtime::DraftNodeRef node, std::string name) {
    nodePortNames_[node.id] = std::move(name);
}

void DraftGraphBuilder::registerFuncTarget(runtime::DraftNodeRef node, FuncTarget target) {
    GUARD(target != nullptr, "DraftGraphBuilder function target cannot be null.");
    funcTargets_[node.id] = std::move(target);
}

void DraftGraphBuilder::registerDrefTarget(runtime::DraftNodeRef node, DrefTarget target) {
    drefTargets_[node.id] = std::move(target);
}

void DraftGraphBuilder::registerOperTarget(runtime::DraftNodeRef node, oper_idx_ptr_t target) {
    GUARD(target != nullptr, "DraftGraphBuilder operator target cannot be null.");
    registerOperIndex(target);
    operTargets_[node.id] = std::move(target);
}

void DraftGraphBuilder::eraseNodeColdData(runtime::DraftNodeRef node) {
    nodePortNames_.erase(node.id);
    funcTargets_.erase(node.id);
    drefTargets_.erase(node.id);
    operTargets_.erase(node.id);
}

::OperatorIndex *DraftGraphBuilder::registerOperIndex(std::shared_ptr<::OperatorIndex> idx) {
    auto *raw               = idx.get();
    operIndexRegistry_[raw] = std::move(idx);
    return raw;
}

std::shared_ptr<::OperatorIndex>
DraftGraphBuilder::lookupOperIndex(const ::OperatorIndex *raw) const {
    auto it = operIndexRegistry_.find(raw);
    GUARD(it != operIndexRegistry_.end(), "DraftGraphBuilder operator index not found.");
    return it->second;
}

} // namespace camel::compile::gir