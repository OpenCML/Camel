// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY checks of the graph facts (see facts.h).
 */

#include "facts.h"

#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/base.h"
#include "camel/execute/pass/registration.h"
#include "camel/facts/core_kinds.h"
#include "camel/facts/facts.h"
#include "camel/facts/range.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/graph/graph_view.h"
#include "execute/camel_pass.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace camel::runtime;
using namespace camel::facts;

/// The kinds of this test, of the owner `facttest`, registered once per process.
struct TestKinds {
    KindId kind, nodecl, target, content, pair;
};

/// The kind of node a node is, as an int: a value any node has.
std::optional<int> nodeKind(
    std::span<const Anchor> anchors, const GraphAccess &, ReadLog &) {
    const auto *graph = dynamic_cast<const GCGraph *>(anchors[0].graph);
    if (graph == nullptr || anchors[0].node == kWholeGraph) {
        return std::nullopt;
    }
    return static_cast<int>(graph->node(anchors[0].node)->kind);
}

std::string printInt(const int &value) { return std::to_string(value); }

const TestKinds &testKinds() {
    static const TestKinds kinds = [] {
        TestKinds k{};
        k.kind = registerKind<int>(Kind<int>{
            .key               = "facttest.kind",
            .owner             = "facttest",
            .scope             = Scope::Node,
            .dependence        = Dependence::Anchors,
            .readsDeclarations = true,
            .compute           = nodeKind,
            .print             = printInt,
        });
        k.nodecl = registerKind<int>(Kind<int>{
            .key               = "facttest.nodecl",
            .owner             = "facttest",
            .scope             = Scope::Node,
            .dependence        = Dependence::Anchors,
            .readsDeclarations = false,
            .compute           = nodeKind,
            .print             = printInt,
        });
        k.target = registerKind<int>(Kind<int>{
            .key   = "facttest.target",
            .owner = "facttest",
            .cls   = Class::Target,
            .scope = Scope::Node,
            .print = printInt,
        });
        k.content = registerKind<int>(Kind<int>{
            .key     = "facttest.content",
            .owner   = "facttest",
            .cls     = Class::Content,
            .scope   = Scope::Graph,
            .compute =
                [](std::span<const Anchor> anchors, const GraphAccess &, ReadLog &)
                -> std::optional<int> {
                const auto *graph = dynamic_cast<const GCGraph *>(anchors[0].graph);
                return graph ? std::optional<int>(static_cast<int>(graph->nodeCount()))
                             : std::nullopt;
            },
            .print = printInt,
        });
        k.pair = registerKind<std::string>(Kind<std::string>{
            .key        = "facttest.pair",
            .owner      = "facttest",
            .scope      = Scope::CrossGraph,
            .dependence = Dependence::Anchors,
            .print      = [](const std::string &s) { return s; },
        });
        return k;
    }();
    return kinds;
}

/// Runs `body` and prints `FACTS <check> accepted` or `... rejected: <why>`.
template <typename Body> void attempt(std::ostream &os, std::string_view check, Body &&body) {
    try {
        body();
        os << "FACTS " << check << " accepted\n";
    } catch (const std::invalid_argument &e) {
        os << "FACTS " << check << " rejected: " << e.what() << "\n";
    }
}

GCGraph *named(const Program &program, GCGraph *root, std::string_view name) {
    for (auto *graph : collectReachableGraphs(program, root)) {
        if (graph->name() == name) {
            return graph;
        }
    }
    throw std::runtime_error(std::format("test::facts needs a graph named '{}'", name));
}

/// `FACTS <check> <status>` for the fact of `kind` at `anchors`.
void probe(
    std::ostream &os, Store &store, std::string_view check, KindId kind,
    std::vector<Anchor> anchors, uint64_t target = 0) {
    os << "FACTS " << check << " " << statusName(store.probe(kind, anchors, target)) << "\n";
}

} // namespace

