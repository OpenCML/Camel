// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Share already-demanded array transfers through private closure captures.

#include "tiles/internal/resident_capture.h"

#include "camel/core/context/context.h"
#include "camel/core/mm/gen.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"
#include "tiles/device.h"
#include "tiles/internal/closure_targets.h"
#include "tiles/internal/lowering.h"

#include <algorithm>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace camel::tiles {
namespace {
namespace rt  = runtime;
namespace sem = core::sem;
using Node    = rt::gc_node_ref_t;
using Kind    = rt::GCNodeKind;

bool isArrayTransfer(const rt::GCGraph &graph, Node node, core::OperId transfer) {
    const auto *header = graph.node(node);
    return header && header->kind == Kind::Oper &&
           graph.nodeBodyAs<rt::GCOperBody>(node)->oper == transfer &&
           graph.normInputsOf(node).size() == 1 && graph.withInputsOf(node).empty() &&
           deviceArrayType(header->dataType());
}

bool constructsClosure(const rt::GCGraph &graph, Node node) {
    return graph.node(node)->kind == Kind::Bind;
}

// Each edge in the walk is a value the source must evaluate in the capture's activation.
// A dependency through a branch, loop or join can belong to a different dynamic path.
std::vector<bool> eagerInputs(const rt::GCGraph &graph, Node capture, bool throughInline = false) {
    const auto activation = [&](Node value) {
        auto region = graph.nodeRegion(value);
        while (throughInline && region != 0 &&
               graph.region(region)->kind == rt::GCRegionKind::Inline)
            region = graph.region(region)->parent;
        return region;
    };
    const auto region = activation(capture);
    std::vector<bool> seen(graph.nodeCount());
    std::vector<Node> work{capture};
    while (!work.empty()) {
        const auto node = work.back();
        work.pop_back();
        if (node == rt::kInvalidNodeRef || seen.at(node) || activation(node) != region)
            continue;
        seen[node]      = true;
        const auto kind = graph.node(node)->kind;
        if (rt::ownsControlRegions(kind))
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
    const rt::ResourceOwner &owner, const rt::GCGraph &graph, std::span<const Node> live,
    Node source, Node upload, Node capture) {
    // The closure can be called after another writer in this activation.
    for (auto node : live) {
        if (node == upload || node == capture)
            continue;
        for (const auto &access : rt::resourcesOf(owner, graph, node).accesses) {
            if (!sem::writes(access.mode) || (access.resource.cls != sem::ResourceClass::Unknown &&
                                              access.resource.cls != sem::ResourceClass::Object))
                continue;
            if ((access.anyValue || access.value == rt::kInvalidNodeRef ||
                 rt::mayAlias(owner, graph, source, access.value)) &&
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
    const rt::ResourceOwner &owner, const rt::GCGraph &graph, std::span<const Node> live,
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
                !mayChangeInput(owner, graph, live, input, upload, capture)) {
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
    const rt::ResourceOwner &graphs, const ClosureTargets &targets, const rt::GCGraph &owner,
    Node closure);

void rememberReuses(
    rt::RuntimeGraphDraftSession &session, const rt::ResourceOwner &owner, rt::GCGraph *base,
    core::OperId retain, const ClosureTargets &targets, std::vector<Change> &changes,
    std::vector<BlockCaptureInputs> &overrides) {
    const auto *graph = rt::ownerGraphById(owner, base->id());
    if (!graph)
        return;
    const auto live = rt::liveNodesOf(*graph);
    std::unordered_map<Node, std::vector<Node>> uploads;
    for (auto node : live)
        if (isArrayTransfer(*graph, node, retain))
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
        auto next = reusedInputs(owner, *graph, live, uploads, capture);
        if (std::ranges::equal(next, graph->withInputsOf(capture)) ||
            !privateCaptureUse(owner, targets, *graph, capture))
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

/// The plan, kept to the graphs the rewrite visits. `writeBlockObservations` writes an observation
/// into the graph it was planned for, and it visits the graphs of the commit closure: a graph the
/// commit does not keep is not run, so no host read of its values exists to materialize, and an
/// observation planned there is one the write can never place. Planning it anyway leaves the write
/// with a promise it cannot keep, so the plan is cut here -- the pass's own scope is what it
/// commits, and this is that scope stated where the plan is made rather than where it is written.
std::vector<BlockObservation> withinRewriteClosure(
    rt::RuntimeGraphDraftSession &session, const rt::ResourceOwner &graphs,
    std::vector<BlockObservation> observations) {
    std::unordered_set<const rt::GCGraph *> rewritten;
    for (auto *graph : session.collectReachableRuntimeGraphs())
        if (const auto *frozen = rt::ownerGraphById(graphs, graph->id()))
            rewritten.insert(frozen);
    std::erase_if(observations, [&](const BlockObservation &observation) {
        return !rewritten.contains(observation.graph);
    });
    return observations;
}

bool writesObjects(const rt::ResourceOwner &owner, const rt::GCGraph &graph, Node node) {
    const auto effects = rt::resourcesOf(owner, graph, node);
    return std::ranges::any_of(effects.accesses, [](const auto &access) {
        return sem::writes(access.mode) && (access.resource.cls == sem::ResourceClass::Object ||
                                            access.resource.cls == sem::ResourceClass::Unknown);
    });
}

bool privateCaptureUse(
    const rt::ResourceOwner &graphs, const ClosureTargets &targets, const rt::GCGraph &owner,
    Node closure) {
    const auto *callee = rt::ownerGraphById(graphs, owner.calleeIdOf(closure));
    if (!callee || targets.escapes(*callee))
        return false;
    const auto reads = targets.callers(*callee);
    if (reads.size() != 1 || targets.at(*reads.front().graph, reads.front().call) != callee ||
        mayWriteCapturedObjects(graphs, targets, *callee))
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
                return privateCaptureUse(graphs, targets, owner, nested.front());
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
               !rt::orderedBefore(*reader, read, node) && writesObjects(graphs, *reader, node);
    });
}

} // namespace

bool mayWriteCapturedObjects(
    const rt::ResourceOwner &graphs, const ClosureTargets &targets, const rt::GCGraph &root) {
    namespace sem = core::sem;
    std::vector<const rt::GCGraph *> pending{&root};
    std::set<const rt::GCGraph *> seen;
    while (!pending.empty()) {
        const auto *graph = pending.back();
        pending.pop_back();
        if (!seen.insert(graph).second)
            continue;
        for (auto node : rt::liveNodesOf(*graph)) {
            const auto effects = rt::resourcesOf(graphs, *graph, node);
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
                kind == Kind::Func
                    ? (graphs.callee
                           ? dynamic_cast<const rt::GCGraph *>(graphs.callee(*graph, node))
                           : nullptr)
                    : targets.at(*graph, node);
            if (!callee || callee->returnNodeRef() == rt::kInvalidNodeRef)
                return true;
            pending.push_back(callee);
        }
    }
    return false;
}

std::vector<RegionInputCapture> regionInputCaptures(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, std::span<const size_t> members,
    std::span<const size_t> inputs) {
    std::vector<RegionInputCapture> result;
    if (members.empty())
        return result;
    const auto live = rt::liveNodesOf(graph);
    for (auto closure : live) {
        if (!constructsClosure(graph, closure))
            continue;
        if (!rt::ownerGraphById(graphs, graph.calleeIdOf(closure)))
            continue;
        const auto eager = eagerInputs(graph, closure);
        if (std::ranges::none_of(members, [&](size_t id) { return eager[id]; }))
            continue;
        for (auto input : graph.withInputsOf(closure))
            if (deviceArrayType(graph.node(input)->dataType()) &&
                std::ranges::find(inputs, input) != inputs.end() &&
                std::ranges::none_of(members, [&](size_t member) {
                    return mayChangeInput(
                        graphs,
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
    rt::RuntimeGraphDraftSession &session, const rt::ResourceOwner &graphs, const rt::GCGraph &root,
    std::span<const OriginalCapture> originals) {
    if (originals.empty())
        return true;
    std::vector<BlockCaptureInputs> overrides;
    const ClosureTargets targets(graphs, root);
    for (const auto &original : originals) {
        const auto *graph = rt::ownerGraphById(graphs, original.graph->id());
        const auto refs   = session.committedNodeRefs(original.graph);
        auto inputs       = original.inputs;
        for (auto &input : inputs)
            input = refs[input];
        if (refs[original.closure] == rt::kInvalidNodeRef ||
            std::ranges::find(inputs, rt::kInvalidNodeRef) != inputs.end() ||
            !privateCaptureUse(graphs, targets, *graph, refs[original.closure]))
            return false;
        overrides.push_back({graph, refs[original.closure], std::move(inputs)});
    }
    const auto unmodified = planBlockObservations(graphs, root, overrides);
    const auto rewritten  = planBlockObservations(graphs, root);
    return unmodified && rewritten && key(*unmodified) == key(*rewritten);
}

std::optional<std::vector<BlockObservation>> reuseResidentCaptures(
    rt::RuntimeGraphDraftSession &session, const rt::ResourceOwner &graphs, const rt::GCGraph &root,
    core::OperId retain) {
    auto original = planBlockObservations(graphs, root);
    if (!original)
        return std::nullopt;
    const ClosureTargets targets(graphs, root);
    std::vector<Change> changes;
    std::vector<BlockCaptureInputs> overrides;
    for (auto *graph : session.collectReachableRuntimeGraphs())
        rememberReuses(session, graphs, graph, retain, targets, changes, overrides);
    if (changes.empty())
        return withinRewriteClosure(session, graphs, std::move(*original));

    // Prove the alternate capture edges against the same private graph and node numbering.
    // An observing host edge may not be added by the optimization.
    auto proof = planBlockObservations(graphs, root, overrides);
    if (!proof || key(*proof) != key(*original))
        return withinRewriteClosure(session, graphs, std::move(*original));

    for (const auto &change : changes) {
        auto &draft = session.edit(change.base).edit();
        rt::GraphDraft::NamedEdit edit(draft, rt::EditKind::Outline);
        draft.setWithInputs(change.capture, change.inputs);
    }
    // After the edits, so that the plan is cut by the same closure the write will walk.
    return withinRewriteClosure(session, graphs, std::move(*proof));
}

namespace {
// The already materialized host array must stay private. A scalar result cannot
// give a second reader a writable alias to that array.
bool privateScalarRead(const rt::GCGraph &graph, Node value) {
    const auto uses = graph.uses().norm(value);
    if (uses.size() != 1 || !graph.uses().with(value).empty() || graph.returnNodeRef() == value)
        return false;
    const auto *reader = graph.node(uses.front());
    return reader->kind == Kind::Oper && !reader->dataType()->isGCTraced() &&
           core::OperatorTable::instance()
               .find(graph.nodeBodyAs<rt::GCOperBody>(uses.front())->oper)
               .value_or(core::OperatorTraits{})
               .pure;
}

bool hostCapture(const rt::GCGraph &graph, Node port, core::OperId download) {
    if (graph.returnNodeRef() == port || !graph.uses().with(port).empty())
        return false;
    size_t observations = 0;
    for (auto node : graph.uses().norm(port)) {
        if (graph.node(node)->kind != Kind::Oper)
            return false;
        if (isArrayTransfer(graph, node, download)) {
            ++observations;
            continue;
        }
        const auto *lower = operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(node)->oper);
        if (!lower || lower->kind != LoweringKind::StaticQuery)
            return false;
    }
    return observations == 1;
}

bool mayWriteBeforeCall(
    const rt::ResourceOwner &owner, const rt::GCGraph &graph, std::span<const Node> live,
    Node mirror, Node read) {
    for (auto node : live) {
        if (node == mirror || node == read || rt::orderedBefore(graph, node, mirror) ||
            rt::orderedBefore(graph, read, node))
            continue;
        for (const auto &access : rt::resourcesOf(owner, graph, node).accesses) {
            const auto cls = access.resource.cls;
            if (sem::writes(access.mode) &&
                (cls == sem::ResourceClass::Unknown || cls == sem::ResourceClass::Object ||
                 cls == sem::ResourceClass::Foreign))
                return true;
        }
    }
    return false;
}
} // namespace

const rt::Program *shareHostCaptureReads(
    core::context::Context &context, const rt::Program *program, core::OperId download,
    rt::CommittedGraphs *out) {
    using Node = rt::gc_node_ref_t;
    if (out != nullptr)
        out->clear();
    if (!program || !program->root())
        return program;
    const auto owner = rt::frozenResourceOwner(*program);
    core::mm::NoCollectionScope noCollection;
    rt::RuntimeGraphDraftSession session(context.shared_from_this(), program);
    std::optional<ClosureTargets> targets;
    bool changed = false;
    for (auto *graph : session.collectReachableRuntimeGraphs()) {
        const auto live = rt::liveNodesOf(*graph);
        std::unordered_map<Node, std::vector<Node>> mirrors;
        for (auto node : live)
            if (isArrayTransfer(*graph, node, download) && privateScalarRead(*graph, node))
                mirrors[graph->normInputsOf(node).front()].push_back(node);
        if (mirrors.empty())
            continue;
        for (auto closure : live) {
            if (!constructsClosure(*graph, closure))
                continue;
            const auto args = graph->withInputsOf(closure);
            if (std::ranges::none_of(args, [&](Node arg) { return mirrors.contains(arg); }))
                continue;
            const auto *callee = rt::ownerGraphById(owner, graph->calleeIdOf(closure));
            if (!callee || callee->closureNodes().size() != args.size())
                continue;
            if (!targets)
                targets.emplace(owner, *program->root(), ClosureTargetScope::GraphDependencies);
            const auto uses = graph->uses().norm(closure);
            if (uses.size() != 1 || !graph->uses().with(closure).empty() ||
                !graph->uses().sync(closure).empty() || !graph->uses().order(closure).empty() ||
                rt::nodeOperatorOf(*graph, uses.front()) != rt::NodeOperator::Fill ||
                graph->nodeRegion(closure) != graph->nodeRegion(uses.front()))
                continue;
            const auto aggregateInputs = eagerInputs(*graph, uses.front());
            const auto sites           = targets->callers(*callee);
            if (targets->escapes(*callee) || sites.size() != 1 ||
                targets->at(*sites.front().graph, sites.front().call) != callee ||
                mayWriteCapturedObjects(owner, *targets, *callee))
                continue;
            const auto [reader, read] = sites.front();
            const auto demanded       = eagerInputs(*reader, read, true);
            Node last                 = read;
            if (reader == graph) {
                if (!demanded[uses.front()])
                    continue;
            } else {
                // The private aggregate may be both returned and unpacked by a
                // unique caller. Check the interval on each side of that call.
                const auto callers = targets->callers(*graph);
                if (graph->returnNodeRef() != uses.front() || callers.size() != 1 ||
                    callers.front().graph != reader || !demanded[callers.front().call] ||
                    targets->at(*reader, callers.front().call) != graph ||
                    mayWriteBeforeCall(
                        owner,
                        *reader,
                        rt::liveNodesOf(*reader),
                        callers.front().call,
                        read))
                    continue;
                last = uses.front();
            }
            std::vector<Node> next(args.begin(), args.end());
            for (size_t slot = 0; slot < args.size(); ++slot) {
                const auto it = mirrors.find(args[slot]);
                if (it == mirrors.end() ||
                    !hostCapture(*callee, callee->closureNodes()[slot], download))
                    continue;
                for (auto mirror : it->second) {
                    // Reach the mirror via the private aggregate consumed by this call.
                    // A control arm or a loop can have a different dynamic demand.
                    if (!graph->node(args[slot])
                             ->dataType()
                             ->equals(graph->node(mirror)->dataType()) ||
                        !aggregateInputs[mirror] ||
                        graph->nodeRegion(mirror) != graph->nodeRegion(closure) ||
                        rt::orderedBefore(*graph, closure, mirror) ||
                        mayWriteBeforeCall(owner, *graph, live, mirror, last))
                        continue;
                    next[slot] = mirror;
                    break;
                }
            }
            if (std::ranges::equal(args, next))
                continue;
            auto &draft = session.edit(graph).edit();
            rt::GraphDraft::NamedEdit edit(draft, rt::EditKind::Outline);
            draft.setWithInputs(closure, next);
            changed = true;
        }
    }
    if (!changed)
        return program;
    rt::CommittedGraphs moved;
    const auto *committed = session.commit(nullptr, false, out != nullptr ? &moved : nullptr);
    if (out != nullptr)
        *out = std::move(moved);
    return committed;
}

} // namespace camel::tiles
