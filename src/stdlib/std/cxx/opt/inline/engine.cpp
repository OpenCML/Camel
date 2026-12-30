// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Shared runtime rewrite engine for GCGraph-native optimization passes.
 *
 * This file hosts the actual multi-phase rewrite loop used by:
 * - `std::opt::inline`: inline only
 * - `std::opt::devirtualize`: static-call devirtualization only
 * - `std::opt::specialize`: direct-call specialization only
 * - `std::opt`: call-rewrite rounds of the integrated optimizer
 *
 * Keeping the execution engine here avoids smuggling extra optimization phases
 * behind the `InlineRewritePass` wrapper and makes the pass surface explicit.
 */

#include "engine.h"
#include "camel/core/context/context.h"
#include "camel/facts/arrangeable.h"
#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/control.h"
#include "camel/runtime/node_operator.h"

#include "../generic/rewrite.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/source/manager.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/shaped_operators.h"
#include "camel/passes/opt/inline.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/program.h"
#include "camel/utils/log.h"
#include "camel/utils/pointer_set.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/runtime/env_table.h"
#include <algorithm>
#include <format>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;
using camel::runtime::GCRegion;
using camel::runtime::GCRegionKind;
using camel::runtime::kInvalidNodeRef;

constexpr size_t kRuntimeRewriteApplyBudget = 256;

bool hasAnyRewritePhaseEnabled(const OptimizeRewriteConfig &config) {
    return config.enableInlining || config.enableDevirtualization || config.enableSpecialization;
}

bool shouldInlineTarget(
    bool isSmallSubgraph, bool isBranchArmHead, const InlineRewriteConfig &config) {
    switch (config.inlineStrategy) {
    case InlineTargetStrategy::Small:
        return isSmallSubgraph && !isBranchArmHead;
    case InlineTargetStrategy::Arm:
        return isBranchArmHead;
    case InlineTargetStrategy::Hybrid:
        return isSmallSubgraph || isBranchArmHead;
    default:
        return false;
    }
}

/// True when the region a node lies in is one an inline splice added to this graph, directly or
/// through the region that holds it: its nodes are a copy of another function's body, not this
/// function's own computation (GCRegionKind::Inline, camel/runtime/graph.h).
bool nodeCameFromInlineSplice(const GCGraph *graph, uint32_t region) {
    for (uint32_t id = region; id != 0;) {
        const GCRegion *holder = graph->region(id);
        if (!holder) {
            break;
        }
        if (holder->kind == GCRegionKind::Inline) {
            return true;
        }
        id = holder->parent;
    }
    return false;
}

/// The source position `ref` is written at, as a key that tells it apart from other positions:
/// the span its origin resolves to, or the origin itself when the span is not known, and 0 when the
/// node has no origin. Spans and origins are ids of their own, so the high bit keeps them apart.
uint64_t originKeyOf(
    const camel::graph::Graph *graph, const camel::source::SourceContext *source,
    gc_node_ref_t ref) {
    const uint64_t origin = graph->view().originOf(ref);
    if (origin == 0) {
        return 0;
    }
    if (source != nullptr) {
        if (const auto *record = source->origin(origin);
            record != nullptr && record->primarySpan != camel::source::kInvalidSpanId) {
            return (uint64_t{1} << 63) | record->primarySpan;
        }
    }
    return origin;
}

/// The function's own computation: the OPERs, the calls it makes and the structural nodes
/// (PICK/LOOP/FUNC) it is made of. A constant (DATA), a parameter (PORT), a GATE and the
/// bookkeeping an inline splice adds (a GATE per argument, the nodes of a function the
/// splice copied in) are not counted. This is the measure of "how small is the function"
/// (InlineRewriteConfig::smallSubgraphMaxComputeNodes) and what a message about a callee's size
/// reports.
///
/// What the language writes as one operator is one computation, even where the front end builds it
/// from several nodes at one source position: `a ?? b` is a tag_is_null, a tag_null_value and the
/// branch and join that choose between them (camel/core/operator_table.h), and counting each of
/// them made `main` of test/cases/modules/onnx/export_loop.cml -- three prints, one `??`, one
/// export_model call -- read as nine and be refused as too big to inline, which stopped the export.
/// The nodes of that lowering count once (the coalesce positions this function collects first);
/// every other node counts for itself, so a function is measured by the compute nodes it is written
/// as.
///
/// The count is read off the graph the round began with -- the draft's `calleeGraphOf` answers the
/// committed graph, not the draft -- so what a round splices or folds cannot move it: the same
/// function answers the same twice in one round, and its answer changes only when a round commits a
/// change to that function.
size_t inlinedComputeNodeCount(const GCGraph *graph, const camel::source::SourceContext *source) {
    if (!graph) {
        return 0;
    }
    // The source positions where `??` was lowered, whose nodes are one operation (see above).
    std::unordered_set<uint64_t> coalesceSpans;
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const auto *node = *it;
        if (node == nullptr || node->kind != GCNodeKind::Oper) {
            continue;
        }
        const auto *body = graph->nodeBodyAs<camel::runtime::GCOperBody>(it.ref());
        if (body == nullptr || (body->oper != camel::core::oper::TagIsNull &&
                                body->oper != camel::core::oper::TagNullValue)) {
            continue;
        }
        if (const uint64_t span = originKeyOf(graph, source, it.ref()); span != 0) {
            coalesceSpans.insert(span);
        }
    }
    size_t count = 0;
    std::unordered_set<uint64_t> counted; // the `??` groups already counted
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const auto *node = *it;
        if (!node) {
            continue;
        }
        switch (graph->view().kindOf(it.ref())) {
        case camel::graph::NodeKind::Data: // a constant
        case camel::graph::NodeKind::Port: // a parameter
        case camel::graph::NodeKind::Gate: // orders a value after something; a splice adds one per
                                           // argument
            continue;
        case camel::graph::NodeKind::Oper:
        case camel::graph::NodeKind::Func:
        case camel::graph::NodeKind::Call:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Pick:
        case camel::graph::NodeKind::Loop:
        case camel::graph::NodeKind::Each:
        case camel::graph::NodeKind::Join:
            break;
        }
        if (nodeCameFromInlineSplice(graph, graph->nodeRegion(it.ref()))) {
            continue;
        }
        if (!coalesceSpans.empty()) {
            const uint64_t key = originKeyOf(graph, source, it.ref());
            if (key != 0 && coalesceSpans.contains(key) && !counted.insert(key).second) {
                continue; // the rest of the `??` written at that position
            }
        }
        count++;
    }
    return count;
}

bool isSmallRuntimeSubgraphForInline(
    const GCGraph *bodyGraph, const InlineRewriteConfig &config,
    const camel::source::SourceContext *source) {
    return bodyGraph &&
           inlinedComputeNodeCount(bodyGraph, source) <= config.smallSubgraphMaxComputeNodes;
}

/// Nodes of `graph` that inlining copies (all but constants and ports). This is what the copy
/// costs the growth budget and the owner cap; how small the function is is a different question
/// (inlinedComputeNodeCount).
size_t inlinedNodeCount(const GCGraph *graph) {
    size_t count = 0;
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const auto *node = *it;
        count += node && node->kind != GCNodeKind::Data && node->kind != GCNodeKind::Port ? 1 : 0;
    }
    return count;
}

/// The same count for the callee as this session now has it: a graph the session already edited
/// is copied from its draft, and an inlining earlier in the round may have grown it well past the
/// graph the program still holds. Counting the program's graph would charge the nodes the callee
/// had before the round for the nodes it has now, and a chain of calls inlined into one another in
/// one round would copy each link at the size of the one before it.
size_t inlinedNodeCount(
    const camel::runtime::RuntimeGraphDraftSession &session, const GCGraph *graph) {
    const auto *transaction = session.tryDraft(graph);
    if (transaction == nullptr) {
        return inlinedNodeCount(graph);
    }
    const auto &draft = transaction->graph();
    size_t count      = 0;
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        const auto *header = draft.header(id);
        count += header && draft.alive(id) && header->kind != GCNodeKind::Data &&
                         header->kind != GCNodeKind::Port
                     ? 1
                     : 0;
    }
    return count;
}

