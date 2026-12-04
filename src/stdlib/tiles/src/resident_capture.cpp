// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Share an already-demanded upload through an ordinary array closure capture.

#include "tiles/internal/resident_capture.h"

#include "camel/runtime/draft_session.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/resources.h"
#include "graph/graph_view.h"
#include "tiles/device.h"
#include "tiles/internal/closure_targets.h"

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
    return graph.node(node)->kind == Kind::Bind;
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
        if (kind == Kind::Brch || kind == Kind::Loop || kind == Kind::Each)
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

// A closure returned in an eager aggregate is first observable with that aggregate. When
// the closure has no other user, capturing an upload the aggregate already demands can
// neither start that upload earlier nor leak it down an untaken path.
std::vector<bool> demandedAtReturn(const rt::GCGraph &graph, Node capture) {
    const auto result = graph.returnNodeRef();
    const auto &uses  = graph.uses();
    if (result == rt::kInvalidNodeRef ||
        rt::nodeOperatorOf(graph, result) != rt::NodeOperator::Fill ||
        graph.nodeRegion(result) != graph.nodeRegion(capture) || uses.norm(capture).size() != 1 ||
        uses.norm(capture).front() != result || !uses.with(capture).empty() ||
        !uses.sync(capture).empty() || !uses.order(capture).empty())
        return {};
    return eagerInputs(graph, result);
}

