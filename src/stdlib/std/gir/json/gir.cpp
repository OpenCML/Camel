// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Export the materialized runtime graph: IDs and references are data, never parsed labels.

#include "camel/passes/trans/json/gir.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/source/manager.h"
#include "camel/core/symbol.h"
#include "camel/core/tags.h"
#include "camel/execute/pass/registration.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/graph/graph_view.h"
#include "camel/passes/trans/gir_metadata.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/canonical.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/node_roles.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/writings.h"
#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <unordered_map>
using nlohmann::json;

namespace walk = camel::runtime;

namespace {

/// A node attribute's value (camel/core/node_attrs.h): true for a mark, the bit indices of
/// flags, a number, a string, {"graph": stable id} for a graph, an array for a tuple.
json attrValueJson(camel::core::attr::AttrValueId id) {
    namespace attr      = camel::core::attr;
    const attr::Value v = attr::value(id);
    switch (v.kind) {
    case attr::ValueKind::Unit:
        return true;
    case attr::ValueKind::Flags: {
        json bits = json::array();
        for (size_t w = 0; w < v.words.size(); ++w) {
            for (size_t b = 0; b < 64; ++b) {
                if ((v.words[w] >> b) & 1) {
                    bits.push_back(w * 64 + b);
                }
            }
        }
        return bits;
    }
    case attr::ValueKind::Int:
        return v.integer;
    case attr::ValueKind::Float:
        // The number, as JSON carries it: a NaN has no spelling here, and the bit pattern two NaNs
        // differ by is the text form's (node_attrs.cpp, the attribute's own printer).
        return v.real;
    case attr::ValueKind::Symbol:
        return v.text;
    case attr::ValueKind::Graph:
        return json{{"graph", v.text}};
    case attr::ValueKind::Tuple: {
        json items = json::array();
        for (attr::AttrValueId item : v.items) {
            items.push_back(attrValueJson(item));
        }
        return items;
    }
    }
    return nullptr;
}

/// An attribute set as an object keyed by the key's name, empty for kNoAttrs.
json attrSetJson(uint32_t set) {
    namespace attr = camel::core::attr;
    json out       = json::object();
    for (const attr::Attr &entry : attr::entries(set)) {
        out[std::string(attr::keyName(entry.key))] = attrValueJson(entry.value);
    }
    return out;
}

} // namespace
using namespace camel::runtime;
using namespace camel::passes::gir;

namespace {

/// The class id of a value in an `egraph-serialize` document: the value's root writing, named
/// after the graph it belongs to (the ids of the display document are not reused by accident).
std::string egraphClassId(const std::string &graphId, gc_node_ref_t root) {
    return std::format("{}c{}", graphId, root);
}

/// The document `egraph-serialize` reads (§5.04 item 3): `nodes` maps every writing to its
/// operator, to the classes of the values it reads and to the class it is a writing of;
/// `root_eclasses` names the value each graph returns. The shape is the crate's and nothing else
/// is added to it: a tool that opens it (`egraph-visualizer`) is what the export is for. A control
/// input orders a node rather than being a value (design principles 3.3), so it is not a child.
/// No cost is written: `class_data` is empty, because what a writing costs is the target
/// library's judgement and the kernel has no cost of its own to report.
std::string dumpEgraphRuntimeGraph(
    const Program &program, GCGraph *root, const camel::core::context::context_ptr_t &ctx) {
    const auto graphs = walk::runGraphs(program, root);
    std::unordered_map<const GCGraph *, std::string> ids;
    std::unordered_map<const GCGraph *, GraphWritings> classes;
    for (size_t i = 0; i < graphs.size(); ++i) {
        ids[graphs[i]]     = std::format("g{}", i);
        classes[graphs[i]] = graphWritings(program, graphs[i], ctx.get());
    }
    // The class of the value a node is a writing of: the node itself when its value has one
    // writing, the root of its class otherwise.
    const auto classId = [&](GCGraph *g, gc_node_ref_t node) {
        const auto &view = classes.at(g);
        const auto at    = view.nodes.find(node);
        return egraphClassId(ids.at(g), at == view.nodes.end() ? node : at->second);
    };
    json nodes = json::object();
    json roots = json::array();
    for (auto *g : graphs) {
        walk::forEachNode(*g, [&](const walk::NodeView &nodeView) {
            const gc_node_ref_t ref = nodeView.ref;
            json children           = json::array();
            for (gc_node_ref_t input : nodeView.normInputs) {
                children.push_back(classId(g, input));
            }
            for (gc_node_ref_t input : nodeView.withInputs) {
                children.push_back(classId(g, input));
            }
            json entry{
                {"op", recordLabel(program, g, ref, *g->node(ref))},
                {"children", std::move(children)},
                {"eclass", classId(g, ref)}};
            nodes[std::format("{}n{}", ids.at(g), ref)] = std::move(entry);
        });
        // A graph hands one value to its caller: that value's class is a root of the term graph.
        if (const gc_node_ref_t exit = g->exitNodeRef(); exit != kInvalidNodeRef) {
            roots.push_back(classId(g, exit));
        }
    }
    json document{
        {"nodes", std::move(nodes)},
        {"root_eclasses", std::move(roots)},
        {"class_data", json::object()}};
    return document.dump(2);
}

} // namespace

