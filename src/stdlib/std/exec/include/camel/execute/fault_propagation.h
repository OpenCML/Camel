// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Faults travelling on a frame (design principles 3.6).
 *
 * A node that faults hands a fault on instead of a value. The frame keeps it, and a node that
 * reads a value through a data or sync edge from the faulting node does not run: its value is the
 * fault too. A node that depends on none of them runs as usual, external accesses included. At
 * the activation's exit the fault with the smallest canonical number of its graph is the one the
 * activation hands on; the exit behaviour of the graph says whether that is a report, an error
 * value at a fault boundary, or a fault passed to the caller's call node.
 */

#pragma once

#include "camel/core/context/context.h"
#include "camel/core/context/frame.h"
#include "camel/core/error/fault_state.h"
#include "camel/core/error/runtime.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/node_step.h"
#include "camel/runtime/canonical.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <cstdint>
#include <exception>
#include <limits>
#include <utility>
#include <vector>

namespace camel::execute {

/// A fault a non-boundary activation hands to its caller when the activation ends: the caller
/// records it at the call node, so the caller's independent work goes on and the canonical order
/// is decided at the caller's (or the next ancestor's) exit. It is deliberately not a
/// `RuntimeFault` and not a `Diagnostic`: the activation catches of the caller must not report it
/// before the caller has given its own nodes the chance to run.
class PropagatedFault : public std::exception {
  public:
    PropagatedFault(camel::core::error::RuntimeFault fault, camel::core::error::ExecutionSite site)
        : fault(std::move(fault)), site(std::move(site)) {}
    const char *what() const noexcept override { return "a fault passed on to the caller"; }

