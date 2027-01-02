// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/graph_txn.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/core/loop_kind.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_replace.h"
#include "camel/runtime/program.h"
#include "camel/utils/type.h"

#include "frozen_node_copy.h"

#include <array>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::runtime {

namespace {

/// The origin a node made at `at` carries: the origin of the node it stands for, or the origin its
/// place names (`at.origin`).
uint64_t originAt(const GraphDraft &draft, const At &at) {
    if (at.standsFor != kInvalidNodeRef && draft.alive(at.standsFor)) {
        return draft.nodeOrigin(at.standsFor);
    }
    return at.origin;
}

} // namespace

void GraphTransaction::carryPlace(const At &at, gc_node_ref_t made) {
    GraphDraft &draft = edit();
    if (made == kInvalidNodeRef || !draft.alive(made)) {
        return;
    }
    const DraftNodeHeader *const stood =
        at.standsFor != kInvalidNodeRef ? draft.header(at.standsFor) : nullptr;
    if (stood == nullptr) {
        if (at.origin != 0) {
            draft.setNodeOrigin(made, at.origin);
        }
        return;
    }
    draft.setNodeOrigin(made, draft.nodeOrigin(at.standsFor));
    draft.setNodeAttrs(made, draft.nodeAttrs(at.standsFor));
    draft.setNodePermissions(made, draft.nodePermissions(at.standsFor));
    draft.setNodeRuntimeFlags(made, stood->runtimeFlags);
    standIns_.insert(made);
}

std::unique_ptr<GraphTransaction>
GraphTransaction::open(GraphId id, camel::core::type::FunctionType *funcType) {
    auto graph = std::make_unique<GraphDraft>();
    graph->setFuncType(funcType);
    graph->setId(id);
    // A rewrite's draft holds one count for each counted value its static slots hold
    // (`GraphDraft::holdsStaticSlotCounts`); the compiler's draft, which creates its graphs
    // through `createCompileGraph`, holds none.
    graph->holdStaticSlotCounts(true);
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(std::move(graph)));
}

std::unique_ptr<GraphTransaction>
GraphTransaction::decode(const Program &program, const GCGraph *graph) {
    auto draft = GraphDraft::decode(program, graph);
    draft->holdStaticSlotCounts(true);
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(std::move(draft)));
}

std::unique_ptr<GraphTransaction> GraphTransaction::borrow(GraphDraft &draft) {
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(draft));
}

At GraphTransaction::at(gc_node_ref_t node) const {
    const GraphDraft &draft = graph();
    return At{.region = draft.nodeRegion(node), .origin = draft.nodeOrigin(node)};
}

namespace {

/// Copies one node of a frozen graph into a draft, with the regions it owns and the nodes in them.
///
/// The nodes the copy makes are `top_` and every port and node of every region it owns, region
/// after region. Every input is either a node of that set -- copied with it -- or a node the
/// caller's mapping answers for. Whether the mapping has an answer for each of them is asked
/// before anything is made, so a refused copy leaves the draft as it was.
class NodeCopier {
  public:
    NodeCopier(
        GraphDraft &draft, const GCGraph &source,
        const std::function<gc_node_ref_t(gc_node_ref_t)> &mapping)
        : draft_(draft), source_(source), mapping_(mapping) {}

    gc_node_ref_t copyAt(gc_node_ref_t node, uint32_t region) {
        top_       = node;
        topRegion_ = region;
        if (!collect(node) || !everyInputMapped()) {
            return kInvalidNodeRef;
        }
        return copyOne(node, region);
    }

  private:
    /// The nodes the copy makes and the regions they are owned by, read from the source.
    bool collect(gc_node_ref_t top) {
        std::vector<gc_node_ref_t> work{top};
        while (!work.empty()) {
            const gc_node_ref_t ref = work.back();
            work.pop_back();
            if (!subtree_.insert(ref).second) {
                continue;
            }
            const GCNode *const node = source_.node(ref);
            if (node == nullptr || node->kind == GCNodeKind::Dead) {
                return false;
            }
            for (uint32_t r = 1; r < source_.regionCount(); ++r) {
                const GCRegion *const region = source_.region(r);
                if (region == nullptr || region->kind == GCRegionKind::Dead ||
                    region->owner != ref || !owned_.insert(r).second) {
                    continue;
                }
                for (const gc_node_ref_t port : source_.regionPorts(r)) {
                    work.push_back(port);
                }
                for (auto it = source_.nodes().begin(); it != source_.nodes().end(); ++it) {
                    if (source_.nodeRegion(it.ref()) == r) {
                        work.push_back(it.ref());
                    }
                }
            }
        }
        return true;
    }

