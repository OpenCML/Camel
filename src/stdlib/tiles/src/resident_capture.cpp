// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Share an already-demanded upload through an ordinary array closure capture.

#include "tiles/internal/resident_capture.h"

#include "camel/runtime/draft_session.h"
#include "camel/runtime/resources.h"
#include "tiles/device.h"

#include <algorithm>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace camel::tiles {
namespace {
namespace rt  = runtime;
namespace sem = core::sem;
using Node    = rt::gc_node_ref_t;
using Kind    = rt::GCNodeKind;

bool isRetain(const rt::GCGraph &graph, Node node, core::OperId retain) {
    const auto *header = graph.node(node);
    return header && header->kind == Kind::Oper &&
           graph.nodeBodyAs<rt::GCOperBody>(node)->oper == retain &&
           graph.normInputsOf(node).size() == 1 && graph.withInputsOf(node).empty() &&
           deviceArrayType(header->dataType());
}

bool constructsClosure(const rt::GCGraph &graph, Node node) {
    const auto *header = graph.node(node);
    return header && header->kind == Kind::Fill &&
           graph.nodeBodyAs<rt::GCFillBody>(node)->fillKind == rt::GCFillKind::FunctionClosure;
}

// Each edge in the walk is a value the source must evaluate in the capture's activation.
// A dependency through a branch, loop or join can belong to a different dynamic path.
std::vector<bool> eagerInputs(const rt::GCGraph &graph, Node capture) {
    const auto region = graph.nodeRegion(capture);
    std::vector<bool> seen(graph.nodeCount());
    std::vector<Node> work{capture};
    while (!work.empty()) {
        const auto node = work.back();
        work.pop_back();
        if (node == rt::kInvalidNodeRef || seen.at(node) || graph.nodeRegion(node) != region)
            continue;
        seen[node]      = true;
        const auto kind = graph.node(node)->kind;
        if (kind == Kind::Brch || kind == Kind::Join || kind == Kind::Loop || kind == Kind::Each)
            continue;
        if (kind == Kind::Gate) {
            work.push_back(rt::forwardedInputOf(graph, node));
            continue;
        }
        for (auto inputs : {graph.normInputsOf(node), graph.withInputsOf(node)})
            work.insert(work.end(), inputs.begin(), inputs.end());
    }
    return seen;
}

bool mayChangeInput(
    const rt::Program &program, const rt::GCGraph &graph, std::span<const Node> live, Node source,
    Node upload, Node capture) {
    // The closure can be called after another writer in this activation.
    for (auto node : live) {
        if (node == upload || node == capture)
            continue;
        for (const auto &access : rt::resourcesOf(program, graph, node).accesses) {
            if (!sem::writes(access.mode) || (access.resource.cls != sem::ResourceClass::Unknown &&
                                              access.resource.cls != sem::ResourceClass::Object))
                continue;
            if ((access.anyValue || access.value == rt::kInvalidNodeRef ||
                 rt::mayAlias(program, graph, source, access.value)) &&
                !rt::orderedBefore(graph, node, upload))
                return true;
        }
    }
    return false;
}

std::vector<Node> reusedInputs(
    const rt::Program &program, const rt::GCGraph &graph, std::span<const Node> live,
    const std::unordered_map<Node, std::vector<Node>> &uploads, Node capture) {
    const auto present = graph.withInputsOf(capture);
    const auto eager   = eagerInputs(graph, capture);
    std::vector<Node> next(present.begin(), present.end());
    for (auto &input : next) {
        // Match the exact SSA edge so replacing it cannot drop an independent wait.
        const auto found = uploads.find(input);
        if (found == uploads.end())
            continue;
        const auto *type = graph.node(input)->dataType();
        for (const auto upload : found->second) {
            if (eager[upload] && type->equals(graph.node(upload)->dataType()) &&
                !mayChangeInput(program, graph, live, input, upload, capture)) {
                input = upload;
                break;
            }
        }
    }
    return next;
}

struct Change {
    rt::GCGraph *base;
    Node capture;
    std::vector<Node> inputs;
};

void rememberReuses(
    rt::RuntimeGraphDraftSession &session, const rt::Program &program, rt::GCGraph *base,
    core::OperId retain, std::vector<Change> &changes, std::vector<BlockCaptureInputs> &overrides) {
    const auto *graph = program.graph(base->id());
    if (!graph)
        return;
    const auto live = rt::liveNodesOf(*graph);
    std::unordered_map<Node, std::vector<Node>> uploads;
    for (auto node : live)
        if (isRetain(*graph, node, retain))
            uploads[graph->normInputsOf(node).front()].push_back(node);
    if (uploads.empty())
        return;

    std::vector<Node> toDraft;
    if (graph != base) {
        const auto toFrozen = session.committedNodeRefs(base);
        toDraft.resize(graph->nodeCount(), rt::kInvalidNodeRef);
        for (Node node = 0; node < toFrozen.size(); ++node)
            if (toFrozen[node] != rt::kInvalidNodeRef)
                toDraft.at(toFrozen[node]) = node;
    }
    const auto ref = [&](Node node) { return toDraft.empty() ? node : toDraft.at(node); };
    for (auto capture : live) {
        if (!constructsClosure(*graph, capture))
            continue;
        auto next = reusedInputs(program, *graph, live, uploads, capture);
        if (std::ranges::equal(next, graph->withInputsOf(capture)))
            continue;
        const auto target = ref(capture);
        if (target == rt::kInvalidNodeRef)
            continue;
        auto draftInputs = next;
        for (auto &input : draftInputs)
            input = ref(input);
        if (std::ranges::find(draftInputs, rt::kInvalidNodeRef) != draftInputs.end())
            continue;
        overrides.push_back({graph, capture, std::move(next)});
        changes.push_back({base, target, std::move(draftInputs)});
    }
}

using Observation = std::tuple<rt::GraphId, Node, Node, rt::PortRole>;

std::set<Observation> key(std::span<const BlockObservation> observations) {
    std::set<Observation> result;
    for (const auto &entry : observations)
        result.emplace(entry.graph->id(), entry.value, entry.reader, entry.role);
    return result;
}

} // namespace

std::optional<std::vector<BlockObservation>> reuseResidentCaptures(
    rt::RuntimeGraphDraftSession &session, const rt::Program &preview, const rt::GCGraph &root,
    core::OperId retain) {
    auto original = planBlockObservations(preview, root);
    if (!original)
        return std::nullopt;
    std::vector<Change> changes;
    std::vector<BlockCaptureInputs> overrides;
    for (auto *graph : session.collectReachableRuntimeGraphs())
        rememberReuses(session, preview, graph, retain, changes, overrides);
    if (changes.empty())
        return original;

    // Prove the alternate capture edges against the same private graph and node numbering.
    // An observing host edge may not be added by the optimization.
    auto proof = planBlockObservations(preview, root, overrides);
    if (!proof || key(*proof) != key(*original))
        return original;

    for (const auto &change : changes) {
        auto &draft = session.edit(change.base).edit();
        rt::GraphDraft::NamedEdit edit(draft, rt::EditKind::Outline);
        draft.setWithInputs(change.capture, change.inputs);
    }
    return proof;
}

} // namespace camel::tiles
