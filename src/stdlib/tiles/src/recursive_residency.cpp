// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Carry an already-demanded resident input through an immutable recursive argument.

#include "tiles/internal/resident_capture.h"

#include "camel/core/context/context.h"
#include "camel/core/mm/gen.h"
#include "camel/graph/graph_view.h"
#include "camel/passes/opt/inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"
#include "tiles/device.h"
#include "tiles/internal/closure_targets.h"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>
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
        if (rt::ownsControlRegions(kind))
            continue;
        for (const auto inputs : {graph.normInputsOf(node), graph.withInputsOf(node)})
            pending.insert(pending.end(), inputs.begin(), inputs.end());
        const auto waits = graph.view().predecessors(node, camel::graph::EdgeKind::Sync);
        pending.insert(pending.end(), waits.begin(), waits.end());
    }
    return false;
}

// A BIND with no possible invocation cannot observe the input. Reject any other
// capture: a called closure could make a host read through that input on a later trip.
std::optional<std::pair<Node, size_t>> consumer(
    const rt::ResourceOwner &graphs, const ClosureTargets &targets, const rt::GCGraph &graph,
    Node parameter, Node except = rt::kInvalidNodeRef) {
    for (auto user : graph.view().users(parameter, Group::Context)) {
        if (graph.node(user)->kind != Kind::Bind)
            return {};
        const auto *target = rt::ownerGraphById(graphs, graph.calleeIdOf(user));
        if (!target || !targets.uninvoked(*target))
            return {};
    }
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

struct Use {
    const rt::GCGraph *graph;
    Node node;
    size_t ordinal;
};

std::vector<Use> pathToRetain(
    const rt::ResourceOwner &graphs, const ClosureTargets &targets, const rt::GCGraph &owner,
    Node parameter, Node recur, core::OperId retain) {
    const rt::GCGraph *graph = &owner;
    std::set<const rt::GCGraph *> visited;
    std::vector<Use> path;
    while (visited.insert(graph).second) {
        const bool outer = graph == &owner;
        const auto use =
            consumer(graphs, targets, *graph, parameter, outer ? recur : rt::kInvalidNodeRef);
        if (!use)
            return {};
        const auto [node, ordinal] = *use;
        if (!demands(*graph, outer ? recur : graph->returnNodeRef(), node))
            return {};
        path.push_back({graph, node, ordinal});
        if (graph->node(node)->kind == Kind::Oper &&
            graph->nodeBodyAs<rt::GCOperBody>(node)->oper == retain)
            return path;
        // A captured constant function can become a direct call only once its owner
        // has been inlined. The splice still has to resolve that actual carrier.
        const auto *callee = targets.at(*graph, node);
        if (!callee || ordinal >= callee->normPorts().size() || targets.escapes(*callee) ||
            targets.callers(*callee).size() != 1)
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
    core::context::Context &context, const runtime::Program *program, core::OperId retain,
    runtime::CommittedGraphs *out) {
    if (out != nullptr)
        out->clear();
    if (!program || !program->root())
        return program;
    const auto owner = rt::frozenResourceOwner(*program);
    core::mm::NoCollectionScope noCollection;
    rt::RuntimeGraphDraftSession session(context.shared_from_this(), program);
    std::optional<ClosureTargets> targets;
    bool changed = false;
    for (auto *graph : session.collectReachableRuntimeGraphs())
        for (auto recur : rt::liveNodesOf(*graph)) {
            if (graph->node(recur)->kind != Kind::Func ||
                (owner.callee ? dynamic_cast<const rt::GCGraph *>(owner.callee(*graph, recur))
                              : nullptr) != graph)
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
                    targets.emplace(owner, *program->root(), ClosureTargetScope::GraphDependencies);
                const auto path = pathToRetain(owner, *targets, *graph, parameter, recur, retain);
                if (path.empty() || mayWriteCapturedObjects(owner, *targets, *graph))
                    continue;
                // A partial splice is private to this transaction. On refusal, return the
                // input program with its original calls and observations intact.
                if (!exposeRetain(session, session.edit(graph), path, parameter, recur, i))
                    return program;
                changed = true;
                break;
            }
        }
    if (!changed)
        return program;
    runtime::CommittedGraphs moved;
    const auto *committed = session.commit(nullptr, false, out != nullptr ? &moved : nullptr);
    if (out != nullptr)
        *out = std::move(moved);
    return committed;
}
} // namespace camel::tiles
