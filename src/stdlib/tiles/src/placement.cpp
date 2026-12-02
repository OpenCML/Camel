// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// One placement query and its report. See tiles/internal/placement.h for the rule.

#include "tiles/internal/placement.h"

#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/runtime/program.h"
#include "src/stdlib/transforms/node_operator.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::tiles {
namespace {

namespace attr = camel::core::attr;
using camel::graph::GraphView;
using camel::graph::NodeRef;

/// The graph of the function constant a node holds, or nullptr when the node is not one or holds
/// no function: a DATA node whose static slot is a `Function` value (a named function, or the
/// derived graph an expansion pass leaves at a grad call site). The slot is the one `constantOf`
/// answers -- a DATA node's static index, decoded through the node's type -- so the read needs no
/// payload byte (`graph_view.h`, the payload boundary).
const runtime::GCGraph *functionGraphOf(const GraphView &view, NodeRef id) {
    const auto *type = view.typeOf(id);
    if (!type || type->code() != core::type::TypeCode::Function)
        return nullptr;
    const std::optional<::slot_t> slot = view.constantOf(id);
    if (!slot.has_value() || *slot == NullSlot) {
        return nullptr;
    }
    auto *fn = camel::core::rtdata::fromSlot<::Function *>(*slot);
    return fn == nullptr ? nullptr : fn->graph();
}

bool returnsValue(const runtime::GCGraph &graph, NodeRef value) {
    return graph.outputNodeRef() == value || graph.returnNodeRef() == value ||
           graph.exitNodeRef() == value;
}

bool onlyDataUser(const runtime::GCGraph &graph, NodeRef value, NodeRef user) {
    const auto users = graph.view().successors(value, camel::graph::EdgeKind::Data);
    return !returnsValue(graph, value) && !users.empty() &&
           std::ranges::all_of(users, [user](NodeRef other) { return other == user; });
}

std::optional<size_t>
memberSlot(const runtime::GCGraph &graph, const transforms::MemberRead &read) {
    using namespace core::type;
    const auto *type = graph.node(read.value)->dataType();
    if (!type)
        return std::nullopt;
    if (read.kind == runtime::GCAccsKind::TupleIndex && type->code() == TypeCode::Tuple)
        return read.place;
    if (read.kind == runtime::GCAccsKind::StructKey && type->code() == TypeCode::Struct)
        return static_cast<const StructType *>(type)->findField(read.key);
    return std::nullopt;
}

// A returned closure can inherit a scope when its entire use chain is known. In a shared
// factory the same template could be invoked by another caller, so its graph stays unchanged.
const runtime::GCGraph *privateProjectedClosure(
    const runtime::Program &program, const runtime::GCGraph &caller, NodeRef call) {
    using namespace runtime;
    const auto *callNode = caller.node(call);
    if (!callNode || callNode->kind != GCNodeKind::Call || caller.withInputsOf(call).empty() ||
        !placementOf(caller.view(), call).onDevice())
        return nullptr;
    const auto projection = caller.withInputsOf(call).front();
    const auto read       = transforms::memberReadOf(caller, projection);
    if (!read || !onlyDataUser(caller, projection, call) || returnsValue(caller, read->value))
        return nullptr;
    const auto slot        = memberSlot(caller, *read);
    const auto factoryCall = read->value;
    if (!slot || caller.node(factoryCall)->kind != GCNodeKind::Func ||
        placementOf(caller.view(), factoryCall).fact == "cpu")
        return nullptr;
    const auto *factory = program.calleeOf(caller, factoryCall);
    if (!factory || factory == &caller || factory == program.root() ||
        bodyPlacementOf(factory->view()).fact == "cpu")
        return nullptr;
    for (auto user : caller.view().successors(factoryCall, camel::graph::EdgeKind::Data)) {
        const auto member      = transforms::memberReadOf(caller, user);
        const auto memberIndex = member ? memberSlot(caller, *member) : std::nullopt;
        if (!member || member->value != factoryCall || !memberIndex ||
            (*memberIndex == *slot && user != projection))
            return nullptr;
    }

    const auto packed = factory->outputNodeRef();
    const auto result = transforms::fillPayloadOf(*factory, packed);
    if (!result ||
        (result->fillKind != GCFillKind::Tuple && result->fillKind != GCFillKind::Struct) ||
        result->slots.size() != result->values.size() ||
        std::ranges::count(result->slots, *slot) != 1)
        return nullptr;
    const auto field   = std::ranges::find(result->slots, *slot);
    const auto closure = result->values.at(field - result->slots.begin());
    const auto fill    = transforms::fillPayloadOf(*factory, closure);
    const auto inputs  = factory->normInputsOf(closure);
    if (!fill || fill->fillKind != GCFillKind::FunctionClosure || inputs.empty() ||
        std::ranges::count(result->values, closure) != 1 ||
        !onlyDataUser(*factory, closure, packed) ||
        !onlyDataUser(*factory, inputs.front(), closure))
        return nullptr;
    const auto templateNode = inputs.front();
    const auto answer       = factory->staticFunctionGraphOf(templateNode);
    const auto *callee      = answer.hasGraph() ? program.graph(answer.graph) : nullptr;
    if (!callee || callee == factory || callee == &caller || callee == program.root() ||
        bodyPlacementOf(callee->view()).fact == "cpu")
        return nullptr;

    for (const auto *graph : program.graphs()) {
        const auto staticRefs = program.staticGraphRefs(*graph);
        if (std::ranges::find(staticRefs, factory) != staticRefs.end() ||
            (graph != factory && std::ranges::find(staticRefs, callee) != staticRefs.end()))
            return nullptr;
        for (NodeRef ref = 0; ref < graph->nodeCount(); ++ref) {
            const auto *node = graph->node(ref);
            if (!node)
                continue;
            if (node->kind == GCNodeKind::Func) {
                const auto *target = program.calleeOf(*graph, ref);
                if (target == callee ||
                    (target == factory && (graph != &caller || ref != factoryCall)))
                    return nullptr;
            } else if (
                node->kind == GCNodeKind::Data && graph == factory && ref != templateNode &&
                graph->staticFunctionGraphOf(ref).graph == answer.graph) {
                return nullptr;
            }
        }
    }
    return callee;
}

attr::AttrSetId bodyAttrs(const GraphView &view) {
    return view.regionCount() > 0 ? view.region(0).attrs : attr::kNoAttrs;
}

/// The nearest region around `region` that carries the placement fact: a node in an untagged
/// arm of a tagged block belongs to that block's row, not to a row no one prints.
uint32_t factRegion(const GraphView &view, uint32_t region, attr::AttrKey key) {
    while (region != 0 && attr::valueOf(view.region(region).attrs, key) == attr::kNoValue) {
        region = view.region(region).parent;
    }
    return region;
}

/// The fact as written, not its spelling as a tag: the query reads the one key both labels
/// write, so a fact that is neither "gpu" nor "cpu" is reported as written and treated as host.
std::string factText(attr::AttrValueId value) {
    if (value == attr::kNoValue) {
        return {};
    }
    const attr::Value decoded = attr::value(value);
    return decoded.kind == attr::ValueKind::Symbol ? decoded.text : attr::valueText(value);
}

Placement classify(attr::AttrValueId value, bool bodyGpu) {
    if (value == attr::symbol("gpu")) {
        return bodyGpu ? Placement::GpuRequired : Placement::Gpu;
    }
    // `cpu` is the explicit host fact; a value that is neither label cannot name a device Tiles
    // can run on, so it is answered the same way. The report still shows what was written.
    return Placement::Host;
}

const char *regionKindName(runtime::GCRegionKind kind) {
    using runtime::GCRegionKind;
    switch (kind) {
    case GCRegionKind::Root:
        return "body";
    case GCRegionKind::Arm:
        return "arm";
    case GCRegionKind::LoopCond:
        return "loop_cond";
    case GCRegionKind::LoopBody:
        return "loop_body";
    case GCRegionKind::Inline:
        return "inline";
    case GCRegionKind::Block:
        return "block";
    case GCRegionKind::EachBody:
        return "each_body";
    case GCRegionKind::EachCond:
        return "each_cond";
    case GCRegionKind::Dead:
        return "dead";
    }
    return "region";
}

struct Counts {
    size_t nodes = 0, host = 0, gpu = 0, gpuRequired = 0;

