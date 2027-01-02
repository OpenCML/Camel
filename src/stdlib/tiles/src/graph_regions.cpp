// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Partition the dependency DAG using placement facts and the compiler's lowering checks.

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/operator_record.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/tree.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_session.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/operator_instance.h"
#include "src/stdlib/tensor/type.h"
#include "tiles/device.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/dtype_map.h"
#include "tiles/internal/host_side.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/regions.h"
#include "tiles/internal/shape_metadata.h"
#include <algorithm>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace camel::tiles {
namespace {
namespace rt = runtime;
namespace ty = core::type;

bool narrowElement(DType dtype) { return dtype == DType::F16 || dtype == DType::BF16; }

/// The narrow element type of a value, read from the same facts the shape is; nullopt for every
/// other type. A refusal about one names the type it is about (`gpuRefusal`).
std::optional<DType> narrowElementType(ty::Type *type) {
    if (!type)
        return std::nullopt;
    const tensor::TensorFacts facts = tensor::tensorFactsOf(type);
    if (!facts.dtype)
        return std::nullopt;
    const auto element = dtypeOfElementType(*facts.dtype);
    if (element && narrowElement(*element))
        return element;
    return std::nullopt;
}

std::string eligibility(
    const rt::ResourceOwner &graphs, const std::shared_ptr<camel::core::context::Context> &context,
    const rt::GCGraph &graph, rt::gc_node_ref_t id, camel::facts::Store &facts, bool device,
    bool invocationShapes, std::span<const rt::gc_node_ref_t> metadataInputs,
    std::string_view loopReason) {
    const auto *node = graph.node(id);
    // Whether the node is a statement of a block, ordered by the edges that order one. The order of
    // a `sync` block is its chain, so a node the chain reaches is a statement as much as one the
    // control kind names (docs/design/evaluation/evaluation.cn.md 2). Inside a device scope that
    // ordering is where the node runs, not a reason to leave it on the host: the arm or the block
    // the node is written in is the segment that holds it (docs/design/targets/gpu/compile.cn.md
    // 2). Both forms of the wait, both directions, as one question: the face answers the union
    // (`EdgeKind::Wait`), so a node the chain reaches and a node a control edge names are asked
    // the same way and the chain set the graph used to be read into (`chainMembers`) is not built.
    const bool ordered =
        !graph.view().predecessors(id, camel::graph::EdgeKind::Wait).empty() ||
        !graph.view().successors(id, camel::graph::EdgeKind::Wait).empty();
    if (node->kind == rt::GCNodeKind::Loop) {
        if (ordered && !device)
            return "control_edge";
        // Whether the whole loop can be lowered is the loop's own answer, asked once before the
        // nodes written in it are read. A loop whose whole lowering is refused stays on the host,
        // and the design cuts the body and the arms written in it into segments of their own
        // (docs/design/targets/gpu/compile.cn.md 2, 5; README 66): the reason names the structure
        // that stays on the host, not the operators written in it.
        return std::string(loopReason);
    }
    if (node->kind != rt::GCNodeKind::Oper)
        return "node_kind";
    // A construction and a member read are structure, not operators with a kernel: the aggregate
    // and the place stay on the host side of the cut (a fixed projection is admitted below).
    if (const auto shape = camel::runtime::shapeOfOperation(graph, id);
        shape == camel::ops::OperShape::Construction || shape == camel::ops::OperShape::Access)
        return "node_kind";
    if (ordered && !device)
        return "control_edge";
    // The with-arguments of an operator whose kernel takes them after the ordinary ones are
    // operands like the others (`sum<1>(x)` is the kernel's `(x, 1)`).
    if (!rt::kernelArgumentsOf(graph, id).with.empty())
        return "context_arguments";
    const auto oper = graph.nodeBodyAs<rt::GCOperBody>(id)->oper;
    if (!touchesNothing(oper))
        return "effect";
    return operatorEligibility(graphs, context, graph, id, facts, invocationShapes, metadataInputs);
}

struct ShapeMetadata {
    std::vector<rt::gc_node_ref_t> inputs;
    std::vector<rt::gc_node_ref_t> nodes;
};

/// Whether the host has the plan list `value` before the segment runs through operations of its
/// own (constants, shape facts, host-effect results) and not through a device program.
bool planValueFromHost(const rt::GCGraph &graph, rt::gc_node_ref_t value, const HostValues *host) {
    if (host == nullptr || host->source(graph, value) == ValueSource::Unknown)
        return false;
    if (graph.node(value)->kind != rt::GCNodeKind::Oper)
        return true;
    const auto oper    = graph.nodeBodyAs<rt::GCOperBody>(value)->oper;
    const auto *recipe = operatorLowering(oper);
    return !recipe || !recipe->supported() || recipe->kind == LoweringKind::StaticQuery ||
           recipe->kind == LoweringKind::StaticShapeIndex || structuralOperator(oper);
}

ShapeMetadata shapeMetadata(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, const GpuScopes *scopes,
    const HostValues *host, const rt::Program *program) {
    ShapeMetadata result;
    if (!scopes)
        return result;
    if (const auto range = planRange(graphs, graph, program);
        range && scopes->covers(graph, *range))
        result.nodes.push_back(*range);
    for (auto consumer : rt::liveNodesOf(graph)) {
        if (graph.node(consumer)->kind == rt::GCNodeKind::Oper && scopes->covers(graph, consumer)) {
            const auto *lowering =
                operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(consumer)->oper);
            if (lowering && lowering->statedExtents) {
                const auto arguments = rt::kernelArgumentsOf(graph, consumer).norm;
                for (size_t i = lowering->statedExtents; i < arguments.size(); ++i) {
                    const auto arg = arguments[i];
                    if (graph.node(arg)->kind != rt::GCNodeKind::Oper)
                        continue;
                    const auto *source =
                        operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(arg)->oper);
                    if (source && source->kind == LoweringKind::StaticQuery &&
                        source->opcode == "shape") {
                        result.inputs.push_back(arg);
                        result.nodes.push_back(arg);
                    }
                }
            }
        }
        const auto input = integerListPlanInput(graph, consumer);
        if (input && scopes->covers(graph, consumer) &&
            graph.node(*input)->kind == rt::GCNodeKind::Oper) {
            const auto *source = operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(*input)->oper);
            if (source && source->kind == LoweringKind::StaticQuery && source->opcode == "shape" &&
                graph.view().successors(*input, camel::graph::EdgeKind::Data).size() > 1) {
                // Keep the shape visible to sibling users and pass it as a host plan attribute.
                result.inputs.push_back(*input);
                result.nodes.push_back(*input);
                continue;
            }
        }
        if (input && scopes->covers(graph, consumer)) {
            if (extentListPort(graphs, graph, *input, program)) {
                result.inputs.push_back(*input);
                continue;
            }
            const auto *source =
                graph.node(*input)->kind == rt::GCNodeKind::Func && graphs.callee
                    ? dynamic_cast<const rt::GCGraph *>(graphs.callee(graph, *input))
                    : nullptr;
            if (source && planRange(graphs, *source, program)) {
                result.inputs.push_back(*input);
                result.nodes.push_back(*input);
                for (auto bound : graph.normInputsOf(*input)) {
                    const auto users = graph.view().successors(bound, camel::graph::EdgeKind::Data);
                    if (graph.node(bound)->kind == rt::GCNodeKind::Oper && users.size() == 1 &&
                        users.front() == *input && bound != graph.returnNodeRef() &&
                        bound != graph.outputNodeRef() && bound != graph.exitNodeRef())
                        result.nodes.push_back(bound);
                }
                continue;
            }
        }
        if (!input || !scopes->covers(graph, consumer))
            continue;
        if (planValueFromHost(graph, *input, host)) {
            // The host computes the plan list itself: a list of constants and shape facts, or of
            // values a host effect answered, through operations the device does not have to run.
            result.inputs.push_back(*input);
            continue;
        }
        if (graph.nodeRegion(consumer) != 0 || !rt::fillPayloadOf(graph, *input) ||
            *input == graph.outputNodeRef() || *input == graph.exitNodeRef() ||
            *input == graph.returnNodeRef())
            continue;
        const auto users = graph.view().successors(*input, camel::graph::EdgeKind::Data);
        if (users.size() != 1 || users.front() != consumer)
            continue;
        const auto proof = shapeMetadataNodes(graphs, graph, *input, program, host);
        if (!proof || !std::ranges::all_of(*proof, [&](auto member) {
                if (graph.nodeRegion(member) != graph.nodeRegion(consumer) ||
                    member == graph.outputNodeRef() || member == graph.exitNodeRef() ||
                    member == graph.returnNodeRef())
                    return false;
                return std::ranges::all_of(
                    graph.view().successors(member, camel::graph::EdgeKind::Data),
                    [&](auto user) {
                        return user == consumer || std::ranges::find(*proof, user) != proof->end();
                    });
            }))
            continue;
        result.inputs.push_back(*input);
        result.nodes.insert(result.nodes.end(), proof->begin(), proof->end());
    }
    appendShapeGuards(graphs, graph, result.nodes, program, host);
    return result;
}

