// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The registry of fact kinds, and the facts of a graph (camel/facts/facts.h).
 *
 * The registry is process-wide and append-only: a kind is never removed, so a KindId and the
 * KindInfo it names stay valid until the process exits. The records live in a deque, which never
 * moves what it already holds, so a reader of a record reads it without the lock.
 *
 * A store is handed the two things only the owner of the graphs can say -- the view to read a graph
 * through and the version of its content (`GraphAccess`) -- when it is created. A view is made on
 * demand, so its address names nothing: a store is keyed on the graph as a value and never on a
 * view of it, and the same graph read through another adapter finds the same facts.
 *
 * A read finds the entries stored at (kind, first anchor's graph, first anchor's node), one of them
 * at a time when the further anchors differ, and compares each one's stamp: the version of every
 * anchored graph, the operator registry's epoch when the computation reported records (a record
 * completed since may change the answer without the graph moving), and the target hash. A stamp
 * that no longer matches drops the entry and the fact is computed again.
 *
 * What a computation reported reading (`Reads`) is kept beside the value and printed by the dump.
 * It does not decide staleness here: `GraphAccess` carries one version per graph and no version for
 * a node, a region or a name binding, so a version that moved cannot be narrowed to the things the
 * computation reported. The conservative rule therefore decides, which recomputes a fact more often
 * and never answers a question differently; the answer the precise rule produces
 * (`Status::Revalidated`) is not produced until the owner versions what a computation read.
 *
 * `computeAll` and `dump` read the graph handed to them. Reaching a callee would mean making a view
 * of it, which only the owner can do, and the header names no accessor for the store's
 * `GraphAccess`: a callee's facts are filled in when its owner asks for them, at its own anchors.
 */

#include "camel/facts/facts.h"
#include "camel/facts/kind_registry.h"
#include "camel/facts/registration.h"

#include "program_internal.h"

#include "camel/facts/arrangeable.h"
#include "camel/facts/core_values.h"
#include "camel/facts/loop_effect.h"

#include "camel/core/loop_kind.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_types.h"
#include "camel/core/symbol.h"

#include "camel/graph/graph.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/fact_slots.h"
#include "camel/runtime/graph.h"
#include "camel/utils/escape.h"

#include <algorithm>
#include <deque>
#include <format>
#include <ostream>
#include <shared_mutex>
#include <tuple>
#include <unordered_set>

