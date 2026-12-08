// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The persistence hooks of graph facts (camel/runtime/fact_persist.h).
 *
 * The text form of a PortableFact is one line of tab-separated fields:
 *   kind <TAB> version <TAB> anchors <TAB> hashes <TAB> value
 * anchors: `graph#node` (node `-` for a graph as a whole) joined by `;`, the graph by its name in
 * the program (qualifiedNames); hashes: 16 hex
 * digits each, joined by `;`; the value is the kind's encoding, which must not contain a tab or
 * a newline (the core's encodings are short tokens).
 */

#include "camel/runtime/fact_persist.h"

#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/enum.h"
#include "camel/runtime/reachable.h"

#include "camel/graph/graph_view.h"
#include "fnv.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>
#include <queue>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime::fact {

namespace {

std::string mangled(const camel::core::type::Type *type) { return type ? type->mangle() : ""; }

/// The value of a static constant: a scalar by its bits, an object by its printed form. Only an
/// enum has a printed form: `Variant::print` reads the value as a tagged value, and a function
/// value -- GC-traced like an enum, but with no tag to read -- stops it on its guard
/// (src/kernel/core/rtdata/variant.cpp). Anything else is hashed by the slot it holds, which is
/// what a non-GC value gets, so two such constants still differ.
void hashStatic(Fnv1a &h, const GCGraph &graph, const GCNode &node) {
    const camel::core::type::Type *type = node.dataType();
    const slot_t slot                   = graph.staticArea()->get<slot_t>(size_t(-node.dataIndex));
    if (type == nullptr || !type->isGCTraced() || asEnumType(type) == nullptr) {
        h.u64(static_cast<uint64_t>(slot));
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(slot);
    if (object == nullptr) {
        h.str("null");
        return;
    }
    std::ostringstream text;
    object->print(text, type);
    h.str(text.str());
}

/// The content of one graph, with the graphs it refers to counted by their names.
uint64_t ownContentHash(const Program &program, const GCGraph &graph) {
    const auto &table = camel::core::OperatorTable::instance();
    Fnv1a h;
    h.str(graph.name());
    h.str(mangled(graph.funcType()));
    h.refs(graph.normPorts());
    h.refs(graph.withPorts());
    h.refs(graph.closureNodes());
    h.u64(graph.exitNodeRef());
    h.u64(graph.outputNodeRef());
    h.u64(graph.returnNodeRef());
    h.u64(static_cast<uint64_t>(graph.returnKind()));
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode &node = *graph.node(ref);
        h.u64(static_cast<uint64_t>(node.kind));
        h.u64(node.flags);
        h.u64(static_cast<uint64_t>(static_cast<int64_t>(node.dataIndex)));
        h.str(mangled(node.dataType()));
        h.u64(graph.nodePermissions(ref));
        // Attributes by their names (the interned ids differ between processes); nothing for a
        // node without any, so that the hash of a graph without attributes is unchanged.
        if (const uint32_t attrs = graph.nodeAttrs(ref); attrs != 0) {
            h.str("attrs:" + camel::core::attr::text(attrs));
        }
        h.refs(graph.normInputsOf(ref));
        h.refs(graph.withInputsOf(ref));
        // `viewKindOf(Dead)` answers `Data`, and this walk visits every slot a graph has, Dead
        // places among them: they are asked about first, so the `Data` arm below never reads a
        // removed place as a constant (and the static area it would hash).
        if (graph.view().contains(ref)) {
            switch (graph.view().kindOf(ref)) {
            case camel::graph::NodeKind::Oper: {
                const camel::core::OperId oper = graph.nodeBodyAs<GCOperBody>(ref)->oper;
                h.str(table.uri(oper));
                const auto key = table.key(oper);
                h.str(key ? key->toString() : "");
                const auto traits = table.find(oper);
                h.u64(camel::core::operatorTraitBits(traits));
                break;
            }
            case camel::graph::NodeKind::Func:
                h.str(program.calleeOf(graph, ref) ? program.calleeOf(graph, ref)->name() : "");
                break;
            case camel::graph::NodeKind::Loop: {
                // All three fields of the payload are the loop: its form, where its elements come
                // from, and how many values it collects. Its body and condition are regions of this
                // graph and their nodes are hashed with it; these three are the loop's own bytes,
                // and hashing one of them would make two loops that differ in the others one graph
                // to the fact file.
                const auto *body = graph.nodeBodyAs<GCLoopRef>(ref);
                h.u64(static_cast<uint64_t>(body->kind));
                h.u64(static_cast<uint64_t>(body->iterableForm));
                h.u64(body->collectionCount);
                break;
            }
            case camel::graph::NodeKind::Each: {
                // Unlike a loop, an EACH has meaning outside its regions: the body region's nodes
                // say what a round computes, and nothing in them says how the rounds join
                // (positions, the elements the condition keeps, one round's result) or whether the
                // space is an array iterated by element or a range iterated by index. A loop's
                // `kind` is hashed here for the same reason, and leaving these bytes out made two
                // graphs that differ only in them one graph to the fact file.
                const auto *body = graph.nodeBodyAs<GCEachRef>(ref);
                h.u64(static_cast<uint64_t>(body->join));
                h.u64(body->spaceForm);
                break;
            }
            case camel::graph::NodeKind::Bind:
                h.u64(graph.withInputsOf(ref).size());
                break;
            case camel::graph::NodeKind::Brch:
                h.u64(graph.nodeBodyAs<GCBrchBody>(ref)->armCount);
                break;
            case camel::graph::NodeKind::Call:
                h.u64(static_cast<uint64_t>(graph.nodeBodyAs<GCCallBody>(ref)->callKind));
                break;
            case camel::graph::NodeKind::Data:
                if (node.dataIndex < 0 && graph.staticArea() != nullptr) {
                    hashStatic(h, graph, node);
                }
                break;
            default:
                break;
            }
        }
    }
    // The tag set of a region is part of what the graph is: two graphs whose nodes and names are
    // the same but whose body or block says `gpu` and `cpu` are different graphs (the cache key
    // of docs/design/gpu/README.cn.md 4). A region without attributes adds nothing, so a graph
    // that has none keeps the hash it had.
    for (uint32_t r = 0; r < graph.regionCount(); ++r) {
        const GCRegion &region = *graph.region(r);
        if (region.attrs == 0) {
            continue;
        }
        h.u64(r);
        h.str("region_attrs:" + camel::core::attr::text(region.attrs));
    }
    return h.h;
}

std::string_view field(std::string_view &rest) {
    const size_t tab           = rest.find('\t');
    const std::string_view out = rest.substr(0, tab);
    rest = tab == std::string_view::npos ? std::string_view{} : rest.substr(tab + 1);
    return out;
}

std::vector<std::string_view> split(std::string_view text, char sep) {
    std::vector<std::string_view> parts;
    if (text.empty()) {
        return parts;
    }
    size_t start = 0;
    while (true) {
        const size_t at = text.find(sep, start);
        parts.push_back(text.substr(start, at == std::string_view::npos ? text.npos : at - start));
        if (at == std::string_view::npos) {
            return parts;
        }
        start = at + 1;
    }
}

/// The graphs of a program by the names a PortableFact uses for them: the graph's name, and for
/// the second and every later graph of one name, in the order of the GraphIds, the name with
/// `~<ordinal>` appended. A name is only displayed and compared as a whole, never taken apart;
/// it is the same in every process that builds the program the same way.
} // namespace

std::unordered_map<const GCGraph *, std::string>
qualifiedGraphNames(const std::vector<GCGraph *> &graphs) {
    std::vector<const GCGraph *> ordered(graphs.begin(), graphs.end());
    std::sort(ordered.begin(), ordered.end(), [](const GCGraph *a, const GCGraph *b) {
        return toValue(a->id()) < toValue(b->id());
    });
    std::unordered_map<std::string, size_t> seen;
    std::unordered_map<const GCGraph *, std::string> names;
    for (const auto *graph : ordered) {
        const size_t ordinal = ++seen[graph->name()];
        names.emplace(
            graph,
            ordinal == 1 ? graph->name() : std::format("{}~{}", graph->name(), ordinal));
    }
    return names;
}

namespace {

template <typename T> std::optional<T> number(std::string_view text, int base = 10) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

} // namespace

uint64_t portableGraphHash(const Program &program, const GCGraph *graph) {
    // The graph and everything below it, each once, in the order the reference tables give.
    Fnv1a h;
    std::queue<const GCGraph *> work;
    std::unordered_set<const GCGraph *> seen;
    work.push(graph);
    seen.insert(graph);
    while (!work.empty()) {
        const auto *next = work.front();
        work.pop();
        h.u64(ownContentHash(program, *next));
        program.traceGraphs(*next, [&](GCGraph *ref) {
            if (seen.insert(ref).second) {
                work.push(ref);
            }
        });
    }
    return h.h;
}

std::string toText(const PortableFact &fact) {
    std::string anchors, hashes;
    for (const auto &[graph, node] : fact.anchors) {
        anchors += std::format(
            "{}{}#{}",
            anchors.empty() ? "" : ";",
            graph,
            node == kInvalidNodeRef ? std::string("-") : std::to_string(node));
    }
    for (uint64_t hash : fact.graphHashes) {
        hashes += std::format("{}{:016x}", hashes.empty() ? "" : ";", hash);
    }
    return std::format("{}\t{}\t{}\t{}\t{}", fact.kind, fact.version, anchors, hashes, fact.value);
}

std::optional<PortableFact> parsePortableFact(std::string_view line) {
    PortableFact fact;
    std::string_view rest          = line;
    fact.kind                      = std::string(field(rest));
    const auto version             = number<uint16_t>(field(rest));
    const std::string_view anchors = field(rest);
    const std::string_view hashes  = field(rest);
    fact.value                     = std::string(rest);
    if (fact.kind.empty() || !version || anchors.empty()) {
        return std::nullopt;
    }
    fact.version = *version;
    for (std::string_view anchor : split(anchors, ';')) {
        const size_t hash = anchor.rfind('#');
        if (hash == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view node = anchor.substr(hash + 1);
        gc_node_ref_t ref           = kInvalidNodeRef;
        if (node != "-") {
            const auto parsed = number<gc_node_ref_t>(node);
            if (!parsed) {
                return std::nullopt;
            }
            ref = *parsed;
        }
        fact.anchors.emplace_back(std::string(anchor.substr(0, hash)), ref);
    }
    for (std::string_view text : split(hashes, ';')) {
        const auto value = number<uint64_t>(text, 16);
        if (!value) {
            return std::nullopt;
        }
        fact.graphHashes.push_back(*value);
    }
    return fact;
}

std::vector<PortableFact> exportFacts(FactStore &store, const Program &program) {
    const std::vector<GCGraph *> graphs = collectReachableGraphs(program);
    std::unordered_map<GraphId, const GCGraph *> byId;
    for (const auto *graph : graphs) {
        byId.emplace(graph->id(), graph);
    }
    const auto names = qualifiedGraphNames(graphs);
    std::unordered_map<const GCGraph *, uint64_t> hashes;
    const auto portable =
        [&](const KindInfo &kind, std::span<const Anchor> anchors, const void *value) {
            PortableFact fact{.kind = kind.key, .version = kind.version};
            std::vector<const GCGraph *> distinct;
            for (const Anchor &anchor : anchors) {
                fact.anchors.emplace_back(names.at(anchor.graph), anchor.node);
                if (std::find(distinct.begin(), distinct.end(), anchor.graph) == distinct.end()) {
                    distinct.push_back(anchor.graph);
                    auto [it, inserted] = hashes.try_emplace(anchor.graph, 0);
                    if (inserted) {
                        it->second = portableGraphHash(program, anchor.graph);
                    }
                    fact.graphHashes.push_back(it->second);
                }
            }
            fact.value = kind.encode(value);
            return fact;
        };

    std::vector<PortableFact> out;
    std::vector<StoredFact> stored;
    store.forEach([&](const StoredFact &fact) { stored.push_back(fact); });
    for (const StoredFact &fact : stored) {
        const KindInfo &kind = kindInfo(fact.kind);
        if (kind.cls != FactClass::Derived || !kind.encode) {
            continue;
        }
        std::vector<Anchor> anchors;
        for (const auto &[id, node] : fact.anchors) {
            if (auto it = byId.find(id); it != byId.end()) {
                anchors.push_back(Anchor{&program, it->second, node});
            }
        }
        if (anchors.size() == fact.anchors.size() &&
            store.probe(fact.kind, anchors) == Status::Valid) {
            out.push_back(portable(kind, anchors, fact.value.get()));
        }
    }
    for (KindId id : registeredKinds()) {
        const KindInfo &kind = kindInfo(id);
        if (kind.cls != FactClass::GraphContent || !kind.encode) {
            continue;
        }
        for (const auto *graph : graphs) {
            const auto all = kind.anchorsIn ? kind.anchorsIn(program, *graph) : [&] {
                std::vector<std::vector<Anchor>> each;
                if (kind.scope == Scope::Graph) {
                    each.push_back({Anchor{&program, graph}});
                } else {
                    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
                        each.push_back({Anchor{&program, graph, ref}});
                    }
                }
                return each;
            }();
            for (const auto &anchors : all) {
                if (Value value = kind.compute(anchors)) {
                    out.push_back(portable(kind, anchors, value.get()));
                }
            }
        }
    }
    return out;
}

std::string_view importResultName(ImportResult result) {
    switch (result) {
    case ImportResult::Stored:
        return "stored";
    case ImportResult::MatchesGraph:
        return "matches the graph";
    case ImportResult::UnknownKind:
        return "unknown kind (no kind has that key)";
    case ImportResult::NoPortableForm:
        return "no portable form (the kind states no encode and decode)";
    case ImportResult::OtherVersion:
        return "other version";
    case ImportResult::UnknownGraph:
        return "unknown graph";
    case ImportResult::GraphChanged:
        return "graph changed";
    case ImportResult::BadValue:
        return "bad value";
    case ImportResult::DiffersFromGraph:
        return "differs from the graph";
    }
    return "?";
}

ImportResult importFact(FactStore &store, const Program &program, const PortableFact &fact) {
    // The two ways a key can fail to name a usable kind are told apart, because they mean
    // different things to whoever reads the result: no kind has that key (the text came from
    // another build, or from a key this process never registered), or the kind is here and states
    // no portable form (it is a Target kind, or a kind of this build that never wrote text). The
    // second used to be reported as the first, which named nothing and hid a mismatched key.
    const KindId id = findKind(fact.kind);
    if (id == kNoKind) {
        return ImportResult::UnknownKind;
    }
    const KindInfo &kind = kindInfo(id);
    if (!kind.decode || kind.cls == FactClass::Target) {
        return ImportResult::NoPortableForm;
    }
    if (kind.version != fact.version) {
        return ImportResult::OtherVersion;
    }
    const std::vector<GCGraph *> programGraphs = collectReachableGraphs(program);
    const auto names                           = qualifiedGraphNames(programGraphs);
    std::unordered_map<std::string_view, const GCGraph *> byName;
    for (const auto *graph : programGraphs) {
        byName.emplace(names.at(graph), graph);
    }
    std::vector<Anchor> anchors;
    std::vector<const GCGraph *> distinct;
    for (const auto &[name, node] : fact.anchors) {
        auto it = byName.find(name);
        if (it == byName.end() || (node != kInvalidNodeRef && !it->second->containsNodeRef(node))) {
            return ImportResult::UnknownGraph;
        }
        anchors.push_back(Anchor{&program, it->second, node});
        if (std::find(distinct.begin(), distinct.end(), it->second) == distinct.end()) {
            distinct.push_back(it->second);
        }
    }
    if (distinct.size() != fact.graphHashes.size()) {
        return ImportResult::GraphChanged;
    }
    for (size_t i = 0; i < distinct.size(); ++i) {
        if (portableGraphHash(program, distinct[i]) != fact.graphHashes[i]) {
            return ImportResult::GraphChanged;
        }
    }
    Value value = kind.decode(fact.value);
    if (!value) {
        return ImportResult::BadValue;
    }
    if (kind.cls == FactClass::GraphContent) {
        const Value current = kind.compute(anchors);
        return current && kind.equal(current.get(), value.get()) ? ImportResult::MatchesGraph
                                                                 : ImportResult::DiffersFromGraph;
    }
    store.putValue(id, anchors, std::move(value));
    return ImportResult::Stored;
}

} // namespace camel::runtime::fact