const Function *FactsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph        = program->root();
    const TestKinds &k = testKinds();
    Store &store       = context_->factsStore();

    auto *root = graph;
    auto *main = named(*program, root, "main");
    auto *f    = named(*program, root, "f");
    const GraphId initialMainId        = main->id();
    const GraphId initialFId           = f->id();
    const GraphId initialRootId        = root->id();
    const uint64_t initialMainRevision = main->revision();
    const uint64_t initialFRevision    = f->revision();
    const uint64_t initialRootRevision = root->revision();

    // ---- Storing and reading --------------------------------------------------------------
    store.put<int>(k.kind, Anchor{main, 0}, 11);
    os << "FACTS get " << *store.get<int>(k.kind, Anchor{main, 0}) << "\n";
    attempt(os, "get_as_another_type", [&] {
        (void)store.get<double>(k.kind, Anchor{main, 0});
    });
    attempt(os, "node_fact_on_a_graph", [&] {
        store.put<int>(k.kind, Anchor{main, kWholeGraph}, 1);
    });
    attempt(os, "node_out_of_range", [&] {
        store.put<int>(k.kind, Anchor{main, 60000}, 1);
    });
    attempt(os, "store_graph_content", [&] {
        store.put<int>(k.content, Anchor{main, kWholeGraph}, 1);
    });
    const auto content = store.obtain<int>(k.content, Anchor{main, kWholeGraph});
    os << "FACTS content "
       << (content && *content == static_cast<int>(main->nodeCount()) ? "is the graph's" : "differs")
       << "\n";
    attempt(os, "target_without_hash", [&] {
        store.put<int>(k.target, Anchor{main, 0}, 1);
    });
    store.put<int>(k.target, Anchor{main, 0}, 5, /*targetHash=*/7);
    probe(os, store, "target_same", k.target, {Anchor{main, 0}}, 7);
    probe(os, store, "target_other", k.target, {Anchor{main, 0}}, 8);
    store.put<std::string>(
        k.pair,
        std::vector<Anchor>{Anchor{main, 0}, Anchor{f, kWholeGraph}},
        "main.0 ~ f");
    probe(os, store, "cross_graph", k.pair, {Anchor{main, 0}, Anchor{f, kWholeGraph}});
    probe(
        os,
        store,
        "cross_graph_other_anchors",
        k.pair,
        {Anchor{main, 1}, Anchor{f, kWholeGraph}});

    // The validator recomputes and compares.
    store.put<int>(k.kind, Anchor{main, 1}, 999);
    const auto wrong = store.verify(k.kind, std::vector<Anchor>{Anchor{main, 1}});
    os << "FACTS verify_wrong " << (wrong ? (*wrong ? "equal" : "differs") : "none") << "\n";
    (void)store.obtain<int>(k.kind, Anchor{main, 2});
    const auto right = store.verify(k.kind, std::vector<Anchor>{Anchor{main, 2}});
    os << "FACTS verify_right " << (right ? (*right ? "equal" : "differs") : "none") << "\n";

    // ---- A commit that asks to edit main and changes nothing ------------------------------
    store.put<int>(k.kind, Anchor{root, 0}, 1);
    (void)store.obtain<int>(k.kind, Anchor{f, 0});
    {
        RuntimeGraphDraftSession session(context_, program);
        (void)session.edit(main).edit();
        program    = session.commit();
        auto *same = program->root();
        os << "FACTS unchanged_revision_main "
           << (named(*program, same, "main")->revision() == initialMainRevision ? "kept" : "new")
           << "\n";
        context_->collectRuntimeGraphs();
        probe(
            os,
            store,
            "unchanged_main",
            k.kind,
            {Anchor{named(*program, same, "main"), 0}});
        root = same;
        main = named(*program, root, "main");
        f    = named(*program, root, "f");
    }

    // ---- A commit that changes main only (one unused constant more) -----------------------
    RuntimeGraphDraftSession session(context_, program);
    (void)session.edit(main).edit().materializeStaticValue(
        camel::core::rtdata::toSlot<int64_t>(7), camel::core::type::Type::Int64());
    const camel::runtime::Program *program2 = session.commit();
    auto *root2                             = program2->root();
    auto *main2                             = named(*program2, root2, "main");
    auto *f2                                = named(*program2, root2, "f");
    os << "FACTS id_main " << (main2->id() == initialMainId ? "kept" : "new") << "\n";
    os << "FACTS id_f " << (f2->id() == initialFId ? "kept" : "new") << "\n";
    os << "FACTS id_root " << (root2->id() == initialRootId ? "kept" : "new") << "\n";
    os << "FACTS revision_main "
       << (main2->revision() == initialMainRevision ? "kept" : "new") << "\n";
    os << "FACTS revision_f " << (f2->revision() == initialFRevision ? "kept" : "new")
       << "\n";
    os << "FACTS revision_root "
       << (root2->revision() == initialRootRevision ? "kept" : "new") << "\n";
    context_->collectRuntimeGraphs();
    probe(os, store, "after_commit_main", k.kind, {Anchor{main2, 0}});
    probe(os, store, "after_commit_root", k.kind, {Anchor{root2, 0}});
    probe(os, store, "after_commit_f", k.kind, {Anchor{f2, 0}});
    probe(
        os,
        store,
        "after_commit_cross_graph",
        k.pair,
        {Anchor{main2, 0}, Anchor{f2, kWholeGraph}});

    // ---- A new operator declaration -------------------------------------------------------
    (void)store.obtain<int>(k.kind, Anchor{f2, 0});
    (void)store.obtain<int>(k.nodecl, Anchor{f2, 0});
    namespace sem = camel::core::sem;
    camel::core::OperatorTable::instance().declareSemantics(
        "facttest:op",
        sem::OperatorSemantics{
            .key = sem::OperatorKey::of("facttest:op", 1, 0),
            .numeric =
                sem::NumericSemantics{
                    .cls         = sem::NumericClass::CorrectlyRounded,
                    .compute     = camel::core::type::TypeCode::Float32,
                    .sensitiveTo = sem::kReassociate | sem::kFiniteMath,
                    .algorithm   = "a test operator",
                },
        });
    probe(os, store, "after_declaration_reads_declarations", k.kind, {Anchor{f2, 0}});
    probe(os, store, "after_declaration_reads_none", k.nodecl, {Anchor{f2, 0}});

    // ---- Dropping ---------------------------------------------------------------------------
    (void)store.obtain<int>(k.kind, Anchor{f2, 1});
    store.invalidate(k.kind, std::vector<Anchor>{Anchor{f2, 1}});
    probe(os, store, "invalidated", k.kind, {Anchor{f2, 1}});
    (void)store.obtain<int>(k.kind, Anchor{f2, 1});
    store.invalidateGraph(f2);
    probe(os, store, "invalidated_graph", k.kind, {Anchor{f2, 1}});

    // ---- A fact on a graph a later commit did not change --------------------------------
    store.put<int>(k.kind, Anchor{f2, 0}, 4242);
    {
        RuntimeGraphDraftSession later(context_, program2);
        (void)later.edit(main2).edit().materializeStaticValue(
            camel::core::rtdata::toSlot<int64_t>(9),
            camel::core::type::Type::Int64());
        const camel::runtime::Program *program3 = later.commit();
        auto *root3                             = program3->root();
        auto *f3                                = named(*program3, root3, "f");
        auto *main3                             = named(*program3, root3, "main");
        os << "FACTS two_commits_f_id " << (f3->id() == f2->id() ? "kept" : "new") << "\n";
        os << "FACTS two_commits_f_revision "
           << (f3->revision() == f2->revision() ? "kept" : "new") << "\n";
        os << "FACTS two_commits_main_revision "
           << (main3->revision() == main2->revision() ? "kept" : "new") << "\n";
        probe(os, store, "two_commits_f", k.kind, {Anchor{f3, 0}});
        probe(os, store, "two_commits_same_program_f", k.kind, {Anchor{f2, 0}});
    }

    // ---- An owner with no function binding: the effect and resource walks read the graph access
    // alone, so the computations still answer and no null binding is dereferenced.
    auto unboundAccess              = store.access();
    unboundAccess.functionBinding   = {};
    unboundAccess.references        = {};
    const std::shared_ptr<Store> unboundOwner = Store::create(unboundAccess);
    Store &unbound                            = *unboundOwner;
    // An owner with no callee answer either: a call whose callee cannot be resolved is read by
    // `effectwalk::of` with no graph, and an empty summary would say the call has no effect, no
    // fault and is known to end. It is unknown instead: an external effect, a write of state, a
    // possible fault and a run that may not end.
    auto noCalleeAccess            = unboundAccess;
    noCalleeAccess.callee          = {};
    noCalleeAccess.functionBinding = {};
    const std::shared_ptr<Store> noCalleeOwner = Store::create(noCalleeAccess);
    const auto unboundEffects                  = noCalleeOwner->obtain<camel::runtime::EffectSummary>(
        camel::facts::effectsKind(),
        Anchor{main2, kWholeGraph});
    os << "FACTS null_binding effects " << (unboundEffects ? "present" : "absent");
    if (unboundEffects) {
        os << " external=" << (unboundEffects->external ? 1 : 0)
           << " writes=" << (unboundEffects->writesVariables ? 1 : 0)
           << " may_fault=" << (unboundEffects->mayFault ? 1 : 0)
           << " may_not_terminate=" << (unboundEffects->mayNotTerminate ? 1 : 0);
    }
    os << "\n";
    bool threw = false;
    try {
        camel::facts::computeAll(
            unbound,
            *main2,
            main2->view(),
            std::vector<KindId>{
                camel::facts::effectsKind(), camel::facts::resourcesKind()});
    } catch (const std::exception &) {
        threw = true;
    }
    os << "FACTS null_binding compute_all "
       << (threw ? std::string("threw") : std::to_string(unbound.size())) << "\n";

    const Counts c = store.counts();
    os << std::format(
        "FACTS counts puts={} hits={} misses={} stale={} revalidated={} computed={}\n",
        c.puts, c.hits, c.misses, c.stale, c.revalidated, c.computed);
    return passResultFunction(program2);
}