std::string dumpJsonRuntimeGraph(
    GCGraph *root, const camel::core::context::context_ptr_t &ctx, const JsonGirOptions &options) {
    if (!root || !root->hasNodePayload())
        return {};
    const Program *program =
        ctx ? camel::core::context::ContextRuntimeFacts(*ctx).programOfRuntimeGraph(*root)
            : nullptr;
    return program ? dumpJsonRuntimeGraph(*program, root, ctx, options) : std::string{};
}

std::string dumpJsonRuntimeGraph(
    const Program &program, GCGraph *root, const camel::core::context::context_ptr_t &ctx,
    const JsonGirOptions &options) {
    if (!root || !root->hasNodePayload())
        return {};
    // The canonical and the egraph documents are separate shapes, not variations of the display
    // document: each keeps its own body, and neither gains the node's `accesses` (the canonical
    // document is byte-compared as an equivalence key, and the egraph one is the `egraph-serialize`
    // crate's shape, which nothing of ours is added to).
    if (options.egraph)
        return dumpEgraphRuntimeGraph(program, root, ctx);
    if (options.canonical)
        return dumpCanonicalRuntimeGraph(program, root);
    const auto graphs = walk::runGraphs(program, root);
    const walk::ResourceOwner owner = walk::frozenResourceOwner(program);
    std::unordered_map<const GCGraph *, std::string> ids;
    for (size_t i = 0; i < graphs.size(); ++i)
        ids[graphs[i]] = std::format("g{}", i);
    // The numbering is the graph's and the program's, not the creation order's:
    // `canonicalNodeOrder` walks the graph by its own structure and arranges what the ports leave
    // open (camel/runtime/canonical.h, design principles 10). A tie is arranged for the smallest
    // numbering table over the whole program -- a bound graph's ports are numbered together with
    // the binders that read them by those numbers -- so one solve numbers every graph here. A
    // node's id is its number in that order, and the document prints the nodes in it, so two
    // programs whose graphs differ only in what the source spelled -- the order two values were
    // captured in, say -- write one document.
    const CanonicalProgram canonical(program, *root);
    std::unordered_map<const GCGraph *, std::vector<gc_node_ref_t>> orders;
    std::unordered_map<const GCGraph *, std::vector<uint32_t>> numbers;
    for (auto *g : graphs) {
        orders[g]  = canonical.order(*g);
        numbers[g] = canonical.numbers(*g);
        // A graph the solve did not reach (it is not of the root's closure) is numbered on its own,
        // so that no document is left without numbers.
        if (orders[g].empty() && g->nodeCount() != 0) {
            orders[g]  = canonicalNodeOrder(program, *g);
            numbers[g] = canonicalNodeNumbers(program, *g);
        }
    }
    const auto graphId = [&](const GCGraph *g) -> json {
        auto at = ids.find(g);
        return at == ids.end() ? json(nullptr) : json(at->second);
    };
    const auto nodeId = [&](GCGraph *g, gc_node_ref_t n) {
        const auto &place     = numbers.at(g);
        const uint32_t number = n < place.size() ? place[n] : kNoCanonicalNumber;
        return std::format("{}n{}", ids.at(g), number);
    };
    // The position of a capture port among the graph's capture ports, in the canonical order: the
    // capture table's own index is the order the source captured the values in, which is spelling
    // and not a thing the document may show.
    const auto captureRanks = [&](GCGraph *g) {
        std::unordered_map<gc_node_ref_t, uint32_t> rank;
        std::vector<gc_node_ref_t> captures;
        walk::forEachNode(*g, [&](const walk::NodeView &nodeView) {
            if (nodeView.kind != camel::graph::NodeKind::Port)
                return;
            if (portInfo(g, nodeView.ref).kind == "capture")
                captures.push_back(nodeView.ref);
        });
        const auto &place = numbers.at(g);
        std::sort(captures.begin(), captures.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
            return place[a] < place[b];
        });
        for (size_t i = 0; i < captures.size(); ++i)
            rank[captures[i]] = static_cast<uint32_t>(i);
        return rank;
    };
    // A closure value's with inputs are the values it captured, in the order of the capture table
    // -- the order the source captured them in, which is spelling. The slot the document prints
    // for one of them is its rank in the canonical order, and its edges are written in that order;
    // the input list's own indices are the capture table's.
    const auto captureSlots = [&](GCGraph *g, gc_node_ref_t ref) {
        std::unordered_map<gc_node_ref_t, size_t> slot;
        const GCNode *node = g->node(ref);
        if (node == nullptr || node->kind != GCNodeKind::Bind)
            return slot;
        const auto &place = numbers.at(g);
        std::vector<gc_node_ref_t> withs(g->withInputsOf(ref).begin(), g->withInputsOf(ref).end());
        std::sort(withs.begin(), withs.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
            return place[a] < place[b];
        });
        for (size_t i = 0; i < withs.size(); ++i)
            slot[withs[i]] = i;
        return slot;
    };
    // A graph names the node its result comes from, and a document may name only nodes it holds:
    // `null` when the graph has none, the same answer `dumpCanonicalRuntimeGraph` gives
    // (src/stdlib/std/gir/json/gir_canonical.cpp#CanonicalDocument) and the one the dot dump cannot
    // give, because a drawing has no null -- it guards instead
    // (src/stdlib/std/gir/dot/graphviz.cpp#dumpGraph).
    const auto exitId = [&](GCGraph *g) -> json {
        const gc_node_ref_t exit = g->exitNodeRef();
        return g->node(exit) == nullptr ? json(nullptr) : json(nodeId(g, exit));
    };
    // Version 2 is the canonical document (`canonical=true`,
    // src/stdlib/std/gir/json/gir_canonical.cpp#CanonicalDocument), a different shape of the same
    // `format`: this document moves to 3 so that a reader is never handed two shapes under one
    // number. A document without `accesses` on the nodes is version 1.
    json document{
        {"format", "camel.gir"},
        {"version", 3},
        {"root", ids.at(root)},
        {"graphs", json::array()}};
    for (auto *g : graphs) {
        json graph{
            {"id", ids.at(g)},
            {"name", g->name()},
            {"signature", graphTooltip(g->view())},
            {"dependencies", json::array()},
            {"nodes", json::array()},
            {"edges", json::array()},
            {"normalPorts", json::array()},
            {"contextPorts", json::array()},
            {"capturePorts", json::array()},
            {"exit", exitId(g)}};
        walk::forEachRunTarget(program, *g, [&](GCGraph *dep) {
            if (ids.contains(dep))
                graph["dependencies"].push_back(ids.at(dep));
        });
        for (auto n : g->normPorts())
            graph["normalPorts"].push_back(nodeId(g, n));
        for (auto n : g->withPorts())
            graph["contextPorts"].push_back(nodeId(g, n));
        {
            // The capture table's order is the order the source captured the values in, which is
            // spelling: the ports are written in the canonical order instead.
            std::vector<gc_node_ref_t> captures(g->closureNodes().begin(), g->closureNodes().end());
            const auto &place = numbers.at(g);
            std::sort(captures.begin(), captures.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
                return place[a] < place[b];
            });
            for (auto n : captures)
                graph["capturePorts"].push_back(nodeId(g, n));
        }
        // The regions, when the graph has any besides the body (an inlined function is one), and
        // the body itself when it carries a fact (the tags written on the function). A body
        // region with no attributes is left out, so a graph without tags keeps its form.
        const uint32_t bodyAttrs =
            g->regionCount() > 0 ? g->region(0)->attrs : camel::core::attr::kNoAttrs;
        if (g->regionCount() > 1 || bodyAttrs != camel::core::attr::kNoAttrs) {
            // The name of a region's kind, as both JSON forms write it. A switch with a fallback,
            // not an array indexed by the enum's value: an array has exactly as many slots as the
            // kinds it was written with and reads past its end the day one is added -- into a null
            // `const char *`, which becomes a `std::string` right here and throws "construction
            // from null is not valid" out of a pass, with nothing pointing at this table. That is
            // what adding `EachCond` did. A kind this switch does not name is written as "region":
            // a missing case is a compiler warning, not a crash at run time.
            const auto regionKindText = [](GCRegionKind kind) -> const char * {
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
            };
            json regions = json::array();
            if (bodyAttrs != camel::core::attr::kNoAttrs) {
                regions.push_back(
                    json{
                        {"id", std::format("{}r0", ids.at(g))},
                        {"kind", "body"},
                        {"attrs", attrSetJson(bodyAttrs)}});
            }
            for (uint32_t r = 1; r < g->regionCount(); ++r) {
                const GCRegion &region = *g->region(r);
                if (region.kind == GCRegionKind::Dead) {
                    continue;
                }
                json entry{
                    {"id", std::format("{}r{}", ids.at(g), r)},
                    {"kind", regionKindText(region.kind)},
                    {"parent", std::format("{}r{}", ids.at(g), region.parent)}};
                if (region.owner != kInvalidNodeRef)
                    entry["owner"] = nodeId(g, region.owner);
                if (region.result != kInvalidNodeRef)
                    entry["result"] = nodeId(g, region.result);
                if (region.kind == GCRegionKind::Inline) {
                    // The name the region recorded when the body was inlined; the function may be
                    // no graph of the program by now.
                    if (region.inlineName != 0)
                        entry["inlined"] = std::string(camel::core::symbolText(region.inlineName));
                    else if (const GCGraph *source = program.graph(region.inlineOf))
                        entry["inlined"] = source->name();
                }
                // The region's boundary ports and parameters, as the comparison form writes them:
                // the ports name the nodes the boundary is crossed by, and `params` says what the
                // boundary takes in (`norm`) and what it carries (`with`). A loop body's state is
                // one of these, so a document that leaves them out has a state parameter with no
                // port to wire it in by -- which is the thing this document exists to let a reader
                // do. The keys and their order are the comparison form's (`gir_canonical.cpp`,
                // regionJson), and the type is spelled as the rest of this document spells it.
                json ports = json::array();
                for (gc_node_ref_t port : g->regionPorts(r)) {
                    ports.push_back(nodeId(g, port));
                }
                if (!ports.empty()) {
                    entry["ports"] = std::move(ports);
                }
                if (region.params != nullptr) {
                    json with = json::array();
                    json norm = json::array();
                    for (size_t i = 0; i < region.params->withTypesCount(); ++i)
                        with.push_back(
                            camel::core::type::sourceTypeSpelling(
                                region.params->withTypeAt(i)->toString()));
                    for (size_t i = 0; i < region.params->normTypesCount(); ++i)
                        norm.push_back(
                            camel::core::type::sourceTypeSpelling(
                                region.params->normTypeAt(i)->toString()));
                    entry["params"] = json{{"with", std::move(with)}, {"norm", std::move(norm)}};
                }
                if (region.kind == GCRegionKind::Atomic) {
                    json locks = json::array();
                    for (const auto &lock : atomicLocksOf(*g, r))
                        locks.push_back(lock.name);
                    entry["locks"] = std::move(locks);
                }
                if (region.attrs != camel::core::attr::kNoAttrs) {
                    entry["attrs"] = attrSetJson(region.attrs);
                }
                regions.push_back(std::move(entry));
            }
            graph["regions"] = std::move(regions);
        }
        // The values with several writings: their classes and the writings of each. Which writing a
        // target would keep is not written: that is a cost, and no cost is the kernel's to report.
        // A graph with one writing per value prints no `classes` key, so every existing reader
        // keeps its bytes.
        if (!g->executable()) {
            const GraphWritings classes = graphWritings(program, g, ctx.get());
            if (!classes.empty()) {
                json list = json::array();
                for (const auto &value : classes.values) {
                    json writings = json::array();
                    for (gc_node_ref_t member : value.writings)
                        writings.push_back(nodeId(g, member));
                    list.push_back(
                        json{
                            {"id", std::format("{}c{}", ids.at(g), value.root)},
                            {"writings", std::move(writings)}});
                }
                graph["classes"] = std::move(list);
            }
        }
        const auto captureRank = captureRanks(g);
        const auto &place      = numbers.at(g);
        for (gc_node_ref_t ref : orders.at(g)) {
            const auto *node = g->node(ref);
            if (!node)
                continue;
            const auto kind = recordType(*g, ref);
            // A function value has no text (print.cpp, printScalar: `Function::print` names the
            // graph the value stands for, and a slot a pass filled with a tagged value names none).
            // The document says that as a field of its own -- `function` below -- and the label
            // stays the node kind, because a machine document that carries a human text is how a
            // value that cannot be printed took the process down in the first place.
            const auto *slotType =
                node->kind == GCNodeKind::Data ? nodeStaticSlotType(g, *node) : nullptr;
            const bool functionValued = slotType != nullptr &&
                                        slotType->code() == camel::core::type::TypeCode::Function &&
                                        node->dataIndex < 0;
            json value{
                {"id", nodeId(g, ref)},
                {"kind", kind},
                {"label",
                 functionValued ? json("DATA") : json(recordLabel(program, g, ref, *node))},
                {"outputType", nullptr}};
            if (const std::string_view name = g->nodeName(ref); !name.empty())
                value["name"] = std::string(name);
            if (const uint32_t region = g->nodeRegion(ref))
                value["region"] = std::format("{}r{}", ids.at(g), region);
            if (const auto *type = nodeStaticSlotType(g, *node))
                value["outputType"] = camel::core::type::sourceTypeSpelling(type->toString());
            if (node->kind == GCNodeKind::Port) {
                const auto port = portInfo(g, ref);
                // A capture port's own index is where it sits in the capture table, which is the
                // order the source captured the values in: the canonical position among the
                // captures is the one the document may show.
                const auto at      = captureRank.find(ref);
                value["parameter"] = {
                    {"name", port.name},
                    {"kind", port.kind},
                    {"index",
                     at == captureRank.end() ? port.index : static_cast<uint32_t>(at->second)}};
            }
            if (node->kind == GCNodeKind::Func || node->kind == GCNodeKind::Bind)
                value["callee"] = graphId(program.calleeOf(program.enclosingTable(*g), *g, ref));
            if (functionValued) {
                // What the value is, as data: the graph it stands for and the size of the closure
                // it carries. Only a function value names a graph, so the read is one a tagged
                // value is never asked for (the shape that used to abort, `Variant::print`).
                json identity   = json::object();
                const auto slot = static_cast<size_t>(-node->dataIndex);
                const auto *object =
                    slot < g->staticSlots().size()
                        ? camel::core::rtdata::fromSlot<const camel::core::rtdata::Object *>(
                              g->staticSlots()[slot])
                        : nullptr;
                if (object != nullptr && typeid(*object) == typeid(::Function)) {
                    const auto *fn         = static_cast<const ::Function *>(object);
                    identity["graph"]      = graphId(fn->graph());
                    identity["tupleSlots"] = fn->closureType() ? fn->closureType()->size() : 0;
                    value["callee"]        = identity["graph"];
                } else {
                    // A slot typed Function that holds something else has no graph to name; the
                    // field says so instead of splicing a text that does not exist.
                    identity["graph"] = nullptr;
                }
                value["function"] = std::move(identity);
            }
            if (node->kind == GCNodeKind::Loop) {
                value["loop"] = {
                    {"kind", camel::core::loopKindName(g->loopKindOf(ref))},
                    {"conditionRegion",
                     g->loopRegionOf(ref, camel::runtime::GCRegionKind::LoopCond)},
                    {"filterRegion",
                     g->loopRegionOf(ref, camel::runtime::GCRegionKind::LoopFilter)},
                    {"bodyRegion", g->loopRegionOf(ref, camel::runtime::GCRegionKind::LoopBody)}};
            }
            const auto origin = g->nodeOrigin(ref);
            if (origin) {
                // Text preserves the complete uint64 identity in JavaScript clients.
                value["origin"] = std::to_string(origin);
                if (ctx && ctx->sourceContext()) {
                    auto *sc           = ctx->sourceContext().get();
                    const auto *record = sc->origin(origin);
                    if (record && record->primarySpan != camel::source::kInvalidSpanId) {
                        const auto r    = sc->resolveOrigin(origin);
                        value["source"] = {
                            {"file", sc->pathForOrigin(origin)},
                            {"start", {{"line", r.start.line}, {"character", r.start.character}}},
                            {"end", {{"line", r.end.line}, {"character", r.end.character}}}};
                    }
                }
            }
            const camel::core::tag::Facts facts = camel::core::tag::factsOf(*g, ref);
            if (facts.permissions)
                value["numeric"] = camel::core::sem::permissionsText(facts.permissions);
            if (facts.tags != 0) {
                value["attrs"] = json::object();
                for (const auto &a : camel::core::attr::entries(facts.tags))
                    value["attrs"][std::string(camel::core::attr::keyName(a.key))] =
                        attrValueJson(a.value);
            }
            value["roles"] = json::array();
            // The site names the graph and the store the fact a role reads is answered by: a role
            // that speaks about a fact asks it there (camel/runtime/node_roles.h). The adapter is a
            // named local because a site holds a reference to it: a temporary bound to a reference
            // member of an aggregate dies with the statement that made it.
            const camel::graph::FrozenGraphAdapter viewAdapter(*g);
            const camel::runtime::NodeRoleSite roleSite{
                viewAdapter,
                g,
                &program,
                ctx != nullptr ? &ctx->factsStore() : nullptr};
            for (const auto &role : NodeRoleRegistry::instance().classify(roleSite, ref))
                value["roles"].push_back(role.spec.name);
            // What the node does to resources besides its operands' values
            // (camel/runtime/resources.h#resourcesOf): the class and the name of the resource and
            // the mode of the access, said in the semantic layer's own words
            // (camel/core/resource_semantics.h#accessModeName) rather than in words this document
            // invents. The reading is the kernel's: a tool that asks what a loop body touches reads
            // it here instead of walking declarations itself, which is a second answer to the same
            // question. A node that touches nothing prints no key, as every other optional key of a
            // node does. A loop node is the one node whose empty list is a statement rather than an
            // absence: its condition and body are regions of the same graph
            // (camel/runtime/resources.cpp#Resolver::loop), so the nodes inside them are walked
            // like any other and they say what the loop touches. Aggregating the body into the
            // loop node as well would state one effect fact twice, so a loop node prints no
            // accesses of its own: the aggregation belongs to `resourcesOf`, which is what the
            // fact layer reads, and not to the shape this document gives a node.
            const NodeResources nodeResources = resourcesOf(owner, *g, ref);
            if (!nodeResources.accesses.empty()) {
                json accesses = json::array();
                for (const auto &access : nodeResources.accesses) {
                    json entry{{"class", camel::core::sem::resourceClassName(access.resource.cls)}};
                    if (!access.resource.name.empty())
                        entry["resource"] = access.resource.name;
                    entry["mode"] = camel::core::sem::accessModeName(access.mode);
                    if (access.anyValue) {
                        // Any resource of this class the node can reach: no value names one, so
                        // there is no `value` to give.
                        entry["anyValue"] = true;
                    } else if (access.value != kInvalidNodeRef) {
                        entry["value"] = nodeId(g, access.value);
                    }
                    accesses.push_back(std::move(entry));
                }
                value["accesses"] = std::move(accesses);
            }
            graph["nodes"].push_back(std::move(value));
            // Explicit edge classes and indices preserve duplicate inputs and their order. The
            // slots and the edges are written in the canonical order, not in the input list's:
            // `inputSlot` names the slot a source is read in when the list's own index is the
            // capture table's order (see captureSlots above).
            const auto edges = [&](const char *edgeKind,
                                   auto inputs,
                                   auto outputsOf,
                                   const std::unordered_map<gc_node_ref_t, size_t> &inputSlot) {
                std::vector<std::pair<size_t, gc_node_ref_t>> slots;
                for (size_t i = 0; i < inputs.size(); ++i) {
                    const auto at = inputSlot.find(inputs[i]);
                    slots.emplace_back(at == inputSlot.end() ? i : at->second, inputs[i]);
                }
                std::stable_sort(slots.begin(), slots.end(), [](const auto &a, const auto &b) {
                    return a.first < b.first;
                });
                for (const auto &[slot, source] : slots) {
                    const auto outputs = outputsOf(source);
                    // The runtime use index lists each consumer once per edge class,
                    // even when it reads this source in several ordered input slots.
                    // Keep every input edge, sharing its consumer's source-side index.
                    const auto at = std::find(outputs.begin(), outputs.end(), ref);
                    ASSERT(
                        at != outputs.end(),
                        "GIR JSON edge is missing its outgoing connection.");
                    static_cast<void>(at);
                    // The source-side index is the edge's rank among the source's edges of this
                    // class, in the canonical order: the use list's own order is the order the
                    // users were made, which is spelling.
                    std::vector<gc_node_ref_t> users(outputs.begin(), outputs.end());
                    std::sort(users.begin(), users.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
                        return place[a] < place[b];
                    });
                    const auto rank = std::find(users.begin(), users.end(), ref) - users.begin();
                    graph["edges"].push_back(
                        {{"source", nodeId(g, source)},
                         {"target", nodeId(g, ref)},
                         {"kind", edgeKind},
                         {"sourceIndex", static_cast<size_t>(rank)},
                         {"targetIndex", slot}});
                }
            };
            const std::unordered_map<gc_node_ref_t, size_t> noSlots;
            const std::unordered_map<gc_node_ref_t, size_t> capturedSlots = captureSlots(g, ref);
            edges(
                "normal",
                g->normInputsOf(ref),
                [&](auto source) {
                    return g->view().users(source, camel::graph::PortGroup::Normal);
                },
                noSlots);
            edges(
                "context",
                g->withInputsOf(ref),
                [&](auto source) {
                    return g->view().users(source, camel::graph::PortGroup::Context);
                },
                capturedSlots);
            // An order edge and a sync edge are not ports: they live in the graph's own arrays,
            // which is what `std::gir` draws them from too, so neither has an input slot and
            // neither is addressed by one (docs/design/evaluation/evaluation.cn.md 2, 5). A dump
            // that left them out showed a `sync` block's statements joined by nothing.
            const auto chainEdges = [&](const char *edgeKind, auto preds) {
                std::vector<gc_node_ref_t> sources;
                for (const gc_node_ref_t pred : preds) {
                    if (g->containsNodeRef(pred)) {
                        sources.push_back(pred);
                    }
                }
                std::sort(sources.begin(), sources.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
                    return place[a] < place[b];
                });
                for (gc_node_ref_t source : sources) {
                    graph["edges"].push_back(
                        {{"source", nodeId(g, source)},
                         {"target", nodeId(g, ref)},
                         {"kind", edgeKind}});
                }
            };
            chainEdges("order", g->view().predecessors(ref, camel::graph::EdgeKind::Order));
            chainEdges("sync", g->view().predecessors(ref, camel::graph::EdgeKind::Sync));
        }
        document["graphs"].push_back(std::move(graph));
    }
    return document.dump(2);
}
const Function *JsonGirDumpPass::apply(const camel::runtime::Program *program, std::ostream &out) {
    auto *graph = program->root();
    out << dumpJsonRuntimeGraph(*program, graph, context_, options_) << '\n';
    return passResultFunction(program);
}

PassMaker jgirPass() {
    return [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<JsonGirDumpPass>(
            ctx,
            JsonGirOptions{
                .canonical = args.getBool("canonical"),
                .egraph    = args.getBool("egraph")});
    };
}

CAMEL_PASS_KERNEL(jsonGirKernel, "std:jgir", jgirPass(), true);