    /// Whether every input the copy reads from outside the nodes it makes has a node in the
    /// mapping. The answers are kept, so the copy itself reads the mapping once per source node.
    bool everyInputMapped() {
        const auto check = [&](gc_node_ref_t in) -> bool {
            if (subtree_.contains(in)) {
                return true;
            }
            if (external_.contains(in)) {
                return true;
            }
            const gc_node_ref_t image = mapping_(in);
            if (image == kInvalidNodeRef || !draft_.alive(image)) {
                return false;
            }
            external_.emplace(in, image);
            return true;
        };
        for (const gc_node_ref_t ref : subtree_) {
            if (!checkInputs(ref, check)) {
                return false;
            }
        }
        for (const uint32_t r : owned_) {
            const GCRegion *const region = source_.region(r);
            if (region != nullptr && region->result != kInvalidNodeRef && !check(region->result)) {
                return false;
            }
        }
        return true;
    }

    template <typename Check> bool checkInputs(gc_node_ref_t ref, const Check &check) const {
        for (const gc_node_ref_t in : source_.dataPortsOf(ref)) {
            if (!check(in)) {
                return false;
            }
        }
        for (const gc_node_ref_t in : source_.runsAfterOf(ref)) {
            if (!check(in)) {
                return false;
            }
        }
        return true;
    }

    /// The node of this graph that stands for `ref`: the copy, a copy still to be made, or the
    /// mapping's answer.
    gc_node_ref_t imageOf(gc_node_ref_t ref) {
        const auto made = made_.find(ref);
        if (made != made_.end()) {
            return made->second;
        }
        if (subtree_.contains(ref)) {
            uint32_t region = topRegion_;
            if (ref != top_) {
                const auto at = regions_.find(source_.nodeRegion(ref));
                if (at == regions_.end()) {
                    return kInvalidNodeRef;
                }
                region = at->second;
            }
            return copyOne(ref, region);
        }
        const auto external = external_.find(ref);
        return external != external_.end() ? external->second : kInvalidNodeRef;
    }

    gc_node_ref_t copyOne(gc_node_ref_t ref, uint32_t region) {
        const auto already = made_.find(ref);
        if (already != made_.end()) {
            return already->second;
        }
        const GCNode *const node = source_.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            return kInvalidNodeRef;
        }
        const gc_slot_idx_t dataIndex = slots_.slot(draft_, source_, node);
        if (dataIndex == frozen::kNoSlot) {
            return kInvalidNodeRef;
        }
        const gc_node_ref_t made = draft_.addNode(
            frozen::nodeInit(
                source_,
                ref,
                node,
                dataIndex,
                frozen::nodePayload(draft_, source_, ref, node),
                region));
        if (made == kInvalidNodeRef) {
            return kInvalidNodeRef;
        }
        made_.emplace(ref, made);
        // The regions the node owns, each made under the region the node stands in. A node in a
        // region is made after its region; its own regions are made under it in the same way.
        std::vector<uint32_t> owned;
        for (uint32_t r = 1; r < source_.regionCount(); ++r) {
            const GCRegion *const ownedRegion = source_.region(r);
            if (ownedRegion != nullptr && ownedRegion->kind != GCRegionKind::Dead &&
                ownedRegion->owner == ref && owned_.contains(r)) {
                owned.push_back(r);
            }
        }
        for (const uint32_t r : owned) {
            const GCRegion *const ownedRegion = source_.region(r);
            regions_.emplace(
                r,
                draft_.addRegion(ownedRegion->kind, region, made, ownedRegion->index));
        }
        for (const uint32_t r : owned) {
            const GCRegion *const ownedRegion = source_.region(r);
            const uint32_t target             = regions_.at(r);
            for (const gc_node_ref_t port : source_.regionPorts(r)) {
                if (copyOne(port, target) == kInvalidNodeRef) {
                    return kInvalidNodeRef;
                }
            }
            for (auto it = source_.nodes().begin(); it != source_.nodes().end(); ++it) {
                if (it.ref() != ref && source_.nodeRegion(it.ref()) == r &&
                    copyOne(it.ref(), target) == kInvalidNodeRef) {
                    return kInvalidNodeRef;
                }
            }
            if (ownedRegion->result != kInvalidNodeRef) {
                const gc_node_ref_t result = imageOf(ownedRegion->result);
                if (result == kInvalidNodeRef) {
                    return kInvalidNodeRef;
                }
                draft_.setRegionResult(target, result);
            }
            draft_.setRegionExit(target, ownedRegion->exit);
            if (ownedRegion->origin != 0) {
                draft_.setRegionOrigin(target, ownedRegion->origin);
            }
            if (ownedRegion->attrs != 0) {
                draft_.setRegionAttrs(target, ownedRegion->attrs);
            }
            if (ownedRegion->params != nullptr) {
                draft_.setRegionParams(target, ownedRegion->params);
            }
            // A region an inline left behind names the function it was inlined from and the call it
            // came from: a copy of the region is that inline, so the three travel with it.
            draft_.setRegionInline(
                target,
                ownedRegion->inlineOf,
                imageOf(ownedRegion->callSite),
                ownedRegion->inlineName);
        }
        return setInputs(ref, made) ? made : kInvalidNodeRef;
    }