// ---- Anchors closure: a callee graph changes, its caller's fact goes stale ------------------

const Function *FactClosureTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    const TestKinds &k = testKinds();
    Store &store       = context_->factsStore();
    auto *root         = program->root();
    auto *main         = named(*program, root, "main");
    auto *f            = named(*program, root, "f");

    (void)store.obtain<int>(k.kind, Anchor{main, 0});
    (void)store.obtain<int>(k.kind, Anchor{f, 0});
    probe(os, store, "closure_before_main", k.kind, {Anchor{main, 0}});
    const uint64_t mainRevision = main->revision();
    const uint64_t fRevision    = f->revision();
    // The stamp of an Anchors fact holds the closure of its graph: every graph that graph reaches
    // at any depth, by identity and revision. Read it from the stored fact: the caller's own
    // revision does not name the callee, and a commit that changes f replaces both objects, so a
    // probe on the new objects cannot show the closure either.
    const std::uint64_t fIdentity =
        std::uint64_t(camel::runtime::toValue(camel::runtime::graphIdentity(*f)));
    bool stampReadsF = false;
    store.forEach([&](const StoredFact &fact) {
        if (fact.kind != k.kind || fact.anchors.size() != 1 ||
            fact.anchors[0].graph != static_cast<const camel::graph::Graph *>(main) ||
            fact.anchors[0].node != 0) {
            return;
        }
        for (const VersionMark &mark : fact.versions) {
            if (mark.identity == fIdentity && mark.revision == fRevision) {
                stampReadsF = true;
            }
        }
    });
    os << "FACTS closure_reads_f " << (stampReadsF ? "yes" : "no") << "\n";

    RuntimeGraphDraftSession session(context_, program);
    (void)session.edit(f).edit().materializeStaticValue(
        camel::core::rtdata::toSlot<int64_t>(7), camel::core::type::Type::Int64());
    const camel::runtime::Program *changed = session.commit();
    auto *changedRoot                      = changed->root();
    auto *changedMain                      = named(*changed, changedRoot, "main");
    auto *changedF                         = named(*changed, changedRoot, "f");
    os << "FACTS closure_main_revision "
       << (changedMain->revision() == mainRevision ? "kept" : "new") << "\n";
    os << "FACTS closure_f_revision "
       << (changedF->revision() == fRevision ? "kept" : "new") << "\n";
    context_->collectRuntimeGraphs();
    probe(os, store, "closure_main", k.kind, {Anchor{changedMain, 0}});
    probe(os, store, "closure_f", k.kind, {Anchor{changedF, 0}});
    return passResultFunction(changed);
}