    void add(Placement placement) {
        ++nodes;
        switch (placement) {
        case Placement::Host:
            ++host;
            break;
        case Placement::Gpu:
            ++gpu;
            break;
        case Placement::GpuRequired:
            ++gpuRequired;
            break;
        }
    }
};

void addCounts(nlohmann::json &entry, const Counts &counts) {
    entry["nodes"]        = counts.nodes;
    entry["host"]         = counts.host;
    entry["gpu"]          = counts.gpu;
    entry["gpu_required"] = counts.gpuRequired;
}

} // namespace

bool holdsStaticFunction(const GraphView &view, NodeRef node) {
    return functionGraphOf(view, node) != nullptr;
}

const runtime::GCGraph *calleeGraphOf(
    const runtime::Program &program, const runtime::GCGraph &graph, runtime::gc_node_ref_t id) {
    // A caller reaches this for every node of a scope graph, not only for the calls it looks at:
    // a node that is not one of the two call kinds reaches no graph.
    if (graph.node(id) == nullptr || (graph.node(id)->kind != runtime::GCNodeKind::Func &&
                                      graph.node(id)->kind != runtime::GCNodeKind::Call)) {
        return nullptr;
    }
    if (graph.node(id)->kind == runtime::GCNodeKind::Func) {
        return program.calleeOf(graph, id);
    }
    // The call reads its callee as a value: `std::macro` replaces the grad operator at the call
    // site with the function constant of the derived graph (docs/design/gpu/plan.cn.md 2.6), and a
    // call through it is a call to that graph, exactly as a written call to a named function is.
    // A value that is not a constant names no one graph: the run chooses the callee.
    const auto inputs = graph.withInputsOf(id);
    return inputs.empty() ? nullptr : functionGraphOf(graph.view(), inputs.front());
}