    bool setInputs(gc_node_ref_t ref, gc_node_ref_t made) {
        return draft_.setInputsFrom(source_, ref, made, [&](gc_node_ref_t in) {
            return imageOf(in);
        });
    }

    GraphDraft &draft_;
    const GCGraph &source_;
    const std::function<gc_node_ref_t(gc_node_ref_t)> &mapping_;
    gc_node_ref_t top_  = kInvalidNodeRef;
    uint32_t topRegion_ = 0;
    std::unordered_set<gc_node_ref_t> subtree_;
    std::unordered_set<uint32_t> owned_;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> made_;
    std::unordered_map<uint32_t, uint32_t> regions_;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> external_;
    frozen::SlotCopy slots_;
};

} // namespace

gc_node_ref_t GraphTransaction::copy(
    const At &at, const GCGraph &source, gc_node_ref_t node,
    const std::function<gc_node_ref_t(gc_node_ref_t)> &mapping) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() || source.node(node) == nullptr) {
        return kInvalidNodeRef;
    }
    return NodeCopier(draft, source, mapping).copyAt(node, at.region);
}

void GraphTransaction::eraseMade(gc_node_ref_t first) {
    GraphDraft &draft = edit();
    // Node ids are creation order: what a construction made is every live node from `first` on, and
    // newest first takes the readers, the regions they own and what they read before what read
    // them. A node of the range that is already dead was taken by a step of the construction itself
    // (a refused inner choice).
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(draft.nodeSlotCount()); id > first; --id) {
        const gc_node_ref_t made = static_cast<gc_node_ref_t>(id - 1);
        if (draft.alive(made)) {
            draft.eraseNode(made);
        }
    }
}

gc_node_ref_t GraphTransaction::loop(
    const At &at, gc_node_ref_t sequence, gc_node_ref_t initial,
    const std::function<gc_node_ref_t(const LoopRound &round)> &round) {
    GraphDraft &draft                           = edit();
    const DraftNodeHeader *const sequenceHeader = draft.header(sequence);
    const DraftNodeHeader *const initialHeader  = draft.header(initial);
    if (sequenceHeader == nullptr || initialHeader == nullptr ||
        sequenceHeader->dataType == nullptr || initialHeader->dataType == nullptr ||
        sequenceHeader->dataType->code() != camel::core::type::TypeCode::Array) {
        return kInvalidNodeRef;
    }
    camel::core::type::Type *const elementType =
        tt::as_ptr<camel::core::type::ArrayType>(sequenceHeader->dataType)->elemType();
    camel::core::type::Type *const stateType = initialHeader->dataType;
    if (elementType == nullptr || stateType == nullptr) {
        return kInvalidNodeRef;
    }
    GCLoopBody loopBody{};
    loopBody.kind            = camel::core::LoopKind::For;
    loopBody.iterableForm    = camel::core::LoopIterableForm::Array;
    loopBody.collectionCount = 0;
    const uint32_t outer     = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t loop = draft.addLoopNode(loopBody, stateType);
    carryPlace(at, loop);
    const uint32_t bodyRegion = draft.addRegion(GCRegionKind::LoopBody, at.region, loop, 1);
    draft.setInsertRegion(bodyRegion);
    const gc_node_ref_t elementPort =
        draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
    const gc_node_ref_t statePort =
        draft.addPortNode(stateType, draft.allocateRuntimeSlot(stateType));
    const std::array<gc_node_ref_t, 2> bodyPorts{elementPort, statePort};
    draft.setRegionPorts(bodyRegion, bodyPorts);
    const LoopRound body{
        .at      = At{.region = bodyRegion, .origin = originAt(draft, at)},
        .element = elementPort,
        .state   = statePort};
    const gc_node_ref_t result = round(body);
    draft.setInsertRegion(at.region);
    if (result == kInvalidNodeRef || !draft.alive(result)) {
        // Nothing of the refused loop stays: the nodes its round wrote, its ports and the loop
        // itself (erasing the loop dissolves its body region once what it held is gone).
        eraseMade(loop);
        draft.setInsertRegion(outer);
        return kInvalidNodeRef;
    }
    draft.setRegionResult(bodyRegion, result);
    const gc_node_ref_t roundPort = draft.addPortNode(
        camel::core::type::Type::Int64(),
        draft.allocateRuntimeSlot(camel::core::type::Type::Int64()));
    const std::array<gc_node_ref_t, 2> starts{sequence, initial};
    draft.setNormInputs(loop, starts);
    const std::array<gc_node_ref_t, 2> loopWith{result, roundPort};
    draft.setWithInputs(loop, loopWith);
    draft.setInsertRegion(outer);
    return loop;
}