// ---- Seed and check: facts across other passes ----------------------------------------------

namespace {

/// The graphs of the program of `root`, by GraphId.
std::unordered_map<GraphId, GCGraph *> graphsById(const Program &program, GCGraph *root) {
    std::unordered_map<GraphId, GCGraph *> byId;
    for (auto *graph : collectReachableGraphs(program, root)) {
        byId.emplace(graph->id(), graph);
    }
    return byId;
}

/// Prints the revision of every graph of the program of `root`.
void printRevisions(
    std::ostream &os, const Program &program, GCGraph *root, std::string_view prefix) {
    const auto byId = graphsById(program, root);
    for (auto *graph : collectReachableGraphs(program, root)) {
        if (byId.at(graph->id()) != graph) {
            continue;
        }
        os << std::format("FACTS {} revision {} {}\n", prefix, graph->name(), graph->revision());
    }
}

std::set<Store *> storesOf(const Program &program, GCGraph *root) {
    std::set<Store *> stores;
    for (auto *graph : collectReachableGraphs(program, root)) {
        if (Store *store = storeHolding(*graph)) {
            stores.insert(store);
        }
    }
    return stores;
}

/// One fact the seed pass stored: the kind, the GraphId and node of each anchor, and the target
/// hash. The seed names the core kinds it computes, and computing them keeps the facts they read
/// (core.arrangeable, core.calls, core.constant, core.controlRegions, core.sequenceUse,
/// core.targets): those are seeded facts too. The shared store holds more by the time the check
/// reads it -- facts about graph objects a pass has replaced, graphs it has dropped, and facts a
/// pass stored itself -- and the check asks only about the facts the seed left.
struct SeededFact {
    KindId kind = kNoKind;
    std::vector<std::pair<GraphId, NodeId>> anchors;
    std::uint64_t target = 0;
};

std::vector<SeededFact> &seededFacts() {
    static std::vector<SeededFact> facts;
    return facts;
}

/// Where a seeded fact stands against the program now: the store that holds its graph, its anchors
/// on the graphs the program has now (the graph of the same GraphId), and whether every node it
/// names still exists. `graphs` is false when the program no longer has one of the graphs. A graph
/// a rewrite changed is a new graph object (facts.cpp#sameAnchors matches the object, not the
/// identity): the fact the seed stored is about the old object, and the new graph holds none of
/// the seed's facts unless something computed them again.
struct Placed {
    Store *store        = nullptr;
    std::vector<Anchor> anchors;
    bool graphs         = true;
    bool present        = true;
};

Placed placedNow(
    const SeededFact &fact, const std::unordered_map<GraphId, GCGraph *> &byId) {
    Placed placed;
    for (const auto &[id, node] : fact.anchors) {
        const auto it = byId.find(id);
        if (it == byId.end()) {
            placed.graphs = false;
            return placed;
        }
        placed.anchors.push_back(Anchor{it->second, node});
        if (node != kWholeGraph && !it->second->view().contains(node)) {
            placed.present = false;
        }
    }
    if (placed.anchors.empty()) {
        placed.graphs = false;
        return placed;
    }
    placed.store = storeHolding(*placed.anchors[0].graph);
    return placed;
}

struct Tally {
    size_t valid = 0, revalidated = 0, stale = 0, gone = 0;
};

/// The tallies of a scan of the seeded facts: per graph and per kind. `gone` counts the seeded
/// facts the program cannot answer now: its graph is gone, or the node it names, or the store holds
/// no fact for the anchor the program has (a fact the store did not carry to the graph the program
/// has now, or a kind that holds no fact for that node now).
struct Scan {
    std::map<std::string, Tally> perGraph;
    std::map<std::pair<std::string, std::string>, Tally> perKind;
    size_t gone = 0;
};

/// Reads every seeded fact against the program of `root` and prints the tallies of what the reads
/// find: valid, revalidated (a revision moved, what the computation reported did not), stale (the
/// stamp no longer matches: a consumer computes it again) and gone (no fact for the program now).
Scan tally(std::ostream &os, const Program &program, GCGraph *root, std::string_view prefix) {
    const auto byId = graphsById(program, root);
    Scan scan;
    for (const SeededFact &fact : seededFacts()) {
        const Placed placed = placedNow(fact, byId);
        if (!placed.graphs || placed.store == nullptr) {
            ++scan.gone;
            continue;
        }
        const auto *anchoredGraph = dynamic_cast<const GCGraph *>(placed.anchors.at(0).graph);
        const std::string graphName =
            anchoredGraph != nullptr ? anchoredGraph->name() : std::string("?");
        const std::string kindName              = kindInfo(fact.kind).key;
        Tally &t                                = scan.perGraph[graphName];
        Tally &k                                = scan.perKind[{graphName, kindName}];
        const auto bump                         = [&](size_t Tally::*field) {
            ++(t.*field);
            ++(k.*field);
        };
        if (!placed.present) {
            bump(&Tally::gone);
            ++scan.gone;
            continue;
        }
        switch (placed.store->probe(fact.kind, placed.anchors, fact.target)) {
        case Status::Valid:
            bump(&Tally::valid);
            break;
        case Status::Revalidated:
            bump(&Tally::revalidated);
            break;
        case Status::Stale:
            bump(&Tally::stale);
            break;
        default:
            bump(&Tally::gone);
            ++scan.gone;
            break;
        }
    }
    for (const auto &[name, t] : scan.perGraph) {
        os << std::format(
            "FACTS {} {} valid={} revalidated={} stale={} gone={}\n",
            prefix, name, t.valid, t.revalidated, t.stale, t.gone);
    }
    for (const auto &[key, t] : scan.perKind) {
        os << std::format(
            "FACTS {} kind {} {} valid={} revalidated={} stale={} gone={}\n",
            prefix, key.first, key.second, t.valid, t.revalidated, t.stale, t.gone);
    }
    return scan;
}

const std::vector<KindId> &seededKinds() {
    static const std::vector<KindId> kinds{
        camel::facts::effectsKind(),
        camel::facts::nodeEffectsKind(),
        camel::facts::regionEffectsKind(),
        camel::facts::operatorEffectsKind(),
        camel::facts::loopDomainKind(),
        camel::facts::resourcesKind(),
        camel::facts::portNeedsWholeSequenceKind(),
        camel::facts::shapeKind(),
        camel::facts::instanceKind(),
        camel::facts::reorderKind(),
        camel::facts::rangeKind()};
    return kinds;
}

/// Computes every seeded core fact for every graph the program reaches.
void seedCore(const Program &program) {
    const auto &kinds = seededKinds();
    for (auto *graph : collectReachableGraphs(program)) {
        Store *store = storeHolding(*graph);
        if (store == nullptr || graph == nullptr) {
            continue;
        }
        for (const KindId kind : kinds) {
            const KindInfo &info = kindInfo(kind);
            if (info.cls == Class::Target || info.cls == Class::Content) {
                continue;
            }
            try {
                if (kind == camel::facts::nodeEffectsKind() ||
                    kind == camel::facts::regionEffectsKind() ||
                    kind == camel::facts::operatorEffectsKind()) {
                    for (const camel::graph::NodeRef ref : graph->view().nodes()) {
                        const Anchor anchor{graph, ref};
                        (void)store->obtainValue(kind, std::span<const Anchor>(&anchor, 1));
                    }
                } else {
                    const std::vector<KindId> one{kind};
                    camel::facts::computeAll(*store, *graph, graph->view(), one);
                }
            } catch (const std::exception &) {
                // A kind that refuses this graph has no fact on it; the other kinds still seed.
            }
        }
    }
}

} // namespace

