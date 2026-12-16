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
#include "camel/runtime/program.h"
#include "tiles/internal/closure_targets.h"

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

/// The graph a static function constant names, asked of the kernel's one reader for it. A call
/// operand that is a constant of another type -- `with_grad(loss)<1.5>` leaves the double 1.5
/// among the call's operands -- names no graph: `constantOf` hands out the word of any constant,
/// and the reader decodes that word through the node's type (`graph_view.h`). Reading the word
/// here as a `Function` instead is what a pointer decoded from the bits of 1.5 costs.
const runtime::GCGraph *staticFunctionGraphOf(
    const runtime::Program &program, const runtime::GCGraph &graph, runtime::gc_node_ref_t id) {
    const runtime::GCStaticFunctionAnswer answer = graph.staticFunctionGraphOf(id);
    return answer.hasGraph() ? program.graph(answer.graph) : nullptr;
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

/// Whether the placement fact names the device -- the one place that answers the question. The
/// answer is read from the fact's own spelling (`factText`), not by comparing the value with one
/// interned symbol, so the reader that decides what a scope needs and the report that prints the
/// fact beside it cannot answer differently. `cpu` and every other place Tiles does not claim are
/// the host's: a place this library does not own is code that runs here.
bool namesDevice(attr::AttrValueId value) { return factText(value) == "gpu"; }

Placement classify(attr::AttrValueId value, bool bodyGpu) {
    if (namesDevice(value)) {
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
    case GCRegionKind::Atomic:
        return "atomic";
    case GCRegionKind::EachBody:
        return "each_body";
    case GCRegionKind::EachCond:
        return "each_cond";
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

bool holdsStaticFunction(const runtime::GCGraph &graph, runtime::gc_node_ref_t node) {
    return graph.staticFunctionGraphOf(node).hasGraph();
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
    // site with the function constant of the derived graph (docs/design/gpu/README.cn.md 2.6), and
    // a call through it is a call to that graph, exactly as a written call to a named function is.
    // A value that is not a constant names no one graph: the run chooses the callee.
    const auto inputs = graph.withInputsOf(id);
    return inputs.empty() ? nullptr : staticFunctionGraphOf(program, graph, inputs.front());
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
    if (!program.root() || !hasPlacementFact(program))
        return &program;

    const ClosureTargets targets(program, *program.root());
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
            const auto *target = kind == runtime::GCNodeKind::Func ? program.calleeOf(graph, n)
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
    // (docs/design/gpu/README.cn.md 2.3: an unmarked callee called from a `#gpu` scope runs on the
    // device, in the same compilation unit; a function called at two placements is compiled
    // twice, which is what the copies above are). The pass answers the question itself, so it
    // writes the answer on the graph instead of leaving it to be inferred from the call sites:
    // the region outline refuses an operator of a `#gpu` scope that has no proven device
    // placement, and a graph only the device calls has none until this fact is there -- the
    // closure of an unmarked function called from a `#gpu` scope is exactly that shape.
    // `contexts` is the census the walk above took: a call from the host anywhere in the program
    // the walk reaches would have set its bit, and a graph with both bits is compiled twice.
    bool stamped = false;
    for (const auto &[graph, context] : contexts) {
        if (context != 2 || bodyPlacementOf(graph->view()).scope != PlacementScope::Default)
            continue;
        auto &draft = session.edit(program.graph(graph->id())).edit();
        draft.setRegionAttrs(0, attr::single(attr::key("tiles.placement"), attr::symbol("gpu")));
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
    for (const auto &call : deviceCalls) {
        const auto it = copies.find(call.callee);
        if (it == copies.end())
            continue;
        auto &draft = *it->second;
        // Named after the callee it is a device copy of, so it answers about its name the way the
        // callee does.
        draft.setNameComesFromSource(call.callee->nameComesFromSource());
        auto *graph = draft.encode(
            std::string(call.callee->mangledName()) + "$gpu",
            std::string(call.callee->name()) + "$gpu");
        std::vector<Node> sources;
        for (Node n = 0; n < draft.nodeSlotCount(); ++n)
            if (draft.keepsNodeIds() || draft.alive(n))
                sources.push_back(draft.alive(n) ? draft.sourceRefOf(n) : runtime::kInvalidNodeRef);
        session.noteMadeGraph(graph);
        session.noteDerivation(graph, call.callee, std::move(sources));
        copies.erase(it);
    }
    return session.commit();
}

const runtime::Program *
specializePlacementCalls(core::context::Context &context, const runtime::Program &program) {
    return specializePlacementCalls(context, program, true);
}

GpuScopes::GpuScopes(const runtime::Program &program, bool everyNodeOnDevice) : everyNode_(everyNodeOnDevice) {
    const auto *root = program.root();
    const auto targets =
        root ? std::optional<ClosureTargets>(std::in_place, program, *root) : std::nullopt;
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
        if (graph.node(id)->kind != runtime::GCNodeKind::Func ||
            placementOf(graph.view(), id).fact == "cpu")
            return;
        const auto *callee = calleeGraphOf(program, graph, id);
        if (callee == nullptr || scopeOf_.contains(callee) ||
            bodyPlacementOf(callee->view()).fact == "cpu")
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
        for (const auto *candidate : program.graphs()) {
            if (scopeOf_.contains(candidate) || targets->escapes(*candidate) ||
                bodyPlacementOf(candidate->view()).fact == "cpu")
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
    for (const auto *graph : program.graphs()) {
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

const runtime::GCGraph *GpuScopes::writtenScopeOf(const runtime::GCGraph &graph) const {
    const auto found = writtenScopeOf_.find(&graph);
    return found == writtenScopeOf_.end() ? nullptr : found->second;
}

} // namespace camel::tiles
