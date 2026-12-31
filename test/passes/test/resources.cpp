// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY checks of the resource declarations and their resolution (see resources.h).
 */

#include "resources.h"
#include "camel/core/resource_semantics.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/ref.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/frozen_resource_owner.h"

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using camel::core::OperatorTable;
using namespace camel::core::sem;
namespace rt = camel::runtime;

/// One conflicting pair of nodes of one graph, with whether and how the graph orders it: what the
/// pairwise reading below answers, and what the `RESOURCES order` lines print from.
struct PairwiseOrdering {
    rt::gc_node_ref_t first  = rt::kInvalidNodeRef; // the one the graph runs first, when it orders them
    rt::gc_node_ref_t second = rt::kInvalidNodeRef;
    rt::ConflictKind why     = rt::ConflictKind::None;
    /// The graph orders them (a path from first to second).
    bool ordered = false;
    /// The path is a data path (dependsOn): their order needs no control edge.
    bool byData = false;
};

/// Whether `a` and `b` lie in different arms of one branch: never both run. The arms a node is in
/// are the Arm regions around it.
bool exclusive(const rt::GCGraph &graph, rt::gc_node_ref_t a, rt::gc_node_ref_t b) {
    std::vector<std::pair<rt::gc_node_ref_t, uint32_t>> armsOfA; // (PICK, arm)
    for (uint32_t r = graph.nodeRegion(a); r != 0 && r < graph.regionCount();
         r          = graph.region(r)->parent) {
        const rt::GCRegion &region = *graph.region(r);
        if (region.kind == rt::GCRegionKind::Arm) {
            armsOfA.emplace_back(region.owner, region.index);
        }
    }
    for (uint32_t r = graph.nodeRegion(b); r != 0 && r < graph.regionCount();
         r          = graph.region(r)->parent) {
        const rt::GCRegion &region = *graph.region(r);
        if (region.kind != rt::GCRegionKind::Arm) {
            continue;
        }
        for (const auto &[pick, arm] : armsOfA) {
            if (pick == region.owner && arm != region.index) {
                return true;
            }
        }
    }
    return false;
}

/// Every conflicting pair of nodes of `graph`, by node order, except pairs in different arms of one
/// branch (they never both run) and pairs one thing stands for: the pairwise reading the order check
/// made before it read the graph by resource, kept here as the pass's own and as the control the
/// commit's walk is held to. The order between two accesses is asked of the two nodes that stand
/// for them in the innermost control region both are judged in (`orderStandingPair`): a node inside
/// a loop stands there as the loop node, so two loops' bodies are ordered when their loops are. A
/// pair the graph does not order (ordered = false) is two effects on one resource the program left
/// unordered (design principles 16, undecided: writes through references outside a sync block).
std::vector<PairwiseOrdering>
pairwiseOrderings(const rt::ResourceOwner &owner, const rt::GCGraph &graph) {
    std::vector<rt::gc_node_ref_t> touching;
    for (rt::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        if (!rt::resourcesOf(owner, graph, ref).none()) {
            touching.push_back(ref);
        }
    }
    std::vector<PairwiseOrdering> pairs;
    for (size_t i = 0; i < touching.size(); ++i) {
        for (size_t j = i + 1; j < touching.size(); ++j) {
            if (exclusive(graph, touching[i], touching[j])) {
                continue; // different arms of one branch: they never both run
            }
            const rt::ResourceConflict c =
                rt::resourceConflict(owner, graph, touching[i], touching[j]);
            if (!c) {
                continue;
            }
            const std::optional<std::pair<rt::gc_node_ref_t, rt::gc_node_ref_t>> stands =
                rt::orderStandingPair(graph, touching[i], touching[j]);
            if (!stands) {
                continue; // one thing stands for both: owner and member, or two regions of one owner
            }
            const auto &[standsFirst, standsSecond] = *stands;
            PairwiseOrdering o{.first = touching[i], .second = touching[j], .why = c.kind};
            if (rt::orderedBefore(graph, standsFirst, standsSecond)) {
                o.ordered = true;
                o.byData  = rt::dependsOn(graph, standsSecond, standsFirst);
            } else if (rt::orderedBefore(graph, standsSecond, standsFirst)) {
                o.first   = touching[j];
                o.second  = touching[i];
                o.ordered = true;
                o.byData  = rt::dependsOn(graph, standsFirst, standsSecond);
            }
            pairs.push_back(o);
        }
    }
    return pairs;
}