/// True when running `graph` has a node that is not freely schedulable
/// (camel/facts/arrangeable.h): an effect, an operator that may fault, a conversion that can
/// fail, a call of a function value (callee unknown here), or a graph it reaches that has one. A
/// body like that runs after the effects its arguments waited for, and must keep doing so once it
/// is spliced in. A cycle of graphs is free when none of its members has such a node of its own.
bool bodyNeedsOrder(
    const camel::runtime::Program &program, const GCGraph *graph,
    std::unordered_set<const GCGraph *> &seen) {
    if (!graph || !seen.insert(graph).second) {
        return false;
    }
    const camel::runtime::EnvTable *table = program.enclosingTable(*graph);
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const auto *node = *it;
        if (!node) {
            continue;
        }
        switch (graph->view().kindOf(it.ref())) {
        case camel::graph::NodeKind::Call:
            return true;
        case camel::graph::NodeKind::Oper:
            if (!camel::facts::nodeIsFreelyArrangeable(*graph, it.ref())) {
                return true;
            }
            break;
        case camel::graph::NodeKind::Func:
            if (bodyNeedsOrder(program, program.calleeOf(table, *graph, it.ref()), seen)) {
                return true;
            }
            break;
        case camel::graph::NodeKind::Loop:
        case camel::graph::NodeKind::Each:
            // A loop and an each are their regions (design principles 4.3):
            // neither names a graph, so there is nothing here to walk. The nodes written inside a
            // round are nodes of this graph, and this walk has visited them already; reading an
            // `Each` as "a node with a body to order" would order a body that is already in hand.
            break;
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Port:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Pick:
        case camel::graph::NodeKind::Join:
        case camel::graph::NodeKind::Gate:
            break;
        }
    }
    for (auto *sub : program.subGraphs(*graph)) {
        if (bodyNeedsOrder(program, sub, seen)) {
            return true;
        }
    }
    return false;
}

bool bodyNeedsOrder(const camel::runtime::Program &program, const GCGraph *graph) {
    std::unordered_set<const GCGraph *> seen;
    return bodyNeedsOrder(program, graph, seen);
}

/// True when values of `type` may hold a function: inlining a callee returning one exposes the
/// closure it builds, so that calls of it can be devirtualized (autodiff's (value, pullback)).
bool mayHoldFunction(const camel::core::type::Type *type) {
    using camel::core::type::TypeCode;
    if (!type) {
        return false;
    }
    if (type->code() == TypeCode::Function) {
        return true;
    }
    if (type->code() == TypeCode::Tuple) {
        for (auto *element : static_cast<const camel::core::type::TupleType *>(type)->types()) {
            if (mayHoldFunction(element)) {
                return true;
            }
        }
    }
    return false;
}

/// Whether the function's exit type may hold a function value. The only reading is the graph's own
/// type, which the view answers, so this asks the graph by value and not the representation.
bool returnsClosure(const camel::graph::Graph *graph) {
    const auto *type = graph ? graph->view().funcType() : nullptr;
    return type && type->hasExitType() && mayHoldFunction(type->exitType());
}

/// The callee of each direct call in `graph`, read from the session's draft where the graph is
/// being edited (calls of graphs created in this session exist only there).
std::vector<const camel::graph::Graph *>
directCallees(const camel::runtime::RuntimeGraphDraftSession &session, const GCGraph *graph) {
    std::vector<const camel::graph::Graph *> callees;
    if (const auto *transaction = session.tryDraft(graph)) {
        const auto &draft = transaction->graph();
        for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            const auto *header = draft.header(id);
            if (!header || header->kind != GCNodeKind::Func) {
                continue;
            }
            if (auto *callee = draft.calleeGraphOf(id)) {
                callees.push_back(callee);
            }
        }
        return callees;
    }
    const camel::runtime::EnvTable *table = session.work().enclosingTable(*graph);
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        if (auto *callee = session.work().calleeOf(table, *graph, it.ref())) {
            callees.push_back(callee);
        }
    }
    return callees;
}

/// The nodes `id` runs after other than through `skip` (its transitive inputs of every kind).
std::vector<bool> upstreamOf(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, gc_node_ref_t skip) {
    const auto &draft = transaction.graph();
    std::vector<bool> seen(draft.nodeSlotCount(), false);
    std::vector<gc_node_ref_t> work;
    for (const auto &inputs : std::views::single(draft.dependenciesOf(id))) {
        work.insert(work.end(), inputs.begin(), inputs.end());
    }
    while (!work.empty()) {
        const gc_node_ref_t n = work.back();
        work.pop_back();
        if (n >= seen.size() || seen[n] || n == skip) {
            continue;
        }
        seen[n] = true;
        for (const auto &inputs : std::views::single(draft.dependenciesOf(n))) {
            work.insert(work.end(), inputs.begin(), inputs.end());
        }
    }
    return seen;
}

bool isDraftBranchArmHead(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t nodeId) {
    const auto &draft = transaction.graph();
    if (!draft.alive(nodeId)) {
        return false;
    }
    // The head of an arm is a node of the arm's region that none of the arm's other nodes feed or
    // order: the first thing the arm does when it is taken.
    uint32_t region = draft.nodeRegion(nodeId);
    while (region != 0 && region < draft.regionCount() &&
           (draft.region(region).kind == camel::runtime::GCRegionKind::Inline ||
            draft.region(region).kind == camel::runtime::GCRegionKind::Block ||
            draft.region(region).kind == camel::runtime::GCRegionKind::Dead)) {
        region = draft.region(region).parent;
    }
    if (region == 0 || region >= draft.regionCount() ||
        draft.region(region).kind != camel::runtime::GCRegionKind::Arm) {
        return false;
    }
    const auto fedByTheArm = [&](gc_node_ref_t input) {
        return draft.alive(input) && draft.regionWithin(draft.nodeRegion(input), region);
    };
    std::vector<gc_node_ref_t> reads;
    for (const camel::graph::EdgeKind kind :
         {camel::graph::EdgeKind::Data, camel::graph::EdgeKind::Sync}) {
        for (const auto pred : draft.view().predecessors(nodeId, kind)) {
            reads.push_back(pred);
        }
    }
    for (auto inputs : {std::span<const gc_node_ref_t>(reads)}) {
        if (std::ranges::any_of(inputs, fedByTheArm)) {
            return false;
        }
    }
    return true;
}

/// The graphs a macro operator that is still in the program will transform.
///
/// A macro operator over a function value (`grad(f)`) rewrites f's graph. `std::macro` expands
/// it ahead of time; when it has not run (or could not evaluate the call), the operator runs
/// with the program and transforms whatever graph the rewrite passes left. Such transforms are
/// written against the graph as compiled. The pullback builder of `autodiff` takes one pullback
/// per branch-arm call, so it rejects an arm that was merged into its owner, and it crashes on
/// the shape recursion compaction leaves (the recursive call inlined into the arm, which makes
/// the arm's graph an arm of itself). So nothing is inlined into the graphs an unexpanded macro
/// operator can still reach: its function operand, and what that calls or holds as a function
/// constant, including the copies specialization made of them earlier in the same session. Calls
/// of these graphs from elsewhere are inlined as usual (the copy belongs to the caller).
struct MacroOperandGraphs {
    std::unordered_set<const camel::graph::Graph *> graphs;
    /// A macro operator takes a function that is not a constant of the graph (a parameter, the
    /// result of a call): any function of the program may reach it.
    bool all = false;
    /// The closure holds a macro operator, so the set above depends on the drafts.
    bool present = false;

    bool contains(const camel::graph::Graph *graph) const { return all || graphs.contains(graph); }
};

/// The graph of the function value `ref` of `graph`: a function constant (a DATA node) or the
/// graph a BIND names, or null.
GCGraph *functionConstantGraph(
    const camel::runtime::Program &program, const GCGraph *graph, gc_node_ref_t ref) {
    using camel::core::type::TypeCode;
    const auto *node = graph->node(ref);
    if (node->kind == GCNodeKind::Bind) {
        return program.calleeOf(program.enclosingTable(*graph), *graph, ref);
    }
    if (node->kind != GCNodeKind::Data || node->dataIndex >= 0 || !node->dataType() ||
        node->dataType()->code() != TypeCode::Function) {
        return nullptr;
    }
    auto *function = camel::core::rtdata::fromSlot<::Function *>(
        graph->staticArea()->get<slot_t>(static_cast<size_t>(-node->dataIndex)));
    return function ? function->graph() : nullptr;
}