const char *placementName(Placement placement) {
    switch (placement) {
    case Placement::Host:
        return "host";
    case Placement::Gpu:
        return "gpu";
    case Placement::GpuRequired:
        return "gpu-required";
    }
    return "host";
}

const char *placementScopeName(PlacementScope scope) {
    switch (scope) {
    case PlacementScope::Default:
        return "default";
    case PlacementScope::Node:
        return "node";
    case PlacementScope::Region:
        return "region";
    case PlacementScope::Body:
        return "body";
    }
    return "default";
}

PlacementDecision placementOf(const GraphView &view, NodeRef node) {
    PlacementDecision decision;
    // `attr::key` interns the name the core registered as a standard fact; asking for it here
    // does not depend on which module loaded first, and the id is the registered key's.
    const attr::AttrKey key = attr::key("tiles.placement");
    if (key == attr::kNoKey) {
        return decision;
    }
    const attr::AttrSetId body        = bodyAttrs(view);
    const attr::AttrValueId bodyValue = attr::valueOf(body, key);
    const bool bodyGpu                = bodyValue == attr::symbol("gpu");

    const auto decide = [&](attr::AttrValueId value, PlacementScope scope, uint32_t region) {
        decision.placement = classify(value, bodyGpu);
        decision.scope     = scope;
        decision.fact      = factText(value);
        decision.region    = region;
        return decision;
    };

    // 1. The fact the node carries itself. The builder stamps every node written in a tagged
    //    scope, and a rewrite that moves a node keeps its attributes, so this is the placement
    //    the node had where it was written even after the block region is gone.
    const attr::AttrValueId own = attr::valueOf(view.attrsOf(node), key);
    if (own != attr::kNoValue) {
        return decide(own, PlacementScope::Node, kNoPlacementRegion);
    }
    // 2. The nearest tagged region: a tagged block, an arm or a loop body written inside the
    //    node's scope. Annotation regions are looked through by walking their parent chain.
    for (uint32_t region = view.regionOf(node); region != 0; region = view.region(region).parent) {
        const attr::AttrValueId value = attr::valueOf(view.region(region).attrs, key);
        if (value != attr::kNoValue) {
            return decide(value, PlacementScope::Region, region);
        }
    }
    // 3. The function body: a tag written on the function is a fact of region 0.
    if (bodyValue != attr::kNoValue) {
        return decide(bodyValue, PlacementScope::Body, 0);
    }
    // 4. Nothing says otherwise: the host.
    return decision;
}

PlacementDecision bodyPlacementOf(const GraphView &view) {
    PlacementDecision decision;
    const attr::AttrKey key = attr::key("tiles.placement");
    if (key == attr::kNoKey) {
        return decision;
    }
    const attr::AttrValueId value = attr::valueOf(bodyAttrs(view), key);
    if (value == attr::kNoValue) {
        return decision;
    }
    // A body fact is the graph's own scope, so a "gpu" here is GpuRequired, not Gpu.
    decision.placement = classify(value, /*bodyGpu=*/true);
    decision.scope     = PlacementScope::Body;
    decision.fact      = factText(value);
    decision.region    = 0;
    return decision;
}

bool hasPlacementFact(const GraphView &view) {
    const attr::AttrKey key = attr::key("tiles.placement");
    if (key == attr::kNoKey) {
        return false;
    }
    if (attr::valueOf(bodyAttrs(view), key) != attr::kNoValue) {
        return true;
    }
    for (uint32_t region = 1; region < view.regionCount(); ++region) {
        if (attr::valueOf(view.region(region).attrs, key) != attr::kNoValue) {
            return true;
        }
    }
    for (NodeRef node = 0; node < view.nodeSlotCount(); ++node) {
        if (attr::valueOf(view.attrsOf(node), key) != attr::kNoValue) {
            return true;
        }
    }
    return false;
}