/// The order question asked both ways on one graph and held together: the pairs the walk reads as
/// unordered (`unorderedOrderPairsIn` over every node, the commit's reading over the whole body)
/// against the pairs the pairwise loop reads as unordered. Each side names a pair canonically (the
/// smaller node first) and sorts its list, so the two compare as sets. A graph on which they
/// disagree is printed with its name and both sets and fails the pass: the graph is not cut down to
/// either answer, and the two sets are reported as they are.
void checkOrderReading(
    std::ostream &os, std::string_view name, const rt::ResourceOwner &owner, const rt::GCGraph &graph,
    const std::vector<PairwiseOrdering> &pairwise) {
    std::vector<std::pair<rt::gc_node_ref_t, rt::gc_node_ref_t>> byPairs;
    for (const PairwiseOrdering &o : pairwise) {
        if (!o.ordered) {
            byPairs.emplace_back(std::min(o.first, o.second), std::max(o.first, o.second));
        }
    }
    std::sort(byPairs.begin(), byPairs.end());
    byPairs.erase(std::unique(byPairs.begin(), byPairs.end()), byPairs.end());
    std::vector<rt::gc_node_ref_t> everyNode;
    everyNode.reserve(static_cast<size_t>(graph.nodeCount()));
    for (rt::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        everyNode.push_back(ref);
    }
    const std::vector<std::pair<rt::gc_node_ref_t, rt::gc_node_ref_t>> byWalk =
        rt::unorderedOrderPairsIn(owner, graph, everyNode);
    if (byPairs == byWalk) {
        return;
    }
    const auto text = [](const std::vector<std::pair<rt::gc_node_ref_t, rt::gc_node_ref_t>> &pairs) {
        std::string out;
        for (const auto &[x, y] : pairs) {
            if (!out.empty()) {
                out += ",";
            }
            out += std::to_string(x) + "-" + std::to_string(y);
        }
        return out.empty() ? std::string("<none>") : out;
    };
    const std::string message = std::format(
        "order reading mismatch on graph '{}': walk unordered <{}>, pairwise unordered <{}>",
        name,
        text(byWalk),
        text(byPairs));
    os << "RESOURCES order-reading mismatch " << message << "\n";
    throw std::runtime_error(message);
}

/// Declares `resources` for `uri` and prints whether the table accepted them.
void attempt(
    std::ostream &os, std::string_view check, std::string_view uri, ResourceSpec resources) {
    try {
        OperatorTable::instance().declareResources(uri, std::move(resources));
        os << "RESOURCES " << check << " accepted\n";
    } catch (const std::invalid_argument &e) {
        os << "RESOURCES " << check << " rejected: " << e.what() << "\n";
    }
}

/// A one-dimensional instance: d0 < n, the write at offset + d0 (a window of a resource).
IndexedInstance window(int64_t offset, int64_t n) {
    IndexedInstance inst;
    ExprPool &x        = inst.exprs;
    inst.domain.params = {
        Param{.name = "n", .source = ParamSource::Static, .operand = 0, .value = n}};
    inst.domain.dims = {{"d0", x.param(0), DimRole::Parallel}};
    inst.output      = Write{.coords = {x.add(x.dim(0), x.constant(offset))}};
    inst.norm        = {Access{.kind = AccessKind::Affine, .coords = {x.scale(2, x.dim(0))}}};
    return inst;
}

std::string boundsText(const std::optional<rt::RegionBounds> &bounds) {
    if (!bounds) {
        return "unknown";
    }
    if (bounds->empty) {
        return "empty";
    }
    std::string out;
    for (const auto &[lo, hi] : bounds->axes) {
        out += std::format("{}[{}, {}]", out.empty() ? "" : " ", lo, hi);
    }
    return out;
}

/// A short label of node `ref`: its operator's URI, the graph a FUNC calls, or its kind.
std::string label(const rt::Program &program, const rt::GCGraph &graph, rt::gc_node_ref_t ref) {
    switch (graph.node(ref)->kind) {
    case rt::GCNodeKind::Oper:
        return std::string(graph.nodeBodyAs<rt::GCOperBody>(ref)->uri());
    case rt::GCNodeKind::Func:
        return "FUNC " + program.calleeOf(program.enclosingTable(graph), graph, ref)->name();
    case rt::GCNodeKind::Call:
        return "CALL";
    case rt::GCNodeKind::Loop:
        return "LOOP";
    case rt::GCNodeKind::Each:
        return "EACH";
    default:
        return "node";
    }
}

using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::RefType;
using camel::core::type::Type;

/// What the synthetic graphs answer: the handle the operators they call name in their accesses
/// (`handle semtest:Stream`). The graphs stand for functions that hand a handle back, and the
/// model reads them with `Type::Int64()` nodes because the internal model has no handle node type
/// to build with; the **exit type** is what settles where a body's result comes from
/// (`sem::resultAliasOfBody`): a scalar exit would settle every handle model's result as `fresh`
/// and the graphs would stop measuring the `same`/`view` aliases and the data order they are built
/// to measure. Stating the handle as the exit type keeps the model's inputs and the rule that
/// reads them in agreement.
Type *syntheticHandleResult() {
    return RefType::named("semtest:Stream", Type::Int64(), nullptr);
}

FunctionType *nullaryInt() {
    FunctionTypeFactory factory;
    factory.setExitType(syntheticHandleResult());
    return factory.build();
}