MacroOperandGraphs collectMacroOperandGraphs(
    const camel::runtime::RuntimeGraphDraftSession &session,
    const std::vector<GCGraph *> &closure) {
    using camel::core::type::TypeCode;
    MacroOperandGraphs result;
    std::vector<const GCGraph *> work;
    for (auto *graph : closure) {
        if (!graph) {
            continue;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const auto *node = *it;
            if (!node || node->kind != GCNodeKind::Oper) {
                continue;
            }
            const auto *operBody = graph->nodeBodyAs<camel::runtime::GCOperBody>(it.ref());
            const auto &operators = camel::core::OperatorTable::instance();
            if (operBody == nullptr || !operators.isMacro(operBody->oper) ||
                !operators.keepsOperandAsCompiled(operBody->oper)) {
                continue;
            }
            result.present = true;
            for (auto inputs : {graph->normInputsOf(it.ref()), graph->withInputsOf(it.ref())}) {
                for (gc_node_ref_t input : inputs) {
                    const auto *operand = graph->node(input);
                    if (!operand->dataType() || operand->dataType()->code() != TypeCode::Function) {
                        continue;
                    }
                    if (operand->kind == GCNodeKind::Oper) {
                        const auto *body = graph->nodeBodyAs<camel::runtime::GCOperBody>(input);
                        if (body != nullptr && operators.isMacro(body->oper)) {
                            continue; // the result of another macro operator, handled at that one
                        }
                    }
                    auto *target = functionConstantGraph(session.work(), graph, input);
                    if (!target) {
                        result.all = true;
                        return result;
                    }
                    if (result.graphs.insert(target).second) {
                        work.push_back(target);
                    }
                }
            }
        }
    }
    const auto reach = [&](GCGraph *target) {
        if (target && result.graphs.insert(target).second) {
            work.push_back(target);
        }
    };
    while (!work.empty()) {
        const auto *graph = work.back();
        work.pop_back();
        // A graph this session already edited calls what its draft calls: a specialization
        // made in this session is a new graph that only the draft refers to, and it is as much
        // part of what the operator transforms as the function it was copied from.
        if (const auto *transaction = session.tryDraft(graph)) {
            const auto &draft = transaction->graph();
            for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                const auto *header = draft.header(id);
                if (!header ||
                    (header->kind != GCNodeKind::Func && header->kind != GCNodeKind::Bind)) {
                    continue;
                }
                reach(draft.calleeGraphOf(id));
            }
            const auto slots = draft.staticSlots();
            const auto types = draft.staticSlotTypes();
            for (size_t i = 1; i < slots.size() && i < types.size(); ++i) {
                if (types[i] && types[i]->code() == TypeCode::Function) {
                    auto *function = camel::core::rtdata::fromSlot<::Function *>(slots[i]);
                    reach(function ? function->graph() : nullptr);
                }
            }
        }
        if (!graph->hasNodePayload()) {
            continue;
        }
        const camel::runtime::EnvTable *table = session.work().enclosingTable(*graph);
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            if (!*it) {
                continue;
            }
            auto *target = session.work().calleeOf(table, *graph, it.ref());
            if (!target) {
                target = functionConstantGraph(session.work(), graph, it.ref());
            }
            reach(target);
        }
    }
    return result;
}

/// What one analysis of the closure's call graph says: which component each graph is in, which
/// graphs recurse, which are entry graphs, and from which graphs a recursive graph is reachable.
/// Every table is keyed by a graph, and the key is the graph's *identity*
/// (`camel::graph::Graph`), not its representation: what a table stores is the pointer, and a
/// pointer hashes and compares as the pointer it already was (design principles 2.3: a graph's
/// identity is the value, not a number and not a class of the graph's storage). Nothing here reads
/// a graph, so nothing here needs a representation type.
struct RuntimeCallGraphSccInfo {
    std::unordered_map<const camel::graph::Graph *, size_t> componentOf;
    std::vector<std::vector<const camel::graph::Graph *>> components;
    std::unordered_set<const camel::graph::Graph *> recursiveGraphs;
    std::unordered_set<const camel::graph::Graph *> componentEntryGraphs;
    std::unordered_set<const camel::graph::Graph *> externallyCalledGraphs;
    // Graphs from which a recursive graph is reachable (recursive graphs included).
    std::unordered_set<const camel::graph::Graph *> reachesRecursion;
};

RuntimeCallGraphSccInfo analyzeRuntimeCallGraphScc(
    const camel::runtime::Program &program, const std::vector<GCGraph *> &closure) {
    RuntimeCallGraphSccInfo info;
    std::unordered_map<const camel::graph::Graph *, size_t> indexOf;
    indexOf.reserve(closure.size());
    for (size_t i = 0; i < closure.size(); ++i) {
        indexOf.emplace(closure[i], i);
    }

    std::vector<std::vector<size_t>> edges(closure.size());
    std::vector<std::vector<size_t>> reverseEdges(closure.size());
    for (size_t i = 0; i < closure.size(); ++i) {
        auto *graph = closure[i];
        if (!graph) {
            continue;
        }
        const camel::runtime::EnvTable *table = program.enclosingTable(*graph);
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            // A FUNC node calls its callee the way a function called from a loop body calls the
            // function the loop is in; the loop itself names no graph (design principles 4.3).
            for (auto *callee : {program.calleeOf(table, *graph, it.ref())}) {
                if (!callee) {
                    continue;
                }
                auto calleeIt = indexOf.find(callee);
                if (calleeIt == indexOf.end()) {
                    continue;
                }
                edges[i].push_back(calleeIt->second);
                reverseEdges[calleeIt->second].push_back(i);
            }
        }
    }

    std::vector<size_t> order;
    order.reserve(closure.size());
    std::vector<bool> visited(closure.size(), false);
    std::function<void(size_t)> dfs1 = [&](size_t u) {
        if (visited[u]) {
            return;
        }
        visited[u] = true;
        for (size_t v : edges[u]) {
            dfs1(v);
        }
        order.push_back(u);
    };
    for (size_t i = 0; i < closure.size(); ++i) {
        dfs1(i);
    }

    std::fill(visited.begin(), visited.end(), false);
    std::function<void(size_t, std::vector<size_t> &)> dfs2 = [&](size_t u,
                                                                  std::vector<size_t> &component) {
        if (visited[u]) {
            return;
        }
        visited[u] = true;
        component.push_back(u);
        for (size_t v : reverseEdges[u]) {
            dfs2(v, component);
        }
    };

    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        std::vector<size_t> component;
        dfs2(*it, component);
        if (component.empty()) {
            continue;
        }
        const size_t componentId = info.components.size();
        info.components.emplace_back();
        auto &graphsInComponent = info.components.back();
        graphsInComponent.reserve(component.size());
        for (size_t idx : component) {
            info.componentOf.emplace(closure[idx], componentId);
            graphsInComponent.push_back(closure[idx]);
        }

        bool isRecursive = component.size() > 1;
        if (!isRecursive) {
            const size_t u = component.front();
            isRecursive    = std::find(edges[u].begin(), edges[u].end(), u) != edges[u].end();
        }
        if (isRecursive) {
            for (size_t idx : component) {
                info.recursiveGraphs.insert(closure[idx]);
            }
        }

        // SCC entry graphs are nodes that receive edges from outside the SCC.
        // When inlining recursive components, callers may inline helper graphs
        // inside the SCC, but must not inline the SCC entry back into the
        // component or the graph size will grow without bound.
        for (size_t idx : component) {
            if (!reverseEdges[idx].empty()) {
                info.externallyCalledGraphs.insert(closure[idx]);
            }
            for (size_t pred : reverseEdges[idx]) {
                if (std::find(component.begin(), component.end(), pred) == component.end()) {
                    info.componentEntryGraphs.insert(closure[idx]);
                    break;
                }
            }
        }
        if (isRecursive &&
            std::ranges::none_of(graphsInComponent, [&](const camel::graph::Graph *graph) {
                return info.componentEntryGraphs.contains(graph);
            })) {
            // DCE can remove the last external call while the graph registry still retains
            // this SCC. With no known entry there is no profitable compaction boundary:
            // inlining its members into each other only expands an unused recursive cycle.
            // Keep every member as a boundary until an external call identifies an entry.
            info.componentEntryGraphs.insert(graphsInComponent.begin(), graphsInComponent.end());
        }
    }

    std::vector<size_t> work;
    for (size_t i = 0; i < closure.size(); ++i) {
        if (info.recursiveGraphs.contains(closure[i])) {
            info.reachesRecursion.insert(closure[i]);
            work.push_back(i);
        }
    }
    while (!work.empty()) {
        const size_t v = work.back();
        work.pop_back();
        for (size_t u : reverseEdges[v]) {
            if (info.reachesRecursion.insert(closure[u]).second) {
                work.push_back(u);
            }
        }
    }
    return info;
}