    camel::core::error::RuntimeFault fault;
    camel::core::error::ExecutionSite site;
};

inline bool frameHasFaults(const camel::core::context::Frame &frame) noexcept {
    const auto *state = frame.faultState();
    return state != nullptr && !state->empty();
}

/// Whether `node` has the frame's fault mark, asking the fault state the caller already holds: a
/// loop end reads the state once a round and asks it several times (camel/execute/loop_frame.h).
inline bool nodeIsFaultedFrom(
    const camel::core::error::FaultState *state, camel::runtime::gc_node_ref_t node) noexcept {
    return state != nullptr && state->marked(node);
}

inline bool nodeIsFaulted(
    const camel::core::context::Frame &frame, camel::runtime::gc_node_ref_t node) noexcept {
    return nodeIsFaultedFrom(frame.faultState(), node);
}

inline void
markNodeFaulted(camel::core::context::Frame &frame, camel::runtime::gc_node_ref_t node) {
    if (node != camel::runtime::kInvalidNodeRef) {
        frame.ensureFaultState()->mark(node);
    }
}

/// Whether `node` runs no instruction of its own in this run: a value, a port or a gate (a node
/// step fact says those three are not steps), a position the plan elides (the loop state's FILL),
/// or a node the plan does not hold at all. Such a node is never given the fault gate's turn, so
/// no mark of its own says whether it has a value; the walk looks behind it.
inline bool nodeRunsNoInstruction(
    const camel::runtime::GCGraph &graph, const camel::runtime::ExecPlan *plan,
    camel::runtime::gc_node_ref_t node) {
    const auto *record = graph.node(node);
    if (record == nullptr) {
        return true;
    }
    if (!nodeStepFactsOf(record->kind).isStep) {
        return true;
    }
    if (plan == nullptr) {
        return false;
    }
    if (node >= plan->topoIndexByRef.size()) {
        return true;
    }
    const uint32_t pos = plan->topoIndexByRef[node];
    if (pos == camel::runtime::ExecPlan::kNotInPlan || pos >= plan->topo.size()) {
        return true;
    }
    return pos < plan->elidedAt.size() && plan->elidedAt[pos] != 0;
}

/// The walk `nodeBlockedByFault` makes once the frame has fault marks. A function of its own so
/// that a caller's question, asked on every round or every instruction, is the inline test of the
/// fault state and not this walk: a frame that never faulted has no marks and pays the load, not
/// the call.
///
/// The order nodes are decided in is the plan's: a node is asked about only when its turn came, so
/// every predecessor that has a turn of its own has already had it. A predecessor with a mark has
/// no value; a predecessor that ran and has no mark has one. The marks of the node's direct
/// predecessors therefore answer the question, and an ancestor further up is not read for them.
/// What has no turn of its own is a node that runs no instruction (`nodeRunsNoInstruction`): no
/// gate ever asked it, so a mark is looked for behind it, through further such nodes. This is the
/// only part that walks, and it keeps its own set of the nodes it reached so a shared gate is
/// looked at once, not once per path to it. When a mark is found, the chain that led to it is
/// marked too: an instruction-less node with a blocked predecessor has no value either, and the
/// next question reads that from the mark.
inline bool nodeBlockedByFaultFrom(
    const camel::runtime::GCGraph &graph, const camel::runtime::ExecPlan *plan,
    camel::runtime::gc_node_ref_t node, camel::core::error::FaultState *state) {
    if (state->marked(node)) {
        return true;
    }
    // A node that is not in the graph has no predecessors to read.
    if (!graph.containsNodeRef(node)) {
        return false;
    }
    std::vector<camel::runtime::gc_node_ref_t> pending;
    std::vector<camel::runtime::gc_node_ref_t> cameFrom;
    std::vector<uint8_t> reached;
    pending.push_back(node);
    while (!pending.empty()) {
        const camel::runtime::gc_node_ref_t at = pending.back();
        pending.pop_back();
        const auto *record = graph.node(at);
        if (record == nullptr) {
            continue;
        }
        const bool gate = record->kind == camel::runtime::GCNodeKind::Gate;
        for (const ExecutionPredecessor &pred : executionPredecessorsOf(graph, at)) {
            if (pred.kind == ExecutionPredecessor::Kind::Order) {
                continue;
            }
            if (!gate && pred.kind == ExecutionPredecessor::Kind::Control) {
                continue;
            }
            if (state->marked(pred.node)) {
                // The node, and every instruction-less node the walk came through to reach it,
                // has no value: mark the chain so the next question reads it from the marks.
                for (camel::runtime::gc_node_ref_t along = at;; along = cameFrom[along]) {
                    state->mark(along);
                    if (along == node) {
                        break;
                    }
                }
                return true;
            }
            if (!graph.containsNodeRef(pred.node) ||
                !nodeRunsNoInstruction(graph, plan, pred.node)) {
                continue;
            }
            if (reached.empty()) {
                reached.assign(graph.nodeCount(), 0);
                cameFrom.assign(graph.nodeCount(), camel::runtime::kInvalidNodeRef);
            }
            if (reached[pred.node]) {
                continue;
            }
            reached[pred.node]  = 1;
            cameFrom[pred.node] = at;
            pending.push_back(pred.node);
        }
    }
    return false;
}

/// Whether `node` has no value because a node it depends on has no value. The edges that carry a
/// fault are the data edges and the sync edges (principle 3.6); an order edge only orders nodes
/// that both run, and a control input is a chain wait a GATE carries. A GATE emits no instruction
/// in a bytecode engine, so its own bit is not set; its value is blocked when the value it forwards
/// or a wait it carries is. As with any instruction-less predecessor, the walk looks behind it,
/// and a blocked node it finds is marked.
///
/// The fault state is null until the frame's first fault, so the question is answered here, at the
/// caller, for every frame that never faulted; the walk is `nodeBlockedByFaultFrom`. The answer
/// true leaves `node` marked.
inline bool nodeBlockedByFault(
    camel::core::context::Frame &frame, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecPlan *plan, camel::runtime::gc_node_ref_t node) {
    auto *state = frame.faultState();
    if (state == nullptr || state->empty()) {
        return false;
    }
    return nodeBlockedByFaultFrom(graph, plan, node, state);
}

/// Marks `node` and answers true when the node must not run; false otherwise.
inline bool skipNodeIfBlocked(
    camel::core::context::Frame &frame, const camel::runtime::GCGraph &graph,
    camel::runtime::gc_node_ref_t node) {
    if (!nodeBlockedByFault(frame, graph, nullptr, node)) {
        return false;
    }
    markNodeFaulted(frame, node);
    return true;
}

/// A branch head whose selector has no value: the head and every node of its arms and merge are
/// marked, and the selector is made a value the head can compare without reading a slot that was
/// never written. The head still runs so that the arm/merge bookkeeping a backend keeps around it
/// is walked as usual; the marked nodes then make no effect and the marked merge hands on nothing.
/// Answers false when `node` is not a blocked branch head.
inline bool prepareFaultedBranch(
    camel::core::context::Frame &frame, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecPlan &plan, camel::runtime::gc_node_ref_t node) {
    if (node == camel::runtime::kInvalidNodeRef || node >= plan.topoIndexByRef.size()) {
        return false;
    }
    const uint32_t topoIndex = plan.topoIndexByRef[node];
    if (topoIndex >= plan.topo.size()) {
        return false;
    }
    const camel::runtime::ExecBranch *branch = plan.branchAtStep(topoIndex);
    if (branch == nullptr || branch->pick != node) {
        return false;
    }
    const auto norm = graph.normInputsOf(node);
    if (!norm.empty()) {
        const camel::runtime::GCNode *selector = graph.node(norm[0]);
        if (selector != nullptr) {
            const auto with = graph.withInputsOf(node);
            if (with.empty()) {
                // A boolean branch has two arms and false takes the second. A one-arm branch
                // (a guard or a `match` with no alternative) has only arm 0, and false would ask
                // `selectRuntimeBranchArm` for arm 1, past the arm count the head checks.
                frame.set(
                    selector->dataIndex,
                    slot_t{branch->armCount <= 1 ? slot_t{1} : slot_t{0}});
            } else if (
                const camel::runtime::GCNode *firstCase = graph.node(with[0]);
                firstCase != nullptr) {
                frame.set(selector->dataIndex, frame.get<slot_t>(firstCase->dataIndex));
            }
        }
    }
    markNodeFaulted(frame, node);
    for (uint32_t pos = branch->head + 1; pos <= branch->merge && pos < plan.topo.size(); ++pos) {
        markNodeFaulted(frame, plan.topo[pos]);
    }
    return true;
}

/// An edit block's `graph:commit` publishes the block's changes, and the compiler's lowering
/// states that a body that faults never reaches it (compile/src/gct/builder_expr.cpp). The body
/// and the commit are ordered by the draft they share, and an order edge carries no fault; a body
/// that is skipped leaves the commit unblocked by data or sync edges. The commit is therefore
/// blocked by the frame's own fault, whichever node raised it, so all of the body's changes are
/// in or none are (design principles 3.6, graph-editing 2).
inline bool faultBlocksBlockCommit(
    const camel::core::context::Frame &frame, const camel::runtime::GCGraph &graph,
    camel::runtime::gc_node_ref_t node) {
    const auto *state = frame.faultState();
    if (state == nullptr || state->empty() || node == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    const camel::runtime::GCNode *face = graph.node(node);
    if (face == nullptr || face->kind != camel::runtime::GCNodeKind::Oper) {
        return false;
    }
    const auto *body = graph.nodeBodyAs<camel::runtime::GCOperBody>(node);
    return body != nullptr && body->uri() == "graph:commit";
}

/// The gate a bytecode backend calls before it runs the instruction of `node`: true when the node
/// must not run (its bit is set here), false when it runs; a blocked branch head is prepared and
/// still runs. A node the walk finds blocked is marked by the walk, together with the
/// instruction-less chain it came through; a node without a value is therefore marked when its
/// turn comes and before its readers ask.
inline bool faultGateSkipsNode(
    camel::core::context::Frame &frame, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecPlan &plan, camel::runtime::gc_node_ref_t node) {
    if (node == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    if (nodeBlockedByFault(frame, graph, &plan, node)) {
        if (prepareFaultedBranch(frame, graph, plan, node)) {
            return false;
        }
        markNodeFaulted(frame, node);
        return true;
    }
    if (faultBlocksBlockCommit(frame, graph, node)) {
        markNodeFaulted(frame, node);
        return true;
    }
    return false;
}

/// Records a fault at `node` of `frame`'s graph, with the site it was raised at. A fault that
/// arrives from a callee passes the callee's own fault and site; `node` is the caller's call node.
inline void recordFrameFault(
    camel::core::context::Frame &frame, camel::core::error::RuntimeFault fault,
    camel::core::error::ExecutionSite site, camel::runtime::gc_node_ref_t node) {
    frame.ensureFaultState()->record(std::move(fault), std::move(site), node);
}

/// The site of a fault raised at `node`: the graph the node belongs to, and the node's own origin
/// (the position every backend reports). `depth` is the activation depth at the fault.
inline camel::core::error::ExecutionSite makeNodeFaultSite(
    camel::core::context::Context *context, camel::runtime::GCGraph *graph,
    camel::runtime::gc_node_ref_t node, size_t depth) {
    auto sourceContext = context != nullptr ? context->sourceContext() : nullptr;
    camel::core::error::ExecutionSite site =
        camel::core::error::makeGraphExecutionSite(sourceContext, graph, depth);
    site.kind = camel::core::error::ExecutionSiteKind::Node;
    if (graph != nullptr && node != camel::runtime::kInvalidNodeRef) {
        const uint64_t origin = graph->nodeOrigin(node);
        if (origin != 0) {
            site.cachedOrigin = origin;
        }
    }
    return site;
}

/// The fault the activation hands on: the first in the canonical order (9.5) of its graph. The
/// records are the faults actually produced, not the nodes skipped because they depended on one;
/// ties in the canonical numbers keep the order the faults were raised in.
inline const camel::core::error::ActivatedFault *selectCanonicalFrameFault(
    const camel::core::context::Frame &frame, const camel::runtime::Program &program,
    const camel::runtime::GCGraph &graph) {
    const auto *state = frame.faultState();
    if (state == nullptr || state->empty()) {
        return nullptr;
    }
    const auto &faults = state->faults();
    if (faults.size() == 1) {
        return &faults.front();
    }
    const std::vector<uint32_t> numbers = camel::runtime::canonicalNodeNumbers(program, graph);
    const camel::core::error::ActivatedFault *best = nullptr;
    uint32_t bestRank                              = std::numeric_limits<uint32_t>::max();
    for (const auto &fault : faults) {
        const uint32_t rank = fault.node < numbers.size() ? numbers[fault.node]
                                                          : std::numeric_limits<uint32_t>::max();
        if (best == nullptr || rank < bestRank) {
            best     = &fault;
            bestRank = rank;
        }
    }
    return best;
}

/// The diagnostic of a fault that ends the run: recorded in the context's sink.
inline camel::core::error::Diagnostic reportFrameFault(
    camel::core::context::Context &context, const camel::core::error::ActivatedFault &fault) {
    return camel::core::error::reportRuntimeFault(context, fault.fault, fault.site);
}

/// The diagnostic of a fault a fault boundary turns into an error value: described, not recorded,
/// so the boundary's caller builds the error value from it (`faultToExitError`).
inline camel::core::error::Diagnostic describeFrameFault(
    camel::core::context::Context &context, const camel::core::error::ActivatedFault &fault) {
    camel::core::error::DescribedFaultScope described;
    return camel::core::error::reportRuntimeFault(context, fault.fault, fault.site);
}

} // namespace camel::execute