FunctionType *unaryInt() {
    FunctionTypeFactory factory;
    factory.addNormArg("x", Type::Int64(), false);
    factory.setExitType(syntheticHandleResult());
    return factory.build();
}

/// A function type that publishes `uses h` (or `pure`) while its body says nothing: the call's
/// accesses must come from the type (docs/design/evaluation/resources.cn.md 4).
FunctionType *typedUnaryInt(bool usesParameter, bool isVar = false) {
    FunctionTypeFactory factory;
    factory.addNormArg("h", Type::Int64(), isVar);
    factory.setExitType(syntheticHandleResult());
    ResourceSignature signature;
    signature.mode = ResourceSignature::Mode::Concrete;
    if (usesParameter) {
        signature.params.push_back(
            ResourceSignature::ParamUse{
                .index = 0,
                .cls   = ResourceClass::Object,
                .name  = {},
                .mode  = AccessMode::ReadModifyWrite,
            });
    }
    factory.setResources(signature);
    return factory.build();
}

/// Graphs built here rather than by the front end: the model's FUNC/CALL result inference has no
/// syntax yet (the internal model has no spelling to reach it), so the shapes that names are built
/// directly and asked the public queries.
void syntheticGraphs(std::ostream &os, const rt::Program &base) {
    uint32_t nextId = static_cast<uint32_t>(base.tableSize()) + 1000;
    const auto alloc = [&] { return static_cast<rt::GraphId>(nextId++); };
    const rt::GraphId idOpen  = alloc();
    const rt::GraphId idSame  = alloc();
    const rt::GraphId idView  = alloc();
    const rt::GraphId idNext  = alloc();
    const rt::GraphId idPass  = alloc();
    const rt::GraphId idTyped = alloc();
    const rt::GraphId idTypedUnused = alloc();
    const rt::GraphId idTypedCaller = alloc();
    const rt::GraphId idTypedSame   = alloc();
    const rt::GraphId idUnnamed     = alloc();
    enum Caller {
        kOpenTwice,
        kOpenTwiceCtrl,
        kSameTwice,
        kSameOneCtrl,
        kCallerCount,
    };
    std::array<rt::GraphId, kCallerCount> callerIds{};
    for (auto &id : callerIds) {
        id = alloc();
    }

    std::vector<rt::GCGraph *> graphs;
    // The graphs made here join the synthetic program as they are encoded: a graph's references
    // hold the graphs they name, so the encoder's program must hold the graphs made before it.
    rt::Program synthetic(base);
    const auto addPort = [](rt::GraphTransaction &transaction, Type *type) {
        auto &draft                   = transaction.edit();
        const rt::gc_slot_idx_t slot  = draft.allocateRuntimeSlot(type);
        const rt::gc_node_ref_t port = draft.addPortNode(type, slot);
        draft.appendNormPort(port);
        return port;
    };
    const auto finish = [](rt::GraphTransaction &transaction, rt::gc_node_ref_t value) {
        auto &draft = transaction.edit();
        draft.setReturnNode(value, rt::GCReturnKind::Self);
        draft.setOutputNode(value);
        draft.setExitNode(value);
    };
    const auto encode = [&](rt::GraphTransaction &transaction, const std::string &name) {
        auto &draft = transaction.edit();
        // A graph's references hold the graphs they name, so the encoder resolves them in a program
        // that holds the graphs made before this one; each graph joins it as it is encoded.
        draft.setProgram(&synthetic);
        auto *graph = draft.encode("synth_" + name, "synth:" + name);
        synthetic.bind(graph->id(), graph);
        graphs.push_back(graph);
        return graph;
    };
    // A test graph is opened the way the front end opens one: the transaction is the only way to
    // get a draft, here as everywhere else.
    const auto makeDraft = [](rt::GraphId id, FunctionType *type) {
        return rt::GraphTransaction::open(id, type);
    };

    // `open()` makes a fresh object, `same(x)` returns its parameter, `view(x)` a view of it,
    // `next(h)` touches the object the handle names.
    {
        auto transaction = makeDraft(idOpen, nullaryInt());        auto &draft = transaction->edit();
        const rt::gc_node_ref_t value =
            draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_open");
        finish(*transaction, value);
        encode(*transaction, "open");
    }
    {
        auto transaction = makeDraft(idSame, unaryInt());        auto &draft = transaction->edit();
        const rt::gc_node_ref_t port = addPort(*transaction, Type::Int64());
        const std::array<rt::gc_node_ref_t, 1> inputs{port};
        const rt::gc_node_ref_t value =
            draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_same");
        draft.setNormInputs(value, inputs);
        finish(*transaction, value);
        encode(*transaction, "same");
    }
    {
        auto transaction = makeDraft(idView, unaryInt());        auto &draft = transaction->edit();
        const rt::gc_node_ref_t port = addPort(*transaction, Type::Int64());
        const std::array<rt::gc_node_ref_t, 1> inputs{port};
        const rt::gc_node_ref_t value =
            draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_view");
        draft.setNormInputs(value, inputs);
        finish(*transaction, value);
        encode(*transaction, "view");
    }
    {
        auto transaction = makeDraft(idNext, unaryInt());        auto &draft = transaction->edit();
        const rt::gc_node_ref_t port = addPort(*transaction, Type::Int64());
        const std::array<rt::gc_node_ref_t, 1> inputs{port};
        const rt::gc_node_ref_t value =
            draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_next");
        draft.setNormInputs(value, inputs);
        finish(*transaction, value);
        encode(*transaction, "next");
    }
    {
        // A function whose return is its parameter: the result is the port, not fresh.
        auto transaction = makeDraft(idPass, unaryInt());
        finish(*transaction, addPort(*transaction, Type::Int64()));
        encode(*transaction, "passthrough");
    }
    {
        // The same body, but the type publishes `uses h`: the call touches the argument even
        // though the body does not.
        auto transaction = makeDraft(idTyped, typedUnaryInt(true));
        finish(*transaction, addPort(*transaction, Type::Int64()));
        encode(*transaction, "typed");
    }
    {
        // `pure` with a `var` parameter: a call that passes a cell the signature says is unused
        // touches nothing (the plan's 2.2/2.3 property).
        auto transaction = makeDraft(idTypedUnused, typedUnaryInt(false, true));
        finish(*transaction, addPort(*transaction, Type::Int64()));
        encode(*transaction, "typed-unused");
    }
    {
        auto transaction = makeDraft(idTypedCaller, nullaryInt());        auto &draft = transaction->edit();
        draft.addDependency(idOpen);
        draft.addDependency(idPass);
        draft.addDependency(idTyped);
        draft.addDependency(idTypedUnused);
        const rt::gc_node_ref_t a = draft.addFuncNode(idOpen, Type::Int64());
        const rt::gc_node_ref_t b = draft.addFuncNode(idOpen, Type::Int64());
        const std::array<rt::gc_node_ref_t, 1> ax{a};
        const std::array<rt::gc_node_ref_t, 1> by{b};
        const rt::gc_node_ref_t generic = draft.addFuncNode(idPass, Type::Int64());
        draft.setNormInputs(generic, ax);
        const rt::gc_node_ref_t ca = draft.addFuncNode(idTyped, Type::Int64());
        const rt::gc_node_ref_t cb = draft.addFuncNode(idTyped, Type::Int64());
        const rt::gc_node_ref_t ua = draft.addFuncNode(idTypedUnused, Type::Int64());
        draft.setNormInputs(ca, ax);
        draft.setNormInputs(cb, by);
        draft.setNormInputs(ua, ax);
        finish(*transaction, cb);
        encode(*transaction, "typed-caller");
    }
    {
        // Two calls of the same typed function on one value: one resource, serialised. The body
        // says nothing, so before step 2 there is no pair at all.
        auto transaction = makeDraft(idTypedSame, nullaryInt());        auto &draft = transaction->edit();
        draft.addDependency(idOpen);
        draft.addDependency(idTyped);
        const rt::gc_node_ref_t a = draft.addFuncNode(idOpen, Type::Int64());
        const std::array<rt::gc_node_ref_t, 1> ax{a};
        const rt::gc_node_ref_t ca = draft.addFuncNode(idTyped, Type::Int64());
        const rt::gc_node_ref_t cb = draft.addFuncNode(idTyped, Type::Int64());
        draft.setNormInputs(ca, ax);
        draft.setNormInputs(cb, ax);
        const std::array<rt::gc_node_ref_t, 1> after{ca};
        draft.setOrderInputs(cb, after);
        finish(*transaction, cb);
        encode(*transaction, "typed-same");
    }
    {
        // An effect that names no resource at all, next to one that names a cell: the global
        // resource meets every effect (design principles 3.3), where two named resources do not
        // (F9). Before the pair is decided by resource alone there is no pair here at all.
        auto transaction = makeDraft(idUnnamed, unaryInt());        auto &draft = transaction->edit();
        const rt::gc_node_ref_t port = addPort(*transaction, Type::Int64());
        const std::array<rt::gc_node_ref_t, 1> inputs{port};
        const rt::gc_node_ref_t cell =
            draft.addOperNode(Type::Int64(), nullptr, "semtest:cell_write");
        draft.setNormInputs(cell, inputs);
        const rt::gc_node_ref_t global =
            draft.addOperNode(Type::Int64(), nullptr, "semtest:unnamed");
        const std::array<rt::gc_node_ref_t, 1> after{cell};
        draft.setOrderInputs(global, after);
        finish(*transaction, global);
        encode(*transaction, "unnamed-global");
    }

    // (a) open() then two operations on the same returned value: one object, serialised.
    for (const Caller caller : {kOpenTwice, kOpenTwiceCtrl, kSameTwice, kSameOneCtrl}) {
        const bool withCtrl = caller == kOpenTwiceCtrl || caller == kSameOneCtrl;
        auto transaction = makeDraft(callerIds[caller], nullaryInt());        auto &draft = transaction->edit();
        draft.addDependency(idOpen);
        if (caller != kOpenTwice && caller != kOpenTwiceCtrl) {
            draft.addDependency(idSame);
        }
        const rt::gc_node_ref_t a = draft.addFuncNode(idOpen, Type::Int64());
        const rt::gc_node_ref_t b = caller != kSameOneCtrl
                                        ? draft.addFuncNode(idOpen, Type::Int64())
                                        : rt::kInvalidNodeRef;
        rt::gc_node_ref_t first = rt::kInvalidNodeRef;
        rt::gc_node_ref_t second = rt::kInvalidNodeRef;
        if (caller == kOpenTwice || caller == kOpenTwiceCtrl) {
            // Two open() results: before result inference both are Unknown, so the model cannot
            // tell them apart and has to serialise them.
            first  = draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_next");
            second = draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_next");
            const std::array<rt::gc_node_ref_t, 1> x{a};
            const std::array<rt::gc_node_ref_t, 1> y{b};
            draft.setNormInputs(first, x);
            draft.setNormInputs(second, y);
        } else if (caller == kSameTwice) {
            // same(open()) twice: the result is Same of each fresh object.
            const std::array<rt::gc_node_ref_t, 1> ax{a};
            const std::array<rt::gc_node_ref_t, 1> by{b};
            const rt::gc_node_ref_t ia = draft.addFuncNode(idSame, Type::Int64());
            const rt::gc_node_ref_t ib = draft.addFuncNode(idSame, Type::Int64());
            draft.setNormInputs(ia, ax);
            draft.setNormInputs(ib, by);
            first  = draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_next");
            second = draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_next");
            const std::array<rt::gc_node_ref_t, 1> x{ia};
            const std::array<rt::gc_node_ref_t, 1> y{ib};
            draft.setNormInputs(first, x);
            draft.setNormInputs(second, y);
        } else {
            // same(open()) and open() are one object (Same), so the two next calls conflict.
            const std::array<rt::gc_node_ref_t, 1> ax{a};
            const rt::gc_node_ref_t ia = draft.addFuncNode(idSame, Type::Int64());
            draft.setNormInputs(ia, ax);
            first  = draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_next");
            second = draft.addOperNode(Type::Int64(), nullptr, "semtest:handle_next");
            const std::array<rt::gc_node_ref_t, 1> x{ia};
            const std::array<rt::gc_node_ref_t, 1> y{a};
            draft.setNormInputs(first, x);
            draft.setNormInputs(second, y);
        }
        if (withCtrl) {
            const std::array<rt::gc_node_ref_t, 1> after{first};
            draft.setOrderInputs(second, after);
        }
        finish(*transaction, second);
        encode(*transaction, caller == kOpenTwice       ? "open-twice"
                           : caller == kOpenTwiceCtrl ? "open-twice-ctrl"
                           : caller == kSameTwice     ? "same-twice"
                                                      : "same-one-ctrl");
    }

    // The signature is part of the type: equal signatures intern to one object, and a Concrete
    // signature is not the Generic type of the same parameters (docs/design/evaluation/resources.cn.md 4).
    {
        FunctionType *a = typedUnaryInt(true);
        FunctionType *b = typedUnaryInt(true);
        FunctionType *pure = typedUnaryInt(false);
        FunctionType *generic = unaryInt();
        os << "RESOURCES synth type intern " << (a == b ? "same" : "different") << " pure_generic "
           << (pure->equals(generic) ? "same" : "different") << "\n";
    }

    const rt::ResourceOwner owner = rt::frozenResourceOwner(synthetic);
    const auto byName = [&](const std::string &name) -> rt::GCGraph * {
        for (auto *graph : graphs) {
            if (graph->name() == name) {
                return graph;
            }
        }
        return nullptr;
    };
    for (const char *name :
         {"open", "same", "view", "next", "passthrough", "typed", "typed-unused"}) {
        const auto *graph        = byName(std::string("synth:") + name);
        os << "RESOURCES synth result " << name << " "
           << rt::toString(rt::footprintOf(owner, *graph)) << "\n";
    }
    for (const char *name : {
             "open-twice",
             "open-twice-ctrl",
             "same-twice",
             "same-one-ctrl",
             "typed-caller",
             "typed-same",
         }) {
        const auto *graph        = byName(std::string("synth:") + name);
        for (rt::gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            if (graph->node(ref)->kind != rt::GCNodeKind::Func) {
                continue;
            }
            const auto *callee        = synthetic.calleeOf(synthetic.enclosingTable(*graph), *graph, ref);
            os << "RESOURCES synth node " << name << " " << ref << " FUNC "
               << (callee != nullptr ? callee->name() : std::string("<unresolved>")) << ": "
               << rt::toString(rt::resourcesOf(owner, *graph, ref)) << "\n";
        }
        const std::vector<PairwiseOrdering> pairs = pairwiseOrderings(owner, *graph);
        for (const PairwiseOrdering &o : pairs) {
            os << "RESOURCES synth order " << name << " " << o.first << " " << o.second << " "
               << rt::conflictKindName(o.why) << " " << (o.ordered ? "ordered" : "unordered");
            if (o.ordered) {
                os << " by " << (o.byData ? "data" : "control");
            }
            os << "\n";
        }
        checkOrderReading(os, graph->name(), owner, *graph, pairs);
    }
    // An effect outside the program that names no resource at all: the node carries the global
    // identity, and the pair with the named resource beside it is a pair of resources, in the order
    // the graph gives (design principles 3.3; without the identity the node is bare `external` and
    // two such effects are pairs whatever they touch).
    {
        const auto *graph        = byName("synth:unnamed-global");
        for (rt::gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            const rt::NodeResources r = rt::resourcesOf(owner, *graph, ref);
            if (r.none()) {
                continue;
            }
            os << "RESOURCES synth node unnamed-global " << ref << " "
               << label(synthetic, *graph, ref) << ": " << rt::toString(r) << "\n";
        }
        const std::vector<PairwiseOrdering> pairs = pairwiseOrderings(owner, *graph);
        for (const PairwiseOrdering &o : pairs) {
            os << "RESOURCES synth order unnamed-global " << o.first << " " << o.second << " "
               << rt::conflictKindName(o.why) << " " << (o.ordered ? "ordered" : "unordered");
            if (o.ordered) {
                os << " by " << (o.byData ? "data" : "control");
            }
            os << "\n";
        }
        checkOrderReading(os, graph->name(), owner, *graph, pairs);
    }
}

} // namespace