gc_node_ref_t GraphTransaction::call(
    const At &at, GraphId callee, std::span<const gc_node_ref_t> args,
    std::span<const gc_node_ref_t> with) {
    GraphDraft &draft                = edit();
    const Program *const program     = draft.program();
    const GCGraph *const calleeGraph = program != nullptr ? program->graph(callee) : nullptr;
    if (calleeGraph == nullptr || calleeGraph->funcType() == nullptr ||
        !calleeGraph->closureNodes().empty() || args.size() != calleeGraph->normPorts().size() ||
        with.size() != calleeGraph->view().ports(camel::graph::PortGroup::Context).size()) {
        return kInvalidNodeRef;
    }
    camel::core::type::Type *const resultType = calleeGraph->funcType()->loweredExitType();
    if (resultType == nullptr) {
        return kInvalidNodeRef;
    }
    for (gc_node_ref_t arg : args) {
        if (!draft.alive(arg)) {
            return kInvalidNodeRef;
        }
    }
    for (gc_node_ref_t captured : with) {
        if (!draft.alive(captured)) {
            return kInvalidNodeRef;
        }
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t call = draft.addFuncNode(callee, resultType);
    carryPlace(at, call);
    draft.setNormInputs(call, args);
    if (!with.empty()) {
        draft.setWithInputs(call, with);
    }
    draft.setInsertRegion(outer);
    return call;
}

gc_node_ref_t
GraphTransaction::constant(const At &at, slot_t value, camel::core::type::Type *type) {
    GraphDraft &draft = edit();
    if (type == nullptr || at.region >= draft.regionCount()) {
        return kInvalidNodeRef;
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t made = draft.materializeStaticValue(value, type);
    carryPlace(at, made);
    draft.setInsertRegion(outer);
    return made;
}

gc_node_ref_t GraphTransaction::oper(
    const At &at, const OperInstance &instance, std::span<const gc_node_ref_t> inputs,
    std::span<const gc_node_ref_t> with, camel::core::type::Type *result) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() ||
        (instance.uri.empty() && instance.oper == camel::core::kNoOper)) {
        return kInvalidNodeRef;
    }
    if (result == nullptr) {
        // The overload the instance names answers its result type; a node without one (an
        // operator written by its name alone) leaves the type to its caller.
        const camel::core::type::TypeTable &table = camel::core::type::TypeTable::instance();
        camel::core::type::Type *const signatureType =
            instance.signature != camel::core::type::kNoTypeId && table.holds(instance.signature)
                ? table.get(instance.signature)
                : nullptr;
        if (signatureType == nullptr ||
            signatureType->code() != camel::core::type::TypeCode::Function) {
            return kInvalidNodeRef;
        }
        result = static_cast<const camel::core::type::FunctionType *>(signatureType)->exitType();
        if (result == nullptr) {
            return kInvalidNodeRef;
        }
    }
    for (gc_node_ref_t input : inputs) {
        if (!draft.alive(input)) {
            return kInvalidNodeRef;
        }
    }
    for (gc_node_ref_t input : with) {
        if (!draft.alive(input)) {
            return kInvalidNodeRef;
        }
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t made =
        instance.oper != camel::core::kNoOper
            ? draft.addOperNode(result, instance.op, instance.oper, 0, instance.signature)
            : draft.addOperNode(result, instance.op, instance.uri, 0, instance.signature);
    if (made != kInvalidNodeRef) {
        carryPlace(at, made);
        if (!inputs.empty()) {
            draft.setNormInputs(made, inputs);
        }
        if (!with.empty()) {
            draft.setWithInputs(made, with);
        }
    }
    draft.setInsertRegion(outer);
    return made;
}

gc_node_ref_t GraphTransaction::closure(
    const At &at, GraphId graph, std::span<const gc_node_ref_t> captures,
    camel::core::type::Type *type) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() || !isValid(graph)) {
        return kInvalidNodeRef;
    }
    if (type == nullptr) {
        const Program *const program = draft.program();
        const GCGraph *const target  = program != nullptr ? program->graph(graph) : nullptr;
        if (target == nullptr || target->funcType() == nullptr) {
            return kInvalidNodeRef;
        }
        type = target->funcType();
    }
    for (gc_node_ref_t capture : captures) {
        if (!draft.alive(capture)) {
            return kInvalidNodeRef;
        }
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t made = draft.addBindNode(graph, type, captures);
    carryPlace(at, made);
    draft.setInsertRegion(outer);
    return made;
}

