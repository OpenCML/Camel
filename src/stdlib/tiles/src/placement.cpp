// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// One placement query and its report. See tiles/internal/placement.h for the rule.

#include <unordered_set>

#include "tiles/internal/placement.h"

#include "camel/core/context/context.h"
#include "camel/core/mm/gen.h"
#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/func.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"
#include "tiles/internal/closure_targets.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::tiles {
namespace {

namespace attr = camel::core::attr;
using camel::graph::GraphView;
using camel::graph::NodeRef;

/// The graph a static function constant names, asked of the kernel's one reader for it. A call
/// operand that is a constant of another type -- `with_grad(loss)<1.5>` leaves the double 1.5
/// among the call's operands -- names no graph: `constantOf` hands out the word of any constant,
/// and the reader decodes that word through the node's type (`graph_view.h`). Reading the word
/// here as a `Function` instead is what a pointer decoded from the bits of 1.5 costs.
const runtime::GCGraph *staticFunctionGraphOf(
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph,
    runtime::gc_node_ref_t id) {
    // A function constant names a graph value; of this program's callers only a graph the program
    // holds is one the walk can place, as before when the answer was looked up by id there.
    const runtime::GCGraph *callee = graph.staticFunctionGraphOf(id).graph;
    return callee != nullptr && runtime::ownerHolds(graphs, *callee) ? callee : nullptr;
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

/// The place an `on` fact carries: the two fields of `Place` in the kernel's generic tuple.
struct PlaceFact {
    bool decoded = false;
    std::string kind;
    int64_t index = 0;
};

PlaceFact decodePlace(attr::AttrValueId value) {
    PlaceFact place;
    if (value == attr::kNoValue) {
        return place;
    }
    const attr::Value decoded = attr::value(value);
    if (decoded.kind != attr::ValueKind::Tuple || decoded.items.size() != 2) {
        return place;
    }
    const attr::Value kind  = attr::value(decoded.items[0]);
    const attr::Value index = attr::value(decoded.items[1]);
    if (kind.kind != attr::ValueKind::Symbol || index.kind != attr::ValueKind::Int) {
        return place;
    }
    place.decoded = true;
    place.kind    = kind.text;
    place.index   = index.integer;
    return place;
}

/// The fact as the report reads it. The kernel stores the generic tuple; a place Tiles defines
/// is spelled by that place's name, and a place it does not define keeps the generic tuple.
std::string factText(attr::AttrValueId value) {
    if (value == attr::kNoValue) {
        return {};
    }
    const PlaceFact place = decodePlace(value);
    if (!place.decoded) {
        return attr::valueText(value);
    }
    if (place.kind == "tiles.gpu") {
        return "tiles.gpu(" + std::to_string(place.index) + ")";
    }
    if (place.kind == "std.host" && place.index == 0) {
        return "host";
    }
    return attr::valueText(value);
}

/// Whether the placement fact names the device -- any `tiles.gpu(i)`. An index Tiles cannot
/// provide is still a device request, and `tiles::compile` refuses it; it is never read as host.
bool namesDevice(attr::AttrValueId value) {
    const PlaceFact place = decodePlace(value);
    return place.decoded && place.kind == "tiles.gpu";
}

Placement classify(attr::AttrValueId value, bool bodyGpu) {
    if (namesDevice(value)) {
        return bodyGpu ? Placement::GpuRequired : Placement::Gpu;
    }
    // `std.host` at index 0 is the explicit host fact; a place Tiles does not define is the
    // host's until a claiming scope refuses it. The report still shows what was written.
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
    case GCRegionKind::LoopFilter:
        return "loop_filter";
    case GCRegionKind::Inline:
        return "inline";
    case GCRegionKind::Block:
        return "block";
    case GCRegionKind::Atomic:
        return "atomic";
    case GCRegionKind::EachBody:
        return "each_body";
    case GCRegionKind::EachCond:
        return "each_cond";
    case GCRegionKind::EachKey:
        return "each_key";
    case GCRegionKind::JoinSegment:
        return "join_segment";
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

core::attr::AttrValueId placeFactValue(std::string_view kind, int64_t index) {
    const attr::AttrValueId items[] = {attr::symbol(kind), attr::integer(index)};
    return attr::tuple(items);
}

bool holdsStaticFunction(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) {
    return graph.staticFunctionGraphOf(node).hasGraph();
}

const runtime::GCGraph *calleeGraphOf(
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph,
    runtime::gc_node_ref_t id) {
    // A caller reaches this for every node of a scope graph, not only for the calls it looks at:
    // a node that is not one of the two call kinds reaches no graph.
    if (graph.node(id) == nullptr || (graph.node(id)->kind != runtime::GCNodeKind::Func &&
                                      graph.node(id)->kind != runtime::GCNodeKind::Call)) {
        return nullptr;
    }
    if (graph.node(id)->kind == runtime::GCNodeKind::Func) {
        return graphs.callee != nullptr
                   ? dynamic_cast<const runtime::GCGraph *>(graphs.callee(graph, id))
                   : nullptr;
    }
    // The call reads its callee as a value: `std::macro` replaces the grad operator at the call
    // site with the function constant of the derived graph (docs/design/gpu/README.cn.md 2.6), and
    // a call through it is a call to that graph, exactly as a written call to a named function is.
    // A value that is not a constant names no one graph: the run chooses the callee.
    const auto inputs = graph.withInputsOf(id);
    return inputs.empty() ? nullptr : staticFunctionGraphOf(graphs, graph, inputs.front());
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
    const attr::AttrKey key = attr::key("on");
    if (key == attr::kNoKey) {
        return decision;
    }
    const attr::AttrSetId body        = bodyAttrs(view);
    const attr::AttrValueId bodyValue = attr::valueOf(body, key);
    const bool bodyGpu                = namesDevice(bodyValue);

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
    const attr::AttrKey key = attr::key("on");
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
    const attr::AttrKey key = attr::key("on");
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

bool hasPlacementFact(const runtime::ResourceOwner &graphs) {
    for (const auto *graph : runtime::ownerGraphs(graphs)) {
        if (hasPlacementFact(graph->view())) {
            return true;
        }
    }
    return false;
}

std::string placementReport(const runtime::ResourceOwner &graphs) {
    if (!hasPlacementFact(graphs)) {
        return {};
    }
    const attr::AttrKey key = attr::key("on");
    std::ostringstream out;
    for (const auto *graph : runtime::ownerGraphs(graphs)) {
        const attr::AttrSetId body        = bodyAttrs(graph->view());
        const attr::AttrValueId bodyValue = attr::valueOf(body, key);
        const bool bodyGpu                = namesDevice(bodyValue);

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

static const runtime::Program *specializePlacementCalls(
    core::context::Context &context, const runtime::Program &program, bool resolveStaticCalls) {
    using Graph = runtime::GCGraph;
    using Node  = runtime::gc_node_ref_t;
    const auto graphs = runtime::frozenResourceOwner(program);
    if (!program.root() || !hasPlacementFact(graphs))
        return &program;

    const ClosureTargets targets(graphs, *program.root());
    struct Unit {
        const Graph *graph;
        bool device;
    };
    std::vector<Unit> work;
    std::unordered_map<const Graph *, unsigned> contexts;
    const auto enqueue = [&](const Graph *graph, bool device) {
        const auto body = bodyPlacementOf(graph->view());
        if (body.scope != PlacementScope::Default)
            device = body.onDevice();
        const unsigned bit = device ? 2 : 1;
        if (!(contexts[graph] & bit)) {
            contexts[graph] |= bit;
            work.push_back({graph, device});
        }
    };
    enqueue(program.root(), false);
    for (const auto *graph : program.graphs()) {
        if (targets.escapes(*graph))
            enqueue(graph, false);
    }

    struct Call {
        Unit caller;
        Node node;
        const Graph *callee;
    };
    std::vector<Call> deviceCalls, indirectCalls;
    for (size_t i = 0; i < work.size(); ++i) {
        const auto caller = work[i];
        const auto &graph = *caller.graph;
        for (Node n = 0; n < graph.nodeCount(); ++n) {
            const auto kind = graph.node(n)->kind;
            if (kind != runtime::GCNodeKind::Func && kind != runtime::GCNodeKind::Call)
                continue;
            const auto *target = kind == runtime::GCNodeKind::Func
                                     ? program.calleeOf(program.tableForGraph(graph), graph, n)
                                     : targets.at(graph, n);
            if (!target)
                continue;
            const auto place = placementOf(graph.view(), n);
            const bool device =
                place.scope == PlacementScope::Default ? caller.device : place.onDevice();
            enqueue(target, device);
            if (device) {
                auto &calls = kind == runtime::GCNodeKind::Func ? deviceCalls : indirectCalls;
                calls.push_back({caller, n, target});
            }
        }
    }
    // Allocate identities before wiring call edges. A recursive component can then point at
    // its own device copies without unrolling recursion or capturing one invocation's values.
    core::mm::NoCollectionScope noCollection;
    runtime::RuntimeGraphDraftSession session(context.shared_from_this(), &program);
    if (resolveStaticCalls) {
        bool changed = false;
        for (const auto &call : indirectCalls) {
            if (contexts.at(call.callee) == 3)
                changed |= runtime::devirtualizeStaticCallInDraft(
                    session,
                    session.edit(program.graph(call.caller.graph->id())),
                    call.node,
                    true);
        }
        if (changed)
            return specializePlacementCalls(context, *session.commit(), false);
    }
    std::unordered_map<const Graph *, std::unique_ptr<runtime::GraphDraft>> copies;
    for (const auto &call : deviceCalls) {
        if (contexts.at(call.callee) != 3 || copies.contains(call.callee))
            continue;
        auto draft = runtime::GraphDraft::decode(program, call.callee);
        draft->setId(context.graphIds().allocate());
        copies.emplace(call.callee, std::move(draft));
    }
    // A function no call from the host reaches is one unit, and that unit is the device
    // (docs/design/gpu/README.cn.md 2.3: an unmarked callee called from a `#on(tiles::gpu(0))`
    // scope runs on the device, in the same compilation unit; a function called at two placements
    // is compiled twice, which is what the copies above are). The pass answers the question itself,
    // so it writes the answer on the graph instead of leaving it to be inferred from the call
    // sites: the region outline refuses an operator of a `#on(tiles::gpu(0))` scope that has no
    // proven device placement, and a graph only the device calls has none until this fact is there
    // -- the closure of an unmarked function called from a `#on(tiles::gpu(0))` scope is exactly
    // that shape. `contexts` is the census the walk above took: a call from the host anywhere in
    // the program the walk reaches would have set its bit, and a graph with both bits is compiled
    // twice.
    bool stamped = false;
    for (const auto &[graph, context] : contexts) {
        if (context != 2 || bodyPlacementOf(graph->view()).scope != PlacementScope::Default)
            continue;
        auto &draft = session.edit(program.graph(graph->id())).edit();
        draft.setRegionAttrs(0, attr::single(attr::key("on"), placeFactValue("tiles.gpu", 0)));
        stamped = true;
    }
    if (copies.empty() && !stamped)
        return &program;
    for (const auto &call : deviceCalls) {
        const auto target = copies.find(call.callee);
        if (target == copies.end())
            continue;
        const auto caller = copies.find(call.caller.graph);
        auto &draft       = caller != copies.end() && call.caller.device
                                ? *caller->second
                                : session.edit(program.graph(call.caller.graph->id())).edit();
        draft.setCalleeGraph(call.node, target->second->id());
        draft.addDependency(target->second->id());
    }
    // A copy is a graph of the session's work table, and it calls the other copies of this pass: a
    // device function called by a device function is a copy too, under an id that exists only once
    // that copy is made. A draft decoded from the program cannot resolve an id the program does
    // not hold, so each copy is encoded against the work table and a reference to a copy that is
    // not there yet is bound once every copy is made (`bindForwardReferences`).
    std::vector<std::pair<runtime::GCGraph *, const runtime::GraphDraft *>> copyGraphs;
    for (auto &[callee, draft] : copies) {
        draft->setProgram(&session.work());
        // Named after the callee it is a copy of, so it answers about its name the way the callee
        // does.
        draft->setNameComesFromSource(callee->nameComesFromSource());
        auto *graph = draft->encode(
            std::string(callee->mangledName()) + "$gpu",
            std::string(callee->name()) + "$gpu");
        std::vector<Node> sources;
        for (Node n = 0; n < draft->nodeSlotCount(); ++n)
            if (draft->keepsNodeIds() || draft->alive(n))
                sources.push_back(
                    draft->alive(n) ? draft->sourceRefOf(n) : runtime::kInvalidNodeRef);
        session.noteMadeGraph(graph);
        session.noteDerivation(graph, callee, std::move(sources));
        copyGraphs.emplace_back(graph, draft.get());
    }
    for (const auto &[graph, draft] : copyGraphs) {
        draft->bindForwardReferences(graph, session.work());
    }
    return session.commit();
}

const runtime::Program *
specializePlacementCalls(core::context::Context &context, const runtime::Program &program) {
    return specializePlacementCalls(context, program, true);
}

GpuScopes::GpuScopes(const runtime::ResourceOwner &graphs, bool everyNodeOnDevice)
    : everyNode_(everyNodeOnDevice) {
    const auto *root   = runtime::ownerRoot(graphs);
    const auto targets = root != nullptr
                             ? std::optional<ClosureTargets>(std::in_place, graphs, *root)
                             : std::nullopt;
    // A body tag makes the whole graph a device unit.
    const auto allGraphs = runtime::ownerGraphs(graphs);
    std::vector<const runtime::GCGraph *> scopes;
    for (const auto *graph : allGraphs) {
        if (bodyPlacementOf(graph->view()).placement == Placement::GpuRequired) {
            scopeOf_.emplace(graph, graph);
            scopes.push_back(graph);
        }
    }
    // A call written in a device scope (a `#on(tiles::gpu(0))` body or block) makes the callee one
    // too, even when the code around the block is the host's: that call is still a device call.
    const auto addCall = [&](const auto &graph, runtime::gc_node_ref_t id) {
        if (graph.node(id)->kind != runtime::GCNodeKind::Func ||
            !placementOf(graph.view(), id).onDevice())
            return;
        const auto *callee = calleeGraphOf(graphs, graph, id);
        if (callee == nullptr || scopeOf_.contains(callee))
            return;
        // A callee with an explicit host body is outside the claim: `#on(host)` is the written
        // exit. A callee whose body names a foreign place is still reached from a device call, so
        // it is claimed and `unavailablePlaces` refuses that place rather than leaving the call
        // with no answer.
        const PlacementDecision body = bodyPlacementOf(callee->view());
        if (body.scope != PlacementScope::Default && body.placement == Placement::Host)
            return;
        const auto found = scopeOf_.find(&graph);
        scopeOf_.emplace(callee, found == scopeOf_.end() ? &graph : found->second);
        scopes.push_back(callee);
    };
    for (const auto *graph : allGraphs)
        for (runtime::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id)
            if (placementOf(graph->view(), id).onDevice())
                addCall(*graph, id);
    // Transitive: a helper of a helper is called by the scope as well.
    size_t next = 0;
    do {
        for (; next < scopes.size(); ++next) {
            const auto *graph = scopes[next];
            for (runtime::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id)
                addCall(*graph, id);
        }
        if (!targets)
            break;
        // An indirect graph can inherit placement only if every call site is covered. Revisit
        // candidates when the worklist adds another caller to a device scope.
        for (const auto *candidate : allGraphs) {
            const PlacementDecision body = bodyPlacementOf(candidate->view());
            if (scopeOf_.contains(candidate) || targets->escapes(*candidate) ||
                (body.scope != PlacementScope::Default && body.placement == Placement::Host))
                continue;
            const auto callers = targets->callers(*candidate);
            if (callers.empty() || !std::ranges::all_of(callers, [&](const auto &caller) {
                    return targets->at(*caller.graph, caller.call) == candidate &&
                           covers(*caller.graph, caller.call);
                }))
                continue;
            const auto *scope = scopeOf(*callers.front().graph);
            scopeOf_.emplace(candidate, scope ? scope : callers.front().graph);
            scopes.push_back(candidate);
        }
    } while (next < scopes.size());
    // What the source wrote, beside what covers a node. `specializePlacementCalls` stamps the same
    // body fact on a function only the device calls, and after the stamp the fact cannot say who
    // wrote it -- so the walk climbs callers while they carry a body fact of their own: a stamp
    // always has the written body fact above it (it marks a function reached only from the device),
    // and the highest graph of the chain is the one the source wrote. One answer per scope
    // (docs/design/gpu/README.cn.md 2.4): a message about a stamped function names that graph.
    const auto hasBodyFact = [](const runtime::GCGraph &graph) {
        return bodyPlacementOf(graph.view()).scope == PlacementScope::Body;
    };
    for (const auto *graph : allGraphs) {
        if (!hasBodyFact(*graph))
            continue;
        const runtime::GCGraph *top = graph;
        std::unordered_set<const runtime::GCGraph *> chain{graph};
        while (targets) {
            const auto callers            = targets->callers(*top);
            const runtime::GCGraph *above = nullptr;
            bool ambiguous                = false;
            for (const auto &caller : callers) {
                if (!hasBodyFact(*caller.graph) || chain.contains(caller.graph))
                    continue;
                if (above != nullptr && above != caller.graph) {
                    ambiguous = true;
                    break;
                }
                above = caller.graph;
            }
            if (ambiguous || above == nullptr)
                break;
            chain.insert(above);
            top = above;
        }
        for (const auto *member : chain)
            writtenScopeOf_.emplace(member, top);
    }
}

bool GpuScopes::covers(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) const {
    const PlacementDecision decision = placementOf(graph.view(), node);
    // A fact of the node's own wins, in both directions: `#on(host)` is the written way out of
    // a scope, and a nested `#on(tiles::gpu(0))` block is on the device.
    if (decision.onDevice())
        return true;
    if (everyNode_ && decision.fact != "host")
        return true;
    return decision.scope == PlacementScope::Default && scopeOf_.contains(&graph);
}

const runtime::GCGraph *GpuScopes::scopeOf(const runtime::GCGraph &graph) const {
    const auto found = scopeOf_.find(&graph);
    return found == scopeOf_.end() ? nullptr : found->second;
}

const runtime::GCGraph *GpuScopes::writtenScopeOf(const runtime::GCGraph &graph) const {
    const auto found = writtenScopeOf_.find(&graph);
    return found == writtenScopeOf_.end() ? nullptr : found->second;
}

std::vector<UnavailablePlace>
unavailablePlaces(const runtime::ResourceOwner &graphs, const GpuScopes &scopes) {
    std::vector<UnavailablePlace> out;
    const attr::AttrKey key = attr::key("on");
    if (key == attr::kNoKey) {
        return out;
    }
    enum class Outer { None, Host, Device };
    const auto outerOf = [](attr::AttrValueId value) {
        const PlaceFact place = decodePlace(value);
        if (place.decoded && place.kind == "std.host" && place.index == 0) {
            return Outer::Host;
        }
        if (place.decoded && place.kind == "tiles.gpu") {
            return Outer::Device;
        }
        return Outer::None;
    };
    const auto scopeName = [&](const runtime::GCGraph &graph) {
        if (const auto *written = scopes.writtenScopeOf(graph)) {
            return std::string(written->name());
        }
        if (const auto *scope = scopes.scopeOf(graph)) {
            return std::string(scope->name());
        }
        return std::string(graph.name());
    };
    const auto firstNodeIn = [&](const runtime::GCGraph &graph, uint32_t region) {
        for (runtime::gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
            if (region == 0) {
                return id;
            }
            for (uint32_t r = graph.view().regionOf(id); r != 0;
                 r          = graph.view().region(r).parent) {
                if (r == region) {
                    return id;
                }
            }
        }
        return runtime::gc_node_ref_t{0};
    };
    std::set<std::string> seen;
    std::vector<UnavailablePlace> found;
    const auto consider =
        [&](const runtime::GCGraph &graph, attr::AttrValueId value, uint64_t node, Outer outer) {
            const PlaceFact place = decodePlace(value);
            if (place.decoded && place.kind == "tiles.gpu" && place.index == 0) {
                return;
            }
            if (place.decoded && place.kind == "std.host" && place.index == 0) {
                return;
            }
            const bool deviceIndex = place.decoded && place.kind == "tiles.gpu";
            if (!deviceIndex) {
                // A place Tiles does not define is the host's outside a claim; an explicit host
                // exit above it keeps it outside. Only a claimed scope refuses it.
                if (outer == Outer::Host) {
                    return;
                }
                if (outer != Outer::Device && scopes.scopeOf(graph) == nullptr) {
                    return;
                }
            }
            const std::string scope = scopeName(graph);
            const std::string read  = factText(value);
            const std::string dedup = read + "\n" + scope + "\n" + graph.name();
            if (!seen.insert(dedup).second) {
                return;
            }
            UnavailablePlace entry;
            entry.place  = read;
            entry.node   = node;
            entry.scope  = scope;
            entry.origin = graph.nodeOrigin(static_cast<runtime::gc_node_ref_t>(node));
            found.push_back(std::move(entry));
        };
    for (const auto *graph : runtime::ownerGraphs(graphs)) {
        const auto &view     = graph->view();
        const auto body      = bodyAttrs(view);
        const auto enclosing = [&](const attr::AttrValueId value) {
            if (value == attr::kNoValue)
                return Outer::None;
            const Outer found = outerOf(value);
            return found == Outer::Host || found == Outer::Device ? found : Outer::None;
        };
        const auto outerOfNode = [&](runtime::gc_node_ref_t node) {
            // A foreign place is the node's own fact, not an exit: an explicit host above it
            // still keeps the node's computation on the host.
            for (uint32_t r = view.regionOf(node); r != 0; r = view.region(r).parent) {
                const Outer found = enclosing(attr::valueOf(view.region(r).attrs, key));
                if (found != Outer::None)
                    return found;
            }
            return enclosing(attr::valueOf(body, key));
        };
        for (runtime::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id) {
            const auto value = attr::valueOf(view.attrsOf(id), key);
            if (value != attr::kNoValue) {
                consider(*graph, value, id, outerOfNode(id));
            }
        }
        for (uint32_t region = 0; region < view.regionCount(); ++region) {
            const auto value = attr::valueOf(view.region(region).attrs, key);
            if (value == attr::kNoValue) {
                continue;
            }
            Outer outer = Outer::None;
            if (region != 0) {
                for (uint32_t r = view.region(region).parent;; r = view.region(r).parent) {
                    outer = enclosing(attr::valueOf(view.region(r).attrs, key));
                    if (outer != Outer::None || r == 0)
                        break;
                }
            }
            consider(*graph, value, firstNodeIn(*graph, region), outer);
        }
    }
    out = std::move(found);
    return out;
}

} // namespace camel::tiles