const Function *FactLoadRulesTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    const auto &table     = camel::core::OperatorTable::instance();
    const uint64_t before = table.declarationEpoch();
    std::string problem;
    camel::execute::registerCamelPass(context_, "rules", "simplify", problem);
    os << std::format(
        "FACTS rules_loaded epoch {} -> {} problem={}\n",
        before,
        table.declarationEpoch(),
        problem.empty() ? 0 : 1);
    return passResultFunction(program);
}

const Function *FactSeedTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    seedCore(*program);
    // Record the facts the seed left for the check: every stored fact, the kinds the seed named
    // and the kinds computing them kept. The shared store is not only these by the time the check
    // reads it (a pass replaces graphs, drops graphs and stores facts of its own), so the check
    // asks about this record and not about whatever the store holds then.
    seededFacts().clear();
    std::map<std::string, size_t> perGraph;
    for (Store *store : storesOf(*program, program->root())) {
        store->forEach([&](const StoredFact &fact) {
            SeededFact seeded;
            seeded.kind   = fact.kind;
            seeded.target = fact.target;
            for (const Anchor &anchor : fact.anchors) {
                const auto *graph = dynamic_cast<const GCGraph *>(anchor.graph);
                seeded.anchors.emplace_back(
                    graph != nullptr ? graph->id() : kInvalidGraphId, anchor.node);
            }
            seededFacts().push_back(std::move(seeded));
        });
    }
    std::map<std::string, size_t> perKind;
    const auto byId = graphsById(*program, program->root());
    for (const SeededFact &fact : seededFacts()) {
        ++perKind[kindInfo(fact.kind).key];
        const Placed placed = placedNow(fact, byId);
        if (placed.anchors.empty()) {
            continue;
        }
        const auto *graph = dynamic_cast<const GCGraph *>(placed.anchors[0].graph);
        if (graph != nullptr) {
            ++perGraph[graph->name()];
        }
    }
    for (const auto &[kind, n] : perKind) {
        os << "FACTS seeded " << kind << " " << n << "\n";
    }
    for (const auto &[name, n] : perGraph) {
        os << "FACTS seeded graph " << name << " " << n << "\n";
    }
    os << std::format(
        "FACTS epoch seed={}\n", camel::core::OperatorTable::instance().declarationEpoch());
    printRevisions(os, *program, program->root(), "seed");
    return passResultFunction(program);
}