gc_node_ref_t GraphTransaction::project(const At &at, gc_node_ref_t value, uint32_t index) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() || !draft.alive(value)) {
        return kInvalidNodeRef;
    }
    const DraftNodeHeader *const header   = draft.header(value);
    camel::core::type::Type *const source = header != nullptr ? header->dataType : nullptr;
    if (source == nullptr || source->code() != camel::core::type::TypeCode::Tuple) {
        return kInvalidNodeRef;
    }
    const auto *const tuple = static_cast<const camel::core::type::TupleType *>(source);
    if (index >= tuple->size()) {
        return kInvalidNodeRef;
    }
    camel::core::type::Type *const member = tuple->typeAt(index);
    if (member == nullptr) {
        return kInvalidNodeRef;
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t made = draft.addMemberReadNode(member, index);
    if (made != kInvalidNodeRef) {
        carryPlace(at, made);
        draft.setNormInputs(made, std::span<const gc_node_ref_t>(&value, 1));
    }
    draft.setInsertRegion(outer);
    return made;
}

gc_node_ref_t GraphTransaction::project(const At &at, gc_node_ref_t value, std::string_view key) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() || !draft.alive(value)) {
        return kInvalidNodeRef;
    }
    const DraftNodeHeader *const header   = draft.header(value);
    camel::core::type::Type *const source = header != nullptr ? header->dataType : nullptr;
    if (source == nullptr || source->code() != camel::core::type::TypeCode::Struct) {
        return kInvalidNodeRef;
    }
    const auto *const strct = static_cast<const camel::core::type::StructType *>(source);
    const auto field        = strct->findField(key);
    if (!field.has_value()) {
        return kInvalidNodeRef;
    }
    camel::core::type::Type *const member = strct->typeAt(*field);
    if (member == nullptr) {
        return kInvalidNodeRef;
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t made = draft.addMemberReadNode(member, key);
    if (made != kInvalidNodeRef) {
        carryPlace(at, made);
        draft.setNormInputs(made, std::span<const gc_node_ref_t>(&value, 1));
    }
    draft.setInsertRegion(outer);
    return made;
}