/// Whether inlining this call would put a recursive graph into its own component's body: the
/// decision reads no graph content -- two null checks, a set membership and two map lookups on the
/// analysis above -- so `caller` and `callee` are the graphs' identity and not their
/// representation.
bool shouldSkipRecursiveInline(
    const camel::graph::Graph *caller, const camel::graph::Graph *callee,
    const RuntimeCallGraphSccInfo &sccInfo, const InlineRewriteConfig &config) {
    if (!caller || !callee) {
        return true;
    }
    if (!sccInfo.recursiveGraphs.contains(callee)) {
        return false;
    }

    const auto callerIt = sccInfo.componentOf.find(caller);
    const auto calleeIt = sccInfo.componentOf.find(callee);
    if (callerIt == sccInfo.componentOf.end() || calleeIt == sccInfo.componentOf.end()) {
        return false;
    }

    if (callerIt->second != calleeIt->second) {
        // External callers must not inline a recursive graph wholesale into
        // their own body. The profitable transformation is to compact helper
        // graphs inside the recursive SCC itself so the recursive entry graph
        // becomes scheduler/JIT-friendly, while keeping the recursive cycle
        // encapsulated inside that graph.
        return true;
    }

    if (config.blockCallsToSccEntryCallees && sccInfo.componentEntryGraphs.contains(callee)) {
        return true;
    }
    return false;
}

/// A direct call examined and left, while the graphs are still at hand (see InlineDeclined). The
/// two graphs are kept as identities: what the record says about them is their names, which the
/// view answers when the record is made.
struct DeclinedCall {
    const camel::graph::Graph *caller;
    const camel::graph::Graph *callee;
    InlineDecline why;
    size_t calleeNodes;
    size_t calleeComputeNodes;
    size_t callerNodes;
    size_t callSites;
    /// Where the call is written (see InlineDeclined::origin): taken here, because the graphs the
    /// position is read from are replaced by the commit that follows the run.
    camel::source::origin_id_t origin;
    /// The call node in the caller graph, for a reason the splice decided at the node itself
    /// (`InlineDecline::ValueExit`); `0` for the reasons decided before a call node is examined.
    gc_node_ref_t callNode = 0;
};

/// Where the call `id` of the draft being examined is written: the call node's own position, or the
/// definition of the callee it leaves when the compiler built the call and gave it none. A graph's
/// call of the function it was compiled from -- the entry graph's call of `main` -- is of the
/// second kind, and "inlining 'main' into '__root__'" is a statement about `main`, so the
/// function's definition is the place the reader can look at. Neither is invented: a call with no
/// position and a callee the compiler built (a specialization, a lifted closure) has nothing to
/// point at, and `kInvalidOriginId` says so -- a constant inside the callee's body is not where the
/// call is.
camel::source::origin_id_t leftCallOrigin(
    const camel::core::context::Context *context, const camel::runtime::GraphDraft &draft,
    gc_node_ref_t id, const GCGraph *callee) {
    const uint64_t callOrigin = draft.nodeOrigin(id);
    if (callOrigin != camel::source::kInvalidOriginId) {
        return callOrigin;
    }
    if (context == nullptr || callee == nullptr) {
        return camel::source::kInvalidOriginId;
    }
    const auto source = context->sourceContext();
    if (!source) {
        return camel::source::kInvalidOriginId;
    }
    const uint64_t definition = source->debugMap().graphOrigin(callee->id());
    return definition;
}

/// The direct calls of the graphs in the closure, kept up to date as the session rewrites
/// graphs: the number of calls of each graph, and a stamp per graph that changes whenever
/// something the examination of that graph reads changes (its own draft, the number of calls of
/// a graph it calls, the closure). A graph examined without result keeps its stamp and the
/// calls it declined, so that the rounds after it need not examine it again until the stamp
/// differs. Counting the closure again for every inline made one inline cost (graphs x nodes):
/// 405 s for std::opt::inline on a 36,000-node program of 1,732 graphs.
class CallBook {
  public:
    explicit CallBook(const camel::runtime::RuntimeGraphDraftSession &session)
        : session_(session) {}

    size_t calls(const camel::graph::Graph *callee) const {
        const auto it = index_.find(callee);
        return it == index_.end() ? 0 : slots_[it->second].calls;
    }

    bool counted(const camel::graph::Graph *graph) const {
        const auto it = index_.find(graph);
        return it != index_.end() && slots_[it->second].counted;
    }

    /// Counts the calls of `graph` anew: it entered the closure, or its draft changed.
    void recount(const GCGraph *graph) { replaceHeld(graph, directCallees(session_, graph)); }

    /// `graph` left the closure: its calls no longer count.
    void forget(const camel::graph::Graph *graph) {
        replaceHeld(graph, {});
        slots_[slotOf(graph)].counted = false;
        slots_[slotOf(graph)].clean.reset();
    }

    /// `graph`'s draft was rewritten.
    void rewritten(const GCGraph *graph) {
        ++slots_[slotOf(graph)].own;
        recount(graph);
    }

    /// Everything a scan reads may have changed (the closure, the analyses over it).
    void invalidateAll() { ++global_; }

    /// What the examination of `graph` reads, as one number that changes when any of it does.
    uint64_t stampOf(const camel::graph::Graph *graph) const {
        const auto it = index_.find(graph);
        return it == index_.end() ? global_ : stampOf(slots_[it->second]);
    }

    /// The examination of `graph` found nothing to do, and declined `declined`.
    void examined(const camel::graph::Graph *graph, std::vector<DeclinedCall> declined) {
        Slot &slot = slots_[slotOf(graph)];
        slot.clean = Clean{stampOf(slot), std::move(declined)};
    }

    /// The calls declined by the last examination of `graph`, when nothing it read has changed
    /// since and it found nothing to do; null otherwise.
    const std::vector<DeclinedCall> *unchangedExamination(const camel::graph::Graph *graph) const {
        const auto it = index_.find(graph);
        if (it == index_.end()) {
            return nullptr;
        }
        const Slot &slot = slots_[it->second];
        return slot.clean && slot.clean->stamp == stampOf(slot) ? &slot.clean->declined : nullptr;
    }

  private:
    struct Clean {
        uint64_t stamp;
        std::vector<DeclinedCall> declined;
    };
    struct Slot {
        size_t calls = 0;
        bool counted = false;
        // Monotone, so that the sum of the ones a stamp reads changes exactly when one of them
        // does: `own` counts rewrites of the graph, `version` changes of its call count.
        uint64_t own     = 0;
        uint64_t version = 0;
        std::vector<uint32_t> held; // the callees counted for this graph, one entry per call
        std::optional<Clean> clean;
    };

    uint32_t slotOf(const camel::graph::Graph *graph) {
        const auto [it, inserted] = index_.try_emplace(graph, static_cast<uint32_t>(slots_.size()));
        if (inserted) {
            slots_.emplace_back();
        }
        return it->second;
    }

    uint64_t stampOf(const Slot &slot) const {
        uint64_t stamp = global_ + slot.own;
        for (uint32_t callee : slot.held) {
            stamp += slots_[callee].version;
        }
        return stamp;
    }

    void replaceHeld(
        const camel::graph::Graph *graph, const std::vector<const camel::graph::Graph *> &now) {
        std::vector<uint32_t> nowSlots;
        nowSlots.reserve(now.size());
        for (const auto *callee : now) {
            nowSlots.push_back(slotOf(callee));
        }
        const uint32_t self = slotOf(graph);
        std::unordered_map<uint32_t, long> delta;
        for (uint32_t callee : slots_[self].held) {
            --delta[callee];
        }
        for (uint32_t callee : nowSlots) {
            ++delta[callee];
        }
        for (const auto &[callee, change] : delta) {
            if (change != 0) {
                Slot &slot = slots_[callee];
                slot.calls = static_cast<size_t>(static_cast<long>(slot.calls) + change);
                ++slot.version;
            }
        }
        slots_[self].held    = std::move(nowSlots);
        slots_[self].counted = true;
    }

    const camel::runtime::RuntimeGraphDraftSession &session_;
    std::unordered_map<const camel::graph::Graph *, uint32_t> index_;
    std::vector<Slot> slots_;
    uint64_t global_ = 0;
};

/// Whether a node sits in a region this pass's inlining put down (an `Inline` region, or one
/// nested in it): the nodes a splice brought into the graph, as opposed to the ones the program
/// wrote there.
bool inSplicedRegion(const camel::runtime::GraphDraft &draft, gc_node_ref_t id) {
    uint32_t region = draft.nodeRegion(id);
    for (size_t step = 0; step < draft.regionCount(); ++step) {
        if (region == 0 || region >= draft.regionCount()) {
            return false;
        }
        const camel::runtime::GCRegion &record = draft.region(region);
        if (record.kind == GCRegionKind::Inline) {
            return true;
        }
        if (record.parent == region) {
            return false;
        }
        region = record.parent;
    }
    return false;
}