std::vector<Node> reusedInputs(
    const rt::Program &program, const rt::GCGraph &graph, std::span<const Node> live,
    const std::unordered_map<Node, std::vector<Node>> &uploads, Node capture) {
    const auto present  = graph.withInputsOf(capture);
    const auto eager    = eagerInputs(graph, capture);
    const auto returned = demandedAtReturn(graph, capture);
    std::vector<Node> next(present.begin(), present.end());
    for (auto &input : next) {
        // Match the exact SSA edge so replacing it cannot drop an independent wait.
        const auto found = uploads.find(input);
        if (found == uploads.end())
            continue;
        const auto *type = graph.node(input)->dataType();
        for (const auto upload : found->second) {
            const bool required = eager[upload] || (!returned.empty() && returned[upload] &&
                                                    !rt::orderedBefore(graph, capture, upload));
            if (required && type->equals(graph.node(upload)->dataType()) &&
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

bool privateCaptureUse(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &owner,
    Node closure);

void rememberReuses(
    rt::RuntimeGraphDraftSession &session, const rt::Program &program, rt::GCGraph *base,
    core::OperId retain, const ClosureTargets &targets, std::vector<Change> &changes,
    std::vector<BlockCaptureInputs> &overrides) {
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
        if (std::ranges::equal(next, graph->withInputsOf(capture)) ||
            !privateCaptureUse(program, targets, *graph, capture))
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

using Observation = std::tuple<rt::GraphId, Node, Node, rt::PortRole, std::vector<Node>>;

std::set<Observation> key(std::span<const BlockObservation> observations) {
    std::set<Observation> result;
    for (const auto &entry : observations)
        result
            .emplace(entry.graph->id(), entry.value, entry.reader, entry.role, entry.hostCaptures);
    return result;
}

bool writesObjects(const rt::Program &program, const rt::GCGraph &graph, Node node) {
    const auto effects = rt::resourcesOf(program, graph, node);
    return std::ranges::any_of(effects.accesses, [](const auto &access) {
        return sem::writes(access.mode) && (access.resource.cls == sem::ResourceClass::Object ||
                                            access.resource.cls == sem::ResourceClass::Unknown);
    });
}

bool privateCaptureUse(
    const rt::Program &program, const ClosureTargets &targets, const rt::GCGraph &owner,
    Node closure) {
    const auto *callee = program.graph(owner.calleeIdOf(closure));
    if (!callee || targets.escapes(*callee))
        return false;
    const auto reads = targets.callers(*callee);
    if (reads.size() != 1 || targets.at(*reads.front().graph, reads.front().call) != callee ||
        mayWriteCapturedObjects(program, targets, *callee))
        return false;
    const auto [reader, read] = reads.front();
    if (reader == &owner)
        return eagerInputs(owner, read)[closure];
    // A private closure may be called directly from another private closure returned by
    // this producer. Match the actual BIND slot to the call's function operand: knowing
    // just the code target would confuse different captures of the same function.
    const auto nested = owner.uses().with(closure);
    if (owner.uses().norm(closure).empty() && nested.size() == 1) {
        const auto bind      = rt::bindOf(owner, nested.front());
        const auto arguments = reader->withInputsOf(read);
        if (bind && bind->target == reader->id() && !arguments.empty() &&
            std::ranges::count(bind->captures, closure) == 1) {
            const auto slot  = std::ranges::find(bind->captures, closure) - bind->captures.begin();
            const auto ports = reader->closureNodes();
            if (static_cast<size_t>(slot) < ports.size() && ports[slot] == arguments.front())
                return privateCaptureUse(program, targets, owner, nested.front());
        }
    }
    // A private result may carry the closure one call up. Both calls must run
    // in the same activation and the read must demand the producer's result.
    // Across that boundary the full alias provenance is unknown, so reject any
    // possible object writer between the calls.
    const auto calls = targets.callers(owner);
    if (calls.size() != 1 || calls.front().graph != reader ||
        targets.at(*reader, calls.front().call) != &owner ||
        !eagerInputs(*reader, read)[calls.front().call])
        return false;
    const auto write = calls.front().call;
    return std::ranges::none_of(rt::liveNodesOf(*reader), [&](Node node) {
        return node != write && node != read && !rt::orderedBefore(*reader, node, write) &&
               !rt::orderedBefore(*reader, read, node) && writesObjects(program, *reader, node);
    });
}

} // namespace

bool mayWriteCapturedObjects(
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

std::vector<RegionInputCapture> regionInputCaptures(
    const rt::Program &program, const rt::GCGraph &graph, std::span<const size_t> members,
    std::span<const size_t> inputs) {
    std::vector<RegionInputCapture> result;
    if (members.empty())
        return result;
    const auto live = rt::liveNodesOf(graph);
    for (auto closure : live) {
        if (!constructsClosure(graph, closure))
            continue;
        if (!program.graph(graph.calleeIdOf(closure)))
            continue;
        const auto eager = eagerInputs(graph, closure);
        if (std::ranges::none_of(members, [&](size_t id) { return eager[id]; }))
            continue;
        for (auto input : graph.withInputsOf(closure))
            if (deviceArrayType(graph.node(input)->dataType()) &&
                std::ranges::find(inputs, input) != inputs.end() &&
                std::ranges::none_of(members, [&](size_t member) {
                    return mayChangeInput(
                        program,
                        graph,
                        live,
                        input,
                        static_cast<rt::gc_node_ref_t>(member),
                        closure);
                }))
                result.push_back({closure, input});
    }
    return result;
}

bool preservesCaptureObservations(
    rt::RuntimeGraphDraftSession &session, const rt::Program &preview, const rt::GCGraph &root,
    std::span<const OriginalCapture> originals) {
    if (originals.empty())
        return true;
    std::vector<BlockCaptureInputs> overrides;
    const ClosureTargets targets(preview, root);
    for (const auto &original : originals) {
        const auto *graph = preview.graph(original.graph->id());
        const auto refs   = session.committedNodeRefs(original.graph);
        auto inputs       = original.inputs;
        for (auto &input : inputs)
            input = refs[input];
        if (refs[original.closure] == rt::kInvalidNodeRef ||
            std::ranges::find(inputs, rt::kInvalidNodeRef) != inputs.end() ||
            !privateCaptureUse(preview, targets, *graph, refs[original.closure]))
            return false;
        overrides.push_back({graph, refs[original.closure], std::move(inputs)});
    }
    const auto unmodified = planBlockObservations(preview, root, overrides);
    const auto rewritten  = planBlockObservations(preview, root);
    return unmodified && rewritten && key(*unmodified) == key(*rewritten);
}

std::optional<std::vector<BlockObservation>> reuseResidentCaptures(
    rt::RuntimeGraphDraftSession &session, const rt::Program &preview, const rt::GCGraph &root,
    core::OperId retain) {
    auto original = planBlockObservations(preview, root);
    if (!original)
        return std::nullopt;
    const ClosureTargets targets(preview, root);
    std::vector<Change> changes;
    std::vector<BlockCaptureInputs> overrides;
    for (auto *graph : session.collectReachableRuntimeGraphs())
        rememberReuses(session, preview, graph, retain, targets, changes, overrides);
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