gc_node_ref_t GraphTransaction::pick(
    const At &at, gc_node_ref_t selector, size_t armCount,
    const std::function<gc_node_ref_t(size_t arm, const At &armAt)> &arms,
    camel::core::type::Type *type,
    const std::function<camel::core::type::Type *(
        std::span<const uint32_t> armRegions, std::vector<gc_node_ref_t> &results)> &close) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() || armCount == 0 || !draft.alive(selector)) {
        return kInvalidNodeRef;
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const uint64_t origin = originAt(draft, at);
    // The choice is a node of the region the arms are regions of, so it is made before them (each
    // arm region names it as its owner) and written once its selector and arm count are known.
    const gc_node_ref_t made = draft.addPickNode(nullptr, 0);
    // A refused choice leaves nothing: the node it was making, what its arms and its hook wrote,
    // and the regions it opened. `eraseMade` takes the nodes newest first (erasing the choice
    // dissolves its arm regions once what they held is gone) and this puts the place back.
    const auto refuse = [&]() -> gc_node_ref_t {
        eraseMade(made);
        draft.setInsertRegion(outer);
        return kInvalidNodeRef;
    };
    std::vector<uint32_t> armRegions;
    armRegions.reserve(armCount);
    std::vector<gc_node_ref_t> results;
    results.reserve(armCount);
    for (size_t arm = 0; arm < armCount; ++arm) {
        const uint32_t armRegion =
            draft.addRegion(GCRegionKind::Arm, at.region, made, static_cast<uint32_t>(arm));
        armRegions.push_back(armRegion);
        draft.setInsertRegion(armRegion);
        const gc_node_ref_t result = arms(arm, At{.region = armRegion, .origin = origin});
        draft.setInsertRegion(at.region);
        if (result == kInvalidNodeRef || !draft.alive(result)) {
            return refuse();
        }
        results.push_back(result);
    }
    if (close) {
        // The hook runs once, after every arm is written and before the choice is written: it may
        // write in the arm regions (the place it inserts into is the arm region it writes in) and
        // hand on a node it wrote there. The place is the choice's region when it returns.
        draft.setInsertRegion(at.region);
        type = close(armRegions, results);
        draft.setInsertRegion(at.region);
        if (type == nullptr) {
            return refuse();
        }
        for (size_t arm = 0; arm < armCount; ++arm) {
            if (results[arm] == kInvalidNodeRef || !draft.alive(results[arm]) ||
                draft.nodeRegion(results[arm]) != armRegions[arm]) {
                return refuse();
            }
        }
    }
    if (type == nullptr) {
        // The arms' values are the choice's type; a caller names it itself when the arms are
        // written in types the caller refines.
        const DraftNodeHeader *const first = draft.header(results.front());
        type                               = first != nullptr ? first->dataType : nullptr;
        if (type == nullptr) {
            return refuse();
        }
    }
    DraftNodeInit init;
    init.kind      = GCNodeKind::Pick;
    init.dataType  = type;
    init.dataIndex = draft.allocateRuntimeSlot(type);
    GCPickBody body;
    body.armCount = static_cast<gc_cnt_t>(armCount);
    init.payload =
        std::span<const std::byte>(reinterpret_cast<const std::byte *>(&body), sizeof(body));
    std::vector<gc_node_ref_t> inputs;
    inputs.reserve(1 + armCount);
    inputs.push_back(selector);
    inputs.insert(inputs.end(), results.begin(), results.end());
    init.normInputs = inputs;
    draft.rewriteNode(made, init);
    // Each arm's result is what the region of that arm hands on: the choice reads it as an input
    // and the region says it as its result, so the two cannot name different nodes.
    for (size_t arm = 0; arm < armCount; ++arm) {
        draft.setRegionResult(armRegions[arm], results[arm]);
    }
    carryPlace(at, made);
    draft.setInsertRegion(outer);
    return made;
}