/// The rewritten program, or nullptr when nothing changed. `growthSpent` counts the nodes copied
/// so far against `growthBudget` (see OptimizeRewriteConfig::growthBudget). `declinedOut`
/// receives the direct calls the last round examined and did not inline, with the reason: the
/// last round of a session that changes nothing examines every call that is left.
const camel::runtime::Program *applyRuntimeOptimizeRewrite(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const OptimizeRewriteConfig &config, size_t growthBudget, size_t &growthSpent,
    std::vector<InlineDeclined> &declinedOut,
    const camel::graph::Graph **lastChangedOut = nullptr) {
    camel::runtime::RuntimeGraphDraftSession session(context, program);
    // Where a node is written, so that the size of a function counts one source operation once
    // however many nodes the front end built it from (see inlinedComputeNodeCount).
    const camel::source::SourceContext *const source =
        context ? context->sourceContext().get() : nullptr;
    bool changed              = false;
    size_t appliedInlineCount = 0;
    std::vector<DeclinedCall> declined;
    CAMEL_LOG_INFO_S("OptimizePass", "Runtime rewrite session started.");

    // What the analyses below were computed for: they depend on the closure's members (and on
    // the graphs, which the session does not change) and are computed again only when it grows.
    // The set and the last closure are the graphs' identities: they are counted and compared, and
    // never read, so `camel::graph::Graph` is what they hold (see RuntimeCallGraphSccInfo).
    camel::utils::PointerSet<camel::graph::Graph> closureSet;
    std::vector<const camel::graph::Graph *> previousClosure;
    RuntimeCallGraphSccInfo sccInfo;
    MacroOperandGraphs macroOperands;
    CallBook callBook(session);

    while (true) {
        declined.clear();
        const std::vector<GCGraph *> closure = session.collectReachableRuntimeGraphs();
        CAMEL_LOG_INFO_S(
            "OptimizePass",
            "Runtime rewrite collected reachable closure with {} graphs.",
            closure.size());

        const bool closureChanged =
            closureSet.size() != closure.size() ||
            !std::ranges::all_of(closure, [&](const camel::graph::Graph *g) {
                return closureSet.contains(g);
            });
        if (closureChanged) {
            camel::utils::PointerSet<camel::graph::Graph> members(closure.size());
            for (auto *member : closure) {
                members.insert(member);
            }
            for (auto *left : previousClosure) {
                if (!members.contains(left)) {
                    callBook.forget(left);
                }
            }
            previousClosure.assign(closure.begin(), closure.end());
            closureSet = std::move(members);
            for (auto *runtimeGraph : closure) {
                if (runtimeGraph && !callBook.counted(runtimeGraph)) {
                    callBook.recount(runtimeGraph);
                }
            }
            callBook.invalidateAll();
        }
        if (config.enableInlining) {
            if (closureChanged) {
                for (auto *runtimeGraph : closure) {
                    // A graph this session has a draft of is read through the draft: the closure
                    // follows the draft's live nodes, and the published graph still holds the calls
                    // the draft has since erased.
                    if (!runtimeGraph || session.hasDraft(runtimeGraph)) {
                        continue;
                    }
                    const camel::runtime::EnvTable *table =
                        session.work().enclosingTable(*runtimeGraph);
                    for (auto it = runtimeGraph->nodes().begin(); it != runtimeGraph->nodes().end();
                         ++it) {
                        const auto *node = *it;
                        if (!node || node->kind != GCNodeKind::Func) {
                            continue;
                        }
                        auto *callee = session.work().calleeOf(table, *runtimeGraph, it.ref());
                        if (!callee) {
                            continue;
                        }
                        if (!closureSet.contains(callee)) {
                            throw std::runtime_error(
                                std::format(
                                    "Runtime rewrite discovered FUNC node {} in graph '{}' with "
                                    "callee graph {:p} outside the reachable closure.",
                                    it.ref(),
                                    runtimeGraph->name(),
                                    static_cast<void *>(callee)));
                        }
                    }
                }

                sccInfo = analyzeRuntimeCallGraphScc(session.work(), closure);
                CAMEL_LOG_INFO_S(
                    "OptimizePass",
                    "Runtime rewrite SCC analysis finished: {} components, {} recursive graphs, "
                    "{} entry graphs.",
                    sccInfo.components.size(),
                    sccInfo.recursiveGraphs.size(),
                    sccInfo.componentEntryGraphs.size());
            }
            // Without a macro operator in the program the set is empty whatever the drafts hold.
            if (closureChanged || macroOperands.present) {
                macroOperands = collectMacroOperandGraphs(session, closure);
                if (macroOperands.present) {
                    callBook.invalidateAll();
                }
            }
        }

        bool roundChanged = false;
        bool restartRound = false;
        for (auto it = closure.rbegin(); it != closure.rend(); ++it) {
            auto *nextGraph = *it;
            if (!nextGraph) {
                continue;
            }

            // A graph examined without result (nothing specialized, devirtualized or inlined, no
            // candidate) is not examined again while what the examination read is the same.
            if (const auto *unchanged = callBook.unchangedExamination(nextGraph)) {
                declined.insert(declined.end(), unchanged->begin(), unchanged->end());
                continue;
            }
            const size_t declinedBefore = declined.size();
            bool graphRewritten         = false;

            CAMEL_LOG_INFO_S(
                "OptimizePass",
                "Runtime rewrite scanning graph '{}' for enabled phases.",
                nextGraph->name());
            auto &transaction = session.edit(nextGraph);
            auto &draft       = transaction.edit();
            // The rewrites of this graph are one `inline` edit of it (8.1): the gates and the
            // operands it rewires fold into that record instead of each noting itself.
            camel::runtime::GraphDraft::NamedEdit inlineEdit(
                draft,
                camel::runtime::EditKind::Inline);
            std::vector<gc_node_ref_t> funcNodes;
            std::vector<gc_node_ref_t> callNodes;
            funcNodes.reserve(draft.nodeCount());
            callNodes.reserve(draft.nodeCount());

            for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                const auto *header = draft.header(id);
                if (!header) {
                    continue;
                }
                if (header->kind == GCNodeKind::Func) {
                    funcNodes.push_back(id);
                } else if (header->kind == GCNodeKind::Call) {
                    callNodes.push_back(id);
                }
            }

            if (config.enableSpecialization) {
                for (gc_node_ref_t funcNodeId : funcNodes) {
                    if (!draft.alive(funcNodeId)) {
                        continue;
                    }
                    // A specialization is a copy of the callee, so its cost is known before it is
                    // made: the call is refused when the copy would not fit what is left, and the
                    // budget is never passed and then noticed. The cost is charged as it was
                    // checked, so growthSpent never exceeds growthBudget.
                    const GCGraph *const specializable = draft.calleeGraphOf(funcNodeId);
                    const size_t specializeCost = specializable ? specializable->nodeCount() : 0;
                    if (growthSpent + specializeCost > growthBudget) {
                        continue;
                    }
                    if (camel::runtime::specializeDirectFuncInDraft(
                            session,
                            transaction,
                            funcNodeId,
                            config.specializeOnFunctionValues)) {
                        changed = true;
                        if (lastChangedOut) {
                            *lastChangedOut = nextGraph;
                        }
                        roundChanged   = true;
                        graphRewritten = true;
                        // The copy is counted in full even when an existing one was reused.
                        growthSpent += specializeCost;
                    }
                }
            }

            if (config.enableDevirtualization) {
                for (gc_node_ref_t callNodeId : callNodes) {
                    if (!draft.alive(callNodeId)) {
                        continue;
                    }
                    // A callee projected out of a branch merge stays in the branch's own graph: the
                    // arms are regions of this graph, so the exporter evaluates the branch and
                    // calls an arm's closure inside its If. No rewrite across the branch is needed,
                    // and the sibling JOINs such a rewrite would add are not executable.
                    //
                    // A gate orders the callee value without changing it (`sync` code gates a
                    // callee after the previous statement), so the callee is read through it: the
                    // value a GATE hands on is the value it was given, and leaving the gate in
                    // front of the callee hid every callee this stage can name -- the projection a
                    // differentiated body reads its pullback out of is behind exactly such a gate.
                    // The FUNC keeps the gate as a control input (keepCalleeOrdering), so the
                    // ordering the gate carried stays where the statement wrote it.
                    if (camel::runtime::devirtualizeStaticCallInDraft(
                            session,
                            transaction,
                            callNodeId,
                            /*unwrapGatedCallee=*/true)) {
                        changed = true;
                        if (lastChangedOut) {
                            *lastChangedOut = nextGraph;
                        }
                        roundChanged   = true;
                        graphRewritten = true;
                    }
                }
            }
            // The direct-call counts are shared by the graphs of this round and by the rounds
            // that follow: a rewrite of a graph counts that graph's calls again.
            if (graphRewritten) {
                callBook.rewritten(nextGraph);
            }

            if (!config.enableInlining) {
                continue;
            }
            // An unexpanded macro operator will transform this graph and needs it as compiled
            // (see MacroOperandGraphs): nothing is inlined into it.
            if (macroOperands.contains(nextGraph)) {
                if (!graphRewritten) {
                    callBook.examined(nextGraph, {});
                }
                continue;
            }

            std::vector<gc_node_ref_t> candidates;
            candidates.reserve(draft.nodeCount());
            for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                const auto *header = draft.header(id);
                if (!header || header->kind != GCNodeKind::Func) {
                    continue;
                }
                if (draft.sourceRefOf(id) == kInvalidNodeRef) {
                    continue;
                }
                auto *const calleeGraph = draft.calleeGraphOf(id);
                if (!calleeGraph || calleeGraph == nextGraph) {
                    continue;
                }
                // Growth: the copy must fit the pass's budget and the owner's size cap. Both are
                // checked last (below), so that a call they stop is known to be one the engine
                // would otherwise have inlined.
                const size_t copied = inlinedNodeCount(session, calleeGraph);
                // How small the callee is: its own computation, not what a splice has added to
                // its body (see inlinedComputeNodeCount). Reported with a call the engine leaves.
                const size_t computed = inlinedComputeNodeCount(calleeGraph, source);
                const size_t calls    = callBook.calls(calleeGraph);
                const auto decline    = [&](InlineDecline why) {
                    declined.push_back(
                        {nextGraph,
                         calleeGraph,
                         why,
                         copied,
                         computed,
                         draft.nodeCount(),
                         calls,
                         leftCallOrigin(context.get(), draft, id, calleeGraph)});
                };
                // A declaration that writes a rule tag (`#vjp(rule)`, `#jvp(rule)`,
                // `#transpose(rule)`) keeps every call of it as a call. The rule is the derivative
                // of that function, read through the function where it is called (a declaration
                // fact of the callee's graph, `declaration_tags` in Camel); with the body spliced
                // into the caller there is no call left to read it through, and the caller takes
                // the rule's answer as its own -- a gradient of the caller whose declared type is
                // not the rule's answer is refused at run time, and a caller that calls the
                // decorated function twice answers the rule once. `opt::inline` (`expandable`,
                // stdlib/opt.cml) asks the same fact, so the two inliners leave the same calls.
                if (calleeGraph->declaresRule()) {
                    decline(InlineDecline::RuleTag);
                    continue;
                }
                // A graph whose own exit is a fault boundary (`try` block's body,
                // GraphExitBehavior::FaultsBecomeErrors) hands its caller its value boxed: the
                // exit is where a fault that reached it becomes the failed form of that value. A
                // copy of the body carries no exit with it, so the copy would hand on the body's
                // own value -- unboxed -- to a caller that is typed for the box. The boundary is
                // the call, so the call stays a call. The question is the callee's exit, not
                // whether a `try` block stands somewhere inside it: a function that contains one
                // and whose own exit is not a boundary is inlined as any other.
                if (calleeGraph->exitBehavior() ==
                    camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
                    decline(InlineDecline::FaultBoundary);
                    continue;
                }
                if (shouldSkipRecursiveInline(
                        nextGraph,
                        calleeGraph,
                        sccInfo,
                        config.inlineConfig)) {
                    decline(InlineDecline::Recursive);
                    continue;
                }
                // The inline history: a call of a function that lies in a copy inlined from that
                // same function is the recursion of the copy, not another call. Inlining it there
                // copies the function into itself, and the copy is what the next round inlines
                // into again: a recurrent step would grow a layer per round and never reach its
                // fixed point. The copy says where it came from (GCRegionKind::Inline,
                // camel/runtime/graph.h); the same callee is inlined again outside its copies.
                if (draft.inlinedCopyOf(id, calleeGraph)) {
                    decline(InlineDecline::InlinedCopy);
                    continue;
                }
                const bool overBudget = growthSpent + copied > growthBudget;
                const bool overOwner =
                    draft.nodeCount() + copied > config.inlineConfig.maxOwnerNodes;

                // Beyond small graphs, inlining a callee that reaches no recursion pays when it
                // cannot duplicate code (a graph with one call site) or duplicates little (see
                // duplicationBudgetNodes), or when it exposes a closure the callee builds, so
                // that calls of it can be devirtualized.
                // Graphs created in this session (specializations, lifted closures) are not in
                // the call-graph analysis yet; they qualify in the next session.
                const bool acyclic = sccInfo.componentOf.contains(calleeGraph) &&
                                     !sccInfo.reachesRecursion.contains(calleeGraph);
                const bool isSmall =
                    isSmallRuntimeSubgraphForInline(calleeGraph, config.inlineConfig, source) ||
                    (acyclic && calls == 1) || (acyclic && returnsClosure(calleeGraph)) ||
                    (acyclic && calls > 1 &&
                     (calls - 1) * copied <= config.inlineConfig.duplicationBudgetNodes);
                CAMEL_LOG_INFO_S(
                    "OptimizePass",
                    "Inline probe '{}' -> '{}': small={} acyclic={} calls={} closure={}.",
                    nextGraph->name(),
                    calleeGraph->name(),
                    isSmallRuntimeSubgraphForInline(calleeGraph, config.inlineConfig, source),
                    acyclic,
                    calls,
                    returnsClosure(calleeGraph));
                const bool isArm = isDraftBranchArmHead(transaction, id);
                const bool suppressNonRecursiveArmInlining =
                    config.inlineConfig.inlineStrategy == InlineTargetStrategy::Hybrid &&
                    isSmallRuntimeSubgraphForInline(nextGraph, config.inlineConfig, source) &&
                    sccInfo.externallyCalledGraphs.contains(nextGraph) &&
                    !sccInfo.recursiveGraphs.contains(nextGraph);
                if (suppressNonRecursiveArmInlining && isArm) {
                    decline(InlineDecline::Strategy);
                    continue;
                }
                if (!shouldInlineTarget(isSmall, isArm, config.inlineConfig)) {
                    decline(
                        isSmall     ? InlineDecline::Strategy
                        : !acyclic  ? InlineDecline::ReachesRecursion
                        : calls > 1 ? InlineDecline::Duplication
                                    : InlineDecline::Strategy);
                    continue;
                }
                if (overOwner || overBudget) {
                    decline(overOwner ? InlineDecline::OwnerSize : InlineDecline::GrowthBudget);
                    continue;
                }
                candidates.push_back(id);
            }

            CAMEL_LOG_INFO_S(
                "OptimizePass",
                "Graph '{}' collected {} inline candidates.",
                nextGraph->name(),
                candidates.size());

            for (gc_node_ref_t funcNodeId : candidates) {
                if (!draft.alive(funcNodeId)) {
                    continue;
                }
                const GCGraph *const callee = draft.calleeGraphOf(funcNodeId);
                const size_t copied         = inlinedNodeCount(session, callee);
                // The candidates were chosen against the budget as it stood when they were
                // collected, so each one that is applied narrows what the rest may spend: charge
                // before the copy again, or the candidates of one scan together pass the budget.
                if (growthSpent + copied > growthBudget) {
                    declined.push_back(
                        {nextGraph,
                         callee,
                         InlineDecline::GrowthBudget,
                         copied,
                         inlinedComputeNodeCount(callee, source),
                         draft.nodeCount(),
                         callBook.calls(callee),
                         leftCallOrigin(context.get(), draft, funcNodeId, callee)});
                    continue;
                }
                const camel::runtime::DraftInlineResult inlineResult =
                    camel::passes::opt::inlineCallInOrder(session, transaction, funcNodeId);
                if (!inlineResult) {
                    if (inlineResult.gaveUpOnValueExit) {
                        // The splice copied the body and found no answer to hand back: the call is
                        // left as it is, and this is the one way the engine learned nothing about a
                        // call it examined. Name it, with the node, so the program's remaining
                        // calls are all accounted for.
                        declined.push_back(
                            {nextGraph,
                             callee,
                             InlineDecline::ValueExit,
                             copied,
                             inlinedComputeNodeCount(callee, source),
                             draft.nodeCount(),
                             callBook.calls(callee),
                             leftCallOrigin(context.get(), draft, funcNodeId, callee),
                             static_cast<uint32_t>(funcNodeId)});
                    }
                    continue;
                }
                growthSpent += copied;
                changed = true;
                if (lastChangedOut) {
                    *lastChangedOut = nextGraph;
                }
                roundChanged = true;
                appliedInlineCount++;
                restartRound = true;
                callBook.rewritten(nextGraph);
                // Re-scan the reachable closure after every successful inline.
                // Hybrid inline changes control/value context for the remaining
                // FUNC nodes in the same owner graph, so a precomputed
                // candidate list can become stale within the same round.
                break;
            }
            if (restartRound) {
                break;
            }
            // A body spliced into this graph brings its calls with it. Before the splice, a call
            // whose callee is a tuple projection read a tuple another graph built (`sq.fwd`'s
            // `(value, pullback)`); after it, that tuple is a FILL of this graph and the callee is
            // nameable from here. Devirtualizing those calls is the difference between publishing a
            // call that names its callee and one the effect resolver has to read as "writes
            // everything", and a differentiated body's two calls both land in one region.
            //
            // That they do not write is a rule and not an assumption (design principles 12.1): a
            // reverse half only computes the transposed rules over the values its
            // forward recorded, and its type says so -- `modules/autodiff/pullback.cpp#pureClause`
            // publishes `pure` on every pullback and on the function value the forward hands out.
            // So naming them costs nothing, while leaving them unnamed costs the graph the order
            // completeness Analysis 4.1 asks for.
            //
            // This pass does not lean on that alone: if a pullback ever did touch a resource, the
            // commit of this very graph would refuse the body against the clause its type declares
            // before the reading mattered. Only the calls a splice brought in are taken: a call
            // the program wrote keeps whatever form it had, which is `std::opt::devirtualize`'s
            // business and not this pass's.
            if (config.enableInlining) {
                for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                    if (!draft.alive(id)) {
                        continue;
                    }
                    const camel::runtime::DraftNodeHeader *header = draft.header(id);
                    if (header == nullptr || header->kind != GCNodeKind::Call ||
                        !inSplicedRegion(draft, id)) {
                        continue;
                    }
                    if (camel::runtime::devirtualizeStaticCallInDraft(
                            session,
                            transaction,
                            id,
                            /*unwrapGatedCallee=*/true)) {
                        changed        = true;
                        roundChanged   = true;
                        graphRewritten = true;
                    }
                }
            }
            if (!graphRewritten && candidates.empty()) {
                callBook.examined(
                    nextGraph,
                    std::vector<DeclinedCall>(
                        declined.begin() + static_cast<std::ptrdiff_t>(declinedBefore),
                        declined.end()));
            }
            if (appliedInlineCount >= kRuntimeRewriteApplyBudget) {
                CAMEL_LOG_WARN_S(
                    "OptimizePass",
                    "Runtime rewrite stops at inline apply budget {}.",
                    kRuntimeRewriteApplyBudget);
                break;
            }
        }

        if (appliedInlineCount >= kRuntimeRewriteApplyBudget) {
            break;
        }
        if (!roundChanged) {
            break;
        }
    }

    // By name: the commit below replaces the graphs.
    declinedOut.clear();
    declinedOut.reserve(declined.size());
    for (const DeclinedCall &call : declined) {
        declinedOut.push_back(
            {std::string(call.caller->view().name()),
             std::string(call.callee->view().name()),
             call.why,
             call.calleeNodes,
             call.calleeComputeNodes,
             call.callerNodes,
             call.callSites,
             call.origin,
             call.callNode});
    }

    if (!changed) {
        return nullptr;
    }
    return session.commit();
}

} // namespace