const Function *FactCheckTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph = program->root();
    os << std::format(
        "FACTS epoch check={}\n", camel::core::OperatorTable::instance().declarationEpoch());
    context_->collectRuntimeGraphs();
    const Scan scan = tally(os, *program, graph, "graph");
    os << "FACTS gone " << scan.gone << "\n";
    printRevisions(os, *program, graph, "check");

    std::map<std::string, size_t> validBefore;
    for (const auto &[key, t] : scan.perKind) {
        validBefore[key.second] += t.valid + t.revalidated;
    }
    std::map<Store *, Counts> before;
    for (Store *store : storesOf(*program, graph)) {
        before[store] = store->counts();
    }
    const auto started = std::chrono::steady_clock::now();
    const auto byId   = graphsById(*program, graph);
    seedCore(*program);
    // Compute again every seeded fact the program can still answer: the kinds the seed names on
    // every graph, the recorded facts whose graph and node the program still has (the kinds
    // computing the seed's kinds kept, and any node `seedCore` did not reach).
    for (const SeededFact &fact : seededFacts()) {
        const Placed placed = placedNow(fact, byId);
        if (!placed.graphs || !placed.present || placed.store == nullptr) {
            continue;
        }
        try {
            (void)placed.store->obtainValue(fact.kind, placed.anchors, fact.target);
        } catch (const std::exception &) {
            // A kind that refuses this anchor has no fact on it; the fact stays unreadable.
        }
    }
    const std::chrono::duration<double, std::micro> elapsed =
        std::chrono::steady_clock::now() - started;
    size_t computed = 0, puts = 0;
    for (Store *store : storesOf(*program, graph)) {
        const Counts after = store->counts();
        const Counts was   = before.count(store) ? before.at(store) : Counts{};
        computed += after.computed - was.computed;
        puts += after.puts - was.puts;
    }
    os << "FACTS recomputed " << computed << "\n";
    os << std::format(
        "FACTS recompute us={:.1f} calls={} stored={}\n", elapsed.count(), computed, puts);

    // Every seeded fact the program can still answer must read valid now: what the tally found
    // stale was computed again above, and a fact whose graph or node is gone, or whose kind holds
    // no fact for what the graph has now, is gone (there is nothing a consumer can read). This is
    // the no-silent-staleness check for the facts the seed left behind.
    size_t equal = 0, differ = 0;
    size_t afterValid = 0, afterStale = 0, afterGone = 0;
    std::map<std::string, size_t> validAfter;
    for (const SeededFact &fact : seededFacts()) {
        const Placed placed = placedNow(fact, byId);
        if (!placed.graphs || placed.store == nullptr) {
            ++afterGone;
            continue;
        }
        const auto *anchoredGraph = dynamic_cast<const GCGraph *>(placed.anchors.at(0).graph);
        const std::string graphName =
            anchoredGraph != nullptr ? anchoredGraph->name() : std::string("?");
        const std::string kindName = kindInfo(fact.kind).key;
        const NodeId node          = fact.anchors.at(0).second;
        if (!placed.present) {
            ++afterGone;
            continue;
        }
        switch (placed.store->probe(fact.kind, placed.anchors, fact.target)) {
        case Status::Valid:
        case Status::Revalidated:
            ++afterValid;
            ++validAfter[kindName];
            break;
        case Status::Stale:
            ++afterStale;
            os << std::format("FACTS after stale {} {} {}\n", graphName, kindName, node);
            break;
        default:
            ++afterGone;
            os << std::format("FACTS after gone {} {} {}\n", graphName, kindName, node);
            break;
        }
        if (const auto same = placed.store->verify(fact.kind, placed.anchors)) {
            ++(*same ? equal : differ);
        }
    }
    os << std::format(
        "FACTS after recompute valid={} stale={} gone={}\n", afterValid, afterStale, afterGone);
    for (const auto &[kind, n] : validAfter) {
        const size_t had = validBefore.count(kind) ? validBefore.at(kind) : 0;
        if (n > had) {
            os << std::format("FACTS recomputed kind {} {}\n", kind, n - had);
        }
    }
    os << std::format("FACTS verify equal={} differ={}\n", equal, differ);
    Counts total;
    for (Store *store : storesOf(*program, graph)) {
        const Counts c = store->counts();
        total.puts += c.puts;
        total.hits += c.hits;
        total.misses += c.misses;
        total.stale += c.stale;
        total.revalidated += c.revalidated;
        total.computed += c.computed;
    }
    os << std::format(
        "FACTS counts puts={} hits={} misses={} stale={} revalidated={} computed={}\n",
        total.puts, total.hits, total.misses, total.stale, total.revalidated, total.computed);
    return passResultFunction(program);
}