gc_node_ref_t GraphTransaction::each(
    const At &at, const GCEachBody &body, std::span<const gc_node_ref_t> spaces,
    std::span<camel::core::type::Type *const> elements,
    const std::function<gc_node_ref_t(const EachRound &round)> &round,
    camel::core::type::Type *type) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() || spaces.empty() || elements.empty()) {
        return kInvalidNodeRef;
    }
    for (gc_node_ref_t space : spaces) {
        if (!draft.alive(space)) {
            return kInvalidNodeRef;
        }
    }
    for (camel::core::type::Type *elementType : elements) {
        if (elementType == nullptr) {
            return kInvalidNodeRef;
        }
    }
    const uint64_t origin = originAt(draft, at);
    const uint32_t outer  = draft.insertRegion();
    draft.setInsertRegion(at.region);
    // The body region is the node's region at index 1 (the condition, when there is one, is at 0):
    // its ports are the round's elements, and its result is the value of the round.
    const uint32_t bodyRegion =
        draft.addRegion(GCRegionKind::EachBody, at.region, kInvalidNodeRef, 1);
    draft.setInsertRegion(bodyRegion);
    std::vector<gc_node_ref_t> ports;
    ports.reserve(elements.size());
    camel::core::type::param_vec_t params;
    params.reserve(elements.size());
    for (camel::core::type::Type *elementType : elements) {
        ports.push_back(draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType)));
        params.push_back({elementType, false});
    }
    draft.setRegionPorts(bodyRegion, ports);
    draft.setRegionParams(
        bodyRegion,
        camel::core::type::FunctionType::create(
            camel::core::type::param_vec_t{},
            params,
            camel::core::type::Type::Void()));
    // The slot the rounds are counted in: a port the repetition owns beside its regions.
    draft.setInsertRegion(at.region);
    const gc_node_ref_t countPort = draft.addPortNode(
        camel::core::type::Type::Int64(),
        draft.allocateRuntimeSlot(camel::core::type::Type::Int64()));
    if (origin != 0) {
        draft.setNodeOrigin(countPort, origin);
    }
    // A refused repetition leaves nothing: the ports it made, what its round wrote and the
    // repetition itself go newest first, and the body region is retired once what it held is gone
    // (the ports it published are the nodes just erased).
    const gc_node_ref_t firstMade = ports.front();
    const auto refuse             = [&]() -> gc_node_ref_t {
        eraseMade(firstMade);
        draft.retireRegion(bodyRegion);
        draft.setInsertRegion(outer);
        return kInvalidNodeRef;
    };
    draft.setInsertRegion(bodyRegion);
    const gc_node_ref_t value = round(
        EachRound{
            .at       = At{.region = bodyRegion, .origin = origin},
            .elements = ports,
            .count    = countPort,
        });
    draft.setInsertRegion(at.region);
    if (value == kInvalidNodeRef || !draft.alive(value)) {
        return refuse();
    }
    if (type == nullptr) {
        // A collecting repetition of an array space answers the array of the round's value.
        const DraftNodeHeader *const header      = draft.header(value);
        camel::core::type::Type *const roundType = header != nullptr ? header->dataType : nullptr;
        if (roundType == nullptr) {
            return refuse();
        }
        type = camel::core::type::ArrayType::create(roundType);
    }
    const gc_node_ref_t each = draft.addEachNode(body, type);
    if (each == kInvalidNodeRef) {
        return refuse();
    }
    carryPlace(at, each);
    draft.setRegionOwner(bodyRegion, each, 1);
    draft.setRegionResult(bodyRegion, value);
    const std::array<gc_node_ref_t, 2> withs{value, countPort};
    draft.setNormInputs(each, spaces);
    draft.setWithInputs(each, withs);
    draft.setInsertRegion(outer);
    return each;
}