namespace camel::passes::opt {

camel::runtime::DraftInlineResult inlineCallInOrder(
    camel::runtime::RuntimeGraphDraftSession &session,
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t funcNodeId, bool asArm) {
    auto &draft        = transaction.edit();
    const auto *header = draft.header(funcNodeId);
    if (!header || header->kind != GCNodeKind::Func) {
        return {};
    }
    // The call's users ran after it, so after what its arguments were computed
    // from (an effect before a statement feeding an argument). The inlined body may
    // not read every argument, so they wait on those explicitly.
    // Only sources a user reaches through the call alone need the explicit edge.
    // The same holds for the call's own control predecessors (a write the call was
    // ordered after): when the inlined body neither reads the argument that carried
    // that ordering nor has an effect of its own to hang it on (a recursion's base
    // case, a constant result), nothing else keeps the predecessor reachable, and a
    // write the program made was silently dropped.
    auto argSources = camel::passes::generic::orderedSources(transaction, funcNodeId);
    // And the other way round: the call ran after the ordered sources of ALL its
    // arguments, so the body must too, also where it does not read the argument
    // that carried the ordering (a read of a variable feeding an argument the
    // callee ignores: the callee's writes would otherwise be free to run before
    // that read, and the read would see them). Made explicit on the call before it
    // is spliced; the inliner hands a call's control predecessors to the body.
    // Only a body that has an effect, touches state or may fault cares when it runs; a callee
    // that is freely schedulable throughout (most of a tensor program) gets no extra edge.
    const bool calleeOrdered = bodyNeedsOrder(session.work(), draft.calleeGraphOf(funcNodeId));
    for (gc_node_ref_t source : argSources) {
        if (!calleeOrdered) {
            break;
        }
        if (draft.alive(source)) {
            camel::runtime::appendWait(transaction, source, funcNodeId);
        }
    }
    for (gc_node_ref_t pred : draft.waitInputsOf(funcNodeId)) {
        if (std::ranges::find(argSources, pred) == argSources.end()) {
            argSources.push_back(pred);
        }
    }
    std::vector<std::pair<gc_node_ref_t, std::vector<gc_node_ref_t>>> callUsers;
    if (!argSources.empty()) {
        for (auto group :
             {draft.normUsersOf(funcNodeId),
              draft.withUsersOf(funcNodeId),
              draft.syncUsersOf(funcNodeId)}) {
            for (gc_node_ref_t user : group) {
                if (std::ranges::find(callUsers, user, &decltype(callUsers)::value_type::first) !=
                    callUsers.end()) {
                    continue;
                }
                const auto before = upstreamOf(transaction, user, funcNodeId);
                std::vector<gc_node_ref_t> missing;
                for (gc_node_ref_t source : argSources) {
                    if (source != user && !before[source]) {
                        missing.push_back(source);
                    }
                }
                callUsers.emplace_back(user, std::move(missing));
            }
        }
    }
    // A merge that reads the call as the result of an arm is a user of another kind: the arms it
    // reads from, by position.
    std::vector<std::pair<gc_node_ref_t, std::vector<size_t>>> joinArms;
    for (const auto &[user, missing] : callUsers) {
        const auto *userHeader = draft.header(user);
        if (missing.empty() || !userHeader || !draft.view().isBranchValue(user)) {
            continue;
        }
        std::vector<size_t> arms;
        const auto results = draft.view().armResultsOf(user);
        for (size_t arm = 0; arm < results.size(); ++arm) {
            if (results[arm] == funcNodeId) {
                arms.push_back(arm);
            }
        }
        if (!arms.empty()) {
            joinArms.emplace_back(user, std::move(arms));
        }
    }
    const auto inlineResult =
        camel::runtime::inlineCallableInDraft(session, transaction, funcNodeId, asArm);
    if (!inlineResult) {
        return inlineResult;
    }
    for (const auto &[user, missing] : callUsers) {
        if (!draft.alive(user)) {
            continue;
        }
        std::vector<gc_node_ref_t> sources;
        for (gc_node_ref_t source : missing) {
            if (draft.alive(source) && std::ranges::find(sources, source) == sources.end()) {
                sources.push_back(source);
            }
        }
        if (sources.empty()) {
            continue;
        }
        const auto asArm =
            std::ranges::find(joinArms, user, &decltype(joinArms)::value_type::first);
        if (asArm != joinArms.end()) {
            // The call was the tail of an arm of this merge. What the call ran after is code
            // of that arm, and an arm is what its tail depends on: the wait belongs on the
            // tail. Put on the merge itself, it left the argument's code (which the inlined
            // body may not read at all) between the PICK and its merge in no arm; the back
            // ends lay such code out behind the last arm and enter it by accident or never.
            const gc_node_ref_t pick = user;
            for (size_t arm : asArm->second) {
                // The branch reads its selector, then the value each arm hands on.
                std::vector<gc_node_ref_t> branchInputs(
                    draft.normInputsOf(user).begin(),
                    draft.normInputsOf(user).end());
                const gc_node_ref_t tail  = branchInputs[1 + arm];
                const auto *tailHeader    = draft.header(tail);
                const gc_node_ref_t gated = draft.addNode(
                    camel::runtime::DraftNodeInit{
                        .dataIndex    = tailHeader->dataIndex,
                        .dataType     = tailHeader->dataType,
                        .kind         = GCNodeKind::Gate,
                        .runtimeFlags = 0,
                        .region       = pick != kInvalidNodeRef ? draft.armRegionOf(pick, arm) : 0,
                        .normInputs   = std::span<const gc_node_ref_t>(&tail, 1),
                    });
                for (gc_node_ref_t source : sources) {
                    // The arm's tail is not made to wait for a branch: the call stood in this
                    // arm's chain, and the splice hands its place on by the chain (the tail gate
                    // is a place of that chain), so a wait on the branch says nothing more.
                    if (draft.header(source)->kind == GCNodeKind::Pick) {
                        continue;
                    }
                    (void)camel::runtime::appendWait(transaction, source, gated);
                }
                branchInputs[1 + arm] = gated;
                draft.setNormInputs(user, branchInputs);
                if (const uint32_t armRegion = draft.armRegionOf(pick, arm); armRegion != 0) {
                    draft.setRegionResult(armRegion, gated);
                }
            }
            continue;
        }
        for (gc_node_ref_t source : sources) {
            camel::runtime::appendWait(transaction, source, user);
        }
    }
    (void)draft.eraseOrphanedChainGates();
    camel::runtime::resolvePlaceForks(draft);
    return inlineResult;
}

} // namespace camel::passes::opt