// ---- An upstream constant that changed ------------------------------------------------------

namespace {

/// What the seed half of the pair found: the node whose instance read an integer array constant,
/// and the instance's text before the constant changed.
struct UpstreamSeed {
    GraphId graph = kInvalidGraphId;
    gc_node_ref_t node = kInvalidNodeRef;
    gc_node_ref_t input = kInvalidNodeRef;
    std::string before;
};

std::optional<UpstreamSeed> &upstreamSeed() {
    static std::optional<UpstreamSeed> seed;
    return seed;
}

std::string instanceTextAt(camel::facts::Store &store, GCGraph &graph, gc_node_ref_t node) {
    const camel::facts::Anchor anchor{&graph, static_cast<camel::facts::NodeId>(node)};
    const auto value = store.obtain<camel::runtime::fact::NodeInstance>(
        camel::facts::instanceKind(),
        anchor);
    return value ? value->text : std::string("(no fact)");
}

} // namespace

const Function *FactUpstreamSeedTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    upstreamSeed().reset();
    for (auto *graph : collectReachableGraphs(*program)) {
        camel::facts::Store *store = camel::facts::storeHolding(*graph);
        if (store == nullptr) {
            continue;
        }
        for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            const GCNode *node = graph->node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Oper) {
                continue;
            }
            const std::string before = instanceTextAt(*store, *graph, ref);
            if (before == "(no fact)" || before.empty()) {
                continue;
            }
            std::vector<gc_node_ref_t> inputs;
            for (const auto in : graph->normInputsOf(ref)) {
                inputs.push_back(in);
            }
            for (const auto in : graph->withInputsOf(ref)) {
                inputs.push_back(in);
            }
            for (const gc_node_ref_t in : inputs) {
                const GCNode *constant = graph->node(in);
                if (constant == nullptr || constant->kind != GCNodeKind::Data ||
                    constant->dataIndex >= 0 || constant->dataType() == nullptr ||
                    constant->dataType()->code() != camel::core::type::TypeCode::Array) {
                    continue;
                }
                auto *arrayType = static_cast<camel::core::type::ArrayType *>(
                    const_cast<camel::core::type::Type *>(constant->dataType()));
                const auto code = arrayType->elemTypeCode();
                if (code != camel::core::type::TypeCode::Int32 &&
                    code != camel::core::type::TypeCode::Int64) {
                    continue;
                }
                const auto index = static_cast<size_t>(-constant->dataIndex);
                auto *old        = camel::core::rtdata::fromSlot<::Array *>(graph->staticSlots()[index]);
                if (old == nullptr || old->numel() < 2) {
                    continue;
                }
                // The same integers in the other order: a constant that is another value, in the
                // slot the node already names.
                const size_t n = static_cast<size_t>(old->numel());
                ::Array *other = ::Array::create(camel::core::mm::autoSpace(), arrayType, n);
                for (size_t i = 0; i < n; ++i) {
                    if (code == camel::core::type::TypeCode::Int64) {
                        other->set<int64_t>(i, old->get<int64_t>(n - 1 - i), arrayType);
                    } else {
                        other->set<int32_t>(i, old->get<int32_t>(n - 1 - i), arrayType);
                    }
                }
                RuntimeGraphDraftSession session(context_, program);
                session.edit(graph).edit().setStaticSlot(index, camel::core::rtdata::toSlot(other));
                const camel::runtime::Program *changed = session.commit();
                upstreamSeed() = UpstreamSeed{graph->id(), ref, in, before};
                os << std::format(
                    "FACTS upstream seeded graph={} node={} input={}\n",
                    graph->name(),
                    ref,
                    in);
                return passResultFunction(changed);
            }
        }
    }
    os << "FACTS upstream seeded none\n";
    return passResultFunction(program);
}