gc_node_ref_t GraphTransaction::join(
    const At &at, std::span<const JoinSegment> segments, camel::core::type::Type *type,
    std::span<uint32_t> segmentRegions) {
    GraphDraft &draft = edit();
    if (at.region >= draft.regionCount() || segments.empty() ||
        (!segmentRegions.empty() && segmentRegions.size() < segments.size())) {
        return kInvalidNodeRef;
    }
    for (const JoinSegment &segment : segments) {
        if (!draft.alive(segment.value)) {
            return kInvalidNodeRef;
        }
    }
    if (type == nullptr) {
        const DraftNodeHeader *const first = draft.header(segments.front().value);
        type                               = first != nullptr ? first->dataType : nullptr;
        if (type == nullptr) {
            return kInvalidNodeRef;
        }
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(at.region);
    const gc_node_ref_t made = draft.addJoinNode(type);
    if (made != kInvalidNodeRef) {
        carryPlace(at, made);
        for (size_t k = 0; k < segments.size(); ++k) {
            const uint32_t region = draft.addRegion(
                GCRegionKind::JoinSegment,
                at.region,
                made,
                static_cast<uint32_t>(k));
            draft.setRegionResult(region, segments[k].value);
            if (segments[k].spread) {
                draft.setRegionExit(region, GCRegionExit::Spread);
            }
            if (!segmentRegions.empty()) {
                segmentRegions[k] = region;
            }
        }
    }
    draft.setInsertRegion(outer);
    return made;
}

gc_node_ref_t GraphTransaction::parameter(camel::core::type::Type *type, std::string_view name) {
    GraphDraft &draft = edit();
    if (type == nullptr) {
        return kInvalidNodeRef;
    }
    const uint32_t outer = draft.insertRegion();
    draft.setInsertRegion(0);
    const gc_node_ref_t port = camel::runtime::addParameterPort(draft, type);
    draft.setInsertRegion(outer);
    if (port != kInvalidNodeRef && !name.empty()) {
        draft.setNodeName(port, camel::core::internSymbol(name));
    }
    return port;
}

bool GraphTransaction::result(gc_node_ref_t value) {
    GraphDraft &draft = edit();
    if (!draft.alive(value)) {
        return false;
    }
    draft.setReturnNode(value, GCReturnKind::Self);
    return true;
}

bool GraphTransaction::exit(gc_node_ref_t value) {
    GraphDraft &draft = edit();
    if (!draft.alive(value)) {
        return false;
    }
    draft.setExitNode(value);
    draft.setOutputNode(value);
    return true;
}

GraphTransaction::Refusal GraphTransaction::replace(gc_node_ref_t from, gc_node_ref_t to) {
    GraphDraft &draft = edit();
    // The graph's questions about the edit, asked once here: `graph.replace` and every pass that
    // replaces a node read the answer, and none asks them again.
    if (!draft.alive(from) || !draft.alive(to)) {
        return Refusal::NotANode;
    }
    if (from == to || reaches(*this, from, to)) {
        return Refusal::ItsDependent;
    }
    if (!isReplaceable(*this, from)) {
        // The graph's name for the value is a reader of it: a value node that is the exit hands on
        // itself, and an exit GATE hands on its first normal input. The anchor stays in the graph;
        // the replacement takes the name and the reads.
        gc_node_ref_t handed                = kInvalidNodeRef;
        const DraftNodeHeader *const anchor = draft.header(from);
        if (anchor != nullptr && anchor->kind == GCNodeKind::Gate) {
            const std::span<const gc_node_ref_t> forwarded = draft.normInputsOf(from);
            if (!forwarded.empty()) {
                handed = forwarded.front();
            }
        } else {
            handed = from;
        }
        if (handed == kInvalidNodeRef) {
            return Refusal::Anchored;
        }
        const GraphDraft::NamedEdit named(draft, EditKind::Replace, draft.nodeOrigin(from));
        if (handed == from) {
            if (draft.exitNode() == from) {
                draft.setExitNode(to);
            }
            if (draft.outputNode() == from) {
                draft.setOutputNode(to);
            }
            if (draft.returnNode() == from) {
                draft.setReturnNode(to, draft.returnKind());
            }
        }
        draft.replaceAllValueUses(handed, to);
        return Refusal::None;
    }
    // A named edit of the table (docs/design/evaluation/effect-facts.cn.md 4), whose answer to the
    // effect and the order checks is a theorem about `replace` itself: the nodes this touches are
    // therefore not the low-level changes that would make the commit answer for them.
    const GraphDraft::NamedEdit named(draft, EditKind::Replace, draft.nodeOrigin(from));
    // A replacement made to stand for this node takes its place in the read of `replaceNode`: the
    // place in its block's chain, the order edges written at it, what waits on it and the graph's
    // names for it, in that one step.
    replaceNode(*this, from, to, standIns_.contains(to));
    return Refusal::None;
}

GraphTransaction::Refusal GraphTransaction::erase(gc_node_ref_t node) {
    GraphDraft &draft = edit();
    if (!draft.alive(node)) {
        return Refusal::NotANode;
    }
    if (!isReplaceable(*this, node)) {
        return Refusal::Anchored;
    }
    if (!draft.normUsersOf(node).empty() || !draft.withUsersOf(node).empty()) {
        return Refusal::Read;
    }
    // A named edit: what `erase` re-sequences is the erase's, not a low-level change of the graph.
    const GraphDraft::NamedEdit named(draft, EditKind::Erase, draft.nodeOrigin(node));
    replaceNode(*this, node, kInvalidNodeRef);
    return Refusal::None;
}

gc_node_ref_t GraphTransaction::inlineCall(gc_node_ref_t call) {
    GraphDraft &draft                   = edit();
    const DraftNodeHeader *const header = draft.header(call);
    if (header == nullptr || header->kind != GCNodeKind::Func) {
        return kInvalidNodeRef;
    }
    const GCGraph *const calleeGraph = draft.calleeGraphOf(call);
    if (calleeGraph == nullptr || calleeGraph->id() == draft.id() ||
        calleeGraph->exitBehavior() == GraphExitBehavior::FaultsBecomeErrors) {
        return kInvalidNodeRef;
    }
    const GraphDraft::NamedEdit named(draft, EditKind::Inline, draft.nodeOrigin(call));
    const DraftInlineResult inlined = inlineCallableInDraft(*this, call, nullptr);
    if (!inlined) {
        named.dismiss();
        return kInvalidNodeRef;
    }
    return inlined.valueExit;
}
} // namespace camel::runtime