void ids(std::ostream &out, const std::vector<size_t> &values) {
    out << '[';
    bool first = true;
    for (auto value : values) {
        if (!first)
            out << ',';
        first = false;
        out << value;
    }
    out << ']';
}
} // namespace
bool touchesNothing(core::OperId oper) {
    const camel::ops::Record *record = core::OperatorTable::instance().recordOf(oper);
    // The operator record's clause, and nothing beside it: `external` is the reach that clause
    // states, so a record nobody wrote a clause for answers "it touches something outside" (design
    // principles 3.3) instead of being answered a second way from the table's derived bits.
    if (record == nullptr) {
        return false;
    }
    // The footprint, not the promise: `pure` answers "the clause states no write", which is the
    // operator's own promise about itself, and not what a `#on(tiles::gpu(0))` scope asks. What it
    // asks is whether running the node touches anything the device does not have -- and the
    // footprint says that in one reading, `none()`: no access declared (a read of a resource is as
    // much a place the device does not have as a write is), nothing allocated, no reach outside the
    // program, and no function operand whose own accesses the node brings.
    return !record->external() && record->uses.value.none();
}
bool structuralOperator(core::OperId oper) {
    // The operator forms the front end writes that run nothing of their own: a conversion, a
    // construction, and the two member reads (by place, by name). Each answers a value it was
    // given -- the operand read under a type, an aggregate built from its template and fields, or
    // one member of an aggregate -- so there is no element for a kernel to compute and no shape to
    // index. The specialization reads them where the value lives (`compiler.cpp`, the CAST, FILL
    // and ACCS cases and the `:op/cast`, `:op/fill` and `:op/access` branches), so a device scope
    // is not refused for holding one; what a conversion cannot do is convert an element type this
    // back end has no width for, and that stays a refusal of the use, not of the form.
    //
    // Which of the four the operator is comes from its record (`camel/graph/oper_shape.h`), where
    // the shape is stated once. A copy is `Clone` and is deliberately not here: it is one of the
    // four, and it still has to compute an element type this back end may have no width for, so it
    // is refused by use like any other element computation. A reader that decoded the URI instead
    // sorted the five names by hand and had no way to tell a copy from a conversion but the name.
    switch (camel::runtime::shapeOfOperator(oper)) {
    case camel::ops::OperShape::Conversion:
    case camel::ops::OperShape::Entering:
        // A cast and an entering are both a retype this back end reads as one operation, named
        // side by side because the record states two shapes; a refinement is not here, exactly as
        // it is not in the lowering -- it keeps the refusal every other use gets.
    case camel::ops::OperShape::Construction:
    case camel::ops::OperShape::Access:
        return true;
    default:
        return false;
    }
}
const char *
gpuRefusal(const rt::GCGraph &graph, const SegmentAnalysis &analysis, rt::gc_node_ref_t id) {
    if (id >= analysis.exclusions.size())
        return "";
    const std::string &reason = analysis.exclusions[id];
    if (reason.empty() || !graph.node(id) || graph.node(id)->kind != rt::GCNodeKind::Oper)
        return "";
    if (reason == "semantic_declaration" || reason == "context_arguments") {
        // The operator or the call convention has no lowering, at any shape.
        return "no device program for this operator";
    }
    if (reason == "matrix_rank" || reason == "unsupported_index_contract") {
        // A lowering exists, but not for this shape or element type; a run with actual
        // arguments cannot change a static one.
        return "no device program for this shape";
    }
    if (reason == "device_element_kernel_missing") {
        // The type is read and its width is known, and the host half computes the element: the
        // core's own values outside a kernel, and the host serial executor
        // (`tiles/internal/serial_execute.h`) inside one. What is missing is the device's kernel
        // for a two-byte element, so this is a refusal of the device path and says whose gap it is.
        //
        // It is asked only where a device is in use. A run without one (`--devices cpu`, or a
        // machine with no device) keeps the node out of every region and computes it on the host,
        // which is what such a run does with the whole program; refusing the scope there would say
        // the source is wrong when the device is merely missing a kernel.
        if (!deviceInUse())
            return "";
        const auto element = narrowElementType(graph.node(id)->dataType());
        if (element == DType::BF16)
            return "the device has no kernel for a bf16 element";
        if (element == DType::F16)
            return "the device has no kernel for an f16 element";
        // The operand side of the same gap: the node's own element is not the narrow one.
        return "the device has no kernel for a narrow element";
    }
    // Unresolved types and index instances are retried with actual arguments. Static queries and
    // structural host code do not need device kernels of their own.
    return "";
}
// The reading the residency conclusion is fed with: the graph's placements, and the blocks its
// signature declares. A parameter is the caller's value, and the signature says which value that
// is: a resident parameter type asserts one that lives on the backend already, an ordinary
// declaration asserts the host's -- the runtime enforces the declaration when it checks the call,
// and a resident kernel reads the value it is given by that type. The graph's own value is what its
// exit type declares, in the same way: an ordinary exit type hands the caller an ordinary value, a
// resident exit type leaves the value on the backend. A `#on(tiles::gpu(0))` scope is not a
// declaration of its signature: the operators of its body are declared over ordinary values, so its
// parameters arrive as the caller's ordinary values and its value leaves as one, whatever block the
// body works in.
//
// A call that hands a value to an ordinary parameter is therefore a host boundary: the call writes
// the value back, and the callee writes it to the device at its own entry. A call whose callee
// declares device parameters is no boundary: the call travels with the block of its argument.
//
// The reading sits here, with the graph reader, because it asks the type table for the
// declarations (`asDeviceType`), which only the module links.
namespace {

namespace rt = runtime;

/// Whether a parameter of `g` is declared as a device value. `typeOf` answers the node's value
/// type, which is the one field this reading asked the record for.
bool parameterIsDevice(const camel::graph::GraphView &g, camel::graph::NodeRef port) {
    return asDeviceType(g.typeOf(port)) != nullptr;
}

/// Whether a call node hands a value to a parameter the callee declares as an ordinary value. A
/// callee only the run knows reaches no declaration, and is a host boundary too.
bool passesOrdinaryArgument(
    const rt::ResourceOwner &graphs, const rt::GCGraph &caller, rt::gc_node_ref_t call) {
    const auto *callee = calleeGraphOf(graphs, caller, call);
    if (callee == nullptr)
        return true;
    for (auto port : callee->normPorts())
        if (!parameterIsDevice(callee->view(), port))
            return true;
    return false;
}

/// Whether the host observes what the graph returns: its exit type declares an ordinary value, and
/// the graph hands the caller one. A resident exit type hands it a value that stays on the
/// backend.
bool returnsToHost(const camel::graph::GraphView &g) {
    const auto *type = g.funcType();
    return type == nullptr || !type->hasExitType() || asDeviceType(type->exitType()) == nullptr;
}

/// Whether the node takes what it is given where it lies: a call whose callee declares device
/// parameters travels with the argument's block, so the call writes nothing back.
bool readsInPlace(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, const rt::GCNode &node,
    rt::gc_node_ref_t ref) {
    if (node.kind != rt::GCNodeKind::Func && node.kind != rt::GCNodeKind::Call)
        return false;
    return !passesOrdinaryArgument(graphs, graph, ref);
}

/// Whether a call writes its own value back to the host. A call hands the value to a callee the
/// run only knows, to one that declares an ordinary parameter, or to one whose body is the host's:
/// the callee writes it out, so the value the call leaves behind is the host's too. Where the call
/// is *written* does not answer this: a `#on(host)` call inside a `#on(tiles::gpu(0))` body is
/// written where the body is, and still runs, and writes, on the host. The reading that answers it
/// is the callee's, which `passesOrdinaryArgument` and `bodyPlacementOf` read.
bool hostBoundaryCall(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, const rt::GCNode &node,
    rt::gc_node_ref_t ref) {
    if (node.kind != rt::GCNodeKind::Func && node.kind != rt::GCNodeKind::Call)
        return false;
    const auto *callee = calleeGraphOf(graphs, graph, ref);
    if (callee == nullptr)
        return true;
    return !bodyPlacementOf(callee->view()).onDevice() ||
           passesOrdinaryArgument(graphs, graph, ref);
}

} // namespace