bool hasPlacementFact(const runtime::Program &program) {
    for (const auto *graph : program.graphs()) {
        if (hasPlacementFact(graph->view())) {
            return true;
        }
    }
    return false;
}

std::string placementReport(const runtime::Program &program) {
    if (!hasPlacementFact(program)) {
        return {};
    }
    const attr::AttrKey key = attr::key("tiles.placement");
    std::ostringstream out;
    for (const auto *graph : program.graphs()) {
        const attr::AttrSetId body        = bodyAttrs(graph->view());
        const attr::AttrValueId bodyValue = attr::valueOf(body, key);
        const bool bodyGpu                = bodyValue == attr::symbol("gpu");

        Counts total;
        std::unordered_map<uint32_t, Counts> perRegion;
        for (runtime::gc_node_ref_t node = 0; node < graph->nodeCount(); ++node) {
            const PlacementDecision decision = placementOf(graph->view(), node);
            total.add(decision.placement);
            perRegion[factRegion(graph->view(), graph->view().regionOf(node), key)].add(
                decision.placement);
        }

        nlohmann::json entry;
        entry["graph"]     = graph->name();
        entry["body"]      = placementName(bodyGpu ? Placement::GpuRequired : Placement::Host);
        entry["body_fact"] = factText(bodyValue);
        addCounts(entry, total);

        nlohmann::json regions = nlohmann::json::array();
        for (uint32_t id = 0; id < graph->regionCount(); ++id) {
            const runtime::GCRegion &region = *graph->region(id);
            const attr::AttrValueId value   = attr::valueOf(region.attrs, key);
            if (value == attr::kNoValue) {
                continue;
            }
            const auto found    = perRegion.find(id);
            const Counts counts = found == perRegion.end() ? Counts{} : found->second;
            nlohmann::json row;
            row["id"]     = id;
            row["kind"]   = regionKindName(region.kind);
            row["parent"] = region.parent;
            row["fact"]   = factText(value);
            addCounts(row, counts);
            regions.push_back(std::move(row));
        }
        entry["regions"] = std::move(regions);
        out << "TILES_PLACEMENT " << entry.dump() << '\n';
    }
    return out.str();
}

GpuScopes::GpuScopes(const runtime::Program &program, bool everyNodeOnDevice) : everyNode_(everyNodeOnDevice) {
    // A body tag makes the whole graph a device unit.
    std::vector<const runtime::GCGraph *> scopes;
    for (const auto *graph : program.graphs()) {
        if (bodyPlacementOf(graph->view()).placement == Placement::GpuRequired) {
            scopeOf_.emplace(graph, graph);
            scopes.push_back(graph);
        }
    }
    // A call written in a device scope (a `#gpu` body or block) makes the callee one too, even
    // when the code around the block is the host's: that call is still a device call.
    const auto addCall = [&](const auto &graph, runtime::gc_node_ref_t id) {
        if (placementOf(graph.view(), id).fact == "cpu")
            return;
        const auto *callee = calleeGraphOf(program, graph, id);
        if (!callee)
            callee = privateProjectedClosure(program, graph, id);
        if (callee == nullptr || scopeOf_.contains(callee))
            return;
        const auto found = scopeOf_.find(&graph);
        scopeOf_.emplace(callee, found == scopeOf_.end() ? &graph : found->second);
        scopes.push_back(callee);
    };
    for (const auto *graph : program.graphs())
        for (runtime::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id)
            if (placementOf(graph->view(), id).onDevice())
                addCall(*graph, id);
    // Transitive: a helper of a helper is called by the scope as well.
    for (size_t next = 0; next < scopes.size(); ++next) {
        const auto *graph = scopes[next];
        for (runtime::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id)
            addCall(*graph, id);
    }
}

bool GpuScopes::covers(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) const {
    const PlacementDecision decision = placementOf(graph.view(), node);
    // A fact of the node's own wins, in both directions: `#cpu` is the written way out of a
    // scope, and a nested `#gpu` block is on the device.
    if (decision.onDevice())
        return true;
    if (everyNode_ && decision.fact != "cpu")
        return true;
    return decision.scope == PlacementScope::Default && scopeOf_.contains(&graph);
}

const runtime::GCGraph *GpuScopes::scopeOf(const runtime::GCGraph &graph) const {
    const auto found = scopeOf_.find(&graph);
    return found == scopeOf_.end() ? nullptr : found->second;
}

} // namespace camel::tiles
