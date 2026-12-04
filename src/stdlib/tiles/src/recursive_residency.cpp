// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Carry an already-demanded resident input through an immutable recursive argument.

#include "tiles/internal/resident_capture.h"

#include "camel/core/mm/gen.h"
#include "camel/passes/opt/inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/resources.h"
#include "graph/graph_view.h"
#include "tiles/device.h"
#include "tiles/internal/closure_targets.h"
#include "tiles/internal/placement.h"

#include <algorithm>
#include <optional>
#include <set>
#include <vector>

namespace camel::tiles {
namespace {
namespace rt = runtime;
using Node   = rt::gc_node_ref_t;
using Kind   = rt::GCNodeKind;
using Group  = camel::graph::PortGroup;

// A call that merely orders its predecessor need not demand it. Follow only inputs whose
// value is required on this path, stopping before another conditional activation.
bool demands(const rt::GCGraph &graph, Node user, Node sought) {
    if (graph.nodeRegion(user) != graph.nodeRegion(sought))
        return false;
    std::vector<bool> seen(graph.nodeCount());
    std::vector<Node> pending{user};
    while (!pending.empty()) {
        auto node = pending.back();
        pending.pop_back();
        if (node == sought)
            return true;
        if (seen[node] || graph.nodeRegion(node) != graph.nodeRegion(user))
            continue;
        seen[node]      = true;
        const auto kind = graph.node(node)->kind;
        if (kind == Kind::Brch || kind == Kind::Loop || kind == Kind::Each)
            continue;
        for (const auto inputs :
             {graph.normInputsOf(node), graph.withInputsOf(node), graph.syncInputsOf(node)})
            pending.insert(pending.end(), inputs.begin(), inputs.end());
    }
    return false;
}

// Only a single value use in a normal parameter position. A second use, a context capture
// or a host observation would each require an independent residence and alias proof.
std::optional<std::pair<Node, size_t>>
consumer(const rt::GCGraph &graph, Node parameter, Node except = rt::kInvalidNodeRef) {
    if (!graph.view().users(parameter, Group::Context).empty())
        return {};
    std::optional<std::pair<Node, size_t>> result;
    for (auto user : graph.view().users(parameter, Group::Normal)) {
        if (user == except)
            continue;
        const auto inputs = graph.normInputsOf(user);
        const auto match  = std::ranges::find(inputs, parameter);
        if (result || match == inputs.end() || std::ranges::count(inputs, parameter) != 1)
            return {};
        result = {user, static_cast<size_t>(match - inputs.begin())};
    }
    return result;
}

bool mayWriteObjects(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &root) {
    namespace sem = core::sem;
    std::vector<const rt::GCGraph *> pending{&root};
    std::set<const rt::GCGraph *> seen;
    while (!pending.empty()) {
        const auto *graph = pending.back();
        pending.pop_back();
        if (!seen.insert(graph).second)
            continue;
        for (auto node : rt::liveNodesOf(*graph)) {
            const auto effects = rt::resourcesOf(program, *graph, node);
            if (std::ranges::none_of(effects.accesses, [](const auto &access) {
                    const auto cls = access.resource.cls;
                    return sem::writes(access.mode) && (cls == sem::ResourceClass::Unknown ||
                                                        cls == sem::ResourceClass::Object ||
                                                        cls == sem::ResourceClass::Foreign);
                }))
                continue;
            // A call's signature is an upper bound on what it may do. When that bound
            // includes writes, check the actual body only if the graph proves one target.
            // An opaque call or an operator whose resources allow a write ends the proof.
            const auto kind = graph->node(node)->kind;
            if (kind != Kind::Call && kind != Kind::Func)
                return true;
            const auto *callee =
                kind == Kind::Func ? program.calleeOf(*graph, node) : targets.at(*graph, node);
            if (!callee || callee->returnNodeRef() == rt::kInvalidNodeRef)
                return true;
            pending.push_back(callee);
        }
    }
    return false;
}

struct Use {
    const rt::GCGraph *graph;
    Node node;
    size_t ordinal;
};

std::vector<Use> pathToRetain(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &owner,
    Node parameter, Node recur, core::OperId retain) {
    const rt::GCGraph *graph = &owner;
    std::set<const rt::GCGraph *> visited;
    std::vector<Use> path;
    while (visited.insert(graph).second) {
        const bool outer = graph == &owner;
        const auto use   = consumer(*graph, parameter, outer ? recur : rt::kInvalidNodeRef);
        if (!use)
            return {};
        const auto [node, ordinal] = *use;
        if (!demands(*graph, outer ? recur : graph->returnNodeRef(), node))
            return {};
        path.push_back({graph, node, ordinal});
        if (graph->node(node)->kind == Kind::Oper &&
            graph->nodeBodyAs<rt::GCOperBody>(node)->oper == retain)
            return path;
        const auto *callee = calleeGraphOf(program, *graph, node);
        if (!callee || ordinal >= callee->normPorts().size() || targets.escapes(*callee) ||
            targets.callers(*callee).size() != 1 || !callee->closureNodes().empty())
            return {};
        graph     = callee;
        parameter = graph->normPorts()[ordinal];
    }
    return {};
}

// The inliner may gate a formal behind an earlier fault or effect. Read through that
// gate to identify its value; the retain in the splice still consumes the gate itself.
bool carriesArgument(const rt::GraphDraft &draft, Node value, Node argument) {
    while (value != argument && value != rt::kInvalidNodeRef &&
           draft.header(value)->kind == Kind::Gate)
        value = rt::forwardedInputOf(draft, value);
    return value == argument;
}

bool exposeRetain(
    rt::RuntimeGraphDraftSession &session, rt::GraphTransaction &txn, const std::vector<Use> &path,
    Node parameter, Node recur, size_t ordinal) {
    auto &draft = txn.edit();
    auto node   = path.front().node;
    for (size_t i = 1; i < path.size(); ++i) {
        if (draft.header(node)->kind == Kind::Call) {
            const auto callee = draft.withInputsOf(node).front();
            if (!rt::devirtualizeStaticCallInDraft(session, txn, node))
                return false;
            // A sole function constant used as the former callee would otherwise keep
            // the whole unspliced function DAG in the program through its data slot.
            if (draft.header(callee)->kind == Kind::Data && draft.normUsersOf(callee).empty() &&
                draft.withUsersOf(callee).empty() && draft.syncUsersOf(callee).empty() &&
                draft.orderUsersOf(callee).empty())
                draft.eraseNode(callee);
        }
        const auto start = draft.nodeSlotCount();
        if (!passes::opt::inlineCallInOrder(session, txn, node))
            return false;
        const auto &expected = path[i];
        node                 = rt::kInvalidNodeRef;
        for (Node copy = static_cast<Node>(start); copy < draft.nodeSlotCount(); ++copy) {
            if (!draft.alive(copy) ||
                draft.header(copy)->kind != expected.graph->node(expected.node)->kind)
                continue;
            if (draft.header(copy)->kind == Kind::Oper &&
                draft.view().operatorOf(copy) != expected.graph->view().operatorOf(expected.node))
                continue;
            const auto args = draft.normInputsOf(copy);
            if (expected.ordinal >= args.size() ||
                !carriesArgument(draft, args[expected.ordinal], parameter) ||
                draft.nodeOrigin(copy) != expected.graph->nodeOrigin(expected.node))
                continue;
            if (node != rt::kInvalidNodeRef)
                return false;
            node = copy;
        }
        if (node == rt::kInvalidNodeRef)
            return false;
    }
    auto args = draft.normInputsOf(recur);
    std::vector<Node> carried(args.begin(), args.end());
    carried[ordinal] = node;
    draft.setNormInputs(recur, carried);
    return true;
}
} // namespace

const runtime::Program *carryRecursiveResidentInputs(
    core::context::Context &context, const runtime::Program *program, core::OperId retain) {
    if (!program || !program->root())
        return program;
    core::mm::NoCollectionScope noCollection;
    rt::RuntimeGraphDraftSession session(context.shared_from_this(), program);
    std::optional<ClosureTargets> targets;
    bool changed = false;
    for (auto *graph : session.collectReachableRuntimeGraphs())
        for (auto recur : rt::liveNodesOf(*graph)) {
            if (graph->node(recur)->kind != Kind::Func || program->calleeOf(*graph, recur) != graph)
                continue;
            const auto parameters = graph->normPorts();
            const auto arguments  = graph->normInputsOf(recur);
            if (parameters.size() != arguments.size())
                continue;
            for (size_t i = 0; i < parameters.size(); ++i) {
                const auto parameter = parameters[i];
                if (arguments[i] != parameter ||
                    !deviceArrayType(graph->node(parameter)->dataType()) ||
                    std::ranges::count(arguments, parameter) != 1)
                    continue;
                if (!targets)
                    targets.emplace(*program, *program->root());
                const auto path =
                    pathToRetain(*program, *targets, *graph, parameter, recur, retain);
                if (path.empty() || mayWriteObjects(*program, *targets, *graph))
                    continue;
                // A partial splice is private to this transaction. On refusal, return the
                // input program with its original calls and observations intact.
                if (!exposeRetain(session, session.edit(graph), path, parameter, recur, i))
                    return program;
                changed = true;
                break;
            }
        }
    return changed ? session.commit() : program;
}
} // namespace camel::tiles