namespace camel::facts {

namespace {

/// The number a fact that read declarations is stamped with: it moves when a record of the operator
/// registry is completed and when a declaration is made in the operator table (an instance reads the
/// declared index semantics, which the table holds), because either may change what was read.
std::uint64_t declarationEpochNow() {
    return ops::Registry::instance().epoch() + core::OperatorTable::instance().declarationEpoch();
}

/// Whether a kind's value is owned by a program scope's snapshot. A program kind and every
/// call-dependent kind read the one fixed point; the scope installs their values and is the only
/// place they are stored from, so a read under a pin does not store a second copy beside it.
bool scopeOwns(const KindInfo &info) {
    return info.program || info.dependence == Dependence::CallStructure;
}

} // namespace

namespace {

/// The kinds, in registration order, and the key each answers to.
struct Registry {
    std::deque<KindInfo> kinds;
};

Registry &registry() {
    static Registry instance;
    return instance;
}

[[noreturn]] void reject(const std::string &key, std::string_view why) {
    throw std::invalid_argument(std::format("fact kind '{}': {}", key, why));
}

/// The rules `registerKind` states, in the order the header lists them.
void checkKind(const KindInfo &info) {
    const size_t dot = info.key.find('.');
    if (info.owner.empty() || dot == std::string::npos || dot + 1 == info.key.size() ||
        info.key.substr(0, dot) != info.owner) {
        reject(
            info.key,
            std::format("the key must be '<owner>.<name>' with the owner '{}'", info.owner));
    }
    if (!info.print) {
        reject(info.key, "a kind must say how its values are printed");
    }
    // The value laws of a kind that propagates across calls: a choice is the join of its
    // alternatives, two equivalent writings agree on the meet, and an unknown is the top. All
    // three or none, and instead of a merge: what a union of parts is and what two writings of one
    // value agree on are different questions.
    const bool anyValueLaw = info.join || info.meet || info.top;
    if (anyValueLaw) {
        if (!(info.join && info.meet && info.top)) {
            reject(
                info.key,
                "a kind states join, meet and top together: the value of a choice, the value two "
                "equivalent writings agree on, and the value of an unknown");
        }
        if (info.merges || info.merge) {
            reject(
                info.key,
                "a kind states join, meet and top instead of a merge: a union of parts and an "
                "agreement of two writings are different laws");
        }
    }
    if (info.program) {
        if (info.cls != Class::Derived) {
            reject(
                info.key,
                "a program-level fact is derived: it is solved from the program's calls and "
                "function values, not read from the graph");
        }
        if (info.dependence != Dependence::CallStructure) {
            reject(
                info.key,
                "a program-level fact depends on the call structure: its stamp must hold the call "
                "structure and the summaries it read");
        }
    }
    if (info.cls == Class::Content) {
        // The graph's content: read from the view each time, never stored, so it states no law
        // that makes two values one value and there is nothing to invalidate.
        if (info.merges || info.merge) {
            reject(info.key, "a fact of class (i) is read, never stored: it states no merge");
        }
        if (!info.compute) {
            reject(info.key, "a fact of class (i) is the graph's content: the kind must read it");
        }
    }
    // A portable text form is a back end's cache of an answer that is the same in every process:
    // content and derived answers are, and where a target kind's answer applies is the back end's
    // to know, not the core's. Both hooks or neither: a text that cannot be read back is a leak.
    if (bool(info.encode) != bool(info.decode)) {
        reject(
            info.key,
            "a kind that gives one of encode and decode gives both (a text that reads back is "
            "what a cross-process cache needs)");
    }
    if (info.encode && info.cls == Class::Target) {
        reject(
            info.key,
            "a fact of class (iii) states no portable form: where its answer applies is the back "
            "end's, not something the core hands to another process");
    }
}

/// The distinct graphs of `anchors`, in the order they first appear.
std::vector<const graph::Graph *> graphsOf(std::span<const Anchor> anchors) {
    std::vector<const graph::Graph *> graphs;
    for (const Anchor &anchor : anchors) {
        if (std::find(graphs.begin(), graphs.end(), anchor.graph) == graphs.end()) {
            graphs.push_back(anchor.graph);
        }
    }
    return graphs;
}

/// The identity the store keys `graph` on, from the owner (`GraphAccess::identity`). 0 when the
/// access states none: a store cannot invent an identity -- a pointer or a counter of its own would
/// change when the graph is re-encoded, which is the defect the identity exists to remove -- so a
/// graph it cannot name is a graph it cannot key, and the read says so (facts.h, `GraphAccess`).
std::uint64_t identityOf(const GraphAccess &graphs, const graph::Graph &graph) {
    return graphs.identity ? graphs.identity(graph) : 0;
}

/// Whether two anchor lists name the same things, in the same order: the same graph object at the
/// same node. The object, not the identity, is what an entry is matched by -- two graphs can carry
/// one identity and be two different graphs (a value transaction hands out a copy of a function
/// while the original keeps running: design principles 10.1), and a fact taken while running one of
/// them is not a fact about the other. What carries a fact from one version of a graph to the next
/// is the version line itself: when a version ends, its entries are re-anchored on the version that
/// is still there (`graphGone`), and only then is the entry found by the new object.
bool sameAnchors(std::span<const Anchor> left, std::span<const Anchor> right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (size_t i = 0; i < left.size(); ++i) {
        if (left[i].graph != right[i].graph || left[i].node != right[i].node) {
            return false;
        }
    }
    return true;
}

/// Whether the anchors fit the kind's scope, and each names a node of its graph when one is named.
void checkAnchors(
    const KindInfo &kind, std::span<const Anchor> anchors, const GraphAccess &graphs) {
    if (anchors.empty()) {
        reject(kind.key, "a fact needs at least one anchor");
    }
    for (const Anchor &anchor : anchors) {
        if (anchor.graph == nullptr) {
            reject(kind.key, "an anchor without a graph");
        }
        if (anchor.node == kWholeGraph) {
            continue;
        }
        const graph::GraphView *view = graphs.view ? graphs.view(*anchor.graph) : nullptr;
        if (view != nullptr && !view->contains(anchor.node)) {
            reject(kind.key, std::format("node {} is not a node of its graph", anchor.node));
        }
    }
    const bool oneNode  = anchors.size() == 1 && anchors[0].node != kWholeGraph;
    const bool oneGraph = anchors.size() == 1 && anchors[0].node == kWholeGraph;
    bool sameGraph      = true;
    for (const Anchor &anchor : anchors) {
        sameGraph = sameGraph && anchor.graph == anchors[0].graph;
    }
    switch (kind.scope) {
    case Scope::Node:
        if (!oneNode) {
            reject(kind.key, "a Node fact has one anchor, a node");
        }
        break;
    case Scope::Graph:
        if (!oneGraph) {
            reject(kind.key, "a Graph fact has one anchor, a graph as a whole");
        }
        break;
    case Scope::CrossNode:
        if (!sameGraph) {
            reject(kind.key, "a CrossNode fact anchors nodes of one graph");
        }
        break;
    case Scope::CrossGraph:
        break;
    }
}

/// Where a kind has facts in `graph`: `KindInfo::anchorsIn`, or its scope's default.
std::vector<std::vector<Anchor>> anchorsOf(
    const KindInfo &kind, const graph::Graph &graph, const graph::GraphView &view,
    const GraphAccess &graphs) {
    if (kind.anchorsIn) {
        return kind.anchorsIn(graph, graphs);
    }
    std::vector<std::vector<Anchor>> all;
    if (kind.scope == Scope::Node) {
        for (graph::NodeRef ref : view.nodes()) {
            all.push_back({Anchor{&graph, ref}});
        }
    } else if (kind.scope == Scope::Graph) {
        all.push_back({Anchor{&graph, kWholeGraph}});
    }
    return all;
}

/// Every graph `graph` reaches through references and calls, at any depth, each once. The graph
/// itself is included even when no view is available: an anchor's own content is the first thing a
/// fact depends on. A graph reached twice (a recursion, or two calls to one callee) is visited
/// once.
void collectReachableGraphs(
    const graph::Graph &graph, const GraphAccess &graphs,
    std::vector<const graph::Graph *> &reached, std::unordered_set<const graph::Graph *> &seen) {
    if (!seen.insert(&graph).second) {
        return;
    }
    reached.push_back(&graph);
    // A graph refers to another outside its calls too: a function value's graph, a nested body's
    // entry, a declaration tag's rule. The owner resolves those; the walk follows them at any
    // depth, as the store's closure rule has always promised.
    if (graphs.references) {
        for (const graph::Graph *referenced : graphs.references(graph)) {
            if (referenced != nullptr) {
                collectReachableGraphs(*referenced, graphs, reached, seen);
            }
        }
    }
    const graph::GraphView *view = graphs.view ? graphs.view(graph) : runtime::graphViewOf(graph);
    if (view == nullptr) {
        return;
    }
    for (graph::NodeRef node : view->nodes()) {
        // A graph does not know the program that holds it: the owner's answer is the one that
        // names a callee by value (`GraphAccess::callee`). The view is asked only when no owner
        // hook is there, because an adapter built without a resolver refuses a callee rather
        // than answer "no callee".
        const graph::Graph *target = nullptr;
        if (graphs.callee) {
            target = graphs.callee(graph, node);
        } else {
            const graph::CalleeRef callee = view->calleeOf(node);
            if (callee.kind == graph::CalleeRef::Kind::Value) {
                target = callee.graph;
            }
        }
        if (target != nullptr) {
            collectReachableGraphs(*target, graphs, reached, seen);
        }
    }
}

std::vector<const graph::Graph *>
reachableGraphs(const graph::Graph &graph, const GraphAccess &graphs) {
    std::vector<const graph::Graph *> reached;
    std::unordered_set<const graph::Graph *> seen;
    collectReachableGraphs(graph, graphs, reached, seen);
    return reached;
}

/// Adds `graph` and every graph it reaches through calls, at any depth, to `versions`. A graph
/// reached twice (a recursion, or two calls to one callee) is stamped once; the walk never follows
/// an edge it has already taken.
void collectClosure(
    const graph::Graph &graph, const GraphAccess &graphs, std::vector<VersionMark> &versions,
    std::unordered_set<std::uint64_t> &seen) {
    for (const graph::Graph *reached : reachableGraphs(graph, graphs)) {
        const std::uint64_t identity = identityOf(graphs, *reached);
        if (!seen.insert(identity).second) {
            continue;
        }
        versions.push_back(VersionMark{identity, graphs.version ? graphs.version(*reached) : 0});
    }
}

/// The identity and revision of each anchored graph, one per distinct graph. With `closure` the
/// stamp also holds every graph reachable from an anchor through a call, at any depth -- the
/// conservative rule `Dependence::Anchors` promises (a callee's changed body invalidates its
/// caller's fact). Without it only the anchored graph is stamped; a computation that reported a
/// graph read gets the closure through this flag at the store (see `Store::find`).
std::vector<VersionMark>
versionsOf(std::span<const Anchor> anchors, const GraphAccess &graphs, bool closure = false) {
    std::vector<VersionMark> versions;
    std::unordered_set<std::uint64_t> seen;
    for (const graph::Graph *graph : graphsOf(anchors)) {
        if (closure) {
            collectClosure(*graph, graphs, versions, seen);
            continue;
        }
        const std::uint64_t identity = identityOf(graphs, *graph);
        if (!seen.insert(identity).second) {
            continue;
        }
        versions.push_back(VersionMark{identity, graphs.version ? graphs.version(*graph) : 0});
    }
    return versions;
}

/// Publishes `value` into the graph's slot for `kind` (`camel/runtime/fact_slots.h`): the answer
/// the next reader gets without asking this store. Only the two scopes with one fact per place
/// have a slot -- a Graph fact's value, a Node fact's array entry -- so a CrossNode or CrossGraph
/// fact, which has several facts on one graph, is answered by the store alone.
void publishSlot(
    const GraphAccess &graphs, KindId kind, Scope scope, std::span<const Anchor> anchors,
    const void *value) {
    if (anchors.empty() || anchors[0].graph == nullptr) {
        return;
    }
    const Anchor &at = anchors[0];
    if (scope == Scope::Graph && graphs.setSlot) {
        graphs.setSlot(*at.graph, kind, value);
    } else if (scope == Scope::Node && graphs.setNodeSlot && at.node != kWholeGraph) {
        graphs.setNodeSlot(*at.graph, kind, at.node, value);
    }
}

/// Clears the slot `publishSlot` would have written. Called before the value is released, so that
/// a reader never finds a slot naming a fact that is gone. It needs no scope: a graph slot that a
/// Node kind never writes is cleared harmlessly, and the same the other way round.
void clearSlot(const GraphAccess &graphs, KindId kind, std::span<const Anchor> anchors) {
    if (anchors.empty() || anchors[0].graph == nullptr) {
        return;
    }
    const Anchor &at = anchors[0];
    if (at.node == kWholeGraph) {
        if (graphs.setSlot) {
            graphs.setSlot(*at.graph, kind, nullptr);
        }
    } else if (graphs.setNodeSlot) {
        graphs.setNodeSlot(*at.graph, kind, at.node, nullptr);
    }
}

std::string_view className(Class cls) {
    switch (cls) {
    case Class::Content:
        return "content";
    case Class::Derived:
        return "derived";
    case Class::Target:
        return "target";
    }
    return "?";
}

/// One `FACT {json}` line (dump). `stamp` is null for a Content kind: its value is the graph's.
std::string factJson(
    const KindInfo &kind, std::span<const Anchor> anchors, const void *value,
    const StoredFact *stored, const std::function<std::string(const graph::Graph *)> &labelOf) {
    std::string out = std::format(
        "{{\"library\":\"facts\",\"kind\":{},\"version\":{},\"class\":{},\"anchors\":[",
        jsonString(kind.key),
        kind.version,
        jsonString(className(kind.cls)));
    for (size_t i = 0; i < anchors.size(); ++i) {
        out += std::format("{}{{\"graph\":{}", i ? "," : "", jsonString(labelOf(anchors[i].graph)));
        if (anchors[i].node != kWholeGraph) {
            out += std::format(",\"node\":{}", anchors[i].node);
        }
        out += "}";
    }
    out += "],\"value\":" + jsonString(kind.print(value)) + ",\"stamp\":";
    if (stored == nullptr) {
        return out + "null}";
    }
    out += "{\"versions\":[";
    for (size_t i = 0; i < stored->versions.size(); ++i) {
        // The graph's identity, as `anchors` print it: a stamp names the graph, not the object it
        // was read from, and the object may be gone by the time a fact is printed.
        out += std::format(
            "{}{{\"graph\":{},\"version\":{}}}",
            i ? "," : "",
            jsonString(std::to_string(stored->versions[i].identity)),
            stored->versions[i].revision);
    }
    out += "],\"reads\":{\"nodes\":[";
    for (size_t i = 0; i < stored->reads.nodes.size(); ++i) {
        out += std::format("{}{}", i ? "," : "", stored->reads.nodes[i]);
    }
    out += "],\"regions\":[";
    for (size_t i = 0; i < stored->reads.regions.size(); ++i) {
        out += std::format("{}{}", i ? "," : "", stored->reads.regions[i]);
    }
    out += "],\"names\":[";
    for (size_t i = 0; i < stored->reads.names.size(); ++i) {
        out += std::format(
            "{}{{\"name\":{},\"holds\":{}}}",
            i ? "," : "",
            jsonString(stored->reads.names[i].name),
            stored->reads.names[i].holds == nullptr
                ? std::string("null")
                : jsonString(labelOf(stored->reads.names[i].holds)));
    }
    out += "],\"records\":[";
    for (size_t i = 0; i < stored->reads.records.size(); ++i) {
        out += std::format("{}{}", i ? "," : "", stored->reads.records[i]);
    }
    // The epoch and the target are fields of the stamp, not of the fact, and the fact's own
    // closing brace follows the stamp's: a reader parses a FACT line as one object.
    out += "]},\"epoch\":" + std::to_string(stored->epoch) +
           ",\"target\":" + std::to_string(stored->target) + "}}";
    return out;
}

} // namespace

std::vector<const graph::Graph *>
graphsReachedFrom(const graph::Graph &graph, const GraphAccess &graphs) {
    return reachableGraphs(graph, graphs);
}

// ---- Registry --------------------------------------------------------------------------------

KindId registerKind(KindInfo info) {
    checkKind(info);
    return fact_detail::registerKindIn(
        fact_detail::KindLibrary::Facts,
        registry().kinds,
        std::move(info));
}

KindId findKind(std::string_view key) { return fact_detail::findKindIn(registry().kinds, key); }

const KindInfo &kindInfo(KindId kind) {
    return fact_detail::kindInfoIn(registry().kinds, kind, fact_detail::KindLibrary::Facts);
}

std::vector<KindId> registeredKinds() {
    return fact_detail::registeredKindsIn(registry().kinds, fact_detail::KindLibrary::Facts);
}

std::string_view statusName(Status status) { return fact_detail::statusNameFor(status); }

// ---- The read log ----------------------------------------------------------------------------

Reads ReadLog::take() {
    Reads taken = std::move(reads_);
    reads_      = {};
    std::sort(taken.nodes.begin(), taken.nodes.end());
    taken.nodes.erase(std::unique(taken.nodes.begin(), taken.nodes.end()), taken.nodes.end());
    std::sort(taken.regions.begin(), taken.regions.end());
    taken.regions.erase(
        std::unique(taken.regions.begin(), taken.regions.end()),
        taken.regions.end());
    std::sort(
        taken.graphs.begin(),
        taken.graphs.end(),
        [](const VersionMark &left, const VersionMark &right) {
            return std::tie(left.identity, left.revision) <
                   std::tie(right.identity, right.revision);
        });
    taken.graphs.erase(std::unique(taken.graphs.begin(), taken.graphs.end()), taken.graphs.end());
    std::sort(taken.records.begin(), taken.records.end(), [](ops::OperId left, ops::OperId right) {
        return left < right;
    });
    taken.records.erase(
        std::unique(taken.records.begin(), taken.records.end()),
        taken.records.end());
    std::sort(
        taken.names.begin(),
        taken.names.end(),
        [](const NameRead &left, const NameRead &right) {
            return std::tie(left.in, left.name, left.holds) <
                   std::tie(right.in, right.name, right.holds);
        });
    taken.names.erase(
        std::unique(
            taken.names.begin(),
            taken.names.end(),
            [](const NameRead &left, const NameRead &right) {
                return left.in == right.in && left.name == right.name && left.holds == right.holds;
            }),
        taken.names.end());
    std::sort(
        taken.summaries.begin(),
        taken.summaries.end(),
        [](const SummaryRead &left, const SummaryRead &right) {
            return std::tie(left.graph, left.version) < std::tie(right.graph, right.version);
        });
    taken.summaries.erase(
        std::unique(
            taken.summaries.begin(),
            taken.summaries.end(),
            [](const SummaryRead &left, const SummaryRead &right) {
                return left.graph == right.graph && left.version == right.version;
            }),
        taken.summaries.end());
    return taken;
}

// ---- Which store holds a graph ---------------------------------------------------------------

namespace {

/// The graphs the process's stores were told about, by address, with the store that was told. A
/// process makes one store per context, so a graph names one of them; this table is what lets a
/// reader that holds only a graph -- the control-region reader, the graph's own destructor --
/// reach the store of the context that made it, without the graph carrying a member and without
/// the framework reaching for a context the graph does not know.
///
/// Allocated once and never freed, as the store is: a graph can be freed after
/// the last context's teardown, and a table that is gone by then would turn a graph's last act
/// into a use of a dead object. A store that is destroyed takes its rows out, so a graph whose
/// store is gone names nothing rather than a dead store.
struct GraphHolds {
    std::mutex mutex;
    /// Every store that was told about a graph, by the graph's address. A graph is announced to
    /// each store that answers about it (`holdGraph`), so this is a list and not one store per
    /// graph: a second announcement must not displace the first, or the first store would never
    /// hear that the graph ended -- its `alive_` would keep an address that the graph space gives
    /// to the next graph, and it would clear a slot through it. A weak entry rides the store's
    /// owner: a thread that ends a graph upgrades what it will tell while it holds this lock.
    std::unordered_map<const graph::Graph *, std::vector<std::weak_ptr<Store>>> stores;
    /// The store the framework made for a graph and therefore owns (`storeHolding`: a draft has no
    /// program to announce it, so its store is made here). It is destroyed in `forgetGraph`, when
    /// the graph that owns it says it is gone. This map is the strong owner; the entries above stay
    /// weak so a store cannot keep itself alive, and a draft store told about another graph is not
    /// mistaken for that graph's store.
    std::unordered_map<const graph::Graph *, std::shared_ptr<Store>> made;
};

GraphHolds &graphHolds() {
    static GraphHolds *holds = new GraphHolds();
    return *holds;
}

/// Every store that exists. A graph says it is gone once (`forgetGraph`), and every store hears it:
/// an entry names the graphs it read in its anchors, and a store told only about the graph it calls
/// its own would keep an anchor on a graph that ended and read through it later. The list is short
/// (one store per context plus the drafts) and a graph's end is not on any fast path.
struct LiveStores {
    std::mutex mutex;
    std::vector<std::weak_ptr<Store>> stores;
};

LiveStores &liveStores() {
    static LiveStores *live = new LiveStores();
    return *live;
}

void addLiveStore(const std::shared_ptr<Store> &store) {
    std::lock_guard lock(liveStores().mutex);
    liveStores().stores.push_back(store);
}

void removeLiveStore(Store *store) {
    std::lock_guard lock(liveStores().mutex);
    std::erase_if(liveStores().stores, [store](const std::weak_ptr<Store> &weak) {
        const std::shared_ptr<Store> live = weak.lock();
        return live == nullptr || live.get() == store;
    });
}

std::vector<std::weak_ptr<Store>> liveStoreList() {
    std::lock_guard lock(liveStores().mutex);
    return liveStores().stores;
}

} // namespace

GraphAccess frozenGraphs(
    std::function<const graph::Graph *(const graph::Graph &, NodeId)> callee,
    std::function<const graph::Graph *(const graph::Graph &, NodeId)> functionTarget,
    std::function<FunctionBinding(const graph::Graph &)> functionBinding,
    std::function<std::vector<const graph::Graph *>(const graph::Graph &)> references,
    std::function<const graph::Graph *(const graph::Graph &, std::string_view)> name,
    std::function<std::uint64_t()> bindingsEpoch) {
    return GraphAccess{
        // The owner's view, and the owner's refusal of a block that is bound but not built: the
        // view is a virtual call through the graph, so a block reaches the owner's check here
        // before anything reads it (camel/runtime/graph.h, `graphViewOf`).
        .view = [](const graph::Graph &graph) { return runtime::graphViewOf(graph); },
        .identity =
            [](const graph::Graph &graph) {
                return std::uint64_t(runtime::toValue(runtime::graphIdentity(graph)));
            },
        .version = [](const graph::Graph &graph) { return runtime::graphRevision(graph); },
        // What a fact of a kind that reports its reads is checked against: a frozen graph versions
        // its nodes (`GCGraph::nodeContentHash`), so a fact holds while every node it read is
        // unchanged although the graph was re-encoded around it. A region has no such number yet,
        // so a fact that reported reading one keeps the conservative rule (facts.h).
        .nodeVersion =
            [](const graph::Graph &graph, NodeId node) {
                return runtime::graphNodeVersion(graph, static_cast<runtime::gc_node_ref_t>(node));
            },
        // The owner's answer, when it gave one: a graph does not know its program, so the walk
        // across a call asks whoever holds the graphs (facts.h, GraphAccess::callee).
        .callee = std::move(callee),
        // Which graph a function value denotes: the owner's answer for the same reason, because a
        // graph does not know its program (facts.h, GraphAccess::functionTarget).
        .functionTarget = std::move(functionTarget),
        // The owner's function value/environment table binding, opaque to this layer. The owner
        // fills it; computations it registers interpret it (facts.h, GraphAccess::functionBinding).
        .functionBinding = std::move(functionBinding),
        // What the graph refers to outside its calls: the owner resolves the reference table, so
        // the closure a conservative fact stamps reaches a nested body or a function value too.
        .references = std::move(references),
        // The graph's own slots: written and cleared by the store, read by whoever has the graph
        // (camel/runtime/fact_slots.h). A draft keeps none, and these writes land nowhere.
        .setSlot = [](const graph::Graph &graph,
                      KindId kind,
                      const void *value) { runtime::setFactSlotOf(graph, kind, value); },
        .setNodeSlot =
            [](const graph::Graph &graph, KindId kind, NodeId node, const void *value) {
                runtime::setNodeFactSlotOf(graph, kind, node, value);
            },
        // The owner's current environment-table answer for a name; the store reads it to validate
        // the NameReads a computation reported (facts.h, GraphAccess::name).
        .name = std::move(name),
        // The owner's generation of those answers: a closure the store walked under older
        // bindings is walked again (facts.h, GraphAccess::bindingsEpoch).
        .bindingsEpoch = std::move(bindingsEpoch),
    };
}

GraphAccess
draftGraphsFor(const runtime::Program *program, const runtime::GraphDraft *editing = nullptr) {
    // A draft's direct callee and function value resolve through the program it was opened on,
    // and a frozen graph the walk reaches through that program resolves through the same program;
    // a call that lands on the draft's own graph id answers the draft being edited, not the frozen
    // version the program last held. The runtime helpers own these two representation-specific
    // reads (`camel/runtime/graph.h`), so this file includes neither representation and a draft's
    // store follows a call chain the way the published graph's store does.
    const auto callee = [program,
                         editing](const graph::Graph &graph, NodeId node) -> const graph::Graph * {
        return runtime::calleeForFact(
            program,
            editing,
            graph,
            static_cast<runtime::gc_node_ref_t>(node));
    };
    const auto functionTarget =
        [program, editing](const graph::Graph &graph, NodeId node) -> const graph::Graph * {
        return runtime::functionTargetForFact(
            program,
            editing,
            graph,
            static_cast<runtime::gc_node_ref_t>(node));
    };
    GraphAccess access{
        // The owner's view; a bound block is refused here as it is for a frozen graph.
        .view = [](const graph::Graph &graph) { return runtime::graphViewOf(graph); },
        // A draft is a graph too: its id is the identity of the version line the session is
        // editing, and the same id survives the commits a session makes.
        .identity =
            [](const graph::Graph &graph) {
                return std::uint64_t(runtime::toValue(runtime::graphIdentity(graph)));
            },
        // The draft's revision: a fact about a draft must be dropped when an edit makes what it
        // read different, and a constant would keep it forever (facts.h).
        .version = [](const graph::Graph &graph) { return runtime::graphRevision(graph); },
        // The callee and the function value a draft node names are its program's graphs, when the
        // program holds them; a draft has no `Program` of its own to hand the facts layer, so the
        // draft answers from the one it was opened from.
        .callee = callee,
        // A cache hit's declaration placeholder carries its mark on the draft (`GraphDraft`,
        // camel/runtime/draft.h), so the fact layer walking a call reads "the body is not here"
        // from
        // the same question the compiler's body judgment asks.
        .bodyAbsent =
            [](const graph::Graph &graph) { return runtime::graphIsCachedPlaceholder(graph); },
        .functionTarget = functionTarget,
        .setSlot        = [](const graph::Graph &graph,
                             KindId kind,
                             const void *value) { runtime::setFactSlotOf(graph, kind, value); },
        .setNodeSlot =
            [](const graph::Graph &graph, KindId kind, NodeId node, const void *value) {
                runtime::setNodeFactSlotOf(graph, kind, node, value);
            },
    };
    // A higher-order operator's function slot is read through the owner's function-target answer,
    // so the clause and the body the slot states are the same the resource analysis reads: the
    // runtime's lookup installed here is the one the compiler's draft store installs too.
    access.functionSlotClause = runtime::functionSlotClauseLookup(access);
    return access;
}

GraphAccess draftGraphs() { return draftGraphsFor(nullptr); }

void holdGraph(Store &store, const graph::Graph &graph, std::uint64_t identity) {
    // The store's own record of the line: which versions of a graph are alive is what decides
    // whether a fact survives the end of one of them (graphGone).
    store.noteGraph(graph, identity);
    GraphHolds &holds = graphHolds();
    std::lock_guard lock(holds.mutex);
    std::vector<std::weak_ptr<Store>> &told = holds.stores[&graph];
    for (const std::weak_ptr<Store> &weak : told) {
        if (const std::shared_ptr<Store> known = weak.lock(); known.get() == &store) {
            return;
        }
    }
    told.push_back(store.weak_from_this());
}

Store *storeHolding(const graph::Graph &graph) {
    GraphHolds &holds = graphHolds();
    {
        std::lock_guard lock(holds.mutex);
        const auto it = holds.stores.find(&graph);
        if (it != holds.stores.end()) {
            for (const std::weak_ptr<Store> &weak : it->second) {
                if (const std::shared_ptr<Store> store = weak.lock()) {
                    return store.get();
                }
            }
        }
        if (const auto own = holds.made.find(&graph); own != holds.made.end()) {
            return own->second.get();
        }
        if (!runtime::graphIsDraft(graph)) {
            return nullptr;
        }
        // The draft's store, made here on the first ask: a draft has no program to announce it
        // (`program.cpp`, `holdGraph`) and its answers belong to the session it is being built in
        // (docs/internals/facts.cn.md 2), so the framework keeps them itself and drops them with
        // the draft (`forgetGraph`, told from `~GraphDraft`).
        const std::shared_ptr<Store> made = Store::create(
            draftGraphsFor(runtime::programOfDraft(graph), runtime::draftGraphOf(graph)),
            /*persistent=*/false);
        made->noteGraph(graph, runtime::toValue(runtime::graphIdentity(graph)));
        holds.stores[&graph].push_back(made);
        holds.made.emplace(&graph, made);
        return made.get();
    }
}

void forgetGraph(const graph::Graph *graph, std::uint64_t identity) {
    if (graph == nullptr) {
        return;
    }
    std::vector<std::shared_ptr<Store>> owned;
    std::vector<std::shared_ptr<Store>> told;
    std::unordered_set<Store *> seen;
    {
        GraphHolds &holds = graphHolds();
        std::lock_guard lock(holds.mutex);
        if (const auto own = holds.made.find(graph); own != holds.made.end()) {
            owned.push_back(own->second);
            if (seen.insert(own->second.get()).second) {
                told.push_back(own->second);
            }
            holds.made.erase(own);
        }
        if (const auto it = holds.stores.find(graph); it != holds.stores.end()) {
            for (const std::weak_ptr<Store> &weak : it->second) {
                const std::shared_ptr<Store> store = weak.lock();
                if (store == nullptr) {
                    continue; // already on its way out; it has nothing left to hear
                }
                if (seen.insert(store.get()).second) {
                    told.push_back(store);
                }
            }
            holds.stores.erase(it);
        }
    }
    // Every store that named this graph hears it, not only the one it was announced to: an entry
    // that named the graph in an anchor lives wherever it was computed, and a store that keeps
    // such an anchor reads the graph's memory after it is gone. The stores that named it are
    // known without a sweep (`Store::names`: one lookup per store, and the stores are few), so a
    // graph's end costs the entries of the stores that actually hold it and not every entry of
    // every store. The live list holds weak entries: pinning one here keeps it alive through the
    // notice, and an entry that cannot be pinned is already being destroyed and has nothing left
    // to hear. Outside the holds' lock, because a store takes its own (and its destructor takes
    // the holds' again when it takes its rows out); `graphGone` may release a graph and re-enter
    // here, so the lock must not be held across the notice.
    for (const std::weak_ptr<Store> &weak : liveStoreList()) {
        const std::shared_ptr<Store> store = weak.lock();
        if (store == nullptr || seen.find(store.get()) != seen.end()) {
            continue;
        }
        if (!store->names(graph)) {
            continue;
        }
        seen.insert(store.get());
        told.push_back(store);
    }
    for (const std::shared_ptr<Store> &store : told) {
        store->graphGone(graph, identity);
    }
    // `owned` and `told` release the last references after the notices; a store's destructor
    // takes the holds' lock to remove its rows, which is why both vectors die outside it.
}

// ---- Store -----------------------------------------------------------------------------------

size_t Store::KeyHash::operator()(const Key &key) const {
    size_t seed = std::hash<std::uint64_t>{}(key.graph);
    seed ^=
        std::hash<std::uint32_t>{}(key.kind) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
    seed ^= std::hash<NodeId>{}(key.node) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
    return seed;
}

Store::Store(GraphAccess graphs, bool persistent)
    : graphs_(std::move(graphs)), persistent_(persistent) {
    // A graph fact that reads a callee through this access can also ask what the callee's result
    // asks of its first sequence parameter (`core.sequenceUse`). The answer is the program fact,
    // not a second analysis of the callee's graph; the hook is the store itself, filled in here
    // so every computation handed this access reaches the one answer.
    if (!graphs_.sequenceUse) {
        graphs_.sequenceUse = [this](const graph::Graph &function) {
            ProgramScope scope = beginProgramScope(function);
            if (!scope) {
                return camel::core::SequenceUse::None;
            }
            return scope.sequenceUseOf(function).value_or(camel::core::SequenceUse::None);
        };
    }
}

std::shared_ptr<Store> Store::create(GraphAccess graphs, bool persistent) {
    std::shared_ptr<Store> store(new Store(std::move(graphs), persistent));
    addLiveStore(store);
    return store;
}

bool Store::names(const graph::Graph *graph) const {
    std::lock_guard lock(mutex_);
    return named_.find(graph) != named_.end();
}

bool Store::aliveLocked(const graph::Graph *graph) const {
    if (graph == nullptr) {
        return false;
    }
    if (!toldAboutGraphs_) {
        // A store nobody told about graphs (one a check keeps for itself) clears as it always did:
        // its caller is the only one holding the graph, so the graph is there when it clears.
        return true;
    }
    return alive_.find(graph) != alive_.end();
}

const std::vector<VersionMark> &Store::closureVersionsLocked(const graph::Graph &graph) {
    // The memo is a repeat of the closure walk, not a second answer: its stamp is the one
    // `reachableGraphs` produces, and it is usable only while every graph it names is the live
    // object it was stamped from, at the identity and revision it was stamped with. A graph that
    // ended, moved to another version, or was rebuilt at the same address is not that object.
    if (const auto memo = closureMemos_.find(&graph); memo != closureMemos_.end()) {
        bool current = memo->second.graphs.size() == memo->second.versions.size();
        if (current && graphs_.bindingsEpoch && memo->second.bindings != graphs_.bindingsEpoch()) {
            // The owner rebound names since the walk: a call the closure followed may now reach
            // another version, and the closure is walked again from the graphs that are alive.
            current = false;
        }
        for (size_t i = 0; current && i < memo->second.graphs.size(); ++i) {
            const graph::Graph *reached = memo->second.graphs[i];
            const VersionMark &mark     = memo->second.versions[i];
            if (reached == nullptr || !aliveLocked(reached)) {
                current = false;
                break;
            }
            current = identityOf(graphs_, *reached) == mark.identity &&
                      graphs_.version(*reached) == mark.revision;
        }
        if (current) {
            return memo->second.versions;
        }
        closureMemos_.erase(memo);
    }
    ClosureMemo fresh;
    fresh.bindings = graphs_.bindingsEpoch ? graphs_.bindingsEpoch() : 0;
    std::unordered_set<std::uint64_t> seen;
    for (const graph::Graph *reached : reachableGraphs(graph, graphs_)) {
        const std::uint64_t identity = identityOf(graphs_, *reached);
        if (!seen.insert(identity).second) {
            continue;
        }
        fresh.graphs.push_back(reached);
        fresh.versions.push_back(VersionMark{identity, graphs_.version(*reached)});
    }
    ClosureMemo &slot = closureMemos_[&graph];
    slot              = std::move(fresh);
    return slot.versions;
}

std::vector<VersionMark> Store::versionsOfLocked(std::span<const Anchor> anchors, bool closure) {
    // Only a store that knows a graph is alive until it is told otherwise, and that can state the
    // graph's version, can tell a reusable closure from one whose graphs moved. A session's store
    // and a check's own store keep none; they take the uncached walk and keep their old lifetime.
    if (!closure || !persistent_ || !toldAboutGraphs_ || !graphs_.version || !graphs_.identity) {
        return versionsOf(anchors, graphs_, closure);
    }
    std::vector<VersionMark> versions;
    std::unordered_set<std::uint64_t> seen;
    for (const graph::Graph *graph : graphsOf(anchors)) {
        for (const VersionMark &mark : closureVersionsLocked(*graph)) {
            if (seen.insert(mark.identity).second) {
                versions.push_back(mark);
            }
        }
    }
    return versions;
}

bool Store::graphReadsHoldLocked(
    const Reads &reads, std::span<const VersionMark> closureVersions) const {
    if (reads.graphs.empty()) {
        return true;
    }
    if (!graphs_.version) {
        return false;
    }
    for (const VersionMark &mark : reads.graphs) {
        if (mark.identity == 0) {
            return false;
        }
        // The closure the stamp holds already names this read at the same version: the anchor's
        // closure covers it, which is what a store that keeps no line for the graph it was read
        // from (a session's store, told only about the draft) has to go on. The closure is walked
        // on every check for such a store, so a graph that moved or left the closure is caught
        // here by the mark not being named any more.
        bool covered = false;
        for (const VersionMark &version : closureVersions) {
            if (version == mark) {
                covered = true;
                break;
            }
        }
        if (covered) {
            continue;
        }
        const auto line = lines_.find(mark.identity);
        if (line == lines_.end() || line->second.empty()) {
            return false;
        }
        bool found = false;
        for (const graph::Graph *graph : line->second) {
            if (graphs_.version(*graph) == mark.revision) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

bool Store::nameReadsHoldLocked(const Reads &reads) const {
    if (reads.names.empty()) {
        return true;
    }
    if (!graphs_.name || !graphs_.identity || !graphs_.version) {
        return false;
    }
    for (const NameRead &read : reads.names) {
        if (read.in == nullptr) {
            return false;
        }
        // The name is asked again through the graph still alive on the read graph's identity
        // line: a pass that publishes the same content under a new object leaves the fact about
        // the content standing while the object the read named has ended. With no line to read
        // -- a store told nothing of its graphs, a read recorded without an identity -- the
        // object the read named answers.
        std::vector<const graph::Graph *> holders{read.in};
        if (read.inIdentity != 0) {
            if (const auto line = lines_.find(read.inIdentity); line != lines_.end()) {
                std::vector<const graph::Graph *> successors;
                for (const graph::Graph *candidate : line->second) {
                    if (candidate != read.in) {
                        successors.push_back(candidate);
                    }
                }
                if (!successors.empty()) {
                    holders = std::move(successors);
                }
            }
        }
        bool holds = false;
        if (read.holds == nullptr) {
            // A name bound to nothing: every live version of the graph must still leave it
            // unbound, or something now answers the name and the fact is stale.
            holds = true;
            for (const graph::Graph *holder : holders) {
                if (graphs_.name(*holder, read.name) != nullptr) {
                    holds = false;
                    break;
                }
            }
        } else if (read.holdsIdentity != 0) {
            for (const graph::Graph *holder : holders) {
                const graph::Graph *current = graphs_.name(*holder, read.name);
                if (current != nullptr && graphs_.identity(*current) == read.holdsIdentity &&
                    graphs_.version(*current) == read.holdsRevision) {
                    holds = true;
                    break;
                }
            }
        }
        if (!holds) {
            return false;
        }
    }
    return true;
}

void Store::publishProgramSlot(KindId kind, std::span<const Anchor> anchors, const void *value) {
    publishSlot(graphs_, kind, kindInfo(kind).scope, anchors, value);
}

void Store::clearSlotsOfLocked(KindId kind, const Entry &entry) {
    for (const Anchor &anchor : entry.anchors) {
        // A graph that has ended is not cleared through: its slot went with it, and the entry that
        // named it is dropped instead (camel/runtime/fact_slots.h, `clearSlot`).
        if (!aliveLocked(anchor.graph)) {
            continue;
        }
        const Anchor one = anchor;
        clearSlot(graphs_, kind, std::span<const Anchor>(&one, 1));
    }
}

void Store::noteGraph(const graph::Graph &graph, std::uint64_t identity) {
    std::lock_guard lock(mutex_);
    // A graph announced again may be another version at an address an older one held: a closure
    // memo naming that address cannot be trusted to be the same graph. Its entries are checked
    // one by one when it is used (`closureVersionsLocked`), so a new graph only adds a line here
    // and leaves the memo of the graphs already memoized alone.
    // From here on this store is not on its own: it clears only through the graphs it still knows
    // are alive (`aliveLocked`), and it is told when each of them ends.
    toldAboutGraphs_ = true;
    if (identity == 0) {
        // A graph announced while it is still being built has no identity to key a line with. It is
        // still a graph this store must hear the end of, or it would clear a slot through the
        // address after the space handed it to the next graph.
        alive_[&graph] = 0;
        return;
    }
    // An address is a graph only for as long as that graph is there. If this one was already known
    // under another identity, its old line is stale and the address must leave it: the space gives
    // an address to the next graph it builds, and a stale row would make this store re-anchor an
    // entry onto whatever now lives there.
    if (const auto previous = alive_.find(&graph); previous != alive_.end()) {
        if (const auto line = lines_.find(previous->second); line != lines_.end()) {
            line->second.erase(&graph);
            if (line->second.empty()) {
                lines_.erase(line);
            }
        }
    }
    alive_[&graph] = identity;
    lines_[identity].insert(&graph);
}

void Store::graphGone(const graph::Graph *graph, std::uint64_t identity) {
    if (graph == nullptr) {
        return;
    }
    std::lock_guard lock(mutex_);
    // A graph announced again may be another version at an address an older one held: a closure
    // memo naming that address is dropped when it is used, because `alive_` no longer names the
    // address (below) and the per-entry check sees a graph that is not the one it was stamped
    // from. A graph that ended leaves the memo of the graphs still alive alone: the closure they
    // may reach no longer names it, and their memo is walked again when it is used.
    // A graph of a solved scope ended: the state cannot be read through it any more. The sweep
    // below removes the entries that name the graph in any anchor.
    invalidateProgramsOfLocked(identity);
    // Nothing of this store names the graph and it was never told about it: there is no entry to
    // drop and no slot of this store to clear, so the sweep below would visit every entry to find
    // that out.
    if (named_.find(graph) == named_.end() && alive_.find(graph) == alive_.end()) {
        return;
    }
    // The version that is still there, if any: a fact of this graph's own line moves to it instead
    // of going with the object it was read from.
    const graph::Graph *successor = nullptr;
    if (identity != 0) {
        if (const auto line = lines_.find(identity); line != lines_.end()) {
            for (const graph::Graph *candidate : line->second) {
                if (candidate != graph) {
                    successor = candidate;
                    break;
                }
            }
        }
    }
    // Every entry that names this graph in any anchor, not only the ones keyed by its identity: a
    // fact read across a call names several graphs, and the graphs it does not call its own were
    // announced to *their* store, not this one. An anchor left naming a graph that is gone is read
    // by `identityOf`/`versionsOf` -- a cast through freed memory -- and the space hands the
    // address to the next graph it builds, so it is not a read that merely answers wrong.
    // The rows that name the graph are the ones `named_` kept for it, so the sweep below visits
    // only those rows; a row whose entries left the store by another path is looked up and found
    // absent. Walking every row of the store here cost the sweep the size of the store for each
    // graph that ended.
    std::vector<Key> rows;
    if (const auto names = named_.find(graph); names != named_.end()) {
        rows.assign(names->second.begin(), names->second.end());
        named_.erase(names);
    }
    for (const Key &rowKey : rows) {
        const auto row = entries_.find(rowKey);
        if (row == entries_.end()) {
            continue;
        }
        auto &list         = row->second;
        const bool ownLine = identity != 0 && rowKey.graph == identity;
        for (auto entry = list.begin(); entry != list.end();) {
            // The slot this entry published lives in the graph that is ending, and a slot that
            // outlived its fact would name a value nobody owns. It is cleared here, while that
            // graph is still there.
            bool named = false;
            for (const Anchor &anchor : entry->anchors) {
                if (anchor.graph != graph) {
                    continue;
                }
                named = true;
                clearSlot(graphs_, rowKey.kind, std::span<const Anchor>(&anchor, 1));
            }
            if (!named) {
                ++entry;
                continue;
            }
            if (!ownLine || successor == nullptr || kindInfo(rowKey.kind).perObject) {
                // The fact keeps no way back to this graph: its value was computed with the graph
                // that is now gone, so it goes with it. So does a fact of the object itself
                // (`KindInfo::perObject`): its value points into the object that ended.
                entry = list.erase(entry);
                continue;
            }
            // The fact is about the graph, not about the object that held it: it moves to the
            // version that is still there. Its slot is not written there -- a node id is stable
            // along a line only for the nodes the encoding kept, and a slot for a node that
            // version does not carry is a write past the end of its table.
            for (Anchor &anchor : entry->anchors) {
                if (anchor.graph == graph) {
                    anchor.graph = successor;
                }
            }
            // The row now names the version that is still there: its end has to find the row.
            named_[successor].insert(rowKey);
            bool duplicate = false;
            for (auto other = list.begin(); other != entry && !duplicate; ++other) {
                duplicate = sameAnchors(other->anchors, entry->anchors);
            }
            if (duplicate) {
                // The version that is still there already has this fact.
                entry = list.erase(entry);
                continue;
            }
            ++entry;
        }
        if (list.empty()) {
            entries_.erase(rowKey);
        }
    }
    alive_.erase(graph);
    named_.erase(graph);
    if (const auto line = lines_.find(identity); line != lines_.end()) {
        line->second.erase(graph);
        if (line->second.empty()) {
            lines_.erase(line);
        }
    }
}
Store::~Store() {
    removeLiveStore(this);
    invalidateProgramsLocked();
    // A graph may outlive the store (the store goes with its context; a frozen graph can be freed
    // after it). Every slot this store published is cleared while the values it names are still
    // its own -- after this body they are released with the entries, and a slot left behind would
    // name a fact nobody owns (camel/runtime/fact_slots.h).
    for (const auto &[key, list] : entries_) {
        for (const Entry &entry : list) {
            clearSlotsOfLocked(key.kind, entry);
        }
    }
    // A store that goes before the graphs it was told about stops being their answer: the graph's
    // end (`forgetGraph`) then names no store rather than a dead one. Only this store leaves each
    // row: other stores that were told about the same graph keep their entries, and the row goes
    // when it has no store left.
    GraphHolds &holds = graphHolds();
    std::lock_guard lock(holds.mutex);
    for (auto it = holds.stores.begin(); it != holds.stores.end();) {
        std::vector<std::weak_ptr<Store>> &told = it->second;
        std::erase_if(told, [this](const std::weak_ptr<Store> &weak) {
            const std::shared_ptr<Store> store = weak.lock();
            return store == nullptr || store.get() == this;
        });
        if (told.empty()) {
            it = holds.stores.erase(it);
        } else {
            ++it;
        }
    }
}

void Store::checkType(KindId kind, const std::type_info &type) {
    const KindInfo &info = kindInfo(kind);
    if (info.payload != std::type_index(type)) {
        reject(
            info.key,
            std::format("its values are {}, not {}", info.payload.name(), type.name()));
    }
}

Store::Entry *
Store::find(KindId kind, std::span<const Anchor> anchors, std::uint64_t target, Status &status) {
    status      = Status::Absent;
    if (anchors.empty() || anchors[0].graph == nullptr) {
        return nullptr;
    }
    const std::uint64_t identity = identityOf(graphs_, *anchors[0].graph);
    if (identity == 0) {
        return nullptr; // no identity, so nothing can be keyed on it (facts.h, GraphAccess)
    }
    auto bucket = entries_.find(Key{kind, identity, anchors[0].node});
    if (bucket == entries_.end()) {
        return nullptr;
    }
    auto &list = bucket->second;
    auto it    = std::find_if(list.begin(), list.end(), [&](const Entry &entry) {
        return sameAnchors(entry.anchors, anchors);
    });
    if (it == list.end()) {
        return nullptr;
    }

    // A call-dependent fact is not validated by the versions of its anchored graph alone: its
    // stamp holds the call structure and the summaries it was derived from. The state it was
    // solved under is the one a pinned scope holds (the innermost one that covers the anchor), or
    // the default scope rooted at the anchor's graph. A value that is not the exact snapshot of
    // that state is not this fact, even when the hashes happen to match: a scope's answer is the
    // one its fixed point used, and a different scope may have made the same function's parameter
    // unknown for a reason the hash mentions only as the scope's input.
    const KindInfo &info = kindInfo(kind);
    if (info.dependence == Dependence::CallStructure) {
        const bool graphReadsHold =
            graphReadsHoldLocked(it->reads, {}) && nameReadsHoldLocked(it->reads);
        std::shared_ptr<ProgramState> state = pinnedStateFor(*this, identity);
        if (!state) {
            const auto solved = programs_.find(identity);
            if (solved != programs_.end()) {
                state = solved->second;
            }
        }
        bool valid = state && !state->dead && state->fresh(graphs_) && it->programRoot != 0 &&
                     it->programRoot == state->root && state->readsHold(it->reads) &&
                     graphReadsHold;
        if (valid && scopeOwns(info)) {
            const auto snapshot =
                state->values.find(ProgramValueKey{kind, identity, anchors[0].node});
            valid = snapshot != state->values.end() && snapshot->second == it->value;
        }
        if (valid) {
            status = Status::Valid;
            return &*it;
        }
        clearSlotsOfLocked(kind, *it);
        list.erase(it);
        if (list.empty()) {
            entries_.erase(bucket);
        }
        status = Status::Stale;
        ++counts_.stale;
        return nullptr;
    }

    // The stamp: a few integer comparisons.
    // The conservative rule stamps every graph reachable from the anchors through calls. A fact
    // that reported a graph read is stamped the same way, so a change in a graph it read, or in a
    // graph that graph reaches, invalidates it even though the anchored graph stood still.
    const bool closure  = info.dependence == Dependence::Anchors || !it->reads.graphs.empty();
    const auto versions = versionsOfLocked(anchors, closure);
    const bool graphReadsHold =
        graphReadsHoldLocked(it->reads, versions) && nameReadsHoldLocked(it->reads);
    bool current = graphReadsHold && versions.size() == it->versions.size();
    for (size_t i = 0; current && i < versions.size(); ++i) {
        current = it->versions[i] == versions[i];
    }
    // A fact computed from operator records, or a kind that reads declarations without reporting
    // each record (a target fact written with `put`), is stale when a declaration epoch moved: what
    // it asked may have changed while the graph stood still.
    const bool epoch    = (!it->reads.declarations() && !info.readsDeclarations) ||
                          it->epoch == declarationEpochNow();
    const bool onTarget = it->target == target;
    if (current && epoch && onTarget) {
        status = Status::Valid;
        return &*it;
    }
    // The precise rule: the graph's content moved, but the owner versions what this fact reported
    // reading and every one of those is unchanged, so the answer still holds. The entry keeps its
    // value and its stamp moves with the graph, so the next read is a plain hit.
    bool readsHold = false;
    if (info.dependence == Dependence::Reported && it->readsCovered && it->reads.graphs.empty() &&
        !(it->nodeMarks.empty() && it->regionMarks.empty())) {
        readsHold = true;
        for (const auto &[node, hash] : it->nodeMarks) {
            readsHold = readsHold && graphs_.nodeVersion(*anchors[0].graph, node) == hash;
        }
        for (const auto &[region, hash] : it->regionMarks) {
            readsHold = readsHold && graphs_.regionVersion(*anchors[0].graph, region) == hash;
        }
    }
    if (readsHold && epoch && onTarget) {
        it->versions = versions;
        status       = Status::Revalidated;
        ++counts_.revalidated;
        return &*it;
    }
    // The fact is gone: its slot goes first, while the value it names is still the entry's.
    clearSlotsOfLocked(kind, *it);
    list.erase(it);
    if (list.empty()) {
        entries_.erase(bucket);
    }
    status = Status::Stale;
    ++counts_.stale;
    return nullptr;
}

void Store::putValue(
    KindId kind, std::span<const Anchor> anchors, std::shared_ptr<const void> value,
    std::uint64_t target) {
    const KindInfo &info = kindInfo(kind);
    checkAnchors(info, anchors, graphs_);
    if (info.cls == Class::Content) {
        reject(
            info.key,
            "a fact of class (i) is the graph's content; it is written with the graph");
    }
    if (info.cls == Class::Target && target == 0) {
        reject(info.key, "a fact of class (iii) is stored with the hash of its target");
    }
    if (info.cls != Class::Target && target != 0) {
        reject(info.key, "only a fact of class (iii) depends on a target");
    }
    if (!value) {
        reject(info.key, "no value");
    }
    if (anchors.empty() || anchors[0].graph == nullptr) {
        reject(info.key, "no anchor graph");
    }
    const std::uint64_t identity = identityOf(graphs_, *anchors[0].graph);
    if (identity == 0) {
        reject(
            info.key,
            "the store's owner states no identity for the anchor graph (GraphAccess::identity), "
            "so a fact about it cannot be keyed");
    }
    Entry entry;
    entry.anchors  = std::vector<Anchor>(anchors.begin(), anchors.end());
    entry.value    = std::move(value);
    entry.versions = versionsOf(anchors, graphs_, info.dependence == Dependence::Anchors);
    entry.target   = target;
    entry.epoch    = info.readsDeclarations ? declarationEpochNow() : 0;
    std::lock_guard lock(mutex_);
    const Key rowKey{kind, identity, anchors[0].node};
    auto &list = entries_[rowKey];
    auto it    = std::find_if(list.begin(), list.end(), [&](const Entry &known) {
        return sameAnchors(known.anchors, anchors);
    });
    if (it == list.end()) {
        list.push_back(std::move(entry));
        publishSlot(graphs_, kind, info.scope, anchors, list.back().value.get());
    } else {
        *it = std::move(entry);
        publishSlot(graphs_, kind, info.scope, anchors, it->value.get());
    }
    for (const Anchor &anchor : anchors) {
        if (anchor.graph != nullptr) {
            named_[anchor.graph].insert(rowKey);
        }
    }
    ++counts_.puts;
}

std::shared_ptr<const void>
Store::getValue(KindId kind, std::span<const Anchor> anchors, std::uint64_t target) {
    const KindInfo &info = kindInfo(kind);
    checkAnchors(info, anchors, graphs_);
    if (info.cls == Class::Content) {
        // The graph is where it is stored: read it from the view each time.
        ReadLog log(&graphs_);
        return info.compute ? info.compute(anchors, graphs_, log) : nullptr;
    }
    if (scopeOwns(info)) {
        // A pinned scope answers its own snapshot, and answers it even when an inner scope has
        // replaced the store's entries since: the fixed point the outer computation is using is
        // the one its scope solved. A node the snapshot does not hold has no answer here; the
        // local computation is what `obtain` falls back to.
        const std::uint64_t identity = identityOf(graphs_, *anchors[0].graph);
        if (const auto state = pinnedStateFor(*this, identity); state && state->covers(identity)) {
            const auto it = state->values.find(ProgramValueKey{kind, identity, anchors[0].node});
            return it == state->values.end() ? nullptr : it->second;
        }
        // Outside a scope a program fact is the default scope rooted at its own graph. The scope
        // ends with this read; its solve stays in the store for the next reader while it is fresh.
        ProgramScope defaultScope = beginProgramScope(*anchors[0].graph);
        if (defaultScope) {
            if (const auto state = pinnedStateFor(*this, identity);
                state && state->covers(identity)) {
                const auto it =
                    state->values.find(ProgramValueKey{kind, identity, anchors[0].node});
                return it == state->values.end() ? nullptr : it->second;
            }
        }
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    Status status;
    if (Entry *entry = find(kind, anchors, target, status)) {
        ++counts_.hits;
        return entry->value;
    }
    ++counts_.misses;
    return nullptr;
}

std::shared_ptr<const void>
Store::obtainValue(KindId kind, std::span<const Anchor> anchors, std::uint64_t target) {
    const KindInfo &info = kindInfo(kind);
    // A read outside a program scope holds the default scope for the whole read, so a local
    // computation of a node the snapshot does not hold is still an answer the pinned scope owns
    // and not a second fact stored beside it.
    ProgramScope defaultScope;
    if (scopeOwns(info) && !anchors.empty() && anchors[0].graph != nullptr && graphs_.identity) {
        const std::uint64_t scopeIdentity = identityOf(graphs_, *anchors[0].graph);
        if (scopeIdentity != 0 && !pinnedStateFor(*this, scopeIdentity)) {
            defaultScope = beginProgramScope(*anchors[0].graph);
        }
    }
    if (std::shared_ptr<const void> value = getValue(kind, anchors, target)) {
        return value;
    }
    if (!info.compute) {
        return nullptr;
    }
    ReadLog log(&graphs_);
    std::shared_ptr<const void> value = info.compute(anchors, graphs_, log);
    {
        std::lock_guard lock(mutex_);
        ++counts_.computed;
    }
    if (!value) {
        return nullptr;
    }
    Reads reads = log.take();
    // Stored with what it reported reading: the entry's stamp holds it, and the epoch it was
    // computed at is the registry's while those reads name records.
    const std::uint64_t epoch =
        (reads.declarations() || info.readsDeclarations) ? declarationEpochNow() : 0;
    const std::uint64_t identity = identityOf(graphs_, *anchors[0].graph);
    if (identity == 0) {
        // An access without an owner has no identity either (facts.h, GraphAccess): this read still
        // answers, and what it computed is not stored -- a fact that cannot be keyed cannot be
        // found again.
        return value;
    }
    if (scopeOwns(info) && pinnedStateFor(*this, identity)) {
        // A pinned scope answers its own snapshot. What the kind computed here is the local
        // computation of a node the snapshot does not hold (a node made after the solve), or of a
        // fact the scope did not compute: it is the answer for this read, and storing it beside
        // the snapshot would be a second holder for a value the scope's fixed point may not have
        // used.
        return value;
    }
    Entry entry;
    entry.anchors  = std::vector<Anchor>(anchors.begin(), anchors.end());
    entry.value    = value;
    entry.reads    = std::move(reads);
    entry.epoch    = epoch;
    entry.target   = target;
    // The precise rule's stamp: the version of everything it said it read, when the owner states
    // one. A name binding is never covered -- checking it means resolving the name again, and
    // the owner states no hook for that (`GraphAccess::callee` answers a call, not a name) -- and
    // operator records are covered by the epoch. One uncovered read keeps the whole fact on the
    // conservative rule.
    if (info.dependence == Dependence::Reported && entry.reads.names.empty() &&
        entry.reads.graphs.empty() && !entry.reads.uncovered &&
        (entry.reads.nodes.empty() || graphs_.nodeVersion) &&
        (entry.reads.regions.empty() || graphs_.regionVersion)) {
        entry.readsCovered = true;
        for (NodeId node : entry.reads.nodes) {
            entry.nodeMarks.emplace_back(node, graphs_.nodeVersion(*anchors[0].graph, node));
        }
        for (RegionId region : entry.reads.regions) {
            entry.regionMarks.emplace_back(
                region,
                graphs_.regionVersion(*anchors[0].graph, region));
        }
    }
    std::lock_guard lock(mutex_);
    // The stamp is the one `find` compares against: the same closure, taken from the store's memo.
    // A per-node fact is stored once per node, and a conservative read's closure is the whole
    // reachable graph, so a fresh walk here is one walk of the graph for every node of it.
    entry.versions = versionsOfLocked(
        anchors,
        info.dependence == Dependence::Anchors || !entry.reads.graphs.empty());
    const Key rowKey{kind, identity, anchors[0].node};
    auto &list = entries_[rowKey];
    auto it    = std::find_if(list.begin(), list.end(), [&](const Entry &known) {
        return sameAnchors(known.anchors, anchors);
    });
    if (it == list.end()) {
        list.push_back(std::move(entry));
        publishSlot(graphs_, kind, info.scope, anchors, list.back().value.get());
    } else {
        *it = std::move(entry);
        publishSlot(graphs_, kind, info.scope, anchors, it->value.get());
    }
    for (const Anchor &anchor : anchors) {
        if (anchor.graph != nullptr) {
            named_[anchor.graph].insert(rowKey);
        }
    }
    ++counts_.puts;
    return value;
}

Status Store::probe(KindId kind, std::span<const Anchor> anchors, std::uint64_t target) {
    const KindInfo &info = kindInfo(kind);
    checkAnchors(info, anchors, graphs_);
    if (info.cls == Class::Content) {
        return Status::Valid; // read from the graph, never stored, never stale
    }
    if (scopeOwns(info)) {
        const std::uint64_t identity = identityOf(graphs_, *anchors[0].graph);
        std::lock_guard lock(mutex_);
        // What a read would find: the stored entry, validated against the snapshot of the scope
        // that stored it. A value present only in some other solved scope is not the stored fact;
        // the entry and the scope that owns it both have to stand for a read to be Valid.
        const auto bucket = entries_.find(Key{kind, identity, anchors[0].node});
        if (bucket == entries_.end()) {
            return Status::Absent;
        }
        auto it =
            std::find_if(bucket->second.begin(), bucket->second.end(), [&](const Entry &candidate) {
                return sameAnchors(candidate.anchors, anchors);
            });
        if (it == bucket->second.end()) {
            return Status::Absent;
        }
        Entry &entry = *it;
        std::shared_ptr<ProgramState> state;
        if (const auto pinned = pinnedStateFor(*this, identity);
            pinned && pinned->root == entry.programRoot) {
            state = pinned;
        } else if (const auto found = programs_.find(entry.programRoot); found != programs_.end()) {
            state = found->second;
        }
        if (state && !state->dead && state->root == entry.programRoot && state->fresh(graphs_) &&
            state->readsHold(entry.reads)) {
            const auto snapshot =
                state->values.find(ProgramValueKey{kind, identity, anchors[0].node});
            if (snapshot != state->values.end() && snapshot->second == entry.value) {
                return Status::Valid;
            }
        }
        // A read of a stored value that no longer stands drops it, as a read of any other kind
        // does; a value that is only in some solved scope is not the stored fact.
        clearSlotsOfLocked(kind, entry);
        bucket->second.erase(it);
        if (bucket->second.empty()) {
            entries_.erase(bucket);
        }
        return Status::Stale;
    }
    std::lock_guard lock(mutex_);
    Status status;
    (void)find(kind, anchors, target, status);
    return status;
}

std::optional<bool> Store::verify(KindId kind, std::span<const Anchor> anchors) {
    const KindInfo &info = kindInfo(kind);
    if (!info.compute) {
        return std::nullopt;
    }
    checkAnchors(info, anchors, graphs_);
    if (info.cls != Class::Derived) {
        return std::nullopt; // (i) is read, not stored; (iii) is checked by its target's owner
    }
    if (info.dependence == Dependence::CallStructure) {
        const std::uint64_t identity = identityOf(graphs_, *anchors[0].graph);
        std::lock_guard lock(mutex_);
        Entry *entry = nullptr;
        if (const auto bucket = entries_.find(Key{kind, identity, anchors[0].node});
            bucket != entries_.end()) {
            for (Entry &candidate : bucket->second) {
                if (sameAnchors(candidate.anchors, anchors)) {
                    entry = &candidate;
                    break;
                }
            }
        }
        if (entry == nullptr) {
            return std::nullopt;
        }
        // The fresh computation of a value that joins across calls is the snapshot the call
        // structure and the summaries settle; a stored answer stands if it is that snapshot.
        std::shared_ptr<ProgramState> state;
        if (const auto pinned = pinnedStateFor(*this, identity);
            pinned && pinned->root == entry->programRoot) {
            state = pinned;
        } else if (const auto it = programs_.find(entry->programRoot); it != programs_.end()) {
            state = it->second;
        }
        if (!state || state->dead || state->root != entry->programRoot || !state->fresh(graphs_) ||
            !state->readsHold(entry->reads) || !graphReadsHoldLocked(entry->reads, {}) ||
            !nameReadsHoldLocked(entry->reads)) {
            return std::nullopt;
        }
        const auto snapshot = state->values.find(ProgramValueKey{kind, identity, anchors[0].node});
        if (snapshot == state->values.end()) {
            return std::nullopt;
        }
        return snapshot->second == entry->value;
    }
    std::shared_ptr<const void> stored;
    {
        std::lock_guard lock(mutex_);
        Status status;
        if (Entry *entry = find(kind, anchors, 0, status)) {
            stored = entry->value;
        }
    }
    if (!stored) {
        return std::nullopt;
    }
    ReadLog log(&graphs_);
    std::shared_ptr<const void> fresh = info.compute(anchors, graphs_, log);
    return fresh != nullptr && info.equal(stored.get(), fresh.get());
}

void Store::invalidate(KindId kind, std::span<const Anchor> anchors) {
    const KindInfo &info = kindInfo(kind);
    checkAnchors(info, anchors, graphs_);
    if (anchors.empty() || anchors[0].graph == nullptr) {
        return;
    }
    const std::uint64_t identity = identityOf(graphs_, *anchors[0].graph);
    if (identity == 0) {
        return;
    }
    std::lock_guard lock(mutex_);
    if (info.program || info.dependence == Dependence::CallStructure) {
        // A program fact asked to be invalidated: the call structure's answers are one solve, so
        // every state is dropped, not only this entry's.
        invalidateProgramsLocked();
    }
    auto bucket = entries_.find(Key{kind, identity, anchors[0].node});
    if (bucket == entries_.end()) {
        return;
    }
    auto &list = bucket->second;
    for (auto it = list.begin(); it != list.end();) {
        if (sameAnchors(it->anchors, anchors)) {
            clearSlotsOfLocked(kind, *it);
            it = list.erase(it);
        } else {
            ++it;
        }
    }
    if (list.empty()) {
        entries_.erase(bucket);
    }
}

void Store::invalidateGraph(const graph::Graph *graph) {
    if (graph == nullptr) {
        return;
    }
    // The entries of this graph, by identity: every version of it the store answered for is one
    // row of the map, and `graph` names that row whichever version it is.
    const std::uint64_t identity = identityOf(graphs_, *graph);
    std::lock_guard lock(mutex_);
    closureMemos_.clear();
    // A graph of a solved scope moved or was dropped: the scope's answers were computed against
    // the graph it saw, so the whole state goes and the next read solves again.
    invalidateProgramsOfLocked(identity);
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->first.graph != identity) {
            ++it;
            continue;
        }
        for (const Entry &entry : it->second) {
            clearSlotsOfLocked(it->first.kind, entry);
        }
        it = entries_.erase(it);
    }
}

void Store::clear() {
    std::lock_guard lock(mutex_);
    closureMemos_.clear();
    invalidateProgramsLocked();
    for (const auto &[key, list] : entries_) {
        for (const Entry &entry : list) {
            clearSlotsOfLocked(key.kind, entry);
        }
    }
    entries_.clear();
}

void Store::forEach(const std::function<void(const StoredFact &)> &visitor) const {
    std::vector<StoredFact> facts;
    {
        std::lock_guard lock(mutex_);
        for (const auto &[key, list] : entries_) {
            for (const Entry &entry : list) {
                facts.push_back(
                    StoredFact{
                        .kind     = key.kind,
                        .anchors  = entry.anchors,
                        .value    = entry.value,
                        .versions = entry.versions,
                        .reads    = entry.reads,
                        .epoch    = entry.epoch,
                        .target   = entry.target,
                    });
            }
        }
    }
    // A stable order to print in: by kind, then by anchors.
    std::sort(facts.begin(), facts.end(), [](const StoredFact &left, const StoredFact &right) {
        if (left.kind != right.kind) {
            return left.kind < right.kind;
        }
        for (size_t i = 0; i < left.anchors.size() && i < right.anchors.size(); ++i) {
            if (left.anchors[i].graph != right.anchors[i].graph) {
                return left.anchors[i].graph < right.anchors[i].graph;
            }
            if (left.anchors[i].node != right.anchors[i].node) {
                return left.anchors[i].node < right.anchors[i].node;
            }
        }
        return left.anchors.size() < right.anchors.size();
    });
    for (const StoredFact &fact : facts) {
        visitor(fact); // outside the lock: the visitor may read the store
    }
}

size_t Store::size() const {
    std::lock_guard lock(mutex_);
    size_t n = 0;
    for (const auto &[_, list] : entries_) {
        n += list.size();
    }
    return n;
}

Counts Store::counts() const {
    std::lock_guard lock(mutex_);
    return counts_;
}

void Store::resetCounts() {
    std::lock_guard lock(mutex_);
    counts_ = {};
}

// ---- Bulk computation and the dump -----------------------------------------------------------

void computeAll(
    Store &store, const graph::Graph &root, const graph::GraphView &rootView,
    std::span<const KindId> only) {
    for (KindId kind : registeredKinds()) {
        if (!only.empty() && std::find(only.begin(), only.end(), kind) == only.end()) {
            continue;
        }
        const KindInfo &info = kindInfo(kind);
        if (!info.compute || info.cls == Class::Content) {
            continue;
        }
        for (const std::vector<Anchor> &anchors : anchorsOf(info, root, rootView, store.access())) {
            (void)store.obtainValue(kind, anchors);
        }
    }
}

void dump(
    Store &store, const graph::Graph &root, const graph::GraphView &rootView, std::ostream &os,
    std::span<const KindId> only, std::string_view rootLabel) {
    const std::function<std::string(const graph::Graph *)> labelOf =
        [&root, rootLabel](const graph::Graph *graph) {
            return graph == &root ? std::string(rootLabel) : std::string("outside-the-walk");
        };
    // The kinds a dump prints: every one, or the ones the caller named.
    const auto wanted = [only](KindId kind) {
        return only.empty() || std::find(only.begin(), only.end(), kind) != only.end();
    };

    // The stored facts about this graph whose stamps hold for it.
    std::vector<StoredFact> stored;
    store.forEach([&](const StoredFact &fact) { stored.push_back(fact); });
    for (const StoredFact &fact : stored) {
        if (!wanted(fact.kind)) {
            continue;
        }
        bool here = true;
        for (const Anchor &anchor : fact.anchors) {
            here = here && anchor.graph == &root;
        }
        if (!here) {
            continue;
        }
        // Revalidated is printed too: the graph moved and what this fact read did not, so the
        // answer still holds (the precise rule). A stale fact is not printed and is dropped.
        const Status status = store.probe(fact.kind, fact.anchors, fact.target);
        if (status != Status::Valid && status != Status::Revalidated) {
            continue;
        }
        const KindInfo &info = kindInfo(fact.kind);
        os << "FACT " << factJson(info, fact.anchors, fact.value.get(), &fact, labelOf) << "\n";
    }

    // Graph content (class i): read from the graph each time.
    for (KindId kind : registeredKinds()) {
        if (!wanted(kind)) {
            continue;
        }
        const KindInfo &info = kindInfo(kind);
        if (info.cls != Class::Content) {
            continue;
        }
        for (const std::vector<Anchor> &anchors : anchorsOf(info, root, rootView, store.access())) {
            // A Content kind's value is the graph's: asking the store reads it from the view.
            if (std::shared_ptr<const void> value = store.getValue(kind, anchors)) {
                os << "FACT " << factJson(info, anchors, value.get(), nullptr, labelOf) << "\n";
            }
        }
    }
}

// ---- core.arrangeable -------------------------------------------------------------------------

namespace {

Arrangeable andTerms(const Arrangeable &left, const Arrangeable &right) {
    return Arrangeable{
        left.pure && right.pure,
        left.noExternalEffect && right.noExternalEffect,
        left.cannotFault && right.cannotFault,
        left.terminates && right.terminates,
        left.noAccessToWrittenResource && right.noAccessToWrittenResource};
}

/// The four terms of an OPER node, read from the operator and from nothing else. The first three
/// are what the operator record states (`camel/ops/operator_record.h`: `pure` is the empty `uses`
/// clause, `external` is what an access outside the program or an unstated clause amounts to, and
/// `panic` is the fault fact); the fourth is the node's form -- an operator node computes a value
/// and hands it on, so whatever it runs is bounded by the call that asked for that value, and a
/// loop is a LOOP node rather than an operator (design principles 4.3).
Arrangeable termsOfOperator(camel::ops::OperId oper) {
    Arrangeable terms;
    if (oper == camel::ops::kNoOper) {
        // An operator nobody named: none of the four terms is known.
        return terms;
    }
    const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
    if (const camel::ops::Record *record = table.recordOf(oper); record != nullptr) {
        // The record is the one statement of the three, and this is the only place it is read for
        // this kind: `pure` is the empty `uses` clause, `external` the reach that clause states (a
        // clause nobody stated reads as reading and writing every resource, design principles 3.3),
        // and
        // `panic` the fault fact. The built-in module writes its clause into every record it
        // registers, and a Camel declaration writes its own, so a reader of this kind and a reader
        // of the table read one statement instead of two derivations of it.
        terms.pure             = record->pure();
        terms.noExternalEffect = !record->external();
        terms.cannotFault      = !record->mayFault();
        // The fifth term is the footprint, not the promise: `pure` above says the clause declared
        // no write, and this says no resource the clause reads is one a write reaches. A clause
        // that reads a draft's writable `Handle` is still pure and is still not freely
        // arrangeable -- one question, two bits, each with its own one statement
        // recorded where the question is asked.
        //
        // This is the answer for a caller that holds **only an operator** (`operatorArrangeable`:
        // the chain predicate of a graph, a listing). It is asked of the table because that caller
        // has no value to ask about. A caller holding the node -- every reader of the kind -- gets
        // the per-value answer instead (`termsOfOperNode`, `readKeyIsWrittenInThisValue`): "is the
        // key it reads written in this value", not "does any operator in the process write a
        // resource of that name". The two are deliberately different questions and neither is
        // spelled twice.
        terms.noAccessToWrittenResource = !record->accessesWritableResource();
    } else {
        // No record at all: nobody stated anything about the operator, so none of the three terms
        // holds. The table's derived bits are not a second answer to read here -- falling back to
        // them is the pair this kind exists to remove.
        terms = Arrangeable{};
    }
    // The termination term was a constant here: every operator ended, because the table had no
    // field to say otherwise and this kind had nothing to read. It is read from the operator's
    // traits (`OperatorTraits::mayNotTerminate`), which the table derives from the one statement of
    // it, the semantics' -- the operator's own record carries no termination statement, and a
    // field nothing reads is worse than no field. This is the same entry the table's readers use,
    // so a reader of this kind and a reader of the table agree.
    const std::optional<camel::core::OperatorTraits> traits = table.find(oper);
    // Termination and fault are two questions, and a call that runs into the machine's limits
    // answers only the first: running out of stack or of memory is a resource limit, and design
    // principles' chapter on faults -- faults arise only from a fault source -- leaves resource
    // limits out of the fault fact. So an operator that may not end is still an operator that does
    // not fail: it does not fail, it does not stop. Not a gap in this walk.
    terms.terminates = !(traits.has_value() && traits->mayNotTerminate);
    return terms;
}

namespace sem = camel::core::sem;

/// Whether two declaration-level resources are one resource for the fifth term. A resource of class
/// `Unknown` is the top of a class (or of every class) and meets whatever it is compared with; a
/// variable cell, an object changed in place and a handle are named by their class alone (a
/// declaration names an ambient or a foreign resource, `camel/core/resource_types.h`), so a read
/// and a write of one class meet; an ambient and a foreign resource are one resource only under
/// one name. The matching is deliberately coarse: it can call two handles of one declaration one
/// resource and order them, and it cannot miss a conflict the declarations name.
bool resourcesMeet(const sem::Resource &left, const sem::Resource &right) {
    const bool leftAny  = left.cls == sem::ResourceClass::Unknown;
    const bool rightAny = right.cls == sem::ResourceClass::Unknown;
    if (leftAny || rightAny) {
        return true;
    }
    if (left.cls != right.cls) {
        return false;
    }
    if (left.cls == sem::ResourceClass::Ambient || left.cls == sem::ResourceClass::Foreign) {
        return left.name.empty() || right.name.empty() || left.name == right.name;
    }
    return true;
}

/// The resources one side of the fifth term states: what a node reads, or what a node writes.
/// `any` is "every resource" -- an undeclared operator, a call through a value, a declaration that
/// states nothing: no answer is not evidence of no access.
struct ResourceSet {
    bool any = false;
    std::vector<sem::Resource> resources;

    void add(sem::Resource resource) { resources.push_back(std::move(resource)); }
    bool empty() const { return !any && resources.empty(); }
    bool meets(const ResourceSet &other) const {
        if (any || other.any) {
            return true;
        }
        for (const sem::Resource &mine : resources) {
            for (const sem::Resource &theirs : other.resources) {
                if (resourcesMeet(mine, theirs)) {
                    return true;
                }
            }
        }
        return false;
    }
};

/// The reads and the writes a function type's clause states, at a call site. `Generic` is a type
/// that promises nothing; a `uses f` parameter takes its accesses from the callback the call hands
/// it, which a declaration does not name; a closure's captures are not in the signature. Each of
/// them is read as every resource, the conservative side. A read-modify-write access is both a
/// read and a write.
ResourceSet readsOfSignature(const sem::ResourceSignature *signature) {
    ResourceSet out;
    if (signature == nullptr || signature->mode != sem::ResourceSignature::Mode::Concrete) {
        out.any = true;
        return out;
    }
    // An external reach that names no ambient resource (`uses *` and the bare external word name
    // none) reaches what the program cannot name.
    if (signature->external && signature->ambient.empty() && signature->anyOf.empty() &&
        !signature->anyResource.has_value()) {
        out.any = true;
        return out;
    }
    if (!signature->captures.empty()) {
        out.any = true;
        return out;
    }
    for (const sem::ResourceSignature::ParamUse &use : signature->params) {
        if (use.kind == sem::ResourceSignature::ParamKind::Function) {
            out.any = true;
            return out;
        }
        if (!sem::writes(use.mode)) {
            out.add(sem::Resource{use.cls, use.name});
        }
    }
    for (const sem::ResourceSignature::AmbientUse &use : signature->ambient) {
        if (!sem::writes(use.mode)) {
            out.add(sem::Resource{sem::ResourceClass::Ambient, use.name});
        }
    }
    for (const sem::AnyUse &use : signature->anyOf) {
        if (!sem::writes(use.mode)) {
            out.add(sem::Resource{use.cls, {}});
        }
    }
    if (signature->anyResource.has_value() && !sem::writes(*signature->anyResource)) {
        out.any = true;
    }
    return out;
}

ResourceSet writesOfSignature(const sem::ResourceSignature *signature) {
    ResourceSet out;
    if (signature == nullptr || signature->mode != sem::ResourceSignature::Mode::Concrete) {
        out.any = true;
        return out;
    }
    if (signature->external && signature->ambient.empty() && signature->anyOf.empty() &&
        !signature->anyResource.has_value()) {
        out.any = true;
        return out;
    }
    if (!signature->captures.empty()) {
        out.any = true;
        return out;
    }
    for (const sem::ResourceSignature::ParamUse &use : signature->params) {
        if (use.kind == sem::ResourceSignature::ParamKind::Function) {
            out.any = true;
            return out;
        }
        if (sem::writes(use.mode)) {
            out.add(sem::Resource{use.cls, use.name});
        }
    }
    for (const sem::ResourceSignature::AmbientUse &use : signature->ambient) {
        if (sem::writes(use.mode)) {
            out.add(sem::Resource{sem::ResourceClass::Ambient, use.name});
        }
    }
    for (const sem::AnyUse &use : signature->anyOf) {
        if (sem::writes(use.mode)) {
            out.add(sem::Resource{use.cls, {}});
        }
    }
    if (signature->anyResource.has_value() && sem::writes(*signature->anyResource)) {
        out.any = true;
    }
    return out;
}

/// What an operator's record states as reads and as writes: the one statement of its clause, read
/// the way the table's readers read it. A record that states no clause is every resource.
ResourceSet readsOfOperatorRecord(const camel::ops::Record *record) {
    ResourceSet out;
    if (record == nullptr || !record->uses.stated()) {
        out.any = true;
        return out;
    }
    for (const sem::ResourceAccess &access : record->uses.value.accesses) {
        if (!sem::writes(access.mode)) {
            out.add(access.resource);
        }
    }
    return out;
}

ResourceSet writesOfOperatorRecord(const camel::ops::Record *record) {
    ResourceSet out;
    if (record == nullptr || !record->uses.stated()) {
        out.any = true;
        return out;
    }
    for (const sem::ResourceAccess &access : record->uses.value.accesses) {
        if (sem::writes(access.mode)) {
            out.add(access.resource);
        }
    }
    return out;
}

/// The four terms of an OPER node: the operator's four (`termsOfOperator` above), with the fault
/// term asked of **the node** where the operator is a conversion, and the fifth term asked of the
/// **value** rather than of the table.
///
/// The fifth term's two questions are not the same question. A reader holding only an operator
/// cannot see the graph the node is in, so it gets the operator's answer ("does any declaration in
/// the process write a resource this clause reads"). A reader holding the node -- which is every
/// reader of this kind -- gets the value's answer: the write has to be in **this** program, because
/// that is what can reach the read when the node moves. The scope is the value and not the process,
/// which is the whole point of the cut.
///
/// Whether a conversion fails is a property of the pair of types it converts between and not of the
/// operator, and `:op/cast` states the operator's half only: its record says "a cast may fault",
/// which is true of every cast and of none in particular. The pair is the node's own content -- the
/// type of its result and the type of its one input -- and the kernel already has **one** reader of
/// it, `runtime::nodeMayFault` (`castMayFault` inside it), which is what the predicate a pass asks
/// (`graph.may_be_rearranged`) is built on. So the kind asks there instead of stating a second
/// answer from the types, and for a conversion the two cannot disagree: one function, one pair.
///
/// Nothing else moves. Every other operator is answered from the same record by `nodeMayFault` (its
/// elementwise refinement needs the shape argument this kind does not pass, and the predicate does
/// not pass it either). A node whose operator is `kNoOper` -- a FILL or an ACCS the view still
/// folds into `Oper` -- never reaches this function: `ArrangeWalk::at` answers it from the
/// operation the view reports (`GraphView::shapeOf`), because a construction and an access are
/// operations the four terms state in full and an operator record is not what decides them
/// (`graph_view.h`).
///
/// Walks the nodes one node stands for. A branch and a loop carry what runs inside them, so their
/// terms are the conjunction over the nodes of their arms and of their regions: a branch with an
/// effect in one arm is not freely arrangeable.
///
/// A **call** is different. A `Call` and a `Func` node name a callee, and what the node does is
/// what the callee's body does: the effect walk already reads a callee's graph, and the question
/// "may a pass arrange this node anywhere?" is answered by the same facts of that body. The walk
/// therefore reads the callee's graph through the owner's `GraphAccess::callee`, ANDs the terms
/// over the callee's nodes, and guards the recursion with a per-walk active set: a body that
/// reaches itself may not end (the one term the recursion states; every node of the cycle is ANDed
/// by the walk under way). A per-graph answer computed while another graph is active is not
/// memoised, because it is the answer for the cycle it was asked from and not for the graph on its
/// own. The facts a call node carries are its own fifth term -- the call's declaration reads a
/// resource this value writes -- beside the callee's.
///
/// A call the owner cannot name is declined, in the sense the five terms have for a node they
/// cannot state: all false, "it does not answer for this node" (`Arrangeable`, arrangeable.h). A
/// call through a function value names its callee only at run time, and a cache hit leaves a
/// declaration placeholder whose body and facts are not in this store; both are declined. It is not
/// "the call may fault": the terms are not a claim, and a placement decision that acts on the
/// answer keeps the call where the program wrote it.
class ArrangeWalk {
  public:
    explicit ArrangeWalk(ReadLog &log) : log_(log) {}
    ArrangeWalk(ReadLog &log, const GraphAccess *graphs, const graph::Graph *anchor)
        : log_(log), graphs_(graphs), anchor_(anchor) {}

    /// The answer for a node of the graph the walk is anchored on.
    Arrangeable at(const graph::GraphView &view, NodeId node) { return atIn(nullptr, view, node); }
    /// The answer for a node of `graph`, reading callees through the access this walk holds.
    Arrangeable atGraph(const graph::Graph *graph, const graph::GraphView &view, NodeId node) {
        return atIn(graph, view, node);
    }
    /// The terms of `body` as a callee: the conjunction over its nodes, with recursion, EACH and
    /// GATE as `calleeTerms` gives them. The write side of a unit's graph record asks this.
    Arrangeable calleeTermsOf(const graph::Graph *body) { return calleeTerms(body); }

  private:
    bool bodyAbsent(const graph::Graph *graph) const {
        return graphs_ != nullptr && graphs_->bodyAbsent && graphs_->bodyAbsent(*graph);
    }

    void reportCallee(const graph::Graph *callee) {
        if (callee != nullptr && graphs_ != nullptr && graphs_->identity && graphs_->version) {
            // The callee's declaration is another graph's content: the read is reported so the
            // stamp holds the callee's identity and revision (and the closure it reaches).
            log_.graph(*callee);
        }
    }

    /// The environment name a direct call names, reported when the owner validates names: the
    /// call is a dependency on the binding the table holds for that name. A call that resolved
    /// nowhere -- the program that holds the graph is not readable yet, a name the table does not
    /// bind -- is a read of the absent binding as well, so the fact is not kept once the name binds
    /// (a fact computed while a program is not yet an answer must not outlive its publication). An
    /// owner that validates no names (a draft, a test) has no answer to ask again, and a name read
    /// there would leave the fact unkeepable (`nameReadsHoldLocked`), so nothing is reported for
    /// it; the callee's own graph is stamped instead.
    void reportCalleeName(const graph::Graph *graph, NodeId node, const graph::Graph *callee) {
        if (graph == nullptr || graphs_ == nullptr || !graphs_->name) {
            return;
        }
        const std::string_view name =
            runtime::calleeNameForFact(*graph, static_cast<runtime::gc_node_ref_t>(node));
        if (!name.empty()) {
            log_.name(*graph, name, callee);
        }
    }

    /// Adds the accesses of the function values at the operator's declared function slots: a
    /// higher-order operator's accesses are the callback's own clause (design principles 3.3), and
    /// the operator's record names only the slot. The owner resolves the slot through its
    /// `functionSlotClause` hook (`runtime::functionSlotClauseLookup`, the lookup the resource
    /// analysis reads, `runtime::functionValueAt`). A slot whose value is absent, whose clause is
    /// not stated, whose body cannot be resolved, or whose reader holds no graph (a view only)
    /// adds every resource: no answer is not evidence of no access.
    void addFunctionSlotClauses(
        const graph::Graph *graph, graph::NodeRef ref, camel::ops::OperId oper, bool reads,
        ResourceSet &out) {
        if (out.any) {
            return;
        }
        const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
        const sem::OperatorSemantics *semantics = table.semantics(oper);
        if (semantics == nullptr || !semantics->resources.has_value() ||
            semantics->resources->functionSlots.empty()) {
            return;
        }
        if (graph == nullptr || graphs_ == nullptr) {
            out.any = true;
            return;
        }
        if (!graphs_->functionSlotClause) {
            out.any = true;
            return;
        }
        for (const sem::ResourceBinding &slot : semantics->resources->functionSlots) {
            const std::optional<FunctionSlotClause> at =
                graphs_->functionSlotClause(*graph, static_cast<NodeId>(ref), slot);
            if (!at.has_value()) {
                out.any = true;
                return;
            }
            reportCallee(at->body);
            const sem::ResourceSignature *clause = at->clause;
            const ResourceSet fromClause =
                reads ? readsOfSignature(clause) : writesOfSignature(clause);
            if (fromClause.any) {
                out.any = true;
                return;
            }
            for (const sem::Resource &resource : fromClause.resources) {
                out.add(resource);
            }
        }
    }

    /// What the node's own footprint states as its reads, at declaration granularity: an operator's
    /// record (and its function slots' clauses) and a call's callee declaration. A call through a
    /// value is every resource; a region owner's own reading is its members', and those members are
    /// scanned as nodes of the value themselves.
    ResourceSet
    readsOfNode(const graph::Graph *graph, const graph::GraphView &view, graph::NodeRef ref) {
        const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
        switch (view.kindOf(ref)) {
        case graph::NodeKind::Oper: {
            const camel::ops::OperId oper = view.operatorOf(ref);
            ResourceSet out               = readsOfOperatorRecord(table.recordOf(oper));
            addFunctionSlotClauses(graph, ref, oper, /*reads=*/true, out);
            return out;
        }
        case graph::NodeKind::Func: {
            if (graph == nullptr || graphs_ == nullptr || !graphs_->callee) {
                ResourceSet any;
                any.any = true;
                return any;
            }
            const graph::Graph *callee = graphs_->callee(*graph, static_cast<NodeId>(ref));
            reportCalleeName(graph, static_cast<NodeId>(ref), callee);
            reportCallee(callee);
            if (callee == nullptr || bodyAbsent(callee)) {
                ResourceSet any;
                any.any = true;
                return any;
            }
            const core::type::FunctionType *type = callee->view().funcType();
            return readsOfSignature(type != nullptr ? &type->resources() : nullptr);
        }
        case graph::NodeKind::Call: {
            ResourceSet any;
            any.any = true;
            return any;
        }
        default:
            // An owner of a region and a value: the members of the region are scanned as nodes of
            // the value themselves and carry the question; neither writes or reads a resource of
            // its own at this granularity.
            return ResourceSet{};
        }
    }

    /// What the node's own footprint states as its writes, at declaration granularity.
    ResourceSet
    writesOfNode(const graph::Graph *graph, const graph::GraphView &view, graph::NodeRef ref) {
        const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
        switch (view.kindOf(ref)) {
        case graph::NodeKind::Oper: {
            const camel::ops::OperId oper = view.operatorOf(ref);
            ResourceSet out               = writesOfOperatorRecord(table.recordOf(oper));
            addFunctionSlotClauses(graph, ref, oper, /*reads=*/false, out);
            return out;
        }
        case graph::NodeKind::Func: {
            if (graph == nullptr || graphs_ == nullptr || !graphs_->callee) {
                ResourceSet any;
                any.any = true;
                return any;
            }
            const graph::Graph *callee = graphs_->callee(*graph, static_cast<NodeId>(ref));
            reportCalleeName(graph, static_cast<NodeId>(ref), callee);
            reportCallee(callee);
            if (callee == nullptr || bodyAbsent(callee)) {
                ResourceSet any;
                any.any = true;
                return any;
            }
            const core::type::FunctionType *type = callee->view().funcType();
            return writesOfSignature(type != nullptr ? &type->resources() : nullptr);
        }
        case graph::NodeKind::Call: {
            ResourceSet any;
            any.any = true;
            return any;
        }
        default:
            // A region owner's writes are its members', each scanned as a node of the value; a
            // bind, a value, a port and a gate write nothing themselves.
            return ResourceSet{};
        }
    }

    /// The fifth term asked of the value: does the node read a resource another node of **this**
    /// graph writes? A writer's node and operator are reported (`log_`) -- how the answer was
    /// reached is what its stamp carries.
    bool readWrittenInThisValue(
        const graph::Graph *graph, const graph::GraphView &view, graph::NodeRef ref) {
        const ResourceSet reads = readsOfNode(graph, view, ref);
        if (reads.empty()) {
            return false;
        }
        for (std::uint32_t slot = 0; slot < view.nodeSlotCount(); ++slot) {
            const graph::NodeRef other = static_cast<graph::NodeRef>(slot);
            if (other == ref || !view.contains(other)) {
                continue;
            }
            const ResourceSet writes = writesOfNode(graph, view, other);
            if (writes.empty() || !reads.meets(writes)) {
                continue;
            }
            log_.node(static_cast<NodeId>(slot));
            if (view.kindOf(other) == graph::NodeKind::Oper) {
                log_.record(view.operatorOf(other));
            }
            return true;
        }
        return false;
    }

    Arrangeable operTerms(
        const graph::Graph *graph, const graph::GraphView &view, graph::NodeRef ref,
        camel::ops::OperId oper) {
        Arrangeable terms = termsOfOperator(oper);
        // The fifth term, asked of the value: the operator's answer above is the one for a caller
        // that has no graph to ask about (see `termsOfOperator`). Here there is one, so the
        // question is "does this value write what this node reads" -- and the walk reports what it
        // read.
        terms.noAccessToWrittenResource = !readWrittenInThisValue(graph, view, ref);
        if (camel::runtime::shapeOfOperator(oper) != camel::ops::OperShape::Conversion) {
            return terms;
        }
        const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
        const bool oneInput                        = norm.size() == 1;
        if (oneInput) {
            // The input's type is part of the pair this answer reads, so the input is one of the
            // nodes the computation read: the store prints these beside the fact (`Reads`,
            // facts.h).
            log_.node(static_cast<NodeId>(norm[0]));
        }
        terms.cannotFault = !camel::runtime::nodeMayFault(
            camel::runtime::GCNodeKind::Oper,
            oper,
            view.typeOf(ref),
            oneInput ? view.typeOf(norm[0]) : nullptr);
        return terms;
    }

    /// The terms of a body reached through a call: the conjunction over the nodes of the callee's
    /// graph. A body that reaches itself (the active set) answers the one term the recursion
    /// states; a graph answer is memoised only when it was computed as a root (no other graph was
    /// active), because a body computed inside a cycle is the answer for that cycle and not for the
    /// body on its own.
    Arrangeable calleeTerms(const graph::Graph *callee) {
        if (const auto found = graphDone_.find(callee); found != graphDone_.end()) {
            return found->second;
        }
        if (!graphActive_.insert(callee).second) {
            return Arrangeable{true, true, true, false, true};
        }
        const bool root = graphActive_.size() == 1;
        reportCallee(callee);
        const graph::GraphView &view = callee->view();
        Arrangeable terms{true, true, true, true, true};
        for (std::uint32_t slot = 0; slot < view.nodeSlotCount(); ++slot) {
            const graph::NodeRef node = static_cast<graph::NodeRef>(slot);
            if (!view.contains(node)) {
                continue;
            }
            terms = andTerms(terms, atIn(callee, view, static_cast<NodeId>(slot)));
            if (!terms.pure && !terms.noExternalEffect && !terms.cannotFault && !terms.terminates &&
                !terms.noAccessToWrittenResource) {
                break;
            }
        }
        graphActive_.erase(callee);
        if (root) {
            graphDone_.emplace(callee, terms);
        }
        return terms;
    }

    Arrangeable atIn(const graph::Graph *graph, const graph::GraphView &view, NodeId node) {
        const graph::NodeRef ref = static_cast<graph::NodeRef>(node);
        if (!view.contains(ref)) {
            return Arrangeable{};
        }
        const bool anchored = graph == nullptr || graph == anchor_;
        if (anchored) {
            log_.node(node);
        }
        switch (view.kindOf(ref)) {
        case graph::NodeKind::Oper: {
            const camel::ops::OperId oper = view.operatorOf(ref);
            log_.record(oper);
            if (oper == camel::ops::kNoOper) {
                // An OPER node that names no operator is one of the operations the kind states in
                // full: a construction (`FILL`) and an access (`ACCS`), which keep their own
                // payload and answer `kNoOper` (`gc_graph_view.h`). What a pass may do with one is
                // decided by what it *does*, and `shapeOf` says that, so this is the one place the
                // question is asked of the operation instead of the operator.
                //
                // A construction makes a value out of a template and its fields and an access reads
                // a member out of one: neither writes a cell, reaches outside the program, raises a
                // fault where the program wrote it, or fails to end -- the four terms of design
                // principles 3.4, and the answer `runtime::nodeMayFault` gave for both kinds before
                // this fact learned to read them. A node whose shape is one of the other four has a
                // record to read (`:op/cast`, `:op/copy`) and a node whose shape is `None` states
                // nothing, so both decline rather than guess.
                switch (view.shapeOf(ref)) {
                case camel::ops::OperShape::Construction:
                case camel::ops::OperShape::Access:
                    return Arrangeable{true, true, true, true, true};
                default:
                    return Arrangeable{};
                }
            }
            return operTerms(graph, view, ref, oper);
        }
        case graph::NodeKind::Bind:
            // A bind makes a function value out of values it reads: nothing to write, reach,
            // fail or wait for.
            return Arrangeable{true, true, true, true, true};
        case graph::NodeKind::Data:
        case graph::NodeKind::Port:
            // A value and a port of the body: computed from what they read, with nothing to write,
            // nothing to fail and nothing to wait for.
            return Arrangeable{true, true, true, true, true};
        case graph::NodeKind::Gate: {
            // The hand-on of an order, and the four terms cannot state "it stands here": a gate is
            // pure, it reaches no resource, it cannot fault and it ends -- and it still may not be
            // arranged anywhere, because the order it carries is what makes the effect it waits for
            // observably first (design principles 3.3, 3.4). A placement decision acts on the
            // answer, so the kind declines for every gate instead of saying yes: one
            // predicate, and a node it cannot answer for must not be answered "freely
            // arrangeable").
            //
            // Every gate, and not only the one that carries a wait edge, because the order a gate
            // carries is written in one of the two forms the seal reads (`runtime/graph.cpp`,
            // "GATE node without a wait"): a sync predecessor, or the values it hands on beside the
            // value itself -- a region's exit gate reads what the region wrote after the value it
            // hands out (`Builder::layRegionWriteEdges`). Only the first is an `EdgeKind::Wait`, so
            // a gate that carries none of the two is the seal's internal error and is not a node a
            // program can run, so refusing it costs nothing, while answering it "yes" would be one
            // answer in one place and a refusal in every other (every reader refuses a gate: a gate
            // is the anchor
            // an order sits on, and a pass that moved it would move the order with it --
            // docs/design/graph-model/model.cn.md 5.2, 5.3).
            return Arrangeable{};
        }
        case graph::NodeKind::Pick: {
            // The start of the conjunction is AND's identity: the terms hold until a member of the
            // regions says otherwise, and the fifth one -- the footprint -- is a member's answer
            // as well, not a refusal made before the walk begins.
            Arrangeable terms{true, true, true, true, true};
            for (const RegionId region : view.regionsOwnedBy(ref)) {
                terms = andRegions(graph, view, region, terms);
            }
            return terms;
        }
        case graph::NodeKind::Loop: {
            // The loop's own two terms are the effect walk's reading of its form and its iteration
            // space (loopFormEffect): a `while` has no bound to read; a `for` over a stream -- a
            // space that is a stream, or a tuple of streams only -- may fault and may not end; one
            // over several sequences with a counted component among them may fault and ends with
            // the shortest; an array, an interval or a tagged tuple ends with its space. The rest
            // hold until a member of the regions says otherwise, the fifth one (the footprint)
            // with them: the start of the conjunction is AND's identity.
            const camel::facts::LoopEffectTerms own = camel::facts::loopFormEffect(view, ref);
            Arrangeable terms{true, true, !own.mayFault, !own.mayNotTerminate, true};
            for (const RegionId region : view.regionsOwnedBy(ref)) {
                terms = andRegions(graph, view, region, terms);
            }
            return terms;
        }
        case graph::NodeKind::Call:
            // A call through a function value: the program names no body for the target here, so
            // the call's terms are not facts of this value and the node declines.
            return Arrangeable{};
        case graph::NodeKind::Func: {
            if (graph == nullptr || graphs_ == nullptr || !graphs_->callee) {
                return Arrangeable{};
            }
            const graph::Graph *callee = graphs_->callee(*graph, static_cast<NodeId>(ref));
            reportCalleeName(graph, static_cast<NodeId>(ref), callee);
            // A cache hit's placeholder answers its body's terms from the unit's record when the
            // owner supplies one (a unit's record): the builder's `calleeTerms` answer, returned
            // verbatim; the declaration terms and the call site's fifth term below still apply.
            const std::optional<RecordedGraphFacts> recorded =
                callee != nullptr && graphs_->recordedFacts ? graphs_->recordedFacts(*callee)
                                                            : std::nullopt;
            if (callee == nullptr || (bodyAbsent(callee) && !recorded)) {
                // A call that names no graph the store holds, or a cache hit's placeholder whose
                // facts are not here: the body's terms are not known and none is stated.
                reportCallee(callee);
                return Arrangeable{};
            }
            if (recorded) {
                reportCallee(
                    callee); // the record is about this callee graph, and is stamped with it
            }
            Arrangeable terms = recorded ? recorded->arrangeable : calleeTerms(callee);
            // The node's own declaration terms. What a caller knows of a call's writes and of its
            // reach outside the program is the promise the callee's type makes, held whatever the
            // body does: a `uses` clause that names a write, and a signature that reaches outside
            // the program or names captures, clear the two terms even when the body says nothing.
            // A signature that is not closed leaves both open.
            const core::type::FunctionType *callType = callee->view().funcType();
            const sem::ResourceSignature *declared =
                callType != nullptr ? &callType->resources() : nullptr;
            if (!writesOfSignature(declared).empty()) {
                terms.pure = false;
            }
            if (declared == nullptr || declared->mode != sem::ResourceSignature::Mode::Concrete ||
                declared->external || !declared->captures.empty()) {
                terms.noExternalEffect = false;
            }
            // The node's own fifth term: the call's footprint is the callee's declaration, and a
            // resource that declaration reads and this value writes is a conflict the call site
            // carries; the callee's own fifth terms are about the callee's value.
            if (terms.noAccessToWrittenResource && readWrittenInThisValue(graph, view, ref)) {
                terms.noAccessToWrittenResource = false;
            }
            return terms;
        }
        default:
            // An EACH is here. Refusing is the
            // safe answer: a node this fact says nothing about is not moved, and an each's
            // rounds are independent in what they may *do* without being ordered against each
            // other -- that order is a promise the graph makes (the commit refuses two accesses it
            // cannot order), not one this fact may make on the graph's behalf. Answering an each
            // "freely arrangeable" would let a pass move it on that promise alone.
            //
            // When a pass wants to move an each, the case to add is the loop's: the terms ANDed
            // over `regionsOwnedBy`, with the termination term true because the round count is the
            // length of the iteration space. The trigger is a placement pass reporting an each it
            // could not move.
            return Arrangeable{};
        }
    }

    Arrangeable andRegions(
        const graph::Graph *graph, const graph::GraphView &view, RegionId region,
        Arrangeable terms) {
        if (graph == nullptr || graph == anchor_) {
            log_.region(region);
        }
        for (const graph::NodeRef ref : view.regionNodes(region)) {
            terms = andTerms(terms, atIn(graph, view, static_cast<NodeId>(ref)));
        }
        return terms;
    }

    ReadLog &log_;
    const GraphAccess *graphs_  = nullptr;
    const graph::Graph *anchor_ = nullptr;
    /// A graph answer computed as a root (complete over its reachable set), by graph.
    std::unordered_map<const graph::Graph *, Arrangeable> graphDone_;
    /// The bodies whose walk is under way, for the recursion the walk states as "may not end".
    std::unordered_set<const graph::Graph *> graphActive_;
};

} // namespace

Arrangeable operatorArrangeable(camel::ops::OperId oper) { return termsOfOperator(oper); }

Arrangeable nodeArrangeable(const graph::GraphView &view, NodeId node, ReadLog &log) {
    ArrangeWalk walk{log};
    return walk.at(view, node);
}

bool nodeIsStatement(const graph::GraphView &view, NodeId node) {
    const graph::NodeKind kind = view.kindOf(static_cast<graph::NodeRef>(node));
    if (kind == graph::NodeKind::Gate || kind == graph::NodeKind::Call ||
        kind == graph::NodeKind::Func) {
        return false;
    }
    ReadLog log;
    const Arrangeable terms = nodeArrangeable(view, node, log);
    return !(terms.pure && terms.noExternalEffect && terms.noAccessToWrittenResource);
}

bool nodeRunsForItsEffect(const graph::GraphView &view, NodeId node, camel::ops::OperId oper) {
    const graph::NodeKind kind = view.kindOf(static_cast<graph::NodeRef>(node));
    if (kind == graph::NodeKind::Oper) {
        // The operator's own effect (`Undeclared` is read as effectful, design principles 3.3)
        // together with "a pass may not compute it ahead of time" (`mayBeRecomputed`): a pure
        // operator a pass may not fold (a rule's value, an `analysis`) is left out, because its
        // running is the value it writes and a value nobody reads is not a running.
        const auto &table = camel::core::OperatorTable::instance();
        return table.effectOf(oper) != camel::core::sem::Effect::Pure &&
               !table.mayBeRecomputed(oper);
    }
    if (kind == graph::NodeKind::Call || kind == graph::NodeKind::Func) {
        return true;
    }
    // Every other kind answers by what its own regions hold: a loop with an effect in its body, a
    // branch whose arm writes, an each whose round does. A value, a port, a binding and a gate own
    // no region and answer false. This is `nodeIsStatement` (the effect terms of
    // `core.arrangeable`), not a second list of kinds.
    return nodeIsStatement(view, node);
}

bool nodeIsFreelyArrangeable(const graph::Graph &graph, NodeId node) {
    // A node the graph's own face does not have -- a merge, a place that was removed -- is
    // not a node this fact can be asked about: the store rejects an anchor whose node the view does
    // not contain (`checkAnchors`), because "no such node" is a caller's mistake and not a fact.
    // The answer a placement decision gets is "not freely arrangeable", which is where a node a
    // pass cannot place belongs.
    if (!runtime::graphViewOf(graph)->contains(static_cast<graph::NodeRef>(node))) {
        return false;
    }
    Store *store = storeHolding(graph);
    if (store == nullptr) {
        return false;
    }
    return store->obtain<Arrangeable>(arrangeableKind(), Anchor{&graph, node})->all();
}

namespace {

/// The store that can answer about `node` of `graph`, or nullptr when none can. A node the graph's
/// own face does not have -- a merge, a reference to a place that was removed -- is not one a fact
/// is anchored on: the store rejects such an anchor (`checkAnchors`), because "no such node" is a
/// caller's mistake and not a fact. A graph no store was told about has no answers at all
/// (`storeHolding`), and a reader that asked anyway would be inventing one.
Store *storeForNode(const graph::Graph &graph, NodeId node) {
    if (!runtime::graphViewOf(graph)->contains(static_cast<graph::NodeRef>(node))) {
        return nullptr;
    }
    return storeHolding(graph);
}

} // namespace

std::optional<camel::runtime::fact::TensorShape> shapeOf(const graph::Graph &graph, NodeId node) {
    Store *store = storeForNode(graph, node);
    if (store == nullptr) {
        return std::nullopt;
    }
    const std::shared_ptr<const camel::runtime::fact::TensorShape> value =
        store->obtain<camel::runtime::fact::TensorShape>(shapeKind(), Anchor{&graph, node});
    if (value == nullptr) {
        return std::nullopt;
    }
    // A copy: the caller keeps an answer, not the store's entry (which the next read may drop).
    return *value;
}

int permissionsOf(const graph::Graph &graph, NodeId node) {
    Store *store = storeForNode(graph, node);
    if (store == nullptr) {
        return 0;
    }
    const std::shared_ptr<const int> mask =
        store->obtain<int>(permissionsKind(), Anchor{&graph, node});
    return mask != nullptr ? *mask : 0;
}

std::optional<camel::runtime::fact::NodeInstance>
instanceAt(const graph::Graph &graph, NodeId node) {
    Store *store = storeForNode(graph, node);
    if (store == nullptr) {
        return std::nullopt;
    }
    const std::shared_ptr<const camel::runtime::fact::NodeInstance> value =
        store->obtain<camel::runtime::fact::NodeInstance>(instanceKind(), Anchor{&graph, node});
    if (value == nullptr) {
        return std::nullopt;
    }
    return *value;
}

std::string toString(const Arrangeable &arrangeable) {
    if (arrangeable.all()) {
        return "freely arrangeable";
    }
    std::string out;
    const auto add = [&out](bool holds, std::string_view why) {
        if (holds) {
            return;
        }
        if (!out.empty()) {
            out += ", ";
        }
        out += std::string(why);
    };
    add(arrangeable.pure, "not pure");
    add(arrangeable.noExternalEffect, "external effect");
    add(arrangeable.cannotFault, "may fault");
    add(arrangeable.terminates, "may not terminate");
    add(arrangeable.noAccessToWrittenResource, "reads a resource a write reaches");
    return out;
}

CAMEL_FACT_KIND(
    camel::facts, arrangeableKind,
    ::camel::facts::registerKind<Arrangeable>(::camel::facts::Kind<Arrangeable>{
        .key        = "core.arrangeable",
        .owner      = "core",
        .version    = 1,
        .cls        = Class::Derived,
        .scope      = Scope::Node,
        .dependence = Dependence::Reported,
        .monotone   = false,
        .compute    = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                         ReadLog &log) -> std::optional<Arrangeable> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node == kWholeGraph || !graphs.view) {
                return std::nullopt;
            }
            const graph::GraphView *view = graphs.view(*anchors[0].graph);
            if (view == nullptr) {
                return std::nullopt;
            }
            // The graph itself, not only its view: a call node is answered from the callee's own
            // facts, which the owner's `GraphAccess::callee` names (`ArrangeWalk`).
            ArrangeWalk walk{log, &graphs, anchors[0].graph};
            return walk.atGraph(anchors[0].graph, *view, anchors[0].node);
        },
        // The answer for a union of places is the conjunction of the answers for the parts: a
        // place is freely arrangeable when every place it is made of is. Adding nodes can turn
        // the answer false (an effect written into an arm), so the kind is not monotone.
        .merge = [](const Arrangeable &left, const Arrangeable &right)
            -> std::optional<Arrangeable> { return andTerms(left, right); },
        .print     = [](const Arrangeable &arrangeable) { return toString(arrangeable); },
        .anchorsIn = {},
    }));