const camel::runtime::Program *applyOptimizeRewritePass(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const OptimizeRewriteConfig &config, bool *changedOut,
    std::shared_ptr<const InlineReport> *inlineReport) {
    if (!program) {
        return nullptr;
    }
    if (!hasAnyRewritePhaseEnabled(config)) {
        return program;
    }
    const size_t growthBudget = config.growthBudget.nodes;
    // The count is the caller's, the way the not-settling count below is: `std::opt` hands over the
    // count its rounds share, so `growth_budget` bounds the work of the pass, and each pass that
    // runs the engine on its own (`std::opt::inline`, `::devirtualize`, `::specialize`) keeps one
    // and clears it where its run starts, so a run spends the budget the pipeline gave it and the
    // next one does not start on what the last one left. A run given none counts into a local and
    // starts over with no trace, so the bound it enforces is one only that call can see -- a budget
    // in name.
    GUARD(
        config.growthSpentNodes != nullptr,
        std::format(
            "the rewrite engine counts the nodes it copies against `growth_budget` ({}), and this "
            "run was given nowhere to count them (OptimizeRewriteConfig::growthSpentNodes): the "
            "budget it would enforce is one this call keeps and drops, and the next run of the "
            "pass would spend it again",
            growthBudget));
    size_t &growthSpent  = *config.growthSpentNodes;
    const bool hadBudget = growthSpent < growthBudget;
    // A session only inlines calls that existed when it started; calls exposed by its own
    // inlining (nested helpers, devirtualized pullbacks) wait for the next session. Repeat until
    // nothing changes; the bound only guards against a rewrite that never settles.
    constexpr size_t kMaxSessions = 32;
    // The name a refusal names: the pass that owns this run, as its budget does.
    const std::string stepName = config.growthBudget.passName.empty()
                                     ? std::string("std::opt")
                                     : config.growthBudget.passName;
    bool changed               = false;
    std::vector<InlineDeclined> declined;
    // The graph the last session changed, by identity: the report that follows names it, which the
    // view answers.
    const camel::graph::Graph *lastChangedGraph = nullptr;
    for (size_t i = 0; i < kMaxSessions; ++i) {
        const camel::runtime::Program *rewritten = applyRuntimeOptimizeRewrite(
            context,
            program,
            config,
            growthBudget,
            growthSpent,
            declined,
            &lastChangedGraph);
        if (!rewritten) {
            break;
        }
        // The boundary check every optimization step ends with, asked here as the other steps ask
        // it (`rewriteReachableGraphs`, src/stdlib/std/cxx/opt/generic/rewrite.cpp): without it the
        // engine's own steps -- devirtualize, specialize, inline -- go unchecked, and a splice
        // that drops an effect or moves one past another on the same resource would be found only
        // by comparing the output of the whole pipeline, one step after the one that broke it.
        // Asked per session and on the whole program the session returned, for the reason the
        // sibling site gives: a rewrite's edges are not the only ones it moves, so the graph is
        // judged once it is written, not predicted from the node pair the rewrite named. A refusal
        // records the diagnostic naming this pass and stops the chain (execute/pass.cpp reads the
        // diagnostics after the pass). The line below the check is the other half of the reading: a
        // run that went on says so, so "the check was asked and did not refuse" stays
        // distinguishable from "the check was never asked" in the log rather than in a count.
        if (context != nullptr && checkPassBoundary(context, stepName, *program, *rewritten)) {
            return nullptr;
        }
        CAMEL_LOG_INFO_S("Opt", "boundary asked after session {} of '{}'", i, stepName);
        changed = true;
        program = rewritten;
    }
    // A run of this pass does a couple of sessions: the first changes something, the second finds
    // nothing left to do and ends the run. A rewrite that never settles therefore does not show up
    // inside one run -- the round that changes nothing is the one that ends it -- but across runs:
    // the pipeline asks again, and the answer is different again. This counts those runs, per
    // graph, and reports through a diagnostic, which stops the pass chain (execute/pass.cpp reads
    // the diagnostics after the pass) and ends the run with a non-zero code. The growth budget is
    // not the bound that stops it: a pipeline that leaves the budget open has none to reach.
    if (changed && lastChangedGraph != nullptr) {
        // The count lives in the state of the run (OptimizeRewriteConfig::settleStreak) and nowhere
        // else: a local would be made and destroyed with this call, so every run would start from
        // zero, `runs` could never pass 1, and `settle_runs` (32 by default) would never be
        // reached -- the run that never settles would look like one that always does. A caller
        // that runs the engine therefore has to give it the count it keeps across its runs.
        GUARD(
            config.settleStreak != nullptr,
            std::format(
                "the rewrite engine counts the runs in a row that changed a graph, and this run "
                "was "
                "given no state to count them in (OptimizeRewriteConfig::settleStreak): graph '{}' "
                "changed, so the rewrite cannot settle, and the bound `settle_runs` ({}) that says "
                "so has nowhere to reach",
                lastChangedGraph->view().name(),
                config.settleRuns));
        SettleStreak &streak = *config.settleStreak;
        // The name is what the view answers (a `std::string_view`); the streak keeps a
        // `std::string`, so the comparison is made on the view of the stored name rather than by
        // deducing the comparison's template from a mixed pair of types.
        const std::string_view changedName = lastChangedGraph->view().name();
        if (std::string_view(streak.graph) == changedName) {
            ++streak.runs;
        } else {
            streak.graph = changedName;
            streak.runs  = 1;
        }
        if (streak.runs >= config.settleRuns) {
            context->rtmDiags()
                ->of(camel::core::error::RuntimeDiag::PassInternalError)
                .commit(
                    "std::opt",
                    std::format(
                        "the rewrite of graph '{}' did not settle: {} consecutive runs each "
                        "changed "
                        "the program",
                        lastChangedGraph->view().name(),
                        config.settleRuns));
            return nullptr;
        }
    }
    if (config.enableInlining && (context != nullptr || inlineReport != nullptr)) {
        // The record of this run, made once. The caller is handed it -- the round that changed
        // nothing has to say whether it reached the budget or a fixed point, and that answer
        // belongs to this run, so it does not depend on a context existing -- and the same object
        // is the pass fact a later pass reads (onnx::export_model, which explains a call still in
        // the entry graph). One record, two readers; the answer is not written twice.
        auto report                 = std::make_shared<InlineReport>();
        report->growthBudget        = growthBudget;
        report->growthSpent         = growthSpent;
        report->budgetFromParameter = config.growthBudget.written;
        report->passName            = config.growthBudget.passName;
        report->maxOwnerNodes       = config.inlineConfig.maxOwnerNodes;
        report->smallNodes          = config.inlineConfig.smallSubgraphMaxComputeNodes;
        report->declined            = std::move(declined);
        if (inlineReport != nullptr) {
            *inlineReport = report;
        }
        if (context != nullptr) {
            context->setPassFact(kInlineReportFactKey, std::move(report));
        }
    }
    if (hadBudget && growthSpent >= growthBudget) {
        const std::string where =
            config.growthBudget.passName.empty()
                ? std::string("the growth_budget parameter")
                : "the growth_budget parameter of " + config.growthBudget.passName;
        CAMEL_LOG_WARN_S(
            "OptimizePass",
            "Growth budget of {} nodes reached ({}): the remaining calls are neither "
            "specialized nor inlined.",
            growthBudget,
            where);
    }
    if (changedOut) {
        *changedOut = changed;
    }
    return program;
}