const Function *ResourcesTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph                    = program->root();
    OperatorTable &table = OperatorTable::instance();

    // ---- Registration (design 4.4, check 5): each declaration below breaks one rule. ----
    table.set("semtest:cell_write", {.stateOnly = true});
    table.set("semtest:io", {.pure = false});
    table.set("semtest:pure", {.pure = true});
    // Synthetic handle operators: the model's shapes before named reference types and `uses` existed.
    table.set("semtest:handle_open", {.stateOnly = true});
    table.set("semtest:handle_next", {.stateOnly = true});
    table.set("semtest:handle_same", {.stateOnly = true});
    table.set("semtest:handle_view", {.stateOnly = true});
    // A handle: one resource per value, named by the declaration that introduces it.
    constexpr const char *kStream = "semtest:Stream";
    table.declareResources(
        "semtest:handle_open",
        ResourceSpec{.result    = ResultAlias{.kind = ResultAlias::Kind::Fresh},
                     .allocates = Resource{.cls = ResourceClass::Handle, .name = kStream}});
    table.declareResources(
        "semtest:handle_next",
        ResourceSpec{
            .accesses = {operandAccess(
                ResourceClass::Handle, 0, AccessMode::ReadModifyWrite, kStream)},
            .result   = ResultAlias{.kind = ResultAlias::Kind::Fresh}});
    table.declareResources(
        "semtest:handle_same",
        ResourceSpec{
            .accesses = {operandAccess(ResourceClass::Handle, 0, AccessMode::Read, kStream)},
            .result   = ResultAlias{.kind = ResultAlias::Kind::Same, .operand = 0}});
    table.declareResources(
        "semtest:handle_view",
        ResourceSpec{
            .accesses = {operandAccess(ResourceClass::Handle, 0, AccessMode::Read, kStream)},
            .result   = ResultAlias{.kind = ResultAlias::Kind::View, .operand = 0}});
    const ResourceAccess cellWrite = operandAccess(ResourceClass::Variable, 0, AccessMode::Write);
    attempt(os, "valid", "semtest:cell_write", ResourceSpec{.accesses = {cellWrite}});
    // A node's effect has two sources and they may both be stated (design principles 3.3): the
    // accesses the operator declares for itself and the accesses of the function values its
    // `functionSlots` name. The union is the true shape of an operator that runs the program's
    // code and touches something itself, so a spec with both is a declaration, not a contradiction.
    // The operator is its own (`semtest:hof`) because an accepted declaration replaces the record's
    // resources, and `semtest:cell_write` is read by the program below.
    table.set("semtest:hof", {.stateOnly = true});
    attempt(
        os,
        "union_of_accesses_and_function_operand",
        "semtest:hof",
        ResourceSpec{
            .accesses      = {cellWrite},
            .functionSlots = {ResourceBinding{.kind = ResourceBinding::Kind::Norm, .index = 1}}});
    // The one thing such a spec cannot say: that the operand carrying the function is itself a
    // resource. A function value has no identity (design principles 7.2), so there is no resource
    // for an access to bind to there.
    attempt(
        os,
        "access_on_the_function_operand",
        "semtest:hof",
        ResourceSpec{
            .accesses      = {cellWrite},
            .functionSlots = {ResourceBinding{.kind = ResourceBinding::Kind::Norm, .index = 0}}});
    attempt(
        os,
        "unknown_class",
        "semtest:cell_write",
        ResourceSpec{.accesses = {operandAccess(ResourceClass::Unknown, 0, AccessMode::Write)}});
    attempt(
        os,
        "ambient_without_name",
        "semtest:io",
        ResourceSpec{.accesses = {ambientAccess("", AccessMode::Read)}, .externalEffect = true});
    attempt(
        os,
        "variable_with_name",
        "semtest:cell_write",
        ResourceSpec{
            .accesses = {operandAccess(ResourceClass::Variable, 0, AccessMode::Write, "x")}});
    {
        ResourceAccess bound = ambientAccess("fs", AccessMode::Read);
        bound.binding        = ResourceBinding{.kind = ResourceBinding::Kind::Norm, .index = 0};
        attempt(
            os,
            "ambient_bound_to_operand",
            "semtest:io",
            ResourceSpec{.accesses = {bound}, .externalEffect = true});
        ResourceAccess unbound = cellWrite;
        unbound.binding        = ResourceBinding{.kind = ResourceBinding::Kind::Ambient};
        attempt(os, "variable_unbound", "semtest:cell_write", ResourceSpec{.accesses = {unbound}});
        ResourceAccess capture = cellWrite;
        capture.binding = ResourceBinding{.kind = ResourceBinding::Kind::Capture, .index = 0};
        attempt(
            os,
            "operator_bound_to_capture",
            "semtest:cell_write",
            ResourceSpec{.accesses = {capture}});
    }
    attempt(
        os,
        "same_without_operand",
        "semtest:cell_write",
        ResourceSpec{
            .accesses = {cellWrite},
            .result   = ResultAlias{.kind = ResultAlias::Kind::Same}});
    attempt(os, "pure_touches", "semtest:pure", ResourceSpec{.accesses = {cellWrite}});
    // A read is a dependency, not an effect (design principles 3.3 "效应就是写"; 750, "读图是对只读
    // 资源的一次访问，不影响 pure"): a pure operator that says where it reads and writes nothing
    // states a declaration, not a contradiction. This is the shape a query of a draft has
    // (`graph/module.cpp`: a `Read` of `graph::draft`), and the reason the refusal above names a
    // *write* rather than a touch.
    table.set("semtest:pure_read", {.pure = true});
    attempt(
        os,
        "pure_reads",
        "semtest:pure_read",
        ResourceSpec{
            .accesses = {operandAccess(ResourceClass::Handle, 0, AccessMode::Read, kStream)}});
    attempt(os, "effectful_touches_nothing", "semtest:io", ResourceSpec{});
    attempt(
        os,
        "external_against_state_only",
        "semtest:cell_write",
        ResourceSpec{.accesses = {cellWrite}, .externalEffect = true});
    // A refinement of the traits: an operator they count as external that declares no effect
    // outside the program (as the assignments do).
    table.set("semtest:assign", {.pure = false});
    attempt(os, "refines_external", "semtest:assign", ResourceSpec{.accesses = {cellWrite}});
    // An effect outside the program that names nothing at all: the conservative global resource
    // (design principles 3.3). The traits allow an external effect, so the declaration is accepted
    // with no access: the node itself gets the access of unknown class.
    table.set("semtest:unnamed", {.pure = false});
    attempt(
        os,
        "unnamed_effect_declared",
        "semtest:unnamed",
        ResourceSpec{.externalEffect = true});
    attempt(
        os,
        "allocates_ambient",
        "semtest:cell_write",
        ResourceSpec{
            .accesses  = {cellWrite},
            .allocates = Resource{.cls = ResourceClass::Ambient, .name = "x"}});
    // A record that exists gets the resources one minor version up; the same resources again
    // keep the version.
    table.declareSemantics(
        "semtest:pure",
        OperatorSemantics{.key = OperatorKey::of("semtest:pure", 1, 4)});
    attempt(os, "pure_touches_none", "semtest:pure", ResourceSpec{});
    attempt(os, "same_again", "semtest:pure", ResourceSpec{});
    // The declaration is the truth about effects; the `var` parameters of the signature are
    // checked against it (design principles 3.3), whichever is registered first.
    {
        using camel::core::type::StaticFuncTypeResolver;
        using camel::core::type::Type;
        table.set("semtest:var_op", {.stateOnly = true});
        // The table holds a rule weakly (the context owns it), so each one lives as long as the
        // checks that read it.
        const auto varRule =
            StaticFuncTypeResolver::create({}, {{Type::Int64(), true}}, Type::Int64());
        table.checkResolver("semtest:var_op", varRule);
        attempt(os, "var_param_written", "semtest:var_op", ResourceSpec{.accesses = {cellWrite}});
        attempt(
            os,
            "var_param_not_written",
            "semtest:var_op",
            ResourceSpec{
                .accesses = {operandAccess(ResourceClass::Variable, 0, AccessMode::Read)}});
        table.set("semtest:plain_op", {.stateOnly = true});
        const auto plainRule =
            StaticFuncTypeResolver::create({}, {{Type::Int64(), false}}, Type::Int64());
        table.checkResolver("semtest:plain_op", plainRule);
        attempt(
            os,
            "written_without_var",
            "semtest:plain_op",
            ResourceSpec{.accesses = {cellWrite}});
        table.set("semtest:late_op", {.stateOnly = true});
        attempt(
            os,
            "late_declared",
            "semtest:late_op",
            ResourceSpec{
                .accesses = {operandAccess(ResourceClass::Variable, 0, AccessMode::Read)}});
        try {
            const auto lateRule =
                StaticFuncTypeResolver::create({}, {{Type::Int64(), true}}, Type::Int64());
            table.checkResolver("semtest:late_op", lateRule);
            os << "RESOURCES late_resolver accepted\n";
        } catch (const std::invalid_argument &e) {
            os << "RESOURCES late_resolver rejected: " << e.what() << "\n";
        }
        os << "RESOURCES writes var_op "
           << table.writesOperand(*table.lookup("semtest:var_op"), false, 0) << " plain_op "
           << table.writesOperand(*table.lookup("semtest:plain_op"), false, 0) << " late_op "
           << table.writesOperand(*table.lookup("semtest:late_op"), false, 0) << "\n";
    }
    os << "RESOURCES version " << table.key(*table.lookup("semtest:pure"))->toString() << " "
       << table.key(*table.lookup("semtest:cell_write"))->toString() << "\n";
    os << "RESOURCES text "
       << toString(*table.semantics(*table.lookup("semtest:cell_write"))->resources) << "\n";
    os << "RESOURCES conservative " << toString(conservativeResources(2, 1, false, true)) << "\n";
    os << "RESOURCES conservative_pure " << toString(conservativeResources(2, 1, true, false))
       << "\n";

    // ---- Mapped regions: windows of one resource. ----
    const ResourceRegion write{
        .kind = ResourceRegion::Kind::Mapped,
        .map  = ResourceRegion::Map::Write};
    const ResourceRegion read{
        .kind    = ResourceRegion::Kind::Mapped,
        .map     = ResourceRegion::Map::Norm,
        .operand = 0};
    const auto a = rt::regionBounds(window(2, 4), write); // [2, 5]
    const auto b = rt::regionBounds(window(6, 4), write); // [6, 9]
    const auto c = rt::regionBounds(window(5, 3), write); // [5, 7]
    const auto e = rt::regionBounds(window(0, 0), write); // empty
    const auto r = rt::regionBounds(window(0, 4), read);  // [0, 6] (2 * d0)
    os << "RESOURCES bounds " << boundsText(a) << " " << boundsText(b) << " " << boundsText(c)
       << " " << boundsText(e) << " " << boundsText(r) << " "
       << boundsText(rt::regionBounds(window(0, 4), ResourceRegion{})) << "\n";
    os << "RESOURCES overlap a-b " << rt::regionsMayOverlap(a, b) << " a-c "
       << rt::regionsMayOverlap(a, c) << " a-empty " << rt::regionsMayOverlap(a, e) << " a-unknown "
       << rt::regionsMayOverlap(a, std::nullopt) << "\n";

    // ---- The program. ----
    const rt::ResourceOwner owner = rt::frozenResourceOwner(*program);
    std::vector<rt::GCGraph *> graphs = rt::collectReachableGraphs(*program, graph);
    std::sort(graphs.begin(), graphs.end(), [](const rt::GCGraph *x, const rt::GCGraph *y) {
        return x->name() < y->name();
    });
    for (const auto *g : graphs) {
        for (rt::gc_node_ref_t ref = 0; ref < g->nodeCount(); ++ref) {
            const rt::NodeResources resources = rt::resourcesOf(owner, *g, ref);
            if (!resources.none()) {
                os << "RESOURCES node " << g->name() << " " << ref << " "
                   << label(*program, *g, ref) << ": " << rt::toString(resources) << "\n";
            }
        }
        os << "RESOURCES footprint " << g->name() << " "
           << rt::toString(rt::footprintOf(owner, *g)) << "\n";
        const std::vector<PairwiseOrdering> pairs = pairwiseOrderings(owner, *g);
        for (const PairwiseOrdering &o : pairs) {
            os << "RESOURCES order " << g->name() << " " << o.first << " " << o.second << " "
               << rt::conflictKindName(o.why) << " " << (o.ordered ? "ordered" : "unordered");
            if (o.ordered) {
                os << " by " << (o.byData ? "data" : "control");
            }
            os << "\n";
        }
        checkOrderReading(os, g->name(), owner, *g, pairs);
    }
    syntheticGraphs(os, *program);
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(resourcesKernel, kResourcesTestPass, camel::execute::makePass<ResourcesTestPass>());