CAMEL_FACT_KIND(
    camel::facts, calleeArrangeableKind,
    ::camel::facts::registerKind<Arrangeable>(::camel::facts::Kind<Arrangeable>{
        .key        = "core.calleeArrangeable",
        .owner      = "core",
        .version    = 1,
        .cls        = Class::Derived,
        .scope      = Scope::Graph,
        .dependence = Dependence::Reported,
        .monotone   = false,
        .compute    = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                         ReadLog &log) -> std::optional<Arrangeable> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node != kWholeGraph || !graphs.view ||
                graphs.view(*anchors[0].graph) == nullptr) {
                return std::nullopt;
            }
            // The same walk and the same function a call site reads for a callee body: a unit's
            // graph record keeps this answer and the read side returns it verbatim (a unit's
            // record).
            ArrangeWalk walk{log, &graphs, anchors[0].graph};
            return walk.calleeTermsOf(anchors[0].graph);
        },
        .merge = [](const Arrangeable &left, const Arrangeable &right)
            -> std::optional<Arrangeable> { return andTerms(left, right); },
        .print     = [](const Arrangeable &arrangeable) { return toString(arrangeable); },
        .anchorsIn = {},
    }));

/// The `calleeTerms` answer for the body `body`, through the store that holds it. A graph no store
/// holds has no answer: all five terms false, the conservative reading.
Arrangeable calleeArrangeable(const graph::Graph &body) {
    Store *store = storeHolding(body);
    if (store == nullptr) {
        return Arrangeable{};
    }
    const auto terms =
        store->obtain<Arrangeable>(calleeArrangeableKind(), Anchor{&body, kWholeGraph});
    return terms != nullptr ? *terms : Arrangeable{};
}

} // namespace camel::facts