const Function *FactUpstreamCheckTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (!upstreamSeed()) {
        os << "FACTS upstream checked none\n";
        return passResultFunction(program);
    }
    context_->collectRuntimeGraphs();
    for (auto *graph : collectReachableGraphs(*program)) {
        if (graph->id() != upstreamSeed()->graph) {
            continue;
        }
        camel::facts::Store *store = camel::facts::storeHolding(*graph);
        if (store == nullptr) {
            continue;
        }
        const camel::facts::Anchor anchor{
            graph,
            static_cast<camel::facts::NodeId>(upstreamSeed()->node)};
        const auto status = store->probe(camel::facts::instanceKind(), anchor);
        const std::string after = instanceTextAt(*store, *graph, upstreamSeed()->node);
        os << std::format(
            "FACTS upstream checked carried={} recomputed_differs={}\n",
            (status == camel::facts::Status::Valid || status == camel::facts::Status::Revalidated)
                ? 1
                : 0,
            after != upstreamSeed()->before ? 1 : 0);
        return passResultFunction(program);
    }
    os << "FACTS upstream checked none\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace

CAMEL_PASS_KERNEL(
    factClosureKernel, kFactClosureTestPass, camel::execute::makePass<FactClosureTestPass>());
CAMEL_PASS_KERNEL(
    factsKernel, kFactsTestPass, camel::execute::makePass<FactsTestPass>());
CAMEL_PASS_KERNEL(
    factLoadRulesKernel,
    kFactLoadRulesTestPass,
    camel::execute::makePass<FactLoadRulesTestPass>());
CAMEL_PASS_KERNEL(
    factSeedKernel, kFactSeedTestPass, camel::execute::makePass<FactSeedTestPass>());
CAMEL_PASS_KERNEL(
    factCheckKernel, kFactCheckTestPass, camel::execute::makePass<FactCheckTestPass>());
CAMEL_PASS_KERNEL(
    factUpstreamSeedKernel,
    kFactUpstreamSeedTestPass,
    camel::execute::makePass<FactUpstreamSeedTestPass>());
CAMEL_PASS_KERNEL(
    factUpstreamCheckKernel,
    kFactUpstreamCheckTestPass,
    camel::execute::makePass<FactUpstreamCheckTestPass>());