// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Reify a validated operator region as an ordinary Camel function draft.

#include "camel/core/mm/gen.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/operator_instance.h"
#include "src/stdlib/tensor/attrs.h"
#include "tiles/internal/adam_decomposition.h"
#include "tiles/internal/graph_values.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/regions.h"
#include <optional>
#include <stdexcept>
#include <unordered_set>

namespace camel::tiles {
namespace rt = runtime;
namespace ty = core::type;
namespace {
void require(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(std::string("region extraction: ") + reason);
}
/// The type of node `id` of `source`. The record's own answer: a frozen graph's node carries the
/// type of its value, and a node whose value sits in the static area carries it too, because the
/// encoder folds the effective type into the record it writes (`effectiveDraftNodeType` feeding
/// `typeIdOf`, runtime/graph.cpp). The branch this function used to keep for the other case
/// (`source.staticDataType()->typeAt(-dataIndex)`) is therefore dead, and the reading that says so
/// (`test::view_types`, which walks every node of every graph of a program) is what keeps it dead.
ty::Type *typeOf(const rt::GCGraph &source, size_t id) {
    const auto *node = source.node(static_cast<rt::gc_node_ref_t>(id));
    require(node != nullptr, "node outside source graph");
    if (auto *type = node->dataType())
        return type;
    throw std::runtime_error("region extraction: missing value type");
}
} // namespace
namespace {
/// Preserve numerical implementation choices across outlining. Explicit permission bits
/// travel separately. Strict matmul uses the canonical choice on both device and host.
core::attr::AttrSetId numericAttrs(const rt::GCGraph &source, rt::gc_node_ref_t ref, bool safeFp) {
    if (source.node(ref)->kind != rt::GCNodeKind::Oper)
        return core::attr::kNoAttrs;
    const auto *lowering = operatorLowering(source.nodeBodyAs<rt::GCOperBody>(ref)->oper);
    if (lowering && lowering->kind == LoweringKind::AdamRatesStep) {
        const auto key   = core::attr::key(kAdamRatesGuardAttr);
        const auto value = core::attr::valueOf(source.nodeAttrs(ref), key);
        return !safeFp && value == core::attr::unit() &&
                       (core::tag::effectivePermissions(
                            source,
                            ref,
                            core::sem::NumericPolicy::relaxed()) &
                        core::sem::kReassociate) != 0
                   ? core::attr::single(key, value)
                   : core::attr::kNoAttrs;
    }
    if (!lowering ||
        (lowering->kind != LoweringKind::Matmul && lowering->kind != LoweringKind::MatmulGradient))
        return core::attr::kNoAttrs;
    const auto key    = tensor::kernelAttrKey();
    const auto choice = safeFp || !allowsLibraryMatmul(source, ref)
                            ? core::attr::symbol(tensor::kCanonicalKernel)
                            : core::attr::valueOf(source.nodeAttrs(ref), key);
    return choice == core::attr::kNoValue ? core::attr::kNoAttrs : core::attr::single(key, choice);
}

/// The nodes in the condition and the body regions of the LOOP node `loop`, in node order.
std::vector<rt::gc_node_ref_t> loopInternals(const rt::GCGraph &source, rt::gc_node_ref_t loop) {
    const uint32_t cond = source.loopRegionOf(loop, rt::GCRegionKind::LoopCond);
    const uint32_t body = source.loopRegionOf(loop, rt::GCRegionKind::LoopBody);
    std::vector<rt::gc_node_ref_t> nodes;
    const rt::gc_node_ref_t round = source.withInputsOf(loop).back(); // the loop's own port
    for (rt::gc_node_ref_t ref = 0; ref < source.nodeCount(); ++ref) {
        if (!source.containsNodeRef(ref) || source.node(ref) == nullptr) {
            continue;
        }
        if (ref == round) {
            nodes.push_back(ref);
            continue;
        }
        for (uint32_t at = source.nodeRegion(ref); at != 0; at = source.region(at)->parent) {
            if (at == cond || at == body) {
                nodes.push_back(ref);
                break;
            }
        }
    }
    return nodes;
}

/// Copies the nodes of the regions of the LOOP node `loop` into `draft` (their inputs from outside
/// are the nodes `sourceToNode` has), and gives `sourceToNode` the copies.
std::vector<rt::gc_node_ref_t> copyLoopNodes(
    const rt::GCGraph &source, rt::GraphDraft &draft, std::vector<rt::gc_node_ref_t> &sourceToNode,
    rt::gc_node_ref_t loop, bool safeFp) {
    const auto nodes = loopInternals(source, loop);
    for (auto ref : nodes) {
        const auto *node = source.node(ref);
        require(
            node->kind == rt::GCNodeKind::Oper || node->kind == rt::GCNodeKind::Port ||
                node->kind == rt::GCNodeKind::Gate,
            "unsupported node in a loop");
        auto *type = typeOf(source, ref);
        if (node->kind == rt::GCNodeKind::Port) {
            sourceToNode[ref] = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        } else {
            const auto permissions = camel::core::tag::effectivePermissions(
                source,
                ref,
                core::sem::NumericPolicy::explicitOnly());
            sourceToNode[ref] = draft.addNode(
                {.dataIndex    = draft.allocateRuntimeSlot(type),
                 .dataType     = type,
                 .kind         = node->kind,
                 .runtimeFlags = node->flags,
                 .origin       = source.nodeOrigin(ref),
                 .permissions  = permissions,
                 .attrs        = numericAttrs(source, ref, safeFp),
                 .payload      = source.nodePayloadBytes(ref)});
        }
        draft.setNodeOrigin(sourceToNode[ref], source.nodeOrigin(ref));
    }
    const auto mappedInput = [&](rt::gc_node_ref_t input) {
        require(
            input < sourceToNode.size() && sourceToNode[input] != rt::kInvalidNodeRef,
            "a loop reads a node the region does not hold");
        return sourceToNode[input];
    };
    const auto &view = source.view();
    using camel::graph::EdgeKind;
    for (auto ref : nodes) {
        std::vector<rt::gc_node_ref_t> norm, with, sync, order;
        for (auto input : source.normInputsOf(ref))
            norm.push_back(mappedInput(input));
        for (auto input : source.withInputsOf(ref))
            with.push_back(mappedInput(input));
        for (auto input : view.predecessors(ref, EdgeKind::Sync))
            sync.push_back(mappedInput(input));
        for (auto input : view.predecessors(ref, EdgeKind::Order))
            order.push_back(mappedInput(input));
        draft.setNormInputs(sourceToNode[ref], norm);
        draft.setWithInputs(sourceToNode[ref], with);
        draft.setSyncInputs(sourceToNode[ref], sync);
        draft.setOrderInputs(sourceToNode[ref], order);
        const camel::graph::NodeRef chainPrev = view.chainPrevOf(ref);
        if (chainPrev != camel::graph::kNoNode && chainPrev < sourceToNode.size() &&
            sourceToNode[chainPrev] != rt::kInvalidNodeRef) {
            draft.setChainPrev(sourceToNode[ref], sourceToNode[chainPrev]);
        }
    }
    return nodes;
}

/// Makes the regions of the copy of the LOOP node `loop`: the copied nodes are in them.
void makeLoopRegions(
    const rt::GCGraph &source, rt::GraphDraft &draft,
    const std::vector<rt::gc_node_ref_t> &sourceToNode, rt::gc_node_ref_t loop) {
    const auto target = sourceToNode[loop];
    for (auto kind : {rt::GCRegionKind::LoopCond, rt::GCRegionKind::LoopBody}) {
        const uint32_t from = source.loopRegionOf(loop, kind);
        if (from == 0) {
            continue;
        }
        const uint32_t made =
            draft.addRegion(kind, 0, target, kind == rt::GCRegionKind::LoopCond ? 0 : 1);
        const rt::GCRegion &origin = *source.region(from);
        require(
            origin.result < sourceToNode.size() &&
                sourceToNode[origin.result] != rt::kInvalidNodeRef,
            "a loop part results in a node the region does not hold");
        draft.setRegionResult(made, sourceToNode[origin.result]);
        draft.setRegionExit(made, origin.exit);
        draft.setRegionOrigin(made, origin.origin);
        draft.setRegionAttrs(made, origin.attrs);
        std::vector<rt::gc_node_ref_t> ports;
        for (auto port : source.regionPorts(from))
            ports.push_back(sourceToNode[port]);
        draft.setRegionPorts(made, ports);
        draft.setRegionParams(made, origin.params);
        for (auto ref : loopInternals(source, loop)) {
            for (uint32_t at = source.nodeRegion(ref); at != 0; at = source.region(at)->parent) {
                if (at == from) {
                    draft.setNodeRegion(sourceToNode[ref], made);
                    break;
                }
            }
        }
    }
}
} // namespace

RegionDraft
extractRegion(const rt::GCGraph &source, const Segment &region, rt::GraphId id, bool safeFp) {
    require(!region.members.empty() && !region.outputs.empty(), "empty region or result");
    RegionDraft result{
        rt::GraphTransaction::open(id),
        {},
        std::vector<rt::gc_node_ref_t>(source.nodeCount(), rt::kInvalidNodeRef)};
    auto &draft = result.graph->edit();
    // The edit record's high-side entry for this write: taking a region out of a graph is the
    // `outline` row of docs/design/evaluation/effect-facts.cn.md 4, so the copy is recorded as one
    // edit of that kind, with the union of the regions it touched and one notification, rather than
    // as one low-level edit per node it makes.
    rt::GraphDraft::NamedEdit edit(draft, rt::EditKind::Outline);
    std::unordered_set<size_t> members(region.members.begin(), region.members.end());
    require(members.size() == region.members.size(), "duplicate member");
    for (auto id : members)
        require(id < source.nodeCount(), "member outside source graph");
    auto mapped = [&](size_t id) {
        require(
            id < result.sourceToNode.size() && result.sourceToNode[id] != rt::kInvalidNodeRef,
            "missing input or members not in dependency order");
        return result.sourceToNode[id];
    };
    ty::FunctionTypeFactory signature;
    for (auto id : region.inputs) {
        require(!members.contains(id), "member listed as input");
        auto *type = typeOf(source, id);
        require(result.sourceToNode[id] == rt::kInvalidNodeRef, "duplicate input");
        const auto *node = source.node(static_cast<rt::gc_node_ref_t>(id));
        rt::gc_node_ref_t target;
        if (node->kind == rt::GCNodeKind::Data && node->dataIndex < 0) {
            const auto slot = static_cast<size_t>(-node->dataIndex);
            require(slot < source.staticSlots().size(), "invalid constant slot");
            // The source graph keeps its static value; the extracted graph's slot takes a count
            // of its own.
            target =
                draft.materializeBorrowedStaticValue(source.staticSlots()[slot], type, node->flags);
        } else {
            target = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendNormPort(target);
            signature.addNormArg("__tiles_input_" + std::to_string(id) + "__", type, false);
            result.parameters.push_back(id);
        }
        draft.setNodeOrigin(target, source.nodeOrigin(static_cast<rt::gc_node_ref_t>(id)));
        result.sourceToNode[id] = target;
    }
    const auto &view = source.view();
    using camel::graph::EdgeKind;
    for (auto id : region.members) {
        const auto ref   = static_cast<rt::gc_node_ref_t>(id);
        const auto *node = source.node(ref);
        require(
            node->kind == rt::GCNodeKind::Oper || node->kind == rt::GCNodeKind::Loop,
            "unsupported region member");
        // The enclosing call takes the segment's place in the outer block. Waits between
        // members still order their computations, including which fault is observed first.
        require(
            node->kind == rt::GCNodeKind::Loop || rt::kernelArgumentsOf(source, ref).with.empty() ||
                rt::memberReadOf(source, ref).has_value(),
            "context arguments in region");
        std::vector<rt::gc_node_ref_t> inputs;
        for (auto input : source.normInputsOf(ref))
            inputs.push_back(mapped(input));
        std::vector<rt::gc_node_ref_t> sync;
        for (auto pred : view.predecessors(ref, EdgeKind::Sync))
            if (members.contains(pred))
                sync.push_back(mapped(pred));
        std::vector<rt::gc_node_ref_t> captures;
        // The condition and the body of a loop are regions of the graph: their nodes are copied
        // into the draft first, the LOOP node takes their results as its With inputs.
        std::vector<rt::gc_node_ref_t> loopNodes;
        if (node->kind == rt::GCNodeKind::Loop) {
            require(
                source.loopRegionOf(ref, rt::GCRegionKind::LoopFilter) == 0,
                "a loop with an if filter");
            loopNodes = copyLoopNodes(source, draft, result.sourceToNode, ref, safeFp);
            for (auto input : source.withInputsOf(ref))
                captures.push_back(mapped(input));
        } else {
            for (auto input : source.withInputsOf(ref))
                captures.push_back(mapped(input));
        }
        auto *type             = typeOf(source, id);
        const auto permissions = camel::core::tag::effectivePermissions(
            source,
            ref,
            core::sem::NumericPolicy::explicitOnly());
        result.sourceToNode[id] = draft.addNode(
            {.dataIndex    = draft.allocateRuntimeSlot(type),
             .dataType     = type,
             .kind         = node->kind,
             .runtimeFlags = node->flags,
             .origin       = source.nodeOrigin(ref),
             .permissions  = permissions,
             .attrs        = numericAttrs(source, ref, safeFp),
             .payload      = source.nodePayloadBytes(ref),
             .normInputs   = inputs,
             .withInputs   = captures});
        draft.setSyncInputs(result.sourceToNode[id], sync);
        const camel::graph::NodeRef chainPrev = view.chainPrevOf(ref);
        // Only a chain link between two region members is copied: the segment keeps waits between
        // members, and a link to a node outside the segment is not a sync input of the copy.
        if (chainPrev != camel::graph::kNoNode && members.contains(chainPrev) &&
            chainPrev < result.sourceToNode.size() &&
            result.sourceToNode[chainPrev] != rt::kInvalidNodeRef) {
            draft.setChainPrev(result.sourceToNode[id], result.sourceToNode[chainPrev]);
        }
        if (node->kind == rt::GCNodeKind::Loop) {
            makeLoopRegions(source, draft, result.sourceToNode, ref);
        }
    }
    // Order edges do not make a value a dependency of extraction. Their endpoints
    // are mapped once all member values are present.
    for (auto id : region.members) {
        std::vector<rt::gc_node_ref_t> order;
        for (auto pred : view.predecessors(id, EdgeKind::Order))
            if (members.contains(pred))
                order.push_back(mapped(pred));
        draft.setOrderInputs(mapped(id), order);
    }
    std::vector<rt::gc_node_ref_t> outputs;
    std::vector<ty::Type *> types;
    std::unordered_set<size_t> unique;
    for (auto id : region.outputs) {
        require(members.contains(id) && unique.insert(id).second, "invalid or duplicate result");
        outputs.push_back(mapped(id));
        types.push_back(typeOf(source, id));
    }
    auto output      = outputs.front();
    auto *resultType = types.front();
    if (outputs.size() > 1) {
        output     = packGraphTuple(draft, outputs);
        resultType = draft.header(output)->dataType;
    }
    signature.setExitType(resultType);
    draft.setFuncType(signature.build());
    draft.setOutputNode(output);
    draft.setExitNode(output);
    draft.setReturnNode(output, rt::GCReturnKind::Self);
    return result;
}
} // namespace camel::tiles