ResidencyPlan planResidency(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, const std::vector<RegionNode> &nodes,
    const std::vector<Segment> &regions) {
    ResidencyFacts facts;
    facts.values.resize(nodes.size());
    facts.returnsToHost = returnsToHost(graph.view());
    for (size_t ref = 0; ref < nodes.size(); ++ref) {
        const auto id       = static_cast<rt::gc_node_ref_t>(ref);
        const rt::GCNode *node = graph.node(id);
        if (node == nullptr)
            continue;
        auto &value = facts.values[ref];
        if (node->kind == rt::GCNodeKind::Port)
            value.block.placement = parameterIsDevice(graph.view(), id) ? Placement::Gpu
                                                                       : Placement::Host;
        else
            value.block = placementOf(graph.view(), id);
        // A call that writes its value back to the host holds a host value, wherever it is written:
        // the nearest region's fact says where the code sits, not where what the call leaves lives.
        // The answer is reported as no written fact, because no symbol answered it: the call
        // convention did, and the callee's own body.
        if (value.block.onDevice() && hostBoundaryCall(graphs, graph, *node, id))
            value.block = PlacementDecision{};
        value.readsInPlace = readsInPlace(graphs, graph, *node, id);
    }
    return planResidency(facts, nodes, regions);
}

SegmentAnalysis analyzeRegions(
    const rt::ResourceOwner &graphs, const std::shared_ptr<camel::core::context::Context> &context,
    const rt::GCGraph &graph, camel::facts::Store &facts, const GpuScopes *scopes,
    RegionSelection selection, const HostValues *host, const rt::Program *program) {
    const bool placedDevice = selection == RegionSelection::PlacedDevice;
    std::vector<RegionNode> nodes(graph.nodeCount());
    std::vector<std::string> reasons(nodes.size());
    const auto metadata =
        shapeMetadata(graphs, graph, placedDevice ? scopes : nullptr, host, program);
    // A value-dependent index or domain has no static device plan for this
    // graph. Splitting around it would run only part of the graph on the device.
    for (const auto id : rt::liveNodesOf(graph)) {
        if (placementOf(graph.view(), id).fact == "host")
            continue;
        if (const auto operand = runtimeShapeOperand(graph, id, metadata.inputs)) {
            reasons[id]    = runtimeShapeDependency;
            auto residency = planResidency(graphs, graph, nodes, {});
            return {
                {},
                std::move(reasons),
                std::move(residency),
                SegmentAnalysis::RuntimeShapeInput{id, *operand}};
        }
    }
    // Where each node runs (docs/design/targets/gpu/compile.cn.md 2): the body, an arm of a PICK,
    // or a part of a LOOP.
    const rt::ControlRegions control(graph);

    // The nodes of the condition and of the body of a loop are the loop's when the whole loop is
    // lowered: a region that holds the LOOP node holds them, and what they read from outside is
    // read by the LOOP node. A loop whose whole lowering is refused stays on the host, and the
    // design cuts its body and the arms written in it into segments of their own
    // (docs/design/targets/gpu/compile.cn.md 2, 5; README 66): the nodes written in it are not the
    // loop's then, and each answers by its own operator, placement and scope. So the loop's own
    // answer is asked first, and its nodes stay the loop's only when that answer is that the
    // structure can be lowered whole.
    std::vector<bool> insideLoop(nodes.size(), false);
    std::vector<std::vector<rt::gc_node_ref_t>> loopReads(nodes.size());
    std::vector<std::string> loopReasons(nodes.size());
    for (rt::gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
        if (graph.node(id)->kind != rt::GCNodeKind::Loop) {
            continue;
        }
        const rt::LoopView view(graph, id);
        // A loop no placement this selection reads puts on the device cannot be a region here, and
        // its nodes stay the loop's as they always were: the placement answer is what it gives,
        // and the whole lowering is not asked of it.
        if (!(placedDevice && scopes != nullptr && !scopes->covers(graph, id)))
            loopReasons[id] = loopEligibility(graphs, context, graph, id, facts);
        if (loopReasons[id].empty()) {
            for (auto inner : view.regionNodes()) {
                insideLoop[inner] = true;
            }
        }
        // Every value the regions read, constants included: this is dependency analysis (was the
        // read computed outside the loop?), not the loop's capture list. A constant is not a
        // capture and is evaluated in place (LoopView::externalInputs, default without it).
        loopReads[id] = view.externalInputs(true);
    }
    for (rt::gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
        if (insideLoop[id]) {
            reasons[id] = "inside_loop";
            continue;
        }
        const bool device = scopes != nullptr && scopes->covers(graph, id);
        if (placedDevice && !device)
            reasons[id] = "host_placement";
        else if (std::ranges::find(metadata.nodes, id) != metadata.nodes.end())
            reasons[id] = "host_shape_metadata";
        else
            reasons[id] = eligibility(
                graphs,
                context,
                graph,
                id,
                facts,
                device,
                placedDevice && device,
                metadata.inputs,
                loopReasons[id]);
        nodes[id].eligible = reasons[id].empty();
        nodes[id].embedded =
            graph.node(id)->kind == rt::GCNodeKind::Data && graph.node(id)->dataIndex < 0;
        nodes[id].control = control.controlOf(id);
        if (nodes[id].eligible && graph.node(id)->kind == rt::GCNodeKind::Oper) {
            const auto *recipe = operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(id)->oper);
            if (recipe && recipe->faultOperands) {
                const auto operands = graph.normInputsOf(id);
                RegionFaultDomain domain{static_cast<unsigned>(recipe->kind), {}};
                auto mask = recipe->faultOperands;
                for (size_t i = 0; i < operands.size() && mask; ++i, mask >>= 1)
                    if (mask & 1)
                        domain.operands.push_back(operands[i]);
                if (!mask)
                    nodes[id].faultDomain = std::move(domain);
            }
        }
        if (graph.node(id)->kind == rt::GCNodeKind::Loop) {
            for (auto edges : {graph.normInputsOf(id)})
                nodes[id].inputs.insert(nodes[id].inputs.end(), edges.begin(), edges.end());
            nodes[id].inputs.insert(
                nodes[id].inputs.end(),
                loopReads[id].begin(),
                loopReads[id].end());
            if (!loopReasons[id].empty()) {
                // A loop that stays on the host delivers the body's and the condition's values
                // through its With inputs: they are what the loop node reads, so the nodes that
                // compute them are live through it and the segments written in the loop reach the
                // loop's value (a region holds the members reachable from what the program reads).
                for (auto edges : {graph.withInputsOf(id)})
                    nodes[id].inputs.insert(nodes[id].inputs.end(), edges.begin(), edges.end());
            }
        } else {
            for (auto edges : {graph.normInputsOf(id), graph.withInputsOf(id)})
                nodes[id].inputs.insert(nodes[id].inputs.end(), edges.begin(), edges.end());
        }
        // What makes the node run after another one, in either form a wait is written in: the
        // control edges order the node in the block it is written in and are not values, so a
        // region that holds the node reads nothing through them
        // (docs/design/targets/gpu/compile.cn.md 2), and the statement before it in its block's
        // chain orders it the same way (docs/design/evaluation/evaluation.cn.md 2). One question,
        // one answer: the face's wait.
        for (const rt::gc_node_ref_t pred : graph.view().predecessors(id, camel::graph::EdgeKind::Wait))
            nodes[id].order.push_back(pred);
        nodes[id].output = id == graph.outputNodeRef() || id == graph.exitNodeRef();
    }
    // Fixed tuple projections are structural edges of an eligible aggregate
    // producer, not host computation boundaries. Never admit dynamic indexing.
    bool changed;
    do {
        changed = false;
        for (rt::gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
            // A member read is admitted by what it is, not by the kind it wears: an ACCS node and
            // a `:op/access` call are the same read, and `nodeCaseOf` answers both. `memberReadOf`
            // names the value and the member -- the declared shape is one ordinary operand for the
            // value and the place or the name as the call's `with` argument
            // (`__access_value__`, builtin/operators/struct.cpp). The member being a `with`
            // argument is why the "no with input" test does not apply here: asked of every node it
            // excluded every call-form read, which is the whole of what this block is for.
            // Measured on this tree: of 190 admissions, 26 are call-form reads that the kind test
            // silently left out of the region.
            if (nodes[id].eligible || (placedDevice && !scopes->covers(graph, id)) ||
                transforms::nodeCaseOf(graph, id) != transforms::NodeCase::Access ||
                !graph.view().predecessors(id, camel::graph::EdgeKind::Wait).empty() ||
                !graph.view().successors(id, camel::graph::EdgeKind::Wait).empty())
                continue;
            const auto access = transforms::memberReadOf(graph, id);
            if (!access.has_value())
                continue;
            auto *sourceType = graph.node(access->value)->dataType();
            if (sourceType->code() != ty::TypeCode::Tuple ||
                access->kind != rt::MemberKind::TupleIndex)
                continue;
            auto *tuple = static_cast<ty::TupleType *>(sourceType);
            if (access->place >= tuple->size() ||
                tuple->typeAt(access->place) != graph.node(id)->dataType())
                continue;
            nodes[id].fixedProjection = true;
            if (!nodes[access->value].eligible)
                continue;
            nodes[id].eligible = true;
            reasons[id].clear();
            changed = true;
        }
    } while (changed);
    // Pull only fixed projections feeding a device consumer in the same control region.
    // Check the full input type so a string, empty record, or dynamic tensor in a sibling field
    // keeps the existing host projection and scalar/tensor boundary.
    std::vector<bool> inputProjections(nodes.size());
    if (scopes != nullptr) {
        std::vector<std::optional<rt::gc_node_ref_t>> readFrom(nodes.size());
        std::vector<size_t> consumers;
        for (rt::gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
            if (!scopes->covers(graph, id) || insideLoop[id])
                continue;
            if (nodes[id].eligible)
                consumers.push_back(id);
            if (transforms::nodeCaseOf(graph, id) != transforms::NodeCase::Access ||
                !graph.view().predecessors(id, camel::graph::EdgeKind::Wait).empty() ||
                !graph.view().successors(id, camel::graph::EdgeKind::Wait).empty())
                continue;
            const auto access = transforms::memberReadOf(graph, id);
            if (!access)
                continue;
            auto *source = graph.node(access->value)->dataType();
            if (source == nullptr || !ty::tree::isInternal(source))
                continue;
            size_t index = access->place;
            if (access->kind == rt::MemberKind::StructKey &&
                source->code() == ty::TypeCode::Struct) {
                const auto field = static_cast<ty::StructType *>(source)->findField(access->key);
                if (!field)
                    continue;
                index = *field;
            } else if (
                access->kind != rt::MemberKind::TupleIndex ||
                source->code() != ty::TypeCode::Tuple) {
                continue;
            }
            if (index < *ty::tree::arity(source) &&
                ty::tree::childType(source, index) == graph.node(id)->dataType())
                readFrom[id] = access->value;
        }
        while (!consumers.empty()) {
            const auto user = consumers.back();
            consumers.pop_back();
            for (auto input : nodes[user].inputs) {
                if (nodes[input].eligible || !readFrom[input] ||
                    nodes[input].control != nodes[user].control)
                    continue;
                auto root = *readFrom[input];
                while (readFrom[root])
                    root = *readFrom[root];
                if (!supportsStaticParameter(graph.node(root)->dataType()))
                    continue;
                nodes[input].eligible   = true;
                inputProjections[input] = true;
                consumers.push_back(input);
            }
        }
    }
    std::vector<std::pair<size_t, size_t>> shapeAttributes;
    if (placedDevice && scopes) {
        for (rt::gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
            if (!scopes->covers(graph, id) || insideLoop[id])
                continue;
            const auto index = staticIndexSource(graph, id, /*requireInRange=*/true);
            // A literal is embedded by the region extractor. Only a shape query needs to
            // travel with its consumer so the compiler can read the invocation's dimensions.
            const auto shapeIndex =
                index && !graph.view().constantOf(*index) ? index : std::nullopt;
            const auto query = shapeIndex           ? shapeIndex
                               : nodes[id].eligible ? shapeQueryForPlanAttribute(graph, id)
                                                    : std::nullopt;
            if (!query)
                continue;
            if (!scopes->covers(graph, *query) || insideLoop[*query] ||
                nodes[*query].control != nodes[id].control) {
                nodes[id].eligible = false;
                reasons[id]        = shapeIndex ? "static_query" : "unresolved_index_instance";
                continue;
            }
            if (shapeIndex) {
                // An escaping shape stays a host value. Only absorb a shape consumed by this
                // read, and leave an unproven subscript to the host's checked array operator.
                const auto users = graph.view().successors(*query, camel::graph::EdgeKind::Data);
                if (users.size() != 1 || users.front() != id || *query == graph.outputNodeRef() ||
                    *query == graph.exitNodeRef() || *query == graph.returnNodeRef())
                    continue;
                nodes[id].eligible = true;
                reasons[id].clear();
            }
            nodes[*query].eligible = true;
            shapeAttributes.emplace_back(*query, id);
        }
    }

    std::vector<Segment> regions;
    bool repartition;
    do {
        repartition = false;
        regions     = partitionRegions(nodes);
        std::vector<size_t> regionOf(shapeAttributes.empty() ? 0 : nodes.size(), SIZE_MAX);
        for (size_t r = 0; r < regions.size(); ++r) {
            const auto &members = regions[r].members;
            // Projections need a device consumer. A shape attribute must stay with its
            // own consumer so the compiler never transfers the integer list.
            const bool projectionsOnly =
                std::ranges::all_of(members, [&](size_t id) { return inputProjections[id]; });
            if (projectionsOnly) {
                for (auto id : members) {
                    nodes[id].eligible   = false;
                    inputProjections[id] = false;
                }
                repartition = true;
            } else if (!regionOf.empty()) {
                for (auto id : members)
                    regionOf[id] = r;
            }
        }
        for (const auto [query, consumer] : shapeAttributes) {
            if (!nodes[query].eligible ||
                (regionOf[query] != SIZE_MAX && regionOf[query] == regionOf[consumer]))
                continue;
            nodes[query].eligible    = false;
            nodes[consumer].eligible = false;
            reasons[consumer] =
                staticIndexSource(graph, consumer) ? "static_query" : "unresolved_index_instance";
            repartition = true;
        }
    } while (repartition);

    for (size_t id = 0; id < nodes.size(); ++id)
        if (inputProjections[id])
            reasons[id].clear();
    for (const auto &relation : shapeAttributes)
        if (nodes[relation.first].eligible)
            reasons[relation.first].clear();
    // The boundary answer comes from the residency conclusion, not from the partition: the
    // partition says which nodes form a segment, and the conclusion says what crosses its boundary
    // (`tiles/internal/residency.h`).
    for (auto &region : regions)
        for (auto input : region.inputs)
            if (std::ranges::find(metadata.inputs, input) != metadata.inputs.end())
                region.metadataInputs.push_back(input);
    auto residency = planResidency(graphs, graph, nodes, regions);
    return {std::move(regions), std::move(reasons), std::move(residency), {}, metadata.nodes};
}
namespace {
// One graph's regions, the boundaries they extract and why the nodes in none are in none, as the
// report writes them, as the members of the object the caller opened. `skip` names nodes the
// reader is told about elsewhere: the wrapper of a cut scope reports its exec calls as segments,
// and an analysis exclusion of them says nothing.
void writeAnalysis(
    std::ostringstream &out, const rt::ResourceOwner &graphs,
    const std::shared_ptr<camel::core::context::Context> &context, const rt::GCGraph &graph,
    camel::facts::Store &facts, const GpuScopes *scopes, const rt::Program *program,
    std::span<const rt::gc_node_ref_t> skip = {}) {
    HostValues host(graphs, *rt::ownerRoot(graphs));
    const auto analysis = analyzeRegions(
        graphs,
        context,
        graph,
        facts,
        scopes,
        RegionSelection::Capabilities,
        &host,
        program);
    const auto &regions = analysis.regions;
    const auto &reasons = analysis.exclusions;
    // `residency` is keyed by the partition's region index, so the per-segment answer can sit with
    // the segment it belongs to: what the segment uploads, what the host downloads from it, and
    // what it takes from an earlier segment in place.
    const auto &segments = analysis.residency.segments;
    if (analysis.runtimeShape) {
        out << "\"host_reason\":\"" << runtimeShapeDependency
            << "\",\"shape_node\":" << analysis.runtimeShape->node
            << ",\"shape_operand\":" << analysis.runtimeShape->operand + 1 << ',';
    }
    out << "\"regions\":[";
    bool first = true;
    for (size_t r = 0; r < regions.size(); ++r) {
        const auto &region = regions[r];
        if (!first)
            out << ',';
        first = false;
        out << "{\"members\":";
        ids(out, region.members);
        out << ",\"inputs\":";
        ids(out, region.inputs);
        out << ",\"outputs\":";
        ids(out, region.outputs);
        auto extracted = extractRegion(graph, region);
        out << ",\"parameters\":";
        ids(out, extracted.parameters);
        out << ",\"result_arity\":" << region.outputs.size();
        out << ",\"extracted_nodes\":" << extracted.graph->graph().nodeCount();
        const SegmentResidency empty;
        const auto &segment = r < segments.size() ? segments[r] : empty;
        out << ",\"uploads\":";
        ids(out, segment.uploads);
        out << ",\"downloads\":";
        ids(out, segment.downloads);
        out << ",\"resident\":[";
        bool firstHandoff = true;
        for (const auto &handoff : segment.resident) {
            if (!firstHandoff)
                out << ',';
            firstHandoff = false;
            out << "{\"value\":" << handoff.value << ",\"producer\":" << handoff.producer
                << ",\"consumer\":" << handoff.consumer << '}';
        }
        out << ']';
        for (auto id : region.members) {
            const auto *copy       = extracted.graph->graph().header(extracted.sourceToNode[id]);
            const auto permissions = camel::core::tag::effectivePermissions(
                graph,
                id,
                core::sem::NumericPolicy::explicitOnly());
            if (copy->origin != graph.nodeOrigin(id) || copy->permissions != permissions ||
                copy->dataType != graph.node(id)->dataType())
                throw std::runtime_error("region extraction lost source metadata");
        }
        out << '}';
    }
    // Once for the whole graph: the same three answers, which is what writes transfer nodes.
    out << "],\"transfers\":{\"uploads\":";
    ids(out, analysis.residency.uploads);
    out << ",\"downloads\":";
    ids(out, analysis.residency.downloads);
    out << ",\"resident\":[";
    first = true;
    for (const auto &edge : analysis.residency.resident) {
        if (!first)
            out << ',';
        first = false;
        out << "{\"value\":" << edge.value << ",\"producer\":" << edge.producer
            << ",\"consumer\":" << edge.consumer << '}';
    }
    out << "]},\"excluded\":[";
    first = true;
    for (size_t id = 0; id < reasons.size(); ++id) {
        if (reasons[id].empty() ||
            std::find(skip.begin(), skip.end(), static_cast<rt::gc_node_ref_t>(id)) != skip.end())
            continue;
        if (!first)
            out << ',';
        first = false;
        out << "{\"node\":" << id << ",\"reason\":\"" << reasons[id] << "\"}";
    }
    out << ']';
    // The nodes that build a host list only a plan attribute reads (`hostShapeNodes`). The decision
    // keeps them out of the device selection, and the exclusions above name them one by one; this
    // line states the whole list, which is the reading of that decision itself rather than
    // something a reader has to reconstruct by filtering reasons.
    out << ",\"host_shape_nodes\":[";
    first = true;
    for (auto node : analysis.hostShapeNodes) {
        if (!first)
            out << ',';
        first = false;
        out << static_cast<size_t>(node);
    }
    out << ']';
}
} // namespace
std::string inspectRegions(
    const ::Function &function, const std::shared_ptr<camel::core::context::Context> &context,
    camel::facts::Store &facts, std::span<const RegionSegment> segments) {
    if (function.graph() == nullptr) {
        return "{\"schema\":1,\"segments\":[]}";
    }
    // The table is the compiler's view of the value's closure, so it says the same thing the pass
    // would: code written in a `#on(tiles::gpu(0))` scope's arm or loop is a segment of that region
    // (docs/design/targets/gpu/compile.cn.md 2).
    camel::runtime::GraphBuildSession closure(
        context,
        &function,
        camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
            *function.graph(),
            function.envTable()));
    const auto owner = rt::frozenResourceOwner(*closure.program());
    const GpuScopes scopes(owner);
    std::ostringstream out;
    out << "{\"schema\":1";
    std::vector<rt::gc_node_ref_t> cut;
    for (const auto &segment : segments)
        cut.push_back(segment.call);
    // A scope a pass has cut is a wrapper of exec calls: each call carries the graph of its
    // segment, and the segment graphs are what the report is about. The wrapper's own exclusion
    // of those calls (`context_arguments`) says nothing a reader asked for, so it is left out.
    out << ",\"segments\":[";
    bool first = true;
    for (const auto &segment : segments) {
        if (!first)
            out << ',';
        first = false;
        out << "{\"call\":" << segment.call << ",\"graph\":\"" << segment.graph->graph()->name()
            << "\",";
        // The segment's own regions: the code the pass moved into it, cut as the graph it now is.
        // No scope covers a segment's graphs; the analysis a graph with no scope takes is the one
        // the report has always shown.
        camel::runtime::GraphBuildSession segmentClosure(
            context,
            segment.graph,
            segment.graph->graph() != nullptr
                ? camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
                      *segment.graph->graph(),
                      segment.graph->envTable())
                : nullptr);
        const auto segmentOwner = rt::frozenResourceOwner(*segmentClosure.program());
        writeAnalysis(
            out,
            segmentOwner,
            context,
            *segment.graph->graph(),
            facts,
            nullptr,
            segmentClosure.program());
        out << '}';
    }
    out << "],";
    writeAnalysis(out, owner, context, *function.graph(), facts, &scopes, closure.program(), cut);
    out << '}';
    return out.str();
}
} // namespace camel::tiles
