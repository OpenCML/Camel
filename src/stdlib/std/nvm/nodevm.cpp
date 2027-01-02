// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <deque>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "region_opener.h"

#include "camel/core/arrival_table.h"
#include "camel/core/context/context.h"
#include "camel/core/global_config.h"
#include "camel/core/module/module.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/execute/call_result.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/fault_propagation.h"
#include "camel/execute/function_call.h"
#include "camel/execute/fusion_group.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/loop_driver.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/node_dispatch.h"
#include "camel/execute/observer.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/pass/registration.h"
#include "camel/execute/shaped_operators.h"
#include "camel/execute/stream_recipe.h"
#include "camel/graph/graph_view.h"
#include "camel/nvm/schedule.h"
#include "camel/profile/operators.h"
#include "camel/profile/profile.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/formal_slot.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/install.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/program_hold.h"
#include "camel/utils/log.h"
#include "execute/graph_caller.h"
#include "nodevm.h"

#include "camel/core/context/frame.h"
#include "camel/core/effect_trace.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"

#include <algorithm>
#include <limits>
#include <span>

using namespace std;
using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using namespace camel::core::error;
using camel::execute::NodeAction;
using camel::execute::NodeOutcome;

namespace {

using camel::runtime::gc_data_idx_t;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::kInvalidNodeRef;

/// Whether `loop` is a region form of its graph: a LOOP node owns a condition region and a body
/// region. The graph form of a loop (two graphs in the LOOP body) owns none, and NodeVM does not
/// execute it. The pairing is the view's answer, not a scan of the region table here.
bool hasLoopRegions(const camel::graph::GraphView &graph, gc_node_ref_t loop) {
    return !graph.regionsOwnedBy(loop).empty();
}

void bindMarkedFunctionFrame(
    Frame *frame, Function *func, std::span<const slot_t> normArgs,
    std::span<const slot_t> withArgs = {}) {
    GUARD(
        frame != nullptr,
        std::format(
            "binding the call frame of a marked operator: there is no frame for this call, so its "
            "{} norm argument(s) have nowhere to go",
            normArgs.size()));
    GUARD(
        func != nullptr && func->graph() != nullptr,
        std::format(
            "calling a marked operator with {} norm argument(s): the value being called is null or "
            "names no graph, so there are no ports to bind them to",
            normArgs.size()));
    auto *graph             = func->graph();
    const auto normPorts    = graph->normPorts();
    const auto withPorts    = graph->withPorts();
    const auto closureNodes = graph->closureNodes();
    GUARD(
        normArgs.size() == normPorts.size(),
        std::format(
            "calling a marked operator with {} norm argument(s), but the callee declares {} norm "
            "port(s): the graph does not describe the call it makes",
            normArgs.size(),
            normPorts.size()));
    GUARD(
        withArgs.size() == withPorts.size(),
        std::format(
            "calling a marked operator with {} with argument(s), but the callee declares {} with "
            "port(s): the graph does not describe the call it makes",
            withArgs.size(),
            withPorts.size()));

    Tuple *closure = func->tuple();
    GUARD(
        closureNodes.empty() || closure != nullptr,
        std::format(
            "the callee declares {} closure node(s), but the function value carries no closure "
            "tuple: the graph does not describe the call it makes",
            closureNodes.size()));
    GUARD(
        closure == nullptr || closure->size() == closureNodes.size(),
        std::format(
            "the callee declares {} closure node(s), but the closure tuple holds {}: the graph "
            "does "
            "not describe the call it makes",
            closureNodes.size(),
            closure == nullptr ? 0 : closure->size()));

    for (size_t i = 0; i < normPorts.size(); ++i) {
        const auto *port = graph->node(normPorts[i]);
        GUARD(
            port != nullptr,
            std::format(
                "binding norm argument {} of a marked operator call: the callee names node {} in "
                "its "
                "norm port list, but its graph has no node there",
                i,
                normPorts[i]));
        frame->set(port->dataIndex, normArgs[i]);
    }
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const auto *port = graph->node(withPorts[i]);
        GUARD(
            port != nullptr,
            std::format(
                "binding with argument {} of a marked operator call: the callee names node {} in "
                "its "
                "with port list, but its graph has no node there",
                i,
                withPorts[i]));
        frame->set(port->dataIndex, withArgs[i]);
    }
    if (closure != nullptr) {
        for (size_t i = 0; i < closureNodes.size(); ++i) {
            const auto *port = graph->node(closureNodes[i]);
            GUARD(
                port != nullptr,
                std::format(
                    "binding closure slot {} of a marked operator call: the callee names node {} "
                    "in "
                    "its closure node list, but its graph has no node there",
                    i,
                    closureNodes[i]));
            frame->set(
                port->dataIndex,
                camel::runtime::formalSlotValue(port->dataType()->code(), closure->get<slot_t>(i)));
        }
    }
    // The operator's arguments are borrowed (`values-and-memory` 6): the callee takes the
    // references it owns for its formals and runs their entry rows here, where every other entry
    // into a graph does, so the walk that starts at the first node reads a formal the plan counts.
    camel::runtime::applyBorrowedIncomingFormals(camel::execute::planOf(*graph), frame);
}

inline gc_data_idx_t planDataIndex(const camel::runtime::ExecPlan &plan, gc_node_ref_t nodeRef) {
    GUARD(nodeRef < plan.dataIndexByRef.size(), "NodeVM cached data-index lookup is out of range.");
    return plan.dataIndexByRef[nodeRef];
}

inline gc_data_idx_t dataIndexOf(const GCGraph *graph, gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    GUARD(node != nullptr, "NodeVM runtime node lookup resolved to null.");
    return node->dataIndex;
}

/// Fills every formal of a direct call's target frame from the caller's argument slots, without
/// counting: the caller's word is the formal's word. This is the binding of a plan without rows
/// (refused, or the old driver): a plan with rows writes each formal at its call position -- a
/// counted argument by the Copy or Move its shares ask for, a plain one by a Word -- and the
/// caller's pre-fill would make the slot meet its own word again.
void bindDirectCallFrameSlots(
    Frame *sourceFrame, Frame *targetFrame, const camel::runtime::ExecPlan *layout,
    std::span<const runtime_data_idx_t> argSlots, std::vector<slot_t> &scratch) {
    GUARD(sourceFrame != nullptr, "NodeVM direct-call source frame is null.");
    GUARD(targetFrame != nullptr, "NodeVM direct-call target frame is null.");
    GUARD(layout != nullptr, "NodeVM direct-call execution plan is null.");
    GUARD(
        argSlots.size() == layout->calleePortSlots.size(),
        "NodeVM direct-call cache arity mismatch.");

    if (sourceFrame == targetFrame) {
        scratch.resize(argSlots.size());
        for (size_t argIndex = 0; argIndex < argSlots.size(); ++argIndex) {
            scratch[argIndex] = sourceFrame->get<slot_t>(argSlots[argIndex]);
        }
        for (size_t argIndex = 0; argIndex < argSlots.size(); ++argIndex) {
            targetFrame->set(layout->calleePortSlots[argIndex], scratch[argIndex]);
        }
        return;
    }

    for (size_t argIndex = 0; argIndex < argSlots.size(); ++argIndex) {
        targetFrame->set(
            layout->calleePortSlots[argIndex],
            sourceFrame->get<slot_t>(argSlots[argIndex]));
    }
}

} // namespace

NodeVMSchedPass::~NodeVMSchedPass() = default;

// =============================================================================
// Tail-call optimization: frame lifetime
// =============================================================================
//
// FramePool is a stack allocator, so frames must be released in LIFO order and
// every live frame must stay below the pool top (the GC only scans frames below
// it). A call keeps its caller-owned rootFrame plus at most two tail-call frames
// above it, tailLow and tailHigh (tailHigh on top). currFrame is always one of
// rootFrame, tailLow, tailHigh.
//
// A tail call to a different graph T (see tailCallFrame):
//   - T already owns tailLow or tailHigh (mutual recursion, e.g. branch arms):
//     bind arguments into that frame and switch to it; nothing is released.
//   - A free position exists directly above currFrame: acquire T there.
//   - Otherwise let the caller stage what the source frame still holds, release
//     the tail frames that are not needed (top first), and acquire T in the freed
//     position.
// Self recursion rebinds the current frame through the same staging path. A call
// through a function value stages its arguments before this choice, so releasing
// the source frame cannot lose them.
//
// On exit (normal or exceptional) tailHigh, tailLow, and rootFrame are released
// in that order.
// =============================================================================

template <typename Bind, typename StageBeforeRelease>
Frame *NodeVMSchedPass::tailCallFrame(
    camel::runtime::GCGraph *target, Frame *rootFrame, Frame *source, Frame *&tailLow,
    Frame *&tailHigh, Bind &&bind, StageBeforeRelease &&stageBeforeRelease) {
    // Existing live frame for the target: self recursion or an alternating
    // partner (branch arms). rootFrame qualifies too; it is reused, never released.
    for (Frame *candidate : {source, tailHigh, tailLow, rootFrame}) {
        if (candidate != nullptr && candidate->graph() == target) {
            bind(candidate);
            return candidate;
        }
    }
    // A free position directly above the source frame.
    if (source == rootFrame && tailLow == nullptr) {
        tailLow = framePool_.acquire(target->frameLayout());
        bind(tailLow);
        return tailLow;
    }
    if (source == tailLow && tailHigh == nullptr) {
        tailHigh = framePool_.acquire(target->frameLayout());
        bind(tailHigh);
        return tailHigh;
    }
    if (source == tailLow) {
        // Replace the partner above the source; the source itself stays live.
        framePool_.release(tailHigh);
        tailHigh = framePool_.acquire(target->frameLayout());
        bind(tailHigh);
        return tailHigh;
    }
    // The source is rootFrame with tail frames above it, or tailHigh: let the caller copy what it
    // still needs out of the source, drop both tail frames (top first), and start over above root.
    stageBeforeRelease();
    releaseTailFrames(tailLow, tailHigh);
    tailLow = framePool_.acquire(target->frameLayout());
    bind(tailLow);
    return tailLow;
}

void NodeVMSchedPass::releaseTailFrames(Frame *&tailLow, Frame *&tailHigh) {
    if (tailHigh != nullptr) {
        tailHigh->releaseHeldCounts(false);
        framePool_.release(tailHigh);
        tailHigh = nullptr;
    }
    if (tailLow != nullptr) {
        tailLow->releaseHeldCounts(false);
        framePool_.release(tailLow);
        tailLow = nullptr;
    }
}

// Execute one runtime graph call. Arguments for CALL/FUNC are copied from the
// source frame into the callee frame's ports and closure slots.
NodeVMSchedPass::NodeVMSchedPass(const ctx::context_ptr_t &ctx)
    : RuntimeGraphSchedulePass(ctx),
      maxRecursionDepth_(camel::execute::recursionLimit(*ctx).frames),
      framePool_(camel::execute::framePoolBytes(maxRecursionDepth_), true) {
    framePool_.setActivities(&ctx->frameActivities());
    framePool_.registerGcTracer();
}

void NodeVMSchedPass::requireRecursionRoom(const camel::runtime::GCGraph *caller) {
    // currRecursionDepth_ includes the activation of the entry graph and its call of main,
    // which are not calls of the program (camel/execute/limits.h).
    const size_t openCalls = currRecursionDepth_ - 1;
    if (openCalls >= maxRecursionDepth_ + camel::execute::kEntryCalls) {
        // The fault is recorded and the walk leaves by the marker (see `limitStop_`): the report
        // is made once, at the activation whose call was refused, and the walk runs no node after
        // this point. The guard is checked in the caller, before the call, as it always was.
        limitFault_.emplace(
            camel::execute::recursionLimitFault(caller->name(), maxRecursionDepth_));
        limitStop_ = true;
        throw camel::execute::LimitStop{};
    }
    if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
        limitFault_.emplace(camel::execute::nativeStackExhaustedFault(caller->name(), openCalls));
        limitStop_ = true;
        throw camel::execute::LimitStop{};
    }
}

std::atomic<operator_t> *NodeVMSchedPass::resolvedOpersOf(const camel::runtime::ExecPlan &plan) {
    // A plan is a fact of a graph version, and a table is as long as that version's node places.
    // The graph space frees versions while the program runs, and with a version goes its plan: the
    // store drops the entry and the next plan may be placed at the same address. An entry found
    // under that address then holds a table made for the plan that is gone and for *its* graph,
    // which may have fewer node places than the graph the plan found there now belongs to. Indexed
    // with a node reference of the running version, that table answers with whatever lies past its
    // end -- another object's memory, read as an operator and called -- so the plan an entry was
    // made for is kept weakly and compared, and an entry whose plan is gone is dropped rather than
    // answered. It is the same rule the bytecode engine applies to its own per-plan state
    // (fvm/version_state.cpp): an address is not an identity.
    auto found = resolvedOpers_.find(&plan);
    if (found != resolvedOpers_.end() && found->second.plan.lock().get() != &plan) {
        resolvedOpers_.erase(found);
        found = resolvedOpers_.end();
    }
    if (found == resolvedOpers_.end()) {
        const std::shared_ptr<const camel::runtime::ExecPlan> owner =
            plan.graph != nullptr ? camel::runtime::execPlanOf(*plan.graph) : nullptr;
        found = resolvedOpers_
                    .emplace(
                        &plan,
                        ResolvedOpers{
                            owner,
                            std::make_unique<std::atomic<operator_t>[]>(
                                plan.graph != nullptr ? plan.graph->nodeCount() : 0)})
                    .first;
    }
    return found->second.table.get();
}

void NodeVMSchedPass::releaseFrames(NodeWalk &walk) {
    // A normal end transfers the references the plan kept for the program out of the frame that
    // returned them; the frames it passed through on the way, and the frames above it, were left
    // by a tail call and give everything back. The frame the walk ended on is the one whose kept
    // slots stay; every other frame is an abandoned activation and gives every held reference.
    Frame *current        = walk.frame;
    bool currentReleased  = false;
    const auto releaseOne = [&](Frame *frame, bool normalEnd) {
        if (frame != nullptr) {
            frame->releaseHeldCounts(normalEnd);
            framePool_.release(frame);
        }
    };
    if (walk.tailHigh != nullptr) {
        releaseOne(walk.tailHigh, current == walk.tailHigh);
        currentReleased = currentReleased || current == walk.tailHigh;
        walk.tailHigh   = nullptr;
    }
    if (walk.tailLow != nullptr) {
        releaseOne(walk.tailLow, current == walk.tailLow);
        currentReleased = currentReleased || current == walk.tailLow;
        walk.tailLow    = nullptr;
    }
    if (walk.rootFrame != nullptr) {
        const bool isCurrent = current == walk.rootFrame;
        releaseOne(walk.rootFrame, isCurrent);
        currentReleased = currentReleased || isCurrent;
        walk.rootFrame  = nullptr;
    }
    if (!currentReleased && current != nullptr) {
        releaseOne(current, true);
    }
    walk.frame = nullptr;
}

__attribute__((noinline)) bool NodeVMSchedPass::finishFaultedExit(
    const WalkOutcome &outcome, NodeWalk &walk, const camel::runtime::Program *rootProgram,
    bool rootActivation, slot_t &value) {
    // A fault does not unwind this activation: the walk goes on past the node that faulted, so
    // every computation that does not depend on it runs. At the activation's exit the fault the
    // canonical order puts first is the one that leaves: a report at the root, an error value's
    // diagnostic at a fault boundary (the caller's runAcrossBoundary turns it into the value),
    // or a fault passed to the caller's call node.
    // A tail call replaces the activation's frame; the graph it stands in is the walk's
    // current graph, so the exit reads the frame it ended in, not the first frame it opened.
    if (outcome.answer != WalkAnswer::Done) {
        return false;
    }
    Frame *exitFrame = walk.frame != nullptr ? walk.frame : walk.rootFrame;
    if (exitFrame == nullptr || !camel::execute::frameHasFaults(*exitFrame)) {
        return false;
    }
    const camel::runtime::Program *faultProgram =
        walk.closure != nullptr ? walk.closure : rootProgram;
    if (faultProgram == nullptr || walk.runtimeGraph == nullptr) {
        return false;
    }
    const auto *selected =
        camel::execute::selectCanonicalFrameFault(*exitFrame, *faultProgram, *walk.runtimeGraph);
    if (selected == nullptr) {
        return false;
    }
    const camel::core::error::ActivatedFault selectedFault = *selected;
    const bool boundary =
        walk.runtimeGraph->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
    if (rootActivation && boundary) {
        auto diagnostic = camel::execute::describeFrameFault(*context_, selectedFault);
        value           = camel::execute::faultToExitError(diagnostic);
        currRecursionDepth_--;
        releaseFrames(walk);
        return true;
    }
    if (boundary) {
        throw camel::execute::describeFrameFault(*context_, selectedFault);
    }
    if (rootActivation) {
        throw camel::execute::reportFrameFault(*context_, selectedFault);
    }
    throw camel::execute::PropagatedFault(selectedFault.fault, selectedFault.site);
}

namespace {

/// The operator `std:op/yield` is, resolved once from the operator table's URI constant
/// (camel/core/operator_table.h). The branch that hands an element out asks every operator it meets
/// who it is, so it asks this table once and then compares identifiers: a URI is an identity, and
/// an identity compared as text would pay a table lookup and a string comparison per node, and
/// would stop matching if the spelling or an alias ever changed.
std::optional<camel::core::OperId> yieldOperatorId() {
    // Once per process: the table is built before any graph runs, so an answer it does not have now
    // it will not have later. No answer is an answer here -- a table without the operator has no
    // node carrying it, so nothing to compare against and nothing to hand out; that is the state of
    // every program this tree can run, where the operator is not registered.
    static const std::optional<camel::core::OperId> id =
        camel::core::OperatorTable::instance().lookup(camel::core::uri::Yield);
    return id;
}

/// The site a faulted activation reports at, built where the activation is already leaving: the
/// site (a `std::string` task label among its fields) is not kept in the native frame every
/// recursion level of the interpreter holds, which a raised recursion limit
/// (`--max-recursion-depth`, `--native-stack-guard off`) sizes tightly. Called from the catch that
/// has already given back the activation's loops and released its frames.
__attribute__((noinline)) camel::core::error::ExecutionSite callFaultSite(
    camel::source::source_context_ptr_t sourceContext, Frame *frame,
    camel::runtime::GCGraph *runtimeGraph, gc_node_ref_t faultNodeRef, size_t depth) {
    auto *faultRuntimeGraph = frame ? frame->runtimeGraph() : runtimeGraph;
    auto site               = camel::core::error::makeGraphExecutionSite(
        sourceContext,
        faultRuntimeGraph ? faultRuntimeGraph : static_cast<camel::runtime::GCGraph *>(nullptr),
        depth);
    if (runtimeGraph && faultNodeRef != camel::runtime::kInvalidNodeRef) {
        if (const uint64_t origin = runtimeGraph->nodeOrigin(faultNodeRef)) {
            site.cachedOrigin = origin;
        }
    }
    return site;
}

/// The memory-limit report, built out of the activation's native frame for the reason above. The
/// activity stays empty: what the diagnostic says is the space's own sentence, and it does not
/// change with the place the report is made at; the place is the node the execution was at.
__attribute__((noinline)) camel::core::mm::MemoryExhausted memoryExhaustedAt(
    const camel::core::mm::MemoryExhausted &exhausted, camel::runtime::GCGraph *runtimeGraph,
    gc_node_ref_t faultNodeRef) {
    uint64_t origin = camel::source::kInvalidOriginId;
    if (runtimeGraph != nullptr && faultNodeRef != camel::runtime::kInvalidNodeRef) {
        origin = runtimeGraph->nodeOrigin(faultNodeRef);
    }
    return exhausted.during(std::string(), origin);
}

/// The origin a fault that names none gets from the walk it reached: the node the walk stopped
/// at. Callers ask for it only where the fault's hint names no place, so a fault a construct
/// placed itself keeps the place it was given.
inline uint64_t
walkFaultOrigin(const camel::runtime::GCGraph *runtimeGraph, gc_node_ref_t faultNodeRef) {
    if (runtimeGraph == nullptr || faultNodeRef == camel::runtime::kInvalidNodeRef) {
        return 0;
    }
    return runtimeGraph->nodeOrigin(faultNodeRef);
}

/// What a walk does with a fault that reached its boundary, in one place for the three walks
/// that catch one at a pull (`WalkActivity`, `RegionWalkActivity`, `JoinWalkActivity`): give the
/// fault the place the walk arrived at when it names none, then inside a fault boundary answer
/// it there as that boundary's fault (the diagnostic the activity hands on), or outside one hand
/// it on with that place. The fault object the answer is built from and the site it is reported
/// at live in this function's frame, not the activity's: a walk's frame is the one every open
/// call of the interpreter holds, and a fault object carries its report's strings.
__attribute__((noinline)) camel::core::error::Diagnostic answerWalkFault(
    camel::core::context::Context &context, const RuntimeFault &fault,
    camel::runtime::GCGraph *runtimeGraph, uint64_t faultOrigin) {
    ExecutionSiteHint hint = fault.hint();
    if (hint.cachedOrigin == camel::source::kInvalidOriginId && faultOrigin != 0) {
        hint.cachedOrigin = static_cast<camel::source::origin_id_t>(faultOrigin);
    }
    RuntimeFault hinted(
        fault.diag(),
        fault.formatArgs(),
        fault.detail(),
        fault.cause(),
        hint,
        fault.policy(),
        fault.carried(),
        fault.kind(),
        fault.notes(),
        fault.errorLocation());
    if (faultIsolationDepth() == 0 || !isIsolatableFault(fault.diag())) {
        throw hinted;
    }
    auto site = makeGraphExecutionSite(context.sourceContext(), runtimeGraph, 0);
    if (hint.cachedOrigin != camel::source::kInvalidOriginId) {
        site.cachedOrigin = hint.cachedOrigin;
    }
    return reportRuntimeFault(context, hinted, site);
}

/// The fault a callee ended with, kept in the caller's frame at the caller's call node. The copy
/// `recordFrameFault` takes is made here, out of `run`'s frame, for the reason `answerWalkFault`
/// is out of a walk's.
__attribute__((noinline)) void
keepCalleeFault(Frame &frame, const camel::execute::PropagatedFault &fault, gc_node_ref_t nodeRef) {
    camel::execute::recordFrameFault(frame, fault.fault, fault.site, nodeRef);
}

/// A fault of the program's own computation kept in the frame whose node raised it, so the walk
/// goes on with the nodes that do not depend on it: the observer sees it, the site names the
/// node, and the frame takes the fault. The site and the fault copy are made here, out of `run`'s
/// frame, for the reason above.
__attribute__((noinline)) void keepRaisedFault(
    camel::core::context::Context *context, Frame &frame, camel::runtime::GCGraph *runtimeGraph,
    gc_node_ref_t nodeRef, size_t depth, const RuntimeFault &fault) {
    if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
        observer->faultRaised(fault, faultIsCaughtByBoundary(fault));
    }
    auto site = camel::execute::makeNodeFaultSite(context, runtimeGraph, nodeRef, depth);
    camel::execute::recordFrameFault(frame, fault, site, nodeRef);
}

/// A plan that names an operator no implementation table holds: a defect of the pass, not a
/// fault of the program. The fault it raises is built here so `run`'s frame keeps nothing for a
/// path taken only when the plan and the tables disagree.
[[noreturn]] __attribute__((noinline)) void
throwOperatorWithoutImplementation(const std::string &uri) {
    throwRuntimeFault(
        RuntimeDiag::PassInternalError,
        "std::nvm",
        "the operator '" + uri + "' has no implementation");
}

/// A JOIN segment handed its spread something that is neither an array nor a stream: the fault is
/// built here so the join walk's frame -- the one a join holds while its children run -- keeps
/// nothing for a path that ends the join.
[[noreturn]] __attribute__((noinline)) void throwJoinSpreadResultNotArrayOrStream() {
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"a JOIN segment's spread result is neither an array nor a stream"});
}

/// `call`'s invariant readings, built here so the text of a reading the code never takes is not
/// storage in every activation's frame. The condition and its expression stay at the call site;
/// only the reading is formed out of line.
[[noreturn]] __attribute__((noinline)) void failRootGraphMissing() {
    ::cml::fail_invariant(
        "rootRuntimeGraph != nullptr",
        std::format(
            "running this program: its root graph was never materialized, so node 0 has no "
            "frame to run in"));
}

[[noreturn]] __attribute__((noinline)) void failFrameSizeReading(const Frame &frame) {
    const auto *layout = frame.frameLayout();
    ::cml::fail_invariant(
        "walk.frame->frameLayout()->frameSize == "
        "ActiveFrameStore::frameBytesOf(walk.frame->frameLayout())",
        std::format(
            "A frame of runtime graph '{}' is not the size its layout names: {} bytes for "
            "{} slots, which is the count a suspended walk's frame is copied by.",
            layout->name,
            layout->frameSize,
            frame.runtimeDataLayout()->size()));
}

} // namespace
__attribute__((noinline)) std::optional<camel::core::error::Diagnostic>
NodeVMSchedPass::leaveLimitStop(NodeWalk &walk, bool rootActivation) {
    // The walk met a limit of the run. What the activation's handlers would have given back, this
    // gives back; the fault is reported here only when this activation's own walk met it (the
    // site names the call the guard refused), and the report then travels to the entry as the
    // answer of each call on the way out. `LimitStop` is the empty marker that carried the walk
    // here, so no handler of an open call is live under the next one: on Windows a handler of an
    // open call costs about 8-10 KiB of native stack, which is why the guard keeps a fixed margin
    // and a limit is not raised (`limitStop_`, nodevm.h).
    camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, walk.rootFrame, false);
    if (limitFault_) {
        if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
            observer->faultRaised(*limitFault_, faultIsCaughtByBoundary(*limitFault_));
        }
    }
    currRecursionDepth_--;
    if (limitFault_) {
        // The site the report names is built out of line (`callFaultSite`): the activation is
        // already leaving, and the site is not kept in the native frame every recursion level of
        // the interpreter holds.
        limitDiagnostic_.emplace(reportRuntimeFault(
            *context_,
            *limitFault_,
            callFaultSite(
                context_ ? context_->sourceContext() : nullptr,
                walk.frame,
                walk.runtimeGraph,
                walk.faultNodeRef,
                currRecursionDepth_)));
        limitFault_.reset();
    }
    releaseTailFrames(walk.tailLow, walk.tailHigh);
    framePool_.releaseFrom(walk.rootFrame);
    if (currRecursionDepth_ == 0 || rootActivation) {
        // The entry activation, or a call's own entry (rootActivation: `callGraph`, `applyFrom`,
        // `applyWithFunction`): the report leaves here, once, as the throw it always was. A host
        // entry under a running activation is no link of the open-call chain, and no node above it
        // would carry the marker on; it leaves as the diagnostic did.
        limitStop_                                               = false;
        std::optional<camel::core::error::Diagnostic> diagnostic = std::move(*limitDiagnostic_);
        limitDiagnostic_.reset();
        return diagnostic;
    }
    return std::nullopt;
}

slot_t NodeVMSchedPass::call(
    camel::runtime::GCGraph *rootRuntimeGraph, Frame *rootFrame,
    const camel::runtime::Program *rootProgram, bool rootActivation) {
    // Tells a debugger, when one is attached, that an activation starts and ends here
    // (camel/execute/observer.h). One load of a pointer otherwise.
    camel::execute::ActivationScope observedActivation;
    currRecursionDepth_++;
    if (rootRuntimeGraph == nullptr) [[unlikely]] {
        failRootGraphMissing();
    }

    // The walk this activation runs. What a walk is made of is its own struct (nodevm.h): it holds
    // the graph it enters, the frame it reads and writes, and the program its call ids are read in,
    // and `run` resolves the plan and the tables from the graph, so a walk that stops short leaves
    // every one of them where a resume reads it. The frames a tail call may take over are the
    // walk's too, and `call` takes them back when the walk ends.
    NodeWalk walk;
    walk.runtimeGraph = rootRuntimeGraph;
    walk.frame        = rootFrame;
    walk.rootFrame    = rootFrame;
    walk.closure      = rootProgram;

    // A walk that stops short has its frame copied slot for slot into an activity's store
    // (`ActiveFrameStore::adopt`), so the width of that copy is this frame's own: the layout
    // names the slots, and the frame's bytes are that count plus the header. Every activation a
    // graph runs answers this -- one comparison, kept out of the debug-only blocks because it is
    // the only reading there is of that width while no producer exists to run the copy itself.
    if (walk.frame != nullptr && walk.frame->frameLayout()->frameSize !=
                                     ActiveFrameStore::frameBytesOf(walk.frame->frameLayout()))
        [[unlikely]] {
        failFrameSizeReading(*walk.frame);
    }

    // The frames this activation opens start at its root frame: every call this pass opens is
    // entered with a frame the pool acquired (`applyFrom`, `applyWithFunction`, `callGraph`, the
    // operator invoker and the call nodes), so the root frame is the pool's own frame and the
    // activation's catch gives back and releases from it; the frames of the activation that called
    // it, still running below, keep their loops and the values in them. A root a store keeps is
    // never this pass's root frame: the walk a store holds is resumed by its activity on `run`,
    // and the store gives its frame, its loops and its held counts back when the activity is let
    // go (`ActiveFrameStore`). No mark is kept here: a local live over the call would enlarge
    // every recursion level of the interpreter, and a native stack at its depth limit
    // (`--max-recursion-depth`, `--native-stack-guard off`) is measured in tens of bytes per
    // level.
    try {
        WalkOutcome outcome = runLoop<false>(walk, false);

        slot_t faultedValue = NullSlot;
        if (finishFaultedExit(outcome, walk, rootProgram, rootActivation, faultedValue)) {
            return faultedValue;
        }

        currRecursionDepth_--;
        // A walk that stopped with work left is an activity: `Yielded` handed an element out and
        // has more when next pulled. The frames it stopped in become the activity's, not the
        // pool's: a pool is last in, first out, and a paused producer outlives the frames opened
        // after it, so the walk's frame is taken out of the pool and held by the store the
        // activity owns -- allocated one at a time, freed one at a time -- and the values the walk
        // computed before it stopped go with it. Letting the activity go is what frees them: one
        // destructor, one exit, whether the run ended or the activity was abandoned.
        if (outcome.answer != WalkAnswer::Done) {
            class WalkActivity final : public camel::core::exec::StreamActivity {
              public:
                WalkActivity(
                    NodeVMSchedPass *pass, camel::core::context::Context *context, NodeWalk walk,
                    std::unique_ptr<ActiveFrameStore> frames,
                    const camel::runtime::Program *rootProgram)
                    : pass_(pass), context_(context), walk_(std::move(walk)),
                      frames_(std::move(frames)) {
                    // The activation roots the walk's closure and the program it names as the
                    // fallback: a producer suspended between pulls keeps the walk across
                    // safepoints, and the run that started it may be over by the time it resumes.
                    // The walk borrows its closure while it runs synchronously; the root is taken
                    // here, where it starts to outlive the run that opened it.
                    if (context_ != nullptr) {
                        if (!walk_.closureRoot) {
                            walk_.closureRoot =
                                camel::runtime::ProgramHold(*context_, walk_.closure);
                        }
                        rootProgram_ = camel::runtime::ProgramHold(*context_, rootProgram);
                    }
                }
                camel::core::exec::StreamAnswer resume() override {
                    if (faulted_) {
                        return camel::core::exec::StreamAnswer::End;
                    }
                    try {
                        outcome_ = pass_->runLoop<false>(walk_, false);
                        if (outcome_.answer == WalkAnswer::Done) {
                            Frame *exitFrame =
                                walk_.frame != nullptr ? walk_.frame : walk_.rootFrame;
                            const camel::runtime::Program *faultProgram =
                                walk_.closure != nullptr ? walk_.closure : rootProgram_.get();
                            if (exitFrame != nullptr && faultProgram != nullptr &&
                                walk_.runtimeGraph != nullptr &&
                                camel::execute::frameHasFaults(*exitFrame)) {
                                const auto *selected = camel::execute::selectCanonicalFrameFault(
                                    *exitFrame,
                                    *faultProgram,
                                    *walk_.runtimeGraph);
                                if (selected != nullptr) {
                                    // S6: a producer's fault ends its stream at the position the
                                    // producer reached. Inside a boundary the stream answers Fault
                                    // and the boundary turns it into the error element; outside one
                                    // the same described fault leaves to the consumer's report
                                    // path.
                                    if (faultIsolationDepth() != 0) {
                                        fault_ = camel::execute::describeFrameFault(
                                            *context_,
                                            *selected);
                                        faulted_ = true;
                                        outcome_ = WalkOutcome{WalkAnswer::Done, NullSlot};
                                        return camel::core::exec::StreamAnswer::Fault;
                                    }
                                    throw camel::execute::reportFrameFault(*context_, *selected);
                                }
                            }
                            frames_->markNormalEnd();
                        }
                    } catch (const RuntimeFault &fault) {
                        // The producer's round runs inside the consumer's pull, but a fault it
                        // raises is the producer's. Inside a fault boundary it is answered here as
                        // that boundary's fault, at the place the producer stopped; outside one it
                        // leaves as the fault the current report path handles.
                        fault_ = answerWalkFault(
                            *context_,
                            fault,
                            walk_.runtimeGraph,
                            walkFaultOrigin(walk_.runtimeGraph, walk_.faultNodeRef));
                        faulted_ = true;
                        outcome_ = WalkOutcome{WalkAnswer::Done, NullSlot};
                        return camel::core::exec::StreamAnswer::Fault;
                    } catch (const Diagnostic &fault) {
                        if (faultIsolationDepth() != 0 && isIsolatedFault(fault)) {
                            fault_   = fault;
                            faulted_ = true;
                            outcome_ = WalkOutcome{WalkAnswer::Done, NullSlot};
                            return camel::core::exec::StreamAnswer::Fault;
                        }
                        throw;
                    }
                    EXEC_WHEN_DEBUG({
                        // An element handed out is the value of a frame that finished normally: a
                        // frame with a fault has no value to adopt, and the fault leaves through
                        // this activity's fault answer, never as the element.
                        if (outcome_.answer == WalkAnswer::Yielded) {
                            Frame *const live =
                                walk_.frame != nullptr ? walk_.frame : walk_.rootFrame;
                            GUARD(
                                live == nullptr || !camel::execute::frameHasFaults(*live),
                                "NodeVM: a walk's value was adopted from a frame that has a fault: "
                                "the fault leaves through finishFaultedExit or the activity, never "
                                "as the walk's value.");
                        }
                    });
                    return outcome_.answer == WalkAnswer::Yielded
                               ? camel::core::exec::StreamAnswer::Element
                               : camel::core::exec::StreamAnswer::End;
                }
                bool done() const override {
                    return faulted_ || outcome_.answer == WalkAnswer::Done;
                }
                bool delivered(slot_t &element) const override {
                    if (faulted_ || outcome_.answer != WalkAnswer::Yielded) {
                        return false;
                    }
                    element = outcome_.value.take();
                    return true;
                }
                bool fault(Diagnostic &diagnosed) const override {
                    if (!faulted_) {
                        return false;
                    }
                    diagnosed = fault_;
                    return true;
                }

              private:
                NodeVMSchedPass *pass_;
                camel::core::context::Context *context_;
                NodeWalk walk_;
                /// The frames this activation holds, and the collector's way to them: the store is
                /// a root only while this object is, and letting it go frees what the walk left.
                std::unique_ptr<ActiveFrameStore> frames_;
                /// The run's root program, rooted by the activation for as long as it holds the
                /// walk: the walk's closure already roots its own, and this one roots the program
                /// the activation names as the walk's fallback.
                camel::runtime::ProgramHold rootProgram_;
                /// The outcome of the last pull is the activity's: `delivered` takes the element
                /// out of it, and a value the walk leaves behind gives its reference back when the
                /// next pull replaces the outcome.
                mutable WalkOutcome outcome_{WalkAnswer::Done, slot_t{}};
                bool faulted_ = false;
                Diagnostic fault_;
            };
            // A producer makes no tail call (docs/design/streams 2.3), so a frame a tail call
            // may take over is the pool's still.
            releaseTailFrames(walk.tailLow, walk.tailHigh);
            auto frames = std::make_unique<ActiveFrameStore>(true, &context_->frameActivities());
            frames->registerGcTracer();
            Frame *held = frames->adopt(walk.rootFrame);
            framePool_.release(walk.rootFrame);
            walk.frame = walk.rootFrame = held;
            EXEC_WHEN_DEBUG({
                // The point of the store: a walk that may be resumed later may not keep a frame
                // whose storage the pool hands out again in the meantime.
                GUARD(
                    !framePool_.owns(walk.rootFrame),
                    "A suspended walk kept a frame of the frame pool: the pool is last in, first "
                    "out, and a paused producer outlives the frames opened after it.");
            });
            EXEC_WHEN_DEBUG({
                // What the walk hands on is the value of a frame that finished normally: a frame
                // with a fault has no value to adopt, and the fault leaves through
                // finishFaultedExit or the activity that holds the walk, never as this element.
                Frame *const live = walk.frame != nullptr ? walk.frame : walk.rootFrame;
                GUARD(
                    live == nullptr || !camel::execute::frameHasFaults(*live),
                    "NodeVM: a walk's value was adopted from a frame that has a fault: the fault "
                    "leaves through finishFaultedExit or the activity, never as the walk's value.");
            });
            streamRuntime_.open(
                std::make_unique<WalkActivity>(
                    this,
                    context_.get(),
                    std::move(walk),
                    std::move(frames),
                    rootProgram));
            return outcome.value.take();
        }

        // `Done`: the graph ran to its end, the value it answered is the call's, and the activation
        // is over, so its frames come back here. The other answers returned above, where a walk
        // that stopped short hands its frames to the store the activity holds. What is adopted here
        // is a value of a frame without a fault: `finishFaultedExit` has taken a faulted frame away
        // above, and the assertion says so, where the frame is still alive to be asked.
        EXEC_WHEN_DEBUG({
            Frame *const finishedFrame = walk.frame != nullptr ? walk.frame : walk.rootFrame;
            GUARD(
                finishedFrame == nullptr || !camel::execute::frameHasFaults(*finishedFrame),
                "NodeVM: a walk's value was adopted from a frame that has a fault: the fault "
                "leaves through finishFaultedExit or the activity, never as the walk's value.");
        });
        releaseFrames(walk);

        return outcome.value.take();
    } catch (const camel::execute::LimitStop &) {
        // The activation's walk met a limit of the run and left by the marker (`limitStop_`). The
        // loops and the frames give back here, the fault the walk met is reported at the call
        // that was refused, and the report leaves at the entry as the throw it always was; one
        // helper out of line does all of it, so this handler keeps nothing in the native frame
        // every open call holds.
        if (auto diagnostic = leaveLimitStop(walk, rootActivation)) {
            throw std::move(*diagnostic);
        }
        return NullSlot;
    } catch (const camel::core::mm::MemoryExhausted &exhausted) {
        // A space reached its limit while this activation was running. The place the program asked
        // for the memory is the node that was being executed, and a limit reported without it has
        // no place at all -- the one thing about such a failure that is always known is where it
        // happened. The loop driver and the bytecode engine carry their origin out of the same
        // failure the same way (`MemoryExhausted::during`). The frames come back as on every other
        // way out of an activation.
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, walk.rootFrame, false);
        currRecursionDepth_--;
        releaseTailFrames(walk.tailLow, walk.tailHigh);
        framePool_.releaseFrom(walk.rootFrame);
        throw memoryExhaustedAt(exhausted, walk.runtimeGraph, walk.faultNodeRef);
    } catch (const RuntimeFault &fault) {
        // The loops this activation is still inside give back what they held: the run is unwinding
        // past `loopEnd`, and the frames are released below, so the slots this can read are gone a
        // line later (camel/execute/loop_frame.h, `giveBackOpenLoopsOfEveryFrame`). Only the
        // frames at and above the activation's own start unwind; the caller's frames keep their
        // loops.
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, walk.rootFrame, false);
        // A debugger stops here, while every frame of the stack is still alive.
        if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
            observer->faultRaised(fault, faultIsCaughtByBoundary(fault));
        }
        currRecursionDepth_--;
        releaseTailFrames(walk.tailLow, walk.tailHigh);
        framePool_.releaseFrom(walk.rootFrame);
        // The site the report names is built out of line (`callFaultSite`): the activation is
        // already leaving, and the site is not kept in the native frame every recursion level of
        // the interpreter holds.
        throw reportRuntimeFault(
            *context_,
            fault,
            callFaultSite(
                context_ ? context_->sourceContext() : nullptr,
                walk.frame,
                walk.runtimeGraph,
                walk.faultNodeRef,
                currRecursionDepth_));
    } catch (Diagnostic &) {
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, walk.rootFrame, false);
        currRecursionDepth_--;
        releaseTailFrames(walk.tailLow, walk.tailHigh);
        framePool_.releaseFrom(walk.rootFrame);
        throw;
    } catch (...) {
        // Every other exception a native operator throws leaves this device the same way a fault
        // does, and it has to leave with its frames. `FactQueryNoValue` is the one that reaches
        // here in practice: a fact query inside a rule's condition that names parts no value has
        // throws it, and whoever evaluates the condition catches it and answers "this rule does
        // not apply here" (modules/rewrite/module.cpp, callWhen), so it is an ordinary outcome of
        // a condition, not a fault. Measured with the pool's own counters on a case whose
        // condition asks a two-parameter fact: a graph that runs to the end leaves 0 frames
        // outstanding, and the same graph with one such query left 4 -- one per unwinding
        // activation, because only the clauses above released. The pool is a stack allocator
        // whose top is the next frame's address, so a frame that is not released leaves the top
        // above a frame that is still in use and the next acquire hands that frame out twice; the
        // slots of the two activations then overwrite each other.
        camel::execute::giveBackOpenLoopsOfEveryFrame(framePool_, walk.rootFrame, false);
        currRecursionDepth_--;
        releaseTailFrames(walk.tailLow, walk.tailHigh);
        framePool_.releaseFrom(walk.rootFrame);
        throw;
    }
}

/// The frame of a callee activation, acquired for the scope of the call. Every activation a call
/// opens is acquired this way, whether or not the call crosses a fault boundary: a fault such an
/// activation ends with is handed to the caller's call node, which goes on with the nodes that do
/// not depend on it, so unwinding must give back only this activation's frames. The activation's
/// catch knows its start by this frame (its `walk.rootFrame`, or the position the pool's top had
/// when the activation entered when its root is a frame a store keeps), so no mark is stored here.
/// No lambda wraps the call, so the C++ stack a recursion layer holds is the call's own. A tail
/// call opens no activation; it runs in a frame the call that opened it acquired here.
class CallFrameScope {
  public:
    CallFrameScope(camel::core::context::FramePool &pool, const camel::runtime::FrameLayout *layout)
        : frame_(pool.acquire(layout)) {}
    camel::core::context::Frame *get() const { return frame_; }

  private:
    camel::core::context::Frame *frame_;
};

struct NodeVMSchedPass::NodePolicy {
    NodeVMSchedPass &owner;
    NodeWalk &walk;
    const camel::runtime::ExecNode &en;
    const GCNode *n;
    gc_node_ref_t nodeRef;
    size_t i;
    slot_t yieldedElement = NullSlot;

    slot_t yielded() const { return yieldedElement; }

    CAMEL_ALWAYS_INLINE NodeOutcome onBind() {
        camel::execute::runBind(*walk.closure, *walk.runtimeGraph, en, *walk.frame);
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onShaped() {
        // The shaped fast path writes the node's slot itself, so it has to hand its value to the
        // count's rows the way every other operator does: the operator answers a value of its own
        // (retaining the member it read), and the plan's rows run at this node's position.
        (void)camel::execute::callOperator(
            {*walk.plan, *walk.frame, nodeRef, static_cast<uint32_t>(i), walk.scope},
            [&] { return camel::execute::runShapedOperator(*walk.runtimeGraph, en, *walk.frame); },
            false);
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onBranchHead() {
        const camel::runtime::ExecPlan *currPlan = walk.plan;
        Frame *currFrame                         = walk.frame;
        size_t &tillPos                          = walk.tillPos;
        size_t &skipPos                          = walk.skipPos;
        size_t &mergePos                         = walk.mergePos;
        auto &enclosingArms                      = walk.enclosingArms;
        const camel::runtime::ExecBranch &branch = *currPlan->branchAtStep(i);
        const size_t jumpIdx =
            camel::execute::selectRuntimeBranchArm(*currPlan, en, currFrame, false);
        currFrame->set(branch.choiceSlot, fromSlot<Int32>(static_cast<Int32>(jumpIdx)));

        GUARD(jumpIdx < branch.armCount, "Branch arm index out of range in NodeVM.");
        // The head's own rows run on the scope the path reached it on, with the failure question an
        // input failure raises at the head; the rows the selected arm keeps at the head run on the
        // arm's scope, in front of the arm's first node.
        (void)camel::execute::runNode(
            {*currPlan, *currFrame, nodeRef, static_cast<uint32_t>(i), walk.scope},
            [] { return NullSlot; },
            false);
        const uint32_t armScope = 1u + branch.armBegin + static_cast<uint32_t>(jumpIdx);
        walk.scopesBelow.emplace_back(branch.merge, walk.scope);
        walk.scope = armScope;
        camel::runtime::applySlotRowsAtPosition(
            *currPlan,
            currFrame,
            static_cast<uint32_t>(i),
            armScope);
        // The arm runs from its first executable node in the linear order (not from its recorded
        // head: after inlining, nodes of the arm can precede the head) through its tail. An arm
        // with nothing to execute resumes at the merge.
        if (skipPos != NodeWalk::kNoPosition) {
            enclosingArms.emplace_back(skipPos, mergePos);
        }
        mergePos = branch.merge;
        tillPos  = currPlan->armEntriesOf(branch)[jumpIdx];
        skipPos =
            tillPos == mergePos ? NodeWalk::kNoPosition : currPlan->armTailsOf(branch)[jumpIdx];
        EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
            "NodeVM",
            "PICK ref {}: jumpIdx={}, branches={}, tillPos={}, skipPos={}, mergePos={}",
            nodeRef,
            jumpIdx,
            branch.armCount,
            tillPos,
            skipPos,
            mergePos));
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onBranchMerge() {
        const camel::runtime::ExecPlan *currPlan = walk.plan;
        Frame *currFrame                         = walk.frame;
        const camel::runtime::ExecBranch &branch = *currPlan->branchAtStep(i);
        const auto wargs                         = en.withInputs();
        int32_t brIndex                          = currFrame->get<int32_t>(branch.choiceSlot);
        GUARD(
            brIndex >= 0 && static_cast<size_t>(brIndex) < wargs.size(),
            "JOIN branch index out of range in NodeVM.");
        if (n->dataIndex == 0) {
            // The branch has no value to carry.
        } else if (n->dataType() == Type::Void()) {
            currFrame->set(n->dataIndex, NullSlot);
        } else if (!camel::execute::positionInstallsProducedValue(
                       *currPlan,
                       static_cast<uint32_t>(i))) {
            // The selected arm has already executed sequentially. Its tail slot now holds the
            // branch result the merge takes. A branch value the plan gives an install row at the
            // merge is handed over by that row (the arm's slot to the merge's): the merge leaves
            // its slot empty, and the row moves the arm's reference in.
            slot_t branchResult = currFrame->get<slot_t>(
                planDataIndex(*currPlan, wargs[static_cast<size_t>(brIndex)]));
            currFrame->set(n->dataIndex, branchResult);
        }
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onCall() {
        Frame *&currFrame                                    = walk.frame;
        Frame *&tailLow                                      = walk.tailLow;
        Frame *&tailHigh                                     = walk.tailHigh;
        Frame *&rootFrame                                    = walk.rootFrame;
        camel::runtime::GCGraph *&currRuntimeGraph           = walk.runtimeGraph;
        const camel::runtime::ExecPlan *&currPlan            = walk.plan;
        std::span<const gc_node_ref_t> &currNodes            = walk.nodes;
        std::vector<camel::runtime::ExecNode> &currRecordsOf = walk.recordsOf;
        std::atomic<operator_t> *&currOpers                  = walk.opers;
        size_t &tillPos                                      = walk.tillPos;
        size_t &skipPos                                      = walk.skipPos;
        auto &enclosingArms                                  = walk.enclosingArms;

        const auto withInputs = en.withInputs();
        GUARD(!withInputs.empty(), "CALL node must have exactly one callee input");
        Function *func = currFrame->get<Function *>(planDataIndex(*currPlan, withInputs.front()));
        GUARD(func != nullptr, "NodeVM CALL resolved a null Function callee.");
        if (func->targetKind() == FunctionTargetKind::Native) {
            return onNativeCall(func);
        }
        Function *callee = func;
        const camel::runtime::Program *closure =
            camel::runtime::closureProgramFor(*owner.context_, callee);
        func                   = callee;
        auto *funcRuntimeGraph = closure->root();
        if (funcRuntimeGraph == nullptr) {
            camel::core::error::throwUnmaterializedCallTarget();
        }

        // A call through a function value takes the same tail position rule as a direct one; its
        // target is known only now. The entry's own call of main and a target whose exit keeps a
        // fault boundary get an activation of their own, so those fall through to the ordinary
        // call below. Every other tail call replaces this activation; the entry layer and target
        // boundary are the two runtime exceptions.
        const camel::runtime::Program *targetProgram = closure;
        if (currPlan->isTailCallAt(i) && owner.currRecursionDepth_ > 1 &&
            targetProgram != nullptr &&
            funcRuntimeGraph->exitBehavior() !=
                camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
            Frame *lastFrame = currFrame;
            // Read the arguments and closure before choosing a frame: choosing may release this
            // one, and a source-to-target fill in place would alias its own values.
            camel::execute::StagedIndirectCall staged = camel::execute::stageIndirectCall(
                lastFrame,
                currRuntimeGraph,
                nodeRef,
                funcRuntimeGraph);
            if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
                observer->tailCall();
            }
            tillPos = NodeWalk::kNoPosition;
            skipPos = NodeWalk::kNoPosition;
            enclosingArms.clear();
            walk.scope = 0;
            walk.scopesBelow.clear();
            // A producer makes no tail call; if the walk is one anyway, the call ends the segment
            // it was producing instead of carrying its state into another graph.
            walk.producing = nullptr;

            // The call's own result is the target's; the source slot for it is cleared first so the
            // sweep does not answer for a value the source never produced. The target frame takes
            // its references for the counted formals -- the arguments, the `with` ports and the
            // captures among them -- before the source frame is emptied: its give-back then
            // follows, so the count of a value the call passes never passes through zero on the way
            // to the target (camel/execute/operator_call.h, holdIncomingFormal). The same net
            // effect as the position's Move, Copy and Drop rows, which is what a tail call
            // replacing its frame amounts to.
            if (n->dataIndex != 0) {
                lastFrame->set(n->dataIndex, NullSlot);
            }
            if (lastFrame->holdsCounts()) {
                const camel::runtime::ExecPlan &tailTargetPlan =
                    camel::execute::planOf(*funcRuntimeGraph);
                for (const auto &stagedWrite : staged.writes) {
                    camel::execute::holdIncomingFormal(
                        tailTargetPlan,
                        stagedWrite.first,
                        stagedWrite.second);
                }
            }
            lastFrame->releaseHeldCounts(false);

            if (funcRuntimeGraph != currRuntimeGraph) {
                // Switch to the callee graph and its topo sequence. The program may differ even
                // when the graph version is shared, and a direct callee is read in the function
                // value's program.
                currRuntimeGraph = funcRuntimeGraph;
                currPlan         = &camel::execute::planOf(*currRuntimeGraph);
                currRecordsOf    = currPlan->nodesOfTopo();
                walk.records     = currRecordsOf.data();
                currOpers        = owner.resolvedOpersOf(*currPlan);
                currNodes        = currPlan->topo;
            }
            // The walk runs the callee from here on. A call through a value may move the walk to
            // another program's closure; that program is rooted while the walk stands in it, so
            // a producer suspended in the tail call keeps it. A tail call within the same program
            // leaves the closure and its root alone.
            if (targetProgram != walk.closure) {
                walk.closure     = targetProgram;
                walk.closureRoot = camel::runtime::ProgramHold(*owner.context_, targetProgram);
            }
            currFrame    = owner.tailCallFrame(
                funcRuntimeGraph,
                rootFrame,
                lastFrame,
                tailLow,
                tailHigh,
                [&](Frame *dest) {
                    dest->releaseHeldCounts(false);
                    camel::execute::fillFrameFromStagedIndirectCall(dest, staged);
                },
                [] {});
            walk.position = 0;
            return NodeOutcome::TailCall;
        }

        owner.requireRecursionRoom(currRuntimeGraph);
        // A call into a callee whose exit turns faults into errors crosses that boundary: what it
        // answers is the exit's value, boxed at the type the exit hands on, or the boundary's error
        // value when a fault reached it. The plan states the boundary for a call whose callee it
        // knows -- a FUNC node names one -- and a call through a function value reaches its graph
        // only when it runs, so there the graph is asked and the plan's bit saves the question
        // rather than answering it.
        const bool planSaysBoundary = currPlan->crossesFaultBoundaryAt(i);
        const bool isolatedCall =
            planSaysBoundary || funcRuntimeGraph->exitBehavior() ==
                                    camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
        const camel::core::type::Type *exitType =
            planSaysBoundary ? currPlan->exitTypeAt(i)
                             : camel::execute::exitValueType(*funcRuntimeGraph);
        // A destination slot is written whether or not a reader names the answer; box it.
        slot_t callResult = NullSlot;
        if (isolatedCall) {
            // The frame is acquired above the pool's floor and outside the boundary's scope
            // (camel/execute/fault_isolation.h, `runAcrossBoundary`).
            const CallFrameScope activation(owner.framePool_, funcRuntimeGraph->frameLayout());
            camel::core::context::Frame *const calleeFrame = activation.get();
            callResult = camel::execute::runAcrossBoundary(exitType, true, [&] {
                camel::execute::fillFrameForIndirectCall(
                    currFrame,
                    calleeFrame,
                    currRuntimeGraph,
                    nodeRef,
                    currPlan->slotRowRefusal.empty());
                camel::execute::prepareCallFrame(
                    *currPlan,
                    currFrame,
                    static_cast<uint32_t>(i),
                    camel::execute::planOf(*funcRuntimeGraph),
                    calleeFrame,
                    false,
                    walk.scope);
                const slot_t value = owner.call(funcRuntimeGraph, calleeFrame, closure);
                if (owner.limitStop_) [[unlikely]] {
                    // The callee met a limit of the run and returned instead of raising it: the
                    // call node raises the marker here, at the call's return, before the caller
                    // runs anything of its own (no settlement, no box, no next node).
                    throw camel::execute::LimitStop{};
                }
                return value;
            });
        } else {
            const CallFrameScope activation(owner.framePool_, funcRuntimeGraph->frameLayout());
            camel::core::context::Frame *const funcFrame = activation.get();
            camel::execute::fillFrameForIndirectCall(
                currFrame,
                funcFrame,
                currRuntimeGraph,
                nodeRef,
                currPlan->slotRowRefusal.empty());
            camel::execute::prepareCallFrame(
                *currPlan,
                currFrame,
                static_cast<uint32_t>(i),
                camel::execute::planOf(*funcRuntimeGraph),
                funcFrame,
                false,
                walk.scope);
            callResult = owner.call(funcRuntimeGraph, funcFrame, closure);
            if (owner.limitStop_) [[unlikely]] {
                // Same as above: the call returned with a limit of the run recorded, and the
                // call node raises the marker at once, at the call's return.
                throw camel::execute::LimitStop{};
            }
        }
        callResult =
            camel::execute::finishCallResult(callResult, currPlan->dropsCallResultAt(i), currFrame);
        if (n->dataIndex != 0) {
            currFrame->set(n->dataIndex, callResult);
        }
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onFunc() {
        Frame *&currFrame                                    = walk.frame;
        Frame *&tailLow                                      = walk.tailLow;
        Frame *&tailHigh                                     = walk.tailHigh;
        Frame *&rootFrame                                    = walk.rootFrame;
        camel::runtime::GCGraph *&currRuntimeGraph           = walk.runtimeGraph;
        const camel::runtime::ExecPlan *&currPlan            = walk.plan;
        std::span<const gc_node_ref_t> &currNodes            = walk.nodes;
        std::vector<camel::runtime::ExecNode> &currRecordsOf = walk.recordsOf;
        std::atomic<operator_t> *&currOpers                  = walk.opers;
        const camel::runtime::Program *currProgram           = walk.closure;
        size_t &tillPos                                      = walk.tillPos;
        size_t &skipPos                                      = walk.skipPos;
        auto &enclosingArms                                  = walk.enclosingArms;
        auto &callArgScratch_                                = owner.callArgScratch_;
        auto &framePool_                                     = owner.framePool_;

        auto *runtimeTarget = currProgram->graph(currPlan->directCallTargetIds[i]);
        GUARD(
            runtimeTarget != nullptr,
            std::format(
                "a direct call names a function whose graph is not in the program's graph table"));
        const bool isTailCall = currPlan->isTailCallAt(i);
        // The entry graph's own activation is not a call of the program, and its call of `main` is
        // the one call kEntryCalls excuses (camel/execute/limits.h): the room check below subtracts
        // both by name. A tail call reuses its caller's activation, so the entry's call of `main`
        // asked whether it may reuse the entry's activation would leave one activation fewer on the
        // stack and lift the limit by one -- which is what a graph whose entry call is a direct
        // call (`FUNC main`) rather than a call through a function value does, after
        // std::cxx::devirtualize. The count of open calls must not depend on how a call is spelled,
        // so the entry's callee always gets an activation of its own, the way the value-call
        // spelling gives it one. Every other tail call reuses its caller's activation as before.
        if (isTailCall && owner.currRecursionDepth_ > 1) {
            EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                "NodeVM",
                "Optimizing tail-call for node [{}/{}] graph={}: ref={}",
                i + 1,
                currNodes.size(),
                currRuntimeGraph->name(),
                nodeRef));
            // Reuse the current C++ stack frame by rebinding graph/frame state.
            if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
                observer->tailCall();
            }
            Frame *lastFrame = currFrame;
            tillPos          = NodeWalk::kNoPosition;
            skipPos          = NodeWalk::kNoPosition;
            enclosingArms.clear();
            walk.scope = 0;
            walk.scopesBelow.clear();

            const auto argSlots = currPlan->directCallArgSlotsOf(i);
            const camel::runtime::ExecPlan &targetPlan = camel::execute::planOf(*runtimeTarget);
            const auto *layout                         = &targetPlan;
            // Stage every argument before the source frame's rows run: a handoff empties the
            // source slot, and a reused frame is filled only from these staged values.
            callArgScratch_.resize(argSlots.size());
            for (size_t argIndex = 0; argIndex < argSlots.size(); ++argIndex) {
                callArgScratch_[argIndex] = lastFrame->get<slot_t>(argSlots[argIndex]);
            }
            // The call's own result belongs to the target, so its source slot is cleared first.
            // The target frame takes its references for the counted formals -- the arguments, the
            // `with` ports and the captures among them -- before the source frame is emptied: its
            // give-back then follows, so the count of a value the call passes never passes through
            // zero on the way to the target (camel/execute/operator_call.h, holdIncomingFormals).
            if (n->dataIndex != 0) {
                lastFrame->set(n->dataIndex, NullSlot);
            }
            if (lastFrame->holdsCounts()) {
                camel::execute::holdIncomingFormals(
                    targetPlan,
                    layout->calleePortSlots,
                    callArgScratch_);
            }
            lastFrame->releaseHeldCounts(false);
            if (runtimeTarget != currRuntimeGraph) {
                // Switch to the callee graph and its topo sequence.
                currRuntimeGraph = runtimeTarget;
                currPlan         = &targetPlan;
                currRecordsOf    = currPlan->nodesOfTopo();
                walk.records     = currRecordsOf.data();
                currOpers        = owner.resolvedOpersOf(*currPlan);
                currNodes        = currPlan->topo;
            }
            currFrame              = owner.tailCallFrame(
                runtimeTarget,
                rootFrame,
                lastFrame,
                tailLow,
                tailHigh,
                [&](Frame *dest) {
                    dest->releaseHeldCounts(false);
                    for (size_t argIndex = 0; argIndex < argSlots.size(); ++argIndex) {
                        dest->set(layout->calleePortSlots[argIndex], callArgScratch_[argIndex]);
                    }
                },
                [] {});
            // The callee's graph is entered at its own first node: the position is the walk's,
            // and this walk is leaving the graph it had reached in the middle of.
            walk.position = 0;
            return NodeOutcome::TailCall;
        }

        owner.requireRecursionRoom(currRuntimeGraph);
        // The boundary this call may open: the plan knows the callee of a FUNC node, so it states
        // the boundary and the type it boxes at; the graph is asked only where the plan has
        // nothing to say. The callee's frame is acquired inside the boundary.
        const bool planSaysBoundary = currPlan->crossesFaultBoundaryAt(i);
        const bool isolatedCall =
            planSaysBoundary ||
            runtimeTarget->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
        const camel::core::type::Type *exitType =
            planSaysBoundary ? currPlan->exitTypeAt(i)
                             : camel::execute::exitValueType(*runtimeTarget);
        const auto argSlots                        = currPlan->directCallArgSlotsOf(i);
        const camel::runtime::ExecPlan &targetPlan = camel::execute::planOf(*runtimeTarget);
        const auto *layout                         = &targetPlan;
        // A destination slot is written whether or not a reader names the answer; box it.
        slot_t callResult = NullSlot;
        if (isolatedCall) {
            // Not reachable for a tail call: that arm above rebinds this activation and goes on,
            // so the call always gets an activation of its own here, which is what a boundary
            // needs to have something to unwind. The frame is acquired above the pool's floor and
            // outside the boundary's scope (camel/execute/fault_isolation.h, `runAcrossBoundary`).
            const CallFrameScope activation(framePool_, runtimeTarget->frameLayout());
            camel::core::context::Frame *const calleeFrame = activation.get();
            callResult = camel::execute::runAcrossBoundary(exitType, true, [&] {
                if (!currPlan->slotRowRefusal.empty()) {
                    bindDirectCallFrameSlots(
                        currFrame,
                        calleeFrame,
                        layout,
                        argSlots,
                        callArgScratch_);
                }
                camel::execute::prepareCallFrame(
                    *currPlan,
                    currFrame,
                    static_cast<uint32_t>(i),
                    *layout,
                    calleeFrame,
                    false,
                    walk.scope);
                const slot_t value = owner.call(runtimeTarget, calleeFrame, currProgram);
                if (owner.limitStop_) [[unlikely]] {
                    // A limit met in the callee (see onCall): the marker leaves at once, at the
                    // call's return, before anything of the caller's runs.
                    throw camel::execute::LimitStop{};
                }
                return value;
            });
        } else {
            const CallFrameScope activation(framePool_, runtimeTarget->frameLayout());
            camel::core::context::Frame *const funcFrame = activation.get();
            if (!currPlan->slotRowRefusal.empty()) {
                bindDirectCallFrameSlots(currFrame, funcFrame, layout, argSlots, callArgScratch_);
            }
            camel::execute::prepareCallFrame(
                *currPlan,
                currFrame,
                static_cast<uint32_t>(i),
                *layout,
                funcFrame,
                false,
                walk.scope);
            callResult = owner.call(runtimeTarget, funcFrame, currProgram);
            if (owner.limitStop_) [[unlikely]] {
                // Same as above: the call returned with a limit of the run recorded.
                throw camel::execute::LimitStop{};
            }
        }

        callResult =
            camel::execute::finishCallResult(callResult, currPlan->dropsCallResultAt(i), currFrame);
        if (n->dataIndex != 0) {
            currFrame->set(n->dataIndex, callResult);
        }
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onOper() {
        Frame *&currFrame                          = walk.frame;
        camel::runtime::GCGraph *&currRuntimeGraph = walk.runtimeGraph;
        const camel::runtime::ExecPlan *&currPlan  = walk.plan;
        std::atomic<operator_t> *&currOpers        = walk.opers;

        // `std:op/yield` is the operator the interpreter answers itself: the element handed out is
        // the value its first input -- the construction's local resource port -- holds, the walk
        // stops just past this node, and the answer says so. No front end builds one, so this arm
        // answers nothing; when one does, the walk keeps its frame and `call` leaves it to whoever
        // drives the walk (a suspended walk's frame is not the pool's).
        if (const std::optional<camel::core::OperId> yield = yieldOperatorId();
            yield.has_value() &&
            currRuntimeGraph->nodeBodyAs<GCOperBody>(nodeRef)->oper == *yield) {
            const auto yieldInputs = currRuntimeGraph->normInputsOf(nodeRef);
            GUARD(!yieldInputs.empty(), "A `yield` node has no input to hand out.");
            yieldedElement =
                currFrame->get<slot_t>(currRuntimeGraph->node(yieldInputs[0])->dataIndex);
            ++walk.position;
            return NodeOutcome::Yielded;
        }
        const auto *body  = en.bodyAs<GCOperBody>();
        operator_t opFunc = currOpers[nodeRef].load(std::memory_order_relaxed);
        if (!opFunc) {
            // The plan names the operator: an update node whose storage must not be reused runs the
            // plain form of the operator it names, and the copying form of an operator that has an
            // in-place one runs it where the plan handed over the value it was given (4.3.1).
            const std::string uri = currPlan->operatorUriFor(nodeRef);
            auto found            = owner.context_->execMgr().find(uri);
            if (found) {
                opFunc = camel::profile::profiledOperator(uri, *found);
                currOpers[nodeRef].store(opFunc, std::memory_order_relaxed);
            } else {
                if (camel::core::OperatorTable::instance().isMarked(body->oper)) {
                    // The marked evaluator writes this node's output itself, so the value the
                    // count's rows get is the slot it left. The rows are the hook's
                    // (camel/execute/operator_call.h), like every other operator call's.
                    camel::execute::callOperator(
                        {*currPlan, *currFrame, nodeRef, static_cast<uint32_t>(i), walk.scope},
                        [&] {
                            owner.evalMarkedOperator(
                                body->oper,
                                currRuntimeGraph,
                                nodeRef,
                                *currFrame);
                            return n->dataIndex == 0 ? slot_t{0}
                                                     : currFrame->get<slot_t>(n->dataIndex);
                        },
                        false);
                    return NodeOutcome::Continue;
                }
                throwOperatorWithoutImplementation(uri);
            }
        }

        // The anchor's site, in the node form: a `Ref` box made while this operator ran has to be a
        // value the plan names this very node as producing. Asked only while
        // --gc-check wants the counted blocks -- the flag that already pays for the counters, so a
        // program that does not pass it reads nothing here and takes the same path as before -- and
        // the answer is only reported: it cannot refuse the value, change the frame, or move this
        // node to another order.
        const bool anchorWanted = camel::core::mm::allocatorChecks().printForeignResources;
        camel::runtime::CountedBoxesBracket boxes;
        if (anchorWanted) {
            boxes.begin();
        }
        // The count's rows at this position are the hook's
        // (camel/execute/operator_call.h): the holds this node's output takes and the references
        // that come back once it has run, run whether or not the anchor above was asked for --
        // counting is what releases a box (design principles 3.5) and the flag only says whether
        // the process reports what it released.
        const slot_t result = camel::execute::callOperator(
            {*currPlan, *currFrame, nodeRef, static_cast<uint32_t>(i), walk.scope},
            [&] {
                return owner
                    .evalNativeOperator(currRuntimeGraph, en, *currPlan, *currFrame, opFunc);
            },
            false);
        if (anchorWanted) {
            camel::runtime::noteCountedCreationForNode(
                currRuntimeGraph,
                nodeRef,
                boxes.sinceBegin());
        }

        // The normal operator path stores after `callOperator` has run the rows. When those rows
        // have already given back the value's last reference -- a value nothing reads and the
        // program does not keep -- there is nothing left to store: in Count mode the value is gone,
        // and a slot holding it would name a value whose count was already returned. The call,
        // construction and marked paths write the slot before the rows; their final give-back
        // clears it there. A value the count does not own has no rows; its type in the frame, not
        // merely the presence of a row, decides whether the last reference went back.
        if (!camel::execute::positionReleasesProducedValue(
                *currPlan,
                static_cast<uint32_t>(i),
                currFrame)) {
            currFrame->set(n->dataIndex, result);
        }
        return NodeOutcome::Continue;
    }

    // A CALL node whose callee is a function value with a native target: the host's own entry runs
    // here instead of an activation. Out of line, and not inlined: a recursion holds one such frame
    // per open call, so the locals of this path must not be part of every activation's frame. The
    // plan's rows at this call hand the arguments' references to the callee; the entry reads them
    // borrowed, so this node keeps them alive across the call (the host may come back into the
    // runtime and collect while it runs) and gives them back once it returns -- what a callee's
    // frame does with its formals after their last use. The entry answers with a reference of its
    // own, as a callee's answer does. The call runs here even at a position the plan marks tail:
    // the answer a tail call would have handed on is this node's result, and the walk goes on.
    __attribute__((noinline)) NodeOutcome onNativeCall(Function *func);

    CAMEL_ALWAYS_INLINE NodeOutcome onLoop() {
        // Every loop the builders make is a region of its graph: its rounds ran at the events of
        // the plan and the state is its value. A loop of the old graph form (a condition graph and
        // a body graph, run a call per round) is not executed; the plans above prove no such loop
        // reaches this point.
        GUARD(
            hasLoopRegions(walk.runtimeGraph->view(), nodeRef),
            "NodeVM: a LOOP node is not a region of its graph (the graph form of a loop must not "
            "remain): the step that lowers loop regions did not run");
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onEach() {
        // An EACH of regions runs the way a LOOP does, one plan event a round: its rounds have run
        // before this position, and the value they fill -- the array the results are collected
        // into, or the elements their verdicts kept -- is in the node's own slot, which the plan's
        // record of the repetition holds as its state slot (camel/execute/loop_frame.h,
        // `startEachValue` and `joinEachRound`). The node itself executes nothing.
        GUARD(
            hasLoopRegions(walk.runtimeGraph->view(), nodeRef),
            "NodeVM: an EACH node is not a region of its graph (the rounds of a repetition are the "
            "nodes of its body region, so a node without one has no rounds to run)");
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onValue() { return NodeOutcome::Continue; }

    CAMEL_ALWAYS_INLINE NodeOutcome onGate() { return NodeOutcome::Continue; }

    CAMEL_ALWAYS_INLINE NodeOutcome onUnsupported() {
        GUARD(
            false,
            std::format(
                "Node type {} should not appear in NodeVM execution: it belongs to another "
                "scheduler.",
                static_cast<int>(n->kind)));
        return NodeOutcome::Continue;
    }

    // A JOIN carries no node instruction; the walk handles its recipe before dispatch. Keep the
    // refusal for one that reaches here.
    CAMEL_ALWAYS_INLINE NodeOutcome onJoin() { return onUnsupported(); }
};

__attribute__((noinline)) NodeOutcome NodeVMSchedPass::NodePolicy::onNativeCall(Function *func) {
    Frame *&currFrame                          = walk.frame;
    camel::runtime::GCGraph *&currRuntimeGraph = walk.runtimeGraph;
    const camel::runtime::ExecPlan *&currPlan  = walk.plan;
    const NativeFunctionTarget &target         = func->target().native;
    GUARD(target.entry != nullptr, "NodeVM CALL of a native function value has no entry.");
    const auto normRefs = currRuntimeGraph->normInputsOf(nodeRef);
    const auto withRefs = currRuntimeGraph->withInputsOf(nodeRef);
    GUARD(
        normRefs.size() == target.normalCount,
        std::format(
            "NodeVM CALL of a native function value: the call passes {} argument(s), the "
            "value takes {}.",
            normRefs.size(),
            target.normalCount));
    GUARD(
        withRefs.size() >= 1 + target.withCount,
        std::format(
            "NodeVM CALL of a native function value: the call passes {} with argument(s), "
            "the value takes {}.",
            withRefs.size() - 1,
            target.withCount));
    // Read every argument before the rows run: a handoff may empty a slot.
    std::vector<slot_t> normalArgs;
    std::vector<slot_t> withArgs;
    normalArgs.reserve(normRefs.size());
    withArgs.reserve(target.withCount);
    std::deque<camel::core::mm::RootHandle> handed;
    auto readArgument = [&](gc_node_ref_t ref, std::vector<slot_t> &into) {
        // The argument is the value behind any forwarding gate: the plan's rows name the value,
        // and its type is the question those rows ask.
        const gc_node_ref_t valueRef = camel::runtime::valueBehindGates(*currRuntimeGraph, ref);
        const GCNode *valueNode      = currRuntimeGraph->node(valueRef);
        GUARD(valueNode != nullptr, "NodeVM CALL argument resolved to no node.");
        const slot_t value = currFrame->get<slot_t>(valueNode->dataIndex);
        into.push_back(value);
        const auto *valueType = currFrame->typeAt<camel::core::type::Type>(valueNode->dataIndex);
        if (!camel::runtime::isCountedType(valueType) || value == NullSlot || value == DeadSlot) {
            return;
        }
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
        if (object == nullptr) {
            return;
        }
        handed
            .emplace_back(camel::core::mm::autoSpace(), object, valueType, "native call argument");
    };
    for (const gc_node_ref_t ref : normRefs) {
        readArgument(ref, normalArgs);
    }
    for (size_t k = 0; k < target.withCount; ++k) {
        readArgument(withRefs[1 + k], withArgs);
    }
    camel::runtime::applyRefEntriesBeforeCall(
        *currPlan,
        currFrame,
        static_cast<uint32_t>(i),
        false);
    const bool holdsCounts = currFrame->holdsCounts();
    auto giveBackHanded    = [&] {
        for (const camel::core::mm::RootHandle &root : handed) {
            auto *object = static_cast<camel::core::rtdata::Object *>(root.get());
            if (object == nullptr) {
                continue;
            }
            if (holdsCounts) {
                camel::core::rtdata::giveBackTracedCount(object);
            } else {
                camel::core::rtdata::giveBackCountNow(object);
            }
        }
    };
    slot_t callResult = NullSlot;
    try {
        callResult = target.entry(
            func,
            std::span<const slot_t>(normalArgs.data(), normalArgs.size()),
            std::span<const slot_t>(withArgs.data(), withArgs.size()),
            0,
            *owner.context_);
    } catch (...) {
        giveBackHanded();
        throw;
    }
    giveBackHanded();
    if (owner.limitStop_) [[unlikely]] {
        // The entry ran a graph that met a limit of the run and returned (see onCall): the counts
        // are given back above, and the marker leaves at once, at the entry's return.
        throw camel::execute::LimitStop{};
    }
    callResult =
        camel::execute::finishCallResult(callResult, currPlan->dropsCallResultAt(i), currFrame);
    if (n->dataIndex != 0) {
        currFrame->set(n->dataIndex, callResult);
    }
    return NodeOutcome::Continue;
}

KeyedEachRunState::KeyedEachRunState() {
    camel::core::mm::autoSpace().registerExternalRootTracer(
        this,
        "KeyedEachRunState",
        [this](const Object::RefRelocator &relocate) { trace(relocate); });
}

KeyedEachRunState::~KeyedEachRunState() {
    camel::core::mm::autoSpace().unregisterExternalRootTracer(this);
}

void KeyedEachRunState::trace(const Object::RefRelocator &relocate) {
    if (loop == nullptr) {
        return;
    }
    const auto relocateSlot = [&](slot_t &value, const Type *type) {
        if (type == nullptr || value == NullSlot || !isGCTraced(type->code())) {
            return;
        }
        Object *&object = *reinterpret_cast<Object **>(&value);
        object          = relocate(
            object,
            type,
            RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = type,
                .ownerKind = "KeyedEachRunState",
                .slotName  = {},
                .slotIndex = RefTraceInfo::npos,
            });
    };
    for (Group &group : groups) {
        relocateSlot(group.key, loop->keyedKeyType);
        for (size_t s = 0; s < group.elements.size(); ++s) {
            const Type *elementType =
                s < loop->keyedSources.size() ? loop->keyedSources[s].elementType : nullptr;
            for (slot_t &element : group.elements[s]) {
                relocateSlot(element, elementType);
            }
        }
        for (KeyedQueue *queue : group.queues) {
            if (queue == nullptr) {
                continue;
            }
            for (slot_t &element : queue->elements) {
                relocateSlot(element, queue->elementType);
            }
        }
    }
    for (SourceCursor &source : sources) {
        if (source.array != nullptr && source.arrayType != nullptr) {
            source.array = static_cast<Array *>(relocate(
                static_cast<Object *>(source.array),
                source.arrayType,
                RefTraceInfo{
                    .owner     = nullptr,
                    .ownerType = nullptr,
                    .slotType  = source.arrayType,
                    .ownerKind = "KeyedEachRunState",
                    .slotName  = {},
                    .slotIndex = RefTraceInfo::npos,
                }));
        }
    }
    relocateSlot(pendingElement, pendingElementType);
    relocateSlot(pendingKey, loop->keyedKeyType);
    for (size_t s = 0; s < sourceElements.size(); ++s) {
        const Type *elementType =
            s < loop->keyedSources.size() ? loop->keyedSources[s].elementType : nullptr;
        for (slot_t &element : sourceElements[s]) {
            relocateSlot(element, elementType);
        }
    }
    const auto *mapType   = dynamic_cast<const MapType *>(loop->keyedResultType);
    const Type *valueType = mapType != nullptr ? mapType->valueType() : nullptr;
    for (slot_t &value : values) {
        relocateSlot(value, valueType);
    }
    if (map != NullSlot) {
        relocateSlot(map, loop->keyedResultType);
    }
    for (LiveArray &live : arrays) {
        if (live.array == nullptr) {
            continue;
        }
        live.array = static_cast<Array *>(relocate(
            static_cast<Object *>(live.array),
            live.type,
            RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = live.type,
                .ownerKind = "KeyedEachRunState",
                .slotName  = {},
                .slotIndex = RefTraceInfo::npos,
            }));
    }
}

namespace {

/// What one pull of a keyed EACH's stream consumption found: an element, the end, or an open
/// consumption with nothing to hand over yet.
enum class KeyedPull { Element, End, Pending };

/// Pulls the next element of a stream consumption through the common activity protocol. A
/// sequence reads its array at the position the activity names; every other form is asked to
/// resume, hands over to its child when it reaches the stream it ends with, and yields the value
/// it delivered. Pending is forwarded for the router; every other consumption an existing caller
/// opens is a materialized sequence and never answers it.
KeyedPull pullKeyedActivity(
    std::unique_ptr<camel::core::exec::StreamActivity> &holder, const Type *elementType,
    slot_t &out) {
    for (;;) {
        auto *activity = holder.get();
        if (activity == nullptr || activity->done()) {
            return KeyedPull::End;
        }
        if (auto *sequence = dynamic_cast<camel::core::exec::SequenceActivity *>(activity);
            sequence != nullptr) {
            std::size_t at = 0;
            if (!sequence->nextIndex(at)) {
                return KeyedPull::End;
            }
            auto *array = reinterpret_cast<Array *>(sequence->recipe()->sequence());
            out         = camel::execute::loopRoundValue(array, at, elementType);
            return KeyedPull::Element;
        }
        const camel::core::exec::StreamAnswer answer = activity->resume();
        if (answer == camel::core::exec::StreamAnswer::Fault) {
            camel::core::error::Diagnostic fault;
            const bool hasFault = activity->fault(fault);
            GUARD(hasFault, "A stream consumption answered Fault without its diagnostic.");
            throw fault;
        }
        if (answer == camel::core::exec::StreamAnswer::Pending) {
            return KeyedPull::Pending;
        }
        if (answer == camel::core::exec::StreamAnswer::End) {
            return KeyedPull::End;
        }
        if (std::unique_ptr<camel::core::exec::StreamActivity> child = activity->handover()) {
            holder = std::move(child);
            continue;
        }
        slot_t pulled = NullSlot;
        if (activity->delivered(pulled)) {
            out = elementType != nullptr ? materializeCallResult(pulled, elementType) : pulled;
            return KeyedPull::Element;
        }
    }
}

} // namespace

slot_t NodeVMSchedPass::keyedRunRegion(
    NodeWalk &walk, uint32_t begin, uint32_t end, slot_t element, gc_data_idx_t portSlot,
    gc_data_idx_t resultSlot, const camel::runtime::ExecLoop *keyedRegionOf) {
    Frame *frame     = walk.frame != nullptr ? walk.frame : walk.rootFrame;
    Frame *rootFrame = walk.rootFrame != nullptr ? walk.rootFrame : frame;
    if (portSlot != 0) {
        frame->set(portSlot, element);
    }
    NodeWalk sub;
    sub.runtimeGraph  = walk.runtimeGraph;
    sub.frame         = frame;
    sub.rootFrame     = rootFrame;
    sub.closure       = walk.closure;
    sub.position      = begin;
    sub.stopPosition  = end;
    sub.started       = true;
    sub.keyedRegionOf = keyedRegionOf;
    // The region starts inside the keyed repetition's rounds, not at the graph's head: the walk
    // enters on the scope the repetition's round runs on, as the join's segment walk does. A
    // region that begins where the repetition does is the round's all the same: the repetition's
    // first position is its entry moment to the position's own scope, and only the repetition
    // names its round's scope, which is the scope a call in a key or condition region reads its
    // arguments' rows by.
    sub.scope = walk.plan != nullptr ? walk.plan->scopeAtPosition(begin) : 0u;
    // A key region may start at the same node as its keyed EACH. The outer construct is already
    // running and must not start again; the resumed record suppresses its Begin event.
    if (keyedRegionOf != nullptr && walk.plan != nullptr &&
        keyedRegionOf >= walk.plan->loops.data() &&
        keyedRegionOf < walk.plan->loops.data() + walk.plan->loops.size()) {
        const uint32_t index = static_cast<uint32_t>(keyedRegionOf - walk.plan->loops.data());
        sub.scope            = camel::execute::detail::loopRowScope(*walk.plan, index, 1);
        sub.resumedLoop      = index;
    }
    runLoop<false>(sub, false);
    releaseTailFrames(sub.tailLow, sub.tailHigh);
    return resultSlot != 0 ? frame->get<slot_t>(resultSlot) : NullSlot;
}

void NodeVMSchedPass::keyedGroupSources(
    NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state) {
    Frame *frame             = walk.frame != nullptr ? walk.frame : walk.rootFrame;
    state.loop               = &loop;
    const size_t sourceCount = loop.keyedSources.size();
    if (sourceCount == 0 || loop.keyedKeys.size() != sourceCount ||
        (!loop.keyedConds.empty() && loop.keyedConds.size() != sourceCount)) {
        throw std::logic_error(
            "A keyed EACH plan has a source without one key region (or one condition region per "
            "source), so the route cannot group its elements. This is a defect of the compiler, "
            "not an error of the program.");
    }
    state.sourceElements.assign(sourceCount, {});
    for (size_t s = 0; s < sourceCount; ++s) {
        const camel::runtime::ExecEachKeyedSource &source = loop.keyedSources[s];
        const slot_t sourceValue                          = frame->get<slot_t>(source.slot);
        if (source.stream) {
            auto *stream = dynamic_cast<Stream *>(fromSlot<Object *>(sourceValue));
            GUARD(
                stream != nullptr,
                "A keyed EACH source typed as a stream holds no stream value.");
            setRegionOpener(&openRegionOnReferenceExecutor);
            std::unique_ptr<camel::core::exec::StreamActivity> activity =
                camel::execute::openStreamActivity(*stream);
            GUARD(activity != nullptr, "A keyed EACH has no producer for a stream source.");
            slot_t element = NullSlot;
            for (;;) {
                const KeyedPull pulled = pullKeyedActivity(activity, source.elementType, element);
                if (pulled == KeyedPull::Element) {
                    state.sourceElements[s].push_back(element);
                    continue;
                }
                if (pulled == KeyedPull::Pending) {
                    // A materialized body runs only after its sources end. An open source with no
                    // element is not the end; wait for its producer to yield. This route has no way
                    // to suspend the whole body, so an infinite source makes no output here.
                    continue;
                }
                break;
            }
        } else {
            auto *array = dynamic_cast<Array *>(fromSlot<Object *>(sourceValue));
            GUARD(array != nullptr, "A keyed EACH source typed as an array holds no array value.");
            for (size_t i = 0; i < array->size(); ++i) {
                state.sourceElements[s].push_back(array->firstDimensionElement(i));
            }
        }
    }
    state.groups.clear();
    for (size_t s = 0; s < sourceCount; ++s) {
        const camel::runtime::ExecEachKeyedRegion &keyRegion = loop.keyedKeys[s];
        const camel::runtime::ExecEachKeyedRegion *condRegion =
            s < loop.keyedConds.size() ? &loop.keyedConds[s] : nullptr;
        for (slot_t element : state.sourceElements[s]) {
            state.pendingElement     = element;
            state.pendingElementType = loop.keyedSources[s].elementType;
            if (condRegion != nullptr) {
                const slot_t condition = keyedRunRegion(
                    walk,
                    condRegion->begin,
                    condRegion->end,
                    state.pendingElement,
                    loop.slots[condRegion->portOffset],
                    condRegion->resultSlot,
                    &loop);
                if (condition == 0) {
                    state.pendingElement = NullSlot;
                    continue;
                }
            }
            state.pendingKey = keyedRunRegion(
                walk,
                keyRegion.begin,
                keyRegion.end,
                state.pendingElement,
                loop.slots[keyRegion.portOffset],
                keyRegion.resultSlot,
                &loop);
            size_t group = state.groups.size();
            for (size_t g = 0; g < state.groups.size(); ++g) {
                if (valuesEqual(state.groups[g].key, state.pendingKey, loop.keyedKeyType)) {
                    group = g;
                    break;
                }
            }
            if (group == state.groups.size()) {
                KeyedEachRunState::Group entry;
                entry.key = state.pendingKey;
                entry.elements.assign(sourceCount, {});
                state.groups.push_back(std::move(entry));
            }
            state.groups[group].elements[s].push_back(state.pendingElement);
            state.pendingElement = NullSlot;
            state.pendingKey     = NullSlot;
        }
    }
    state.grouped = true;
}

slot_t NodeVMSchedPass::keyedBodyResult(
    NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state,
    std::size_t group) {
    Frame *frame                          = walk.frame != nullptr ? walk.frame : walk.rootFrame;
    const KeyedEachRunState::Group &entry = state.groups[group];
    frame->set(loop.slots[loop.bodyPortsOffset], entry.key);
    if (state.incremental) {
        // The substreams of an incremental group are queue recipes: the body's loop pulls each
        // queue and answers Pending while it is empty and still open.
        for (size_t s = 0; s < loop.keyedSources.size(); ++s) {
            if (s >= entry.queues.size() || entry.queues[s] == nullptr) {
                throw std::logic_error(
                    "An incremental keyed EACH group has no queue for one of its sources. This is "
                    "a defect of the compiler, not an error of the program.");
            }
            const Type *elementType = loop.keyedSources[s].elementType;
            Stream *queueRecipe =
                Stream::createQueue(entry.queues[s], elementType, camel::core::mm::autoSpace());
            frame->set(
                loop.slots[loop.bodyPortsOffset + 1 + s],
                toSlot(static_cast<Object *>(queueRecipe)));
        }
        const slot_t bodyResult = keyedRunRegion(
            walk,
            loop.keyedBodyBegin,
            loop.keyedBodyEnd,
            NullSlot,
            0,
            loop.bodyResultSlot,
            &loop);
        return bodyResult;
    }
    for (size_t s = 0; s < loop.keyedSources.size(); ++s) {
        const Type *elementType             = loop.keyedSources[s].elementType;
        auto *arrayType                     = ArrayType::create(const_cast<Type *>(elementType));
        const std::vector<slot_t> &elements = entry.elements[s];
        Array *array = Array::create(camel::core::mm::autoSpace(), arrayType, elements.size());
        for (size_t i = 0; i < elements.size(); ++i) {
            array->setSlot(i, elements[i], arrayType);
        }
        state.arrays.push_back(KeyedEachRunState::LiveArray{array, arrayType});
        Stream *sequence = Stream::createSequence(
            static_cast<Object *>(array),
            arrayType,
            elementType,
            elements.size(),
            camel::core::mm::autoSpace());
        frame->set(
            loop.slots[loop.bodyPortsOffset + 1 + s],
            toSlot(static_cast<Object *>(sequence)));
    }
    return keyedRunRegion(
        walk,
        loop.keyedBodyBegin,
        loop.keyedBodyEnd,
        NullSlot,
        0,
        loop.bodyResultSlot,
        &loop);
}

void NodeVMSchedPass::keyedInitIncremental(
    NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state) {
    Frame *frame             = walk.frame != nullptr ? walk.frame : walk.rootFrame;
    state.loop               = &loop;
    state.incremental        = true;
    const size_t sourceCount = loop.keyedSources.size();
    state.sources.reserve(sourceCount);
    for (size_t s = 0; s < sourceCount; ++s) {
        const camel::runtime::ExecEachKeyedSource &source = loop.keyedSources[s];
        KeyedEachRunState::SourceCursor cursor;
        cursor.stream            = source.stream;
        cursor.elementType       = source.elementType;
        const slot_t sourceValue = frame->get<slot_t>(source.slot);
        if (source.stream) {
            auto *stream = dynamic_cast<Stream *>(fromSlot<Object *>(sourceValue));
            GUARD(
                stream != nullptr,
                "A keyed EACH source typed as a stream holds no stream value.");
            setRegionOpener(&openRegionOnReferenceExecutor);
            cursor.activity = camel::execute::openStreamActivity(*stream);
            GUARD(cursor.activity != nullptr, "A keyed EACH has no producer for a stream source.");
        } else {
            auto *array = dynamic_cast<Array *>(fromSlot<Object *>(sourceValue));
            GUARD(array != nullptr, "A keyed EACH source typed as an array holds no array value.");
            cursor.array     = array;
            cursor.arrayType = dynamic_cast<const ArrayType *>(
                frame->typeAt<camel::core::type::Type>(source.slot));
        }
        state.sources.push_back(std::move(cursor));
    }
    state.sourceCursor = 0;
}

void NodeVMSchedPass::keyedOpenIncrementalBody(
    NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state,
    std::size_t group) {
    KeyedEachRunState::Group &entry = state.groups[group];
    const slot_t recipe             = keyedBodyResult(walk, loop, state, group);
    auto *stream                    = dynamic_cast<Stream *>(fromSlot<Object *>(recipe));
    if (stream == nullptr) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a keyed EACH body that delivers a stream did not make a stream recipe for one of "
             "its groups"});
    }
    setRegionOpener(&openRegionOnReferenceExecutor);
    std::unique_ptr<camel::core::exec::StreamActivity> activity =
        camel::execute::openStreamActivity(*stream);
    if (activity == nullptr) {
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            {"a keyed EACH body stream has no consumption in this run"});
    }
    entry.body     = std::move(activity);
    entry.bodyOpen = true;
    entry.waiting  = false;
}

void NodeVMSchedPass::runKeyedCollect(NodeWalk &walk, const camel::runtime::ExecLoop &loop) {
    auto state  = std::make_shared<KeyedEachRunState>();
    state->loop = &loop;
    keyedGroupSources(walk, loop, *state);
    Frame *frame        = walk.frame != nullptr ? walk.frame : walk.rootFrame;
    const auto *mapType = dynamic_cast<const MapType *>(loop.keyedResultType);
    const bool isVoid   = loop.keyedResultType != nullptr &&
                          loop.keyedResultType->code() == camel::core::type::TypeCode::Void;
    if (mapType != nullptr) {
        state->values.reserve(state->groups.size());
        for (size_t g = 0; g < state->groups.size(); ++g) {
            state->values.push_back(keyedBodyResult(walk, loop, *state, g));
        }
        Table *table = table::empty(mapType);
        state->map   = toSlot(static_cast<Object *>(table));
        for (size_t g = 0; g < state->groups.size(); ++g) {
            table      = table::put(table, state->groups[g].key, state->values[g], mapType);
            state->map = toSlot(static_cast<Object *>(table));
        }
        frame->set(loop.stateSlot, state->map);
        return;
    }
    if (isVoid) {
        for (size_t g = 0; g < state->groups.size(); ++g) {
            (void)keyedBodyResult(walk, loop, *state, g);
        }
        frame->set(loop.stateSlot, NullSlot);
        return;
    }
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"a keyed EACH whose value is not a Map, a stream or nothing reached the route that "
         "collects a Map"});
}

NodeVMSchedPass::WalkOutcome NodeVMSchedPass::runKeyedProducer(NodeWalk &walk) {
    const camel::runtime::ExecLoop &loop = *walk.producing;
    if (walk.keyedRun == nullptr || walk.keyedRun->loop != &loop) {
        auto state             = std::make_shared<KeyedEachRunState>();
        state->loop            = &loop;
        walk.keyedRun          = state;
        const auto *streamType = dynamic_cast<const StreamType *>(loop.keyedResultType);
        if (streamType == nullptr) {
            throw std::logic_error(
                "A delivering keyed EACH names no stream type, so its body streams have no "
                "element type. This is a defect of the compiler, not an error of the program.");
        }
        keyedInitIncremental(walk, loop, *state);
        state->initialized = true;
    }
    KeyedEachRunState &state = *walk.keyedRun;
    const auto *streamType   = dynamic_cast<const StreamType *>(loop.keyedResultType);
    const Type *elementType  = streamType != nullptr ? streamType->elemType() : nullptr;

    // Grouping (streams spec 2.9): resume the group consumptions first; when every
    // active group waits on its substreams, pull one element from a source, compute its key and
    // enqueue it for that key. On source End close the queues and let the waiting bodies finish.
    const size_t sourceCount = state.sources.size();
    auto pullSource          = [&](size_t s, slot_t &out) -> KeyedPull {
        KeyedEachRunState::SourceCursor &cursor = state.sources[s];
        if (cursor.ended) {
            return KeyedPull::End;
        }
        if (cursor.stream) {
            if (cursor.activity == nullptr) {
                cursor.ended = true;
                return KeyedPull::End;
            }
            const KeyedPull answer = pullKeyedActivity(cursor.activity, cursor.elementType, out);
            cursor.pending         = answer == KeyedPull::Pending;
            if (answer == KeyedPull::End) {
                cursor.ended = true;
            }
            return answer;
        }
        if (cursor.array == nullptr || cursor.index >= cursor.array->size()) {
            cursor.ended = true;
            return KeyedPull::End;
        }
        out = cursor.array->firstDimensionElement(cursor.index++);
        return KeyedPull::Element;
    };
    const auto allSourcesEnded = [&] {
        for (const KeyedEachRunState::SourceCursor &cursor : state.sources) {
            if (!cursor.ended) {
                return false;
            }
        }
        return true;
    };
    const auto closeQueuesOfSource = [&](size_t s) {
        for (KeyedEachRunState::Group &group : state.groups) {
            if (s < group.queues.size() && group.queues[s] != nullptr) {
                group.queues[s]->closed = true;
            }
            if (!group.done) {
                group.waiting = false;
            }
        }
    };
    for (;;) {
        // Resume groups first: each group has its own body-stream consumption.
        bool allDone      = true;
        bool madeProgress = false;
        for (size_t g = 0; g < state.groups.size(); ++g) {
            KeyedEachRunState::Group &group = state.groups[g];
            if (group.done) {
                continue;
            }
            allDone = false;
            if (!group.bodyOpen) {
                keyedOpenIncrementalBody(walk, loop, state, g);
                madeProgress = true;
            }
            if (group.waiting) {
                continue;
            }
            slot_t element         = NullSlot;
            const KeyedPull pulled = pullKeyedActivity(group.body, elementType, element);
            madeProgress           = true;
            if (pulled == KeyedPull::Element) {
                return WalkOutcome{WalkAnswer::Yielded, element};
            }
            if (pulled == KeyedPull::Pending) {
                group.waiting = true;
                continue;
            }
            group.done    = true;
            group.waiting = false;
        }
        if (allDone && allSourcesEnded()) {
            return WalkOutcome{WalkAnswer::Done, NullSlot};
        }
        // Pull one source element, cycling through sources. A source that ended closes its queues
        // for every group; a pending source is tried again after another source or later.
        bool enqueued    = false;
        bool queueClosed = false;
        for (size_t step = 0; sourceCount > 0 && step < sourceCount; ++step) {
            const size_t s = (state.sourceCursor + step) % sourceCount;
            if (state.sources[s].ended) {
                continue;
            }
            slot_t element         = NullSlot;
            const KeyedPull answer = pullSource(s, element);
            if (answer == KeyedPull::End) {
                closeQueuesOfSource(s);
                queueClosed = true;
                continue;
            }
            if (answer == KeyedPull::Pending) {
                continue;
            }
            state.sourceCursor       = (s + 1) % sourceCount;
            state.pendingElement     = element;
            state.pendingElementType = state.sources[s].elementType;

            const camel::runtime::ExecEachKeyedRegion &keyRegion = loop.keyedKeys[s];
            const camel::runtime::ExecEachKeyedRegion *condRegion =
                s < loop.keyedConds.size() ? &loop.keyedConds[s] : nullptr;
            if (condRegion != nullptr) {
                const slot_t condition = keyedRunRegion(
                    walk,
                    condRegion->begin,
                    condRegion->end,
                    state.pendingElement,
                    loop.slots[condRegion->portOffset],
                    condRegion->resultSlot,
                    &loop);
                if (condition == 0) {
                    state.pendingElement = NullSlot;
                    enqueued             = true; // an element was consumed; try the groups again
                    break;
                }
            }
            state.pendingKey = keyedRunRegion(
                walk,
                keyRegion.begin,
                keyRegion.end,
                state.pendingElement,
                loop.slots[keyRegion.portOffset],
                keyRegion.resultSlot,
                &loop);
            size_t group = state.groups.size();
            for (size_t g = 0; g < state.groups.size(); ++g) {
                if (valuesEqual(state.groups[g].key, state.pendingKey, loop.keyedKeyType)) {
                    group = g;
                    break;
                }
            }
            if (group == state.groups.size()) {
                KeyedEachRunState::Group entry;
                entry.key = state.pendingKey;
                entry.queues.assign(sourceCount, nullptr);
                state.groups.push_back(std::move(entry));
                for (size_t source = 0; source < sourceCount; ++source) {
                    state.queues.emplace_back();
                    KeyedQueue &queue                  = state.queues.back();
                    queue.elementType                  = state.sources[source].elementType;
                    queue.closed                       = state.sources[source].ended;
                    state.groups[group].queues[source] = &queue;
                }
            }
            state.groups[group].queues[s]->elements.push_back(state.pendingElement);
            state.groups[group].waiting = false;
            state.pendingElement        = NullSlot;
            state.pendingKey            = NullSlot;
            enqueued                    = true;
            break;
        }
        if (enqueued) {
            continue;
        }
        if (allSourcesEnded()) {
            // Closing the sources woke the groups; their next pull drains what is left. If no
            // group was resumed or woken in this pass, the stream is over.
            if (!madeProgress && !queueClosed) {
                return WalkOutcome{WalkAnswer::Done, NullSlot};
            }
            continue;
        }
        // Every group waits and every source still open answered Pending: the whole keyed EACH
        // waits for its own producer to yield more.
        return WalkOutcome{WalkAnswer::Blocked, NullSlot};
    }
}

template <bool Gated>
NodeVMSchedPass::WalkOutcome NodeVMSchedPass::runLoop(NodeWalk &walk, bool resuming) {
    // The walk's own state, under the names the loop below is written with. Each name is a
    // reference into the walk, not a copy: what a node writes here is in the walk, which is where a
    // resume after a suspension reads it. What this round derives from that state -- the count of
    // nodes, whether a graph has loops, the position as this round's index -- stays a local below.
    Frame *&currFrame = walk.frame;
    // The two frames a tail call may take over, and the frame the activation reads.
    Frame *&tailLow                            = walk.tailLow;
    Frame *&tailHigh                           = walk.tailHigh;
    Frame *&rootFrame                          = walk.rootFrame;
    camel::runtime::GCGraph *&currRuntimeGraph = walk.runtimeGraph;
    auto gcSafepoint                           = [](std::string_view reason) {
        // NVM keeps safepoints at graph boundaries only. Each boundary checks the global
        // slow-path flag (one atomic load), so collections requested during execution, such as
        // the large-object budget, run at the next graph boundary instead of never.
        mm::safepoint(reason);
    };
    // The node being executed, so a fault points at its source expression.
    gc_node_ref_t &faultNodeRef = walk.faultNodeRef;

    const camel::runtime::ExecPlan *&currPlan            = walk.plan;
    std::span<const gc_node_ref_t> &currNodes            = walk.nodes;
    std::vector<camel::runtime::ExecNode> &currRecordsOf = walk.recordsOf;
    const camel::runtime::ExecNode *&currRecords         = walk.records;
    std::atomic<operator_t> *&currOpers                  = walk.opers;
    // The closure the running graph belongs to: its direct callees are in it, and a graph reached
    // through a function value runs in the closure built from that value's graph and tables. The
    // walk always carries it, and no program lookup by graph id stands in for it. A tail call
    // through a function value moves it while this walk continues in the callee, so a recipe
    // reads the closure where it is written and not the one the walk started in.
    GUARD(walk.closure != nullptr, "NodeVM walk has no closure to read its calls in.");

    currPlan      = &camel::execute::planOf(*currRuntimeGraph);
    currNodes     = currPlan->topo;
    currRecordsOf = currPlan->nodesOfTopo();
    currRecords   = currRecordsOf.data();
    currOpers     = resolvedOpersOf(*currPlan);

    // Branch execution is implemented by skipping until the selected arm's
    // entry, executing through the arm tail, and then resuming at the merge. The three are
    // positions of the plan; kNoPosition is "not skipping".
    constexpr size_t kNoPosition = NodeWalk::kNoPosition;
    size_t &tillPos              = walk.tillPos;
    size_t &skipPos              = walk.skipPos;
    size_t &mergePos             = walk.mergePos;
    // A branch met while an arm is still running (a branch nested in an arm of the same graph,
    // e.g. after inlining) must not lose that arm's end: the enclosing (tail, merge) pairs
    // wait here and are restored when the nested merge is reached.
    std::vector<std::pair<size_t, size_t>> &enclosingArms = walk.enclosingArms;
    // The loops of the graph that are running, the innermost last.
    uint32_t &resumedLoop = walk.resumedLoop;
    // Members of a fusion group this round defers to the group's tail (see
    // camel/execute/fusion_group.h). Only a round-local fact: the tail follows the head in
    // the plan, so the list is dropped when a round starts, a loop goes back, or a tail call
    // rebinds the graph.
    std::vector<gc_node_ref_t> &groupDeferred = walk.groupDeferred;
    // Two buffers the walk refills many times in one run: the members of the fusion group a
    // node is the tail of, and the captured values a call hands back. Kept across the nodes
    // they are filled for -- a group per round and a writing call per call are the same size
    // again and again -- so the run allocates each of them once instead of once per use. What
    // a reader of either sees is the contents of this use: both are cleared before they are
    // filled, and neither outlives the node it was filled for.
    std::vector<gc_node_ref_t> &groupMembersOf = walk.groupMembersOf;
    std::vector<slot_t> &withValuesOf          = walk.withValuesOf;
    // Whether the frame carries a fault. The gated loop starts with what the frame has and sets
    // it where it records one; the fast loop has no fault of its own and hands over at the first.
    bool nodeFaults = false;

// Tail-call loop. Rebind currRuntimeGraph/currFrame instead of growing the C++ stack.
loop_start: {
    // A frame's abandoned slots are given back from the plan its record borrows. The bytecode
    // engines ask the record for its plan; this VM reaches the plan by the graph, so it publishes
    // the same borrow here, at every graph a walk enters (a tail call rebinds the frame and comes
    // back to this label without returning to the function's start).
    (void)camel::runtime::execPlanAtVersion(*currFrame->frameLayout());
    gcSafepoint("nodevm graph boundary");
    if constexpr (!Gated) {
        // A faulted entry, or a tail call into a frame that already carries one, runs the gated
        // loop from here. A held walk carries the fault state in its frame; the flag is only the
        // fast loop's promise that it has none until it records one below.
        if (camel::execute::frameHasFaults(*currFrame)) {
            return runLoop<true>(walk, false);
        }
    }
    // A walk handed over at a recorded fault goes on inside its round: the deferred group members
    // and the loop it is in the middle of stay as the node that faulted left them. Every other
    // entry -- a round of a whole graph, a tail call -- starts outside both.
    if (!resuming) {
        groupDeferred.clear();
    }
    const size_t nodesSize = currNodes.size();
    const bool hasLoops    = !currPlan->loops.empty();
    // A walk of a construct stops between two rounds of the loop it produces and takes the round it
    // stopped after up again: the loop it is in the middle of is the one its round's end named, and
    // starting the loop again would give every round the first state. Every other entry into this
    // function -- a round of a whole graph, and a tail call -- begins outside every loop.
    if (!resuming && walk.producing == nullptr && walk.keyedRegionOf == nullptr) {
        resumedLoop = camel::execute::kNoLoop;
    }
    resuming = false;
    if constexpr (Gated) {
        nodeFaults = camel::execute::frameHasFaults(*currFrame);
    }

    // The position is the walk's, not this round's: a walk that stops after a node leaves it where
    // it stopped, and the round it runs next starts there. A walk no round has started begins at
    // its first node -- `call` fills one, and the tail call below points this one at another graph,
    // which it enters the same way.
    if (!walk.started) {
        walk.started  = true;
        walk.position = 0;
    }
    GUARD(
        walk.position <= nodesSize,
        std::format(
            "A walk of graph '{}' goes on at node {} of {}, which the graph does not have.",
            currRuntimeGraph->name(),
            walk.position,
            nodesSize));
    for (; walk.position < nodesSize && walk.position < walk.stopPosition; ++walk.position) {
        const size_t i                     = walk.position;
        const camel::runtime::ExecNode &en = currRecords[i];
        const gc_node_ref_t nodeRef        = en.ref;
        faultNodeRef                       = nodeRef;
        const GCNode *n                    = en.node;

        // A scope's rows end at the position it names: the node after an arm's merge, or after a
        // repetition's position, is back on the scope that arm or round was entered from.
        while (!walk.scopesBelow.empty() && walk.scopesBelow.back().first < i) {
            walk.scope = walk.scopesBelow.back().second;
            walk.scopesBelow.pop_back();
        }

        if (walk.producing != nullptr && walk.producing->keyed && i == walk.producing->begin) {
            return runKeyedProducer(walk);
        }
        if (tillPos != kNoPosition) {
            if (tillPos == i) {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "NodeVM",
                    "Reached tillPos [{}/{}] graph={}: ref={}",
                    i + 1,
                    currNodes.size(),
                    currRuntimeGraph->name(),
                    nodeRef));
                tillPos = kNoPosition;
            } else {
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "NodeVM",
                    "Skipping node [{}/{}] graph={}: ref={}",
                    i + 1,
                    currNodes.size(),
                    currRuntimeGraph->name(),
                    nodeRef));
                continue;
            }
        }
        // A JOIN is one construct: its segments are run by the consumption a pull opens, not by
        // this walk. What the walk hands on at its first segment is the recipe, written into the
        // node's own slot; the join is skipped from there to the node that ends it. A segment walk
        // runs inside one JOIN's segment: the JOIN whose range begins there is the one being run,
        // not a recipe to write, and one whose node stands inside the segment is a nested join
        // delivered like any other. The join handed on is the outermost whose node the walk's range
        // holds: the join being run ends at or after the segment's end, and a nested join that
        // begins where its segment or the whole join begins is still inside the range.
        if (!currPlan->joins.empty()) [[unlikely]] {
            if (const camel::runtime::ExecJoin *join =
                    camel::execute::deliveringJoinAt(*currPlan, i, walk.stopPosition)) {
                camel::execute::writeJoinRecipe(
                    *currFrame,
                    *currPlan,
                    *join,
                    walk.closure,
                    currRuntimeGraph,
                    false);
                // The JOIN stands at its own position, and the walk comes to it: the rows of that
                // position are the rows of the path the walk took -- the reads of what the recipe
                // captured, the writing of the join's own value, and the give-backs the arm's last
                // use leaves there (the arm's tail can be this very position) -- so the walk runs
                // them here, before it skips the segments the consumption runs.
                camel::runtime::applySlotRowsAtPosition(
                    *currPlan,
                    currFrame,
                    join->position,
                    currPlan->scopeAtPosition(join->position));
                tillPos = static_cast<size_t>(join->position) + 1;
                // An arm whose tail is the JOIN ends at this position: the tail's rows have just
                // run and the walk goes on at the arm's merge, not into the part of the range that
                // belongs to the arms that were not chosen.
                if (skipPos != NodeWalk::kNoPosition && skipPos <= join->position) {
                    skipPos = NodeWalk::kNoPosition;
                    tillPos = mergePos;
                }
                continue;
            }
        }
        // A loop of the graph starts, tests its round, or ends one here. These come before the
        // end of an arm is looked for: going back to the start of a round does not pass it.
        if (hasLoops) [[unlikely]] {
            // A keyed EACH is one construct: its sources are grouped once and its body runs for
            // each key. A value or void body is run here, whole; a stream body is a recipe handed
            // on by the delivering path below and pulled by its consumption.
            if (walk.producing == nullptr) {
                for (const camel::runtime::ExecLoop &keyed : currPlan->loops) {
                    if (keyed.keyed && !keyed.delivers && keyed.begin == static_cast<uint32_t>(i) &&
                        &keyed != walk.keyedRegionOf) {
                        runKeyedCollect(walk, keyed);
                        tillPos = static_cast<size_t>(keyed.position) + 1;
                        break;
                    }
                }
                if (tillPos != kNoPosition) {
                    continue;
                }
            }
            // A repetition that delivers its sequence as a stream is not run by the walk that meets
            // it: its elements are made when a consumer pulls, and what the walk hands on is the
            // recipe -- the graph, its version, the construct and the values captured out of it --
            // written into the node's own slot (docs/internals/exec-relation.cn.md 9). The
            // construct is skipped from where it starts to the node it ends at, so none of its
            // rounds runs here. The one repetition a walk produces is the one `producing` names,
            // not "the walk produces nothing": another delivering repetition met by the same walk
            // still hands on its recipe, and running its rounds there would leave the node's slot
            // holding rounds, which a consumer refuses (it is not a recipe).
            const camel::runtime::ExecLoop *delivers =
                camel::execute::deliveringLoopAt(*currPlan, i);
            if (delivers != nullptr && walk.producing != delivers &&
                delivers != walk.keyedRegionOf) {
                camel::execute::writeRegionRecipe(
                    *currFrame,
                    *currPlan,
                    *delivers,
                    walk.closure,
                    currRuntimeGraph,
                    false);
                tillPos = static_cast<size_t>(delivers->position) + 1;
                // An arm whose tail is the repetition ends at this position: the walk leaves for
                // the branch's merge instead of the place after the construct, which is the range
                // the arms that were not chosen hold. The rows of the arm's tail are the loop's
                // own and run when the run it hands out ends, so none is left behind here.
                if (skipPos != NodeWalk::kNoPosition &&
                    skipPos <= static_cast<size_t>(delivers->position)) {
                    skipPos = NodeWalk::kNoPosition;
                    tillPos = mergePos;
                }
                continue;
            }
            // Opening a region consumption is this executor's own answer, given where it opens
            // one instead of installed for the whole program (stream_activity.h, loopBegin).
            camel::core::exec::setRegionOpener(&openRegionOnReferenceExecutor);
            bool pendingLoop             = false;
            const uint32_t resumedBefore = resumedLoop;
            const size_t resume = camel::execute::stepLoops(
                *currPlan,
                i,
                *currFrame,
                resumedLoop,
                camel::execute::loopRoundSafepoint([&] { gcSafepoint("nodevm loop round"); }),
                &pendingLoop,
                false,
                true);
            if (resume == camel::execute::kNoLoopJump) {
                // The round of each loop that starts here runs its body inside the round's scope:
                // the rows of the positions the body holds are the round's own, until the position
                // that ends the round gives the walk back the scope it came from.
                for (const uint32_t code : currPlan->loopEventsAt(i)) {
                    if (camel::runtime::execLoopEventOf(code) !=
                        camel::runtime::ExecLoopEvent::Begin) {
                        continue;
                    }
                    const uint32_t index = camel::runtime::execLoopIndexOf(code);
                    if (index == resumedBefore) {
                        continue;
                    }
                    const camel::runtime::ExecLoop &started = currPlan->loops[index];
                    if (!camel::execute::detail::loopRunsByRows(*currPlan, started)) {
                        continue;
                    }
                    walk.scopesBelow.emplace_back(started.position, walk.scope);
                    walk.scope = camel::execute::detail::loopRowScope(*currPlan, index, 1);
                }
            }
            if (pendingLoop) {
                if (walk.producing != nullptr && walk.producing->keyed) {
                    // A keyed EACH's router saw one of its groups' bodies wait for a substream:
                    // its own pull answers Blocked and keeps its place at the construct's start.
                    return WalkOutcome{WalkAnswer::Blocked, NullSlot};
                }
                // The test stays at this node; `resumedLoop` already names the loop it belongs
                // to, so a later `run` asks the same test again without starting the loop over.
                return WalkOutcome{WalkAnswer::Blocked, NullSlot};
            }
            if (walk.producing != nullptr && i == walk.producing->position) {
                // A walk of a construct is over at the event that ends its round: a round that ran
                // hands its value out and the walk keeps the place it would go back to, so the next
                // pull begins the round after it; a repetition with no round left is the stream's
                // end (docs/internals/exec-relation.cn.md 9).
                if (resume == camel::execute::kNoLoopJump) {
                    return WalkOutcome{WalkAnswer::Done, NullSlot};
                }
                // A round its condition did not keep hands nothing out: the walk goes on at the
                // round after it, and the round's slot still holds the element of the last round
                // that was kept -- handing that out again would give a consumer two of it.
                if (!camel::execute::detail::roundKept(*currFrame, *walk.producing)) {
                    walk.position = resume - 1;
                    continue;
                }
                camel::execute::detail::DeliveredValue element =
                    camel::execute::detail::deliveredRoundValue(
                        *currFrame,
                        *walk.producing,
                        *currPlan);
                walk.position = resume;
                return WalkOutcome{WalkAnswer::Yielded, std::move(element)};
            }
            if (resume != camel::execute::kNoLoopJump) {
                groupDeferred.clear();
                // The round it goes back to is a position of the walk: `continue` steps off the
                // one before `resume`.
                walk.position = resume - 1;
                continue;
            }
        }
        if (skipPos == kNoPosition && !enclosingArms.empty() && i == mergePos) {
            // The nested branch is over; the enclosing arm continues (its tail may be
            // this very merge, which the next check handles).
            skipPos  = enclosingArms.back().first;
            mergePos = enclosingArms.back().second;
            enclosingArms.pop_back();
        }
        if (skipPos != kNoPosition && skipPos == i) {
            EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                "NodeVM",
                "Reached skipPos [{}/{}] graph={}: ref={}",
                i + 1,
                currNodes.size(),
                currRuntimeGraph->name(),
                nodeRef));
            skipPos = kNoPosition;
            tillPos = mergePos;
        }
        // The body's tuple FILL of a loop whose state is kept as its components: nothing
        // reads the tuple, and the loop takes the components themselves (ExecPlan::elidedAt).
        if (hasLoops && !currPlan->elidedAt.empty() && currPlan->elidedAt[i]) [[unlikely]] {
            continue;
        }
        // A position whose value is its region's binding's rather than the node's own (a Port: the
        // slot is written by the binding that owns the port -- a function's parameters at call
        // setup, a region's by the loop events) is not a node this loop runs: reading its slot
        // here would read a port before its binding has run, and FVM emits no instruction for it
        // either. Which positions those are is the plan's and the runtime's answer
        // (`camel::runtime::positionValueAt`), asked here and not listed by kind.
        if (camel::runtime::positionValueAt(n->kind, currPlan->step[i]) ==
            camel::runtime::PositionValue::NoSlot) {
            continue;
        }

        // A fusion group a module registered (camel/execute/fusion_group.h): the members
        // before the group's tail are computed by the tail, so they are skipped, and the
        // tail runs the group in place of its operator. A node no kernel owns runs as the
        // program says: that is the fallback of a group a backend cannot run.
        //
        // A skipped member is not reported to the observer: it does not run, and a stop at a
        // node that does not run would claim an execution the profile says never happened
        // (docs/design/tooling/debugger.cn.md, 1). The tail is reported with the group, before
        // its kernel runs, so a breakpoint or a step still stops where the work happens.
        if (n->kind == GCNodeKind::Oper &&
            (currRuntimeGraph->nodeAttrs(nodeRef) != camel::core::attr::kNoAttrs ||
             !groupDeferred.empty())) {
            if (std::find(groupDeferred.begin(), groupDeferred.end(), nodeRef) !=
                groupDeferred.end()) {
                // Kept until the round ends: the group's tail checks that its earlier
                // members were deferred to it.
                continue;
            }
            groupMembersOf.clear();
            camel::execute::FusionGroupRef group;
            const camel::execute::FusionGroupAction groupAction = camel::execute::runFusionGroup(
                *currRuntimeGraph,
                *currFrame,
                *currPlan,
                nodeRef,
                groupDeferred,
                groupMembersOf,
                group);
            if (groupAction == camel::execute::FusionGroupAction::Deferred) {
                groupDeferred.insert(
                    groupDeferred.end(),
                    groupMembersOf.begin(),
                    groupMembersOf.end());
                continue;
            }
            if (groupAction == camel::execute::FusionGroupAction::Ran) {
                // The tail is the node the group ran at; the members the kernel reported
                // precede it in execution order.
                groupMembersOf.push_back(nodeRef);
                const camel::execute::FusionGroupSite site{group.name, groupMembersOf};
                if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
                    observer->beforeNode(&currRuntimeGraph->view(), currFrame, nodeRef, &site);
                }
                // The group's members are done for this round; a later round defers them
                // again from the head.
                for (const gc_node_ref_t member : groupMembersOf) {
                    if (member != nodeRef) {
                        std::erase(groupDeferred, member);
                    }
                }
                goto node_done;
            }
        }

        if constexpr (Gated) {
            // A node whose data or sync predecessor has no value has no value either and does not
            // run. The shared gate marks it; a blocked branch head is prepared (its arms and merge
            // marked, its selector given a value the head can compare) and still walked so the
            // arm/merge bookkeeping restores the enclosing arm. One implementation answers for all
            // back ends. Asked only for a frame that carries a fault: without one there is no mark
            // to find and the gate would walk the node's predecessors for nothing.
            if (nodeFaults && camel::execute::faultGateSkipsNode(
                                  *currFrame,
                                  *currRuntimeGraph,
                                  *currPlan,
                                  nodeRef)) {
                continue;
            }

            // A blocked branch is prepared by marking its head, arms and merge and letting the
            // head run; the merge itself has no value to hand on when an arm faulted, because the
            // fault is recorded on the frame and the arm's result slot was never written. Running
            // the merge would read that empty slot. Its dependants are gated by the fault, so skip
            // it like any other node whose value a fault took.
            if (nodeFaults && currPlan->step[i] == camel::runtime::ExecStep::BranchMerge &&
                camel::execute::nodeIsFaulted(*currFrame, nodeRef)) {
                continue;
            }
        }

        // Debugger hook: live in release builds, one load of a pointer when no observer
        // is installed. It fires after branch-skip resolution and before the node
        // executes, so breakpoints and steps stop at the node that is about to run.
        if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
            // The head of a branch writes no value of the branch: it is read and written once,
            // at its merge, and a debugger that took it as made here would show the arm's
            // result before the arm ran (ExecStep::BranchMerge below writes it).
            camel::execute::NodeSite position;
            position.branchHead = currPlan->step[i] == camel::runtime::ExecStep::BranchHead;
            observer->beforeNode(&currRuntimeGraph->view(), currFrame, nodeRef, nullptr, &position);
        }

        // A call whose input carries a failure the callee does not take at that position does not
        // run (camel/execute/operator_call.h, `runNode`): for an operator that question is asked
        // inside `callOperator`; for a call it
        // is asked here, before the callee is entered, because `node_done` below is after the call
        // ran. The same `runNode` writes the failure into the call's slot and runs the rows the
        // plan has at its position, and the walk goes on with the node after the call, which
        // reads the failure out of that slot. A tail call whose input failed is skipped the same
        // way -- its frame replacement in `onFunc`/`onCall` never happens -- and the failure is
        // the graph's answer, the tail value.
        if constexpr (Gated) {
            // Asked only for a frame that carries a fault, for the same reason as the gate above.
            if (nodeFaults && (n->kind == GCNodeKind::Func || n->kind == GCNodeKind::Call)) {
                const camel::execute::OperatorCallSite
                    site{*currPlan, *currFrame, nodeRef, static_cast<uint32_t>(i), walk.scope};
                if (camel::execute::faultOfInputs(site).has_value()) {
                    (void)camel::execute::runNode(site, [] { return NullSlot; }, false);
                    continue;
                }
            }
        }

        EXEC_WHEN_DEBUG({
            CAMEL_LOG_DEBUG_S(
                "NodeVM",
                "Executing node [{}/{}] graph={}: ref={} kind={} slot={}",
                i + 1,
                currNodes.size(),
                currRuntimeGraph->name(),
                nodeRef,
                static_cast<int>(n->kind),
                n->dataIndex);
        });
        {
            const NodeAction action =
                camel::execute::nodeActionOf(*currRuntimeGraph, en, currPlan->step[i]);
            NodePolicy policy{*this, walk, en, n, nodeRef, i};
            NodeOutcome outcome = NodeOutcome::Continue;
            try {
                outcome = camel::execute::dispatchNode(action, policy);
            } catch (const camel::execute::PropagatedFault &fault) {
                // The callee's activation has ended with a fault; its frame is already given back.
                // The fault takes the place of this call node's value, and the walk goes on with
                // the nodes that do not depend on it.
                keepCalleeFault(*currFrame, fault, nodeRef);
                if constexpr (!Gated) {
                    walk.position = i + 1;
                    return runLoop<true>(walk, true);
                }
                nodeFaults = true;
                continue;
            } catch (const camel::core::error::RuntimeFault &fault) {
                // A limit of the running program is not a value and is not passed on: it leaves
                // the run the way it did before. Every fault of the program's own computation is
                // kept, and the nodes after this one that do not depend on it run.
                if (!camel::core::error::isIsolatableFault(fault.diag())) {
                    throw;
                }
                keepRaisedFault(
                    context_.get(),
                    *currFrame,
                    currRuntimeGraph,
                    nodeRef,
                    static_cast<size_t>(currRecursionDepth_),
                    fault);
                if constexpr (!Gated) {
                    walk.position = i + 1;
                    return runLoop<true>(walk, true);
                }
                nodeFaults = true;
                continue;
            }
            if (outcome == NodeOutcome::TailCall) {
                goto loop_start;
            }
            if (outcome == NodeOutcome::Yielded) {
                return WalkOutcome{WalkAnswer::Yielded, policy.yielded()};
            }
        }

        // A group's tail computed this node's value in one pass (the dispatch above is the
        // operator's own execution, which the group replaced).
    node_done:;
        // The rows the plan has at this node's position, for every kind whose rows are its own.
        // An operator's run inside `callOperator` above; a LOOP's and an EACH's at the moments the
        // loop driver runs them (the reader is never inside the repetition, so the rows at the
        // node's own position are not the ones a round means); a branch head's own rows and the
        // selected arm's rows at the head run in `onBranchHead`, where the arm is chosen. A CALL
        // and a FILL are nodes of this loop too, so a value a call made is born with its count
        // where the call ran -- before every reader, because the edge the plan has from the call
        // to each reader is also what runs this node first (camel/execute/operator_call.h,
        // `runNode`).
        //
        // A position that produces no value of its own is `camel::runtime::positionValueAt`'s
        // answer and not a list of kinds here. The produced value handed to `runNode` is the
        // node's own slot when the position's value is the node's; the merge's value is written by
        // `onBranchMerge` before these rows run, on the arm's scope. A gate (`Forwarded`) forwards
        // its first ordinary input's value, which every reader of a gate finds through
        // `camel::runtime::valueBehindGates`, and runs none here: a gate with no input is a join's
        // terminal port, whose slot the join writes before the segment that reads it -- reading
        // the gate's own slot would read the join's terminal before the join wrote it.
        const camel::runtime::PositionValue producedAtPosition =
            camel::runtime::positionValueAt(n->kind, currPlan->step[i]);
        // A loop's event positions are the loop's own: the rows of its round's events ran in the
        // driver, at the moment the event happened. The walk runs the rows of the positions
        // between them, on the round's scope.
        const camel::runtime::ExecLoop *roundLoop =
            hasLoops ? camel::execute::detail::loopOfRoundScope(*currPlan, walk.scope) : nullptr;
        const bool eventRows =
            roundLoop != nullptr &&
            (i == roundLoop->begin || i == roundLoop->testAt ||
             (roundLoop->hasFilter && i == roundLoop->condEnd) || i == roundLoop->position);
        if (currPlan->step[i] != camel::runtime::ExecStep::BranchHead &&
            !camel::runtime::rowsRunAtRegionExit(n->kind) && !eventRows &&
            producedAtPosition != camel::runtime::PositionValue::Forwarded) {
            (void)camel::execute::runNode(
                {*currPlan, *currFrame, nodeRef, static_cast<uint32_t>(i), walk.scope},
                [&] {
                    if (producedAtPosition != camel::runtime::PositionValue::Own ||
                        n->dataIndex == 0) {
                        return NullSlot;
                    }
                    return currFrame->get<slot_t>(n->dataIndex);
                },
                false);
        }
        EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
            "NodeVM",
            "Executed node [{}/{}]: ref={}",
            i + 1,
            currNodes.size(),
            nodeRef));
    }
}

    // A walk that stopped at the end of its range -- a JOIN's segment, a keyed region -- is not
    // the graph's own walk: the graph's end rows answer the graph's value in the graph's frame,
    // and a range walk has run neither. Its caller reads the range's result from the frame itself.
    if (walk.stopPosition != NodeWalk::kNoPosition) {
        return WalkOutcome{WalkAnswer::Done, NullSlot};
    }
    // Every arm and round the walk was inside ended at its position: the end rows run on the scope
    // of the whole graph.
    walk.scope = 0;
    walk.scopesBelow.clear();
    // The graph ran out: the end rows at the last position answer its value -- a Move to Return
    // takes the word and the reference its slot held out together for the caller's result slot, a
    // Copy leaves the holder's own reference with the word carrying one for the caller's slot, and
    // every other slot is empty from here on. `Done` is the answer this tree gives; a caller
    // stores the word in its result slot and settles what it held before, and a result it drops
    // gives the word's one reference back (camel/execute/call_result.h, `finishCallResult`). A walk
    // whose ending frame has a fault hands on no value: its rows did not all run, and the fault
    // itself leaves through finishFaultedExit or resume, which do not adopt this outcome.
    if (currFrame != nullptr && camel::execute::frameHasFaults(*currFrame)) {
        return WalkOutcome{WalkAnswer::Done, NullSlot};
    }
    const slot_t result = camel::runtime::applySlotRowsAtEnd(*currPlan, currFrame);
    // The end rows answer the value the plan laid out. A graph that declares a value and has no
    // value return node has no such row, and its empty answer is the compiler's defect, not a
    // result of 0: the same invariant the ref rows state on the way out still stands.
    if (currRuntimeGraph != nullptr && currFrame != nullptr) {
        const auto *funcType     = currRuntimeGraph->funcType();
        const bool declaresValue = funcType != nullptr && funcType->hasExitType() &&
                                   funcType->loweredExitType() != camel::core::type::Type::Void();
        const bool hasReturn =
            currRuntimeGraph->returnKind() != camel::runtime::GCReturnKind::None &&
            currRuntimeGraph->returnNodeRef() != camel::runtime::kInvalidNodeRef;
        if (declaresValue && !hasReturn) {
            return WalkOutcome{
                WalkAnswer::Done,
                camel::execute::readRuntimeGraphReturn(currRuntimeGraph, currFrame)};
        }
    }
    return WalkOutcome{WalkAnswer::Done, result};
}

NodeVMSchedPass::WalkOutcome NodeVMSchedPass::run(NodeWalk &walk) {
    // The entry a caller that has no opinion about the frame uses: a faulted frame runs the gated
    // loop, a clean one the fast loop. The loop's own entry check takes the same decision when a
    // tail call or a resume brings a faulted frame to the fast build.
    return runLoop<false>(walk, false);
}

const Function *NodeVMSchedPass::applyFrom(
    const camel::runtime::Program *program, const camel::runtime::GCGraph *entry,
    std::ostream &os) {
    if (entry == nullptr) {
        return apply(program, os);
    }
    (void)os;
    auto *graph = const_cast<camel::runtime::GCGraph *>(entry);
    GUARD(graph != nullptr, "NodeVM requires a non-null entry graph.");
    if (camel::profile::enabled()) {
        camel::profile::setBackend("std::nvm");
    }
    camel::execute::ClockRunScope clockScope(context_->arrivalTable(), virtualClock());
    camel::execute::RunScope runScope(programs_, *context_, program);
    Frame *rootFrame = framePool_.acquire(graph->frameLayout());
    slot_t result    = call(graph, rootFrame, program, true);
    // No `captureProcessExitCode`: this is a sub-execution a program asked for, not the process's
    // entry `main`. The exit code is derived against `entryResultDeclared_`, the entry's declared
    // result type, and this graph is not the entry; taking its answer would also hand the entry's
    // result handler a graph that is not the entry.
    (void)result;
    return nullptr;
}

const Function *NodeVMSchedPass::applyWithFunction(
    const camel::runtime::Program *program, const Function *function, std::ostream &os) {
    // The value is held by a root for this entry: it lives on the heap and can move while the
    // run scope and the root frame are prepared, before the captures are read. The graph it
    // names is in graph space and does not move.
    std::shared_ptr<camel::core::mm::RootHandle> entryRoot;
    if (function != nullptr) {
        entryRoot = std::make_shared<camel::core::mm::RootHandle>(
            camel::core::mm::autoSpace(),
            const_cast<Function *>(function),
            nullptr,
            "camel.pass.entry");
    }
    auto *graph = entryRoot != nullptr ? entryRoot->getAs<Function>()->graph() : program->root();
    (void)os;
    GUARD(graph != nullptr, "NodeVM requires a non-null runtime root graph.");
    if (camel::profile::enabled()) {
        camel::profile::setBackend("std::nvm");
    }
    camel::execute::ClockRunScope clockScope(context_->arrivalTable(), virtualClock());
    camel::execute::RunScope runScope(programs_, *context_, program);
    Frame *rootFrame = framePool_.acquire(graph->frameLayout());
    if (entryRoot != nullptr) {
        // The body reads what it captured where it was written from the graph's closure nodes;
        // only the holder of the function value knows those values, so they are filled here,
        // through the one rule every entry back end shares. The value is read from its root at
        // the fill, after the frame is acquired.
        camel::execute::bindEntryFunctionCaptures(entryRoot->getAs<Function>(), *graph, *rootFrame);
    }
    slot_t result = call(graph, rootFrame, program, true);
    context_->captureProcessExitCode(graph, result);
    return nullptr;
}

const Function *NodeVMSchedPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    return applyWithFunction(program, nullptr, os);
}

camel::execute::CallResult NodeVMSchedPass::callFunction(
    ::Function *function, std::span<const slot_t> arguments,
    std::span<const slot_t> withArguments) {
    GUARD(function != nullptr, "callFunction needs a function value.");
    GUARD(function->graph() != nullptr, "callFunction needs a function value with a body.");
    // The call's base is the closure of the value's graph version and table, not the program the
    // value was made in.
    const camel::runtime::Program *program = camel::runtime::closureProgramFor(*context_, function);
    // The captures are read from the value immediately before the call: making the closure vector
    // allocates, and a collection between reading the tuple and reaching the frame would move what
    // the slots name. Nothing in between is a safepoint, and the value is the caller's, held where
    // the caller's roots keep it up to date.
    ::Tuple *captured = function->tuple();
    std::vector<slot_t> closure;
    if (captured != nullptr) {
        closure.reserve(captured->size());
        for (size_t i = 0; i < captured->size(); ++i) {
            closure.push_back(captured->get<slot_t>(i));
        }
    }
    return callGraph(program, function->graph(), arguments, withArguments, closure);
}

camel::execute::CallResult NodeVMSchedPass::callGraph(
    const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
    std::span<const slot_t> arguments, std::span<const slot_t> withArguments,
    std::span<const slot_t> closure) {
    // The run starts where this call starts (`graph`), not at the program`s root: a function
    // value the caller holds is run for its own graph, and the graphs it calls are the code.
    camel::execute::RunScope runScope(programs_, *context_, program, graph);
    Frame *frame     = framePool_.acquire(graph->frameLayout());
    const auto ports = graph->normPorts();
    GUARD(ports.size() == arguments.size(), "callGraph needs one argument per parameter.");
    // A frame's formal slots arrive owning a reference. A caller outside the graph runtime (a
    // pass, a rule's condition, a binding) has no call position of its own and keeps its own
    // references to what it hands over, so the entry takes one for every counted argument.
    const auto takeOwned = [&](const camel::runtime::GCNode *port, slot_t value) {
        if (value == NullSlot || value == DeadSlot ||
            !camel::runtime::isCountedType(port->dataType())) {
            return;
        }
        const auto content = camel::core::rtdata::contentOfSlot(value);
        const bool isView  = camel::core::rtdata::isViewPointer(
            reinterpret_cast<void *>(static_cast<uintptr_t>(value)));
        if (content.form != camel::core::rtdata::SlotContent::Form::Object || isView) {
            return;
        }
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
        if (object == nullptr) {
            return;
        }
        if (frame->holdsCounts()) {
            camel::core::rtdata::retainTracedCount(object);
        } else {
            camel::core::rtdata::retainCountNow(object);
        }
    };
    for (size_t i = 0; i < ports.size(); ++i) {
        const camel::runtime::GCNode *port = graph->node(ports[i]);
        takeOwned(port, arguments[i]);
        frame->set(port->dataIndex, arguments[i]);
    }
    const auto withPorts = graph->withPorts();
    GUARD(
        withPorts.size() == withArguments.size(),
        "callGraph needs one argument per with parameter.");
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const camel::runtime::GCNode *port = graph->node(withPorts[i]);
        takeOwned(port, withArguments[i]);
        frame->set(port->dataIndex, withArguments[i]);
    }
    // What the body captured where it was written. The frame's closure nodes are the only place
    // they are read from, and nothing else writes them: a graph whose body captured values is
    // handed its closure, or it is not run at all. A caller that has the graph and not the
    // function value (a rule's condition was once such a caller) must close the graph into a
    // function value first; running it on empty closure slots would be a condition that reads a
    // value the rule never carried.
    const auto closureNodes = graph->closureNodes();
    GUARD(
        closure.size() == closureNodes.size(),
        "callGraph needs one closure value per capture of the graph.");
    for (size_t i = 0; i < closureNodes.size() && i < closure.size(); ++i) {
        const camel::runtime::GCNode *port = graph->node(closureNodes[i]);
        takeOwned(port, closure[i]);
        frame->set(port->dataIndex, closure[i]);
    }
    const camel::core::type::Type *exitType =
        graph->funcType() != nullptr ? graph->funcType()->exitType() : nullptr;
    return camel::execute::CallResult(call(graph, frame, program, true), exitType);
}

std::unique_ptr<camel::core::exec::StreamActivity>
NodeVMSchedPass::openRegion(const ::Stream &recipe, std::shared_ptr<NodeVMSchedPass> owner) {
    if (recipe.isJoin()) {
        return openJoin(recipe, std::move(owner));
    }
    GUARD(recipe.isRegion(), "A region's consumption is opened from a region recipe.");
    const camel::runtime::Program *program = recipe.program();
    GUARD(program != nullptr, "A region recipe names the program its graph is read in.");
    auto *graph = const_cast<camel::runtime::GCGraph *>(program->graph(recipe.graphId()));
    GUARD(graph != nullptr, "A region recipe names a graph its program no longer holds.");
    // A producer's graph may take parameters: the constructs it is made of read them where they
    // stand, and the run that meets this one has just computed them, so the recipe holds their
    // values and this consumption puts them back where the graph reads them (`streams note 2.4`).

    // The construct the recipe names, in the plan of the graph it names: a pull walks the segment
    // of the plan that construct occupies, not the whole graph (docs/internals/exec-relation.cn.md
    // 9). The recipe's number is the place its `ExecLoop` has in the plan, so the two cannot
    // disagree about which repetition they mean.
    const camel::runtime::ExecPlan &plan = camel::execute::planOf(*graph);
    GUARD(
        recipe.construct() < plan.loops.size(),
        std::format(
            "A region recipe names the construct {} of a plan that has {} of them.",
            recipe.construct(),
            plan.loops.size()));
    const camel::runtime::ExecLoop *construct = &plan.loops[recipe.construct()];
    GUARD(
        construct->delivers,
        "A region recipe names a repetition that does not deliver its sequence as a stream.");

    NodeWalk walk;
    walk.runtimeGraph = graph;
    walk.closure      = program;
    walk.closureRoot  = camel::runtime::ProgramHold(*context_, program);
    walk.position     = construct->begin;
    walk.producing    = construct;
    walk.started      = true;
    walk.plan         = &plan;

    // The consumption's frames are its own: a producer that suspends between two pulls outlives the
    // frames opened after it, and the pool hands frames back last in, first out (frame.h,
    // `ActiveFrameStore`). The store is the collector's way to them, and the activity holds it.
    auto frames = std::make_unique<ActiveFrameStore>(true, &context_->frameActivities());
    frames->registerGcTracer();
    Frame *pooled = framePool_.acquire(graph->frameLayout());
    // What the run starts with, put back where the graph's constructs read it: the graph's
    // parameters first, then what the construct read from outside it, in the one place every back
    // end asks (`putRecipeCapturesBack`), which also refuses a recipe holding a different number of
    // values than these slots.
    camel::execute::putRecipeCapturesBack(plan, *graph, *construct, recipe.captures(), *pooled);
    Frame *held = frames->adopt(pooled);
    framePool_.release(pooled);
    walk.frame = walk.rootFrame = held;

    /// The depth a producer's rounds run at: one call deeper than the walk that pulled them, for as
    /// long as the pull runs. A pull is the consumer's own work -- the element does not exist until
    /// it asks -- so the calls a producer makes nest inside it, and this is the depth that says so
    /// to `requireRecursionRoom`. Without it a producer runs at depth 0, which that check reads as
    /// one more open call than any limit allows, and every graph a producer calls would be refused
    /// as an infinite recursion.
    class ProducerDepth {
      public:
        explicit ProducerDepth(NodeVMSchedPass &owner) : owner_(owner) {
            ++owner_.currRecursionDepth_;
        }
        ~ProducerDepth() { --owner_.currRecursionDepth_; }
        ProducerDepth(const ProducerDepth &)            = delete;
        ProducerDepth &operator=(const ProducerDepth &) = delete;

      private:
        NodeVMSchedPass &owner_;
    };

    /// One consumption of a region recipe: the walk that runs the producer, the frames it runs in,
    /// and the answer it last stopped with. A pull is one `run`, which goes on from where the walk
    /// stopped and stops again where the producer hands an element out or reaches its end.
    class RegionWalkActivity final : public camel::core::exec::StreamActivity {
      public:
        RegionWalkActivity(
            std::shared_ptr<NodeVMSchedPass> owner, camel::core::context::Context *context,
            NodeWalk walk, std::unique_ptr<ActiveFrameStore> frames)
            : owner_(std::move(owner)), context_(context), walk_(std::move(walk)),
              frames_(std::move(frames)) {
            windowed_ = walk_.producing != nullptr && walk_.producing->runWindow > 1;
        }

        camel::core::exec::StreamAnswer resume() override {
            if (faulted_) {
                return camel::core::exec::StreamAnswer::End;
            }
            ProducerDepth depth(*owner_);
            try {
                if (windowed_) {
                    return resumeWindowed();
                }
                // A round that handed out a run yields the elements of that run before the walk
                // runs another round: the walk already stands at the round after it, and the run
                // lives in the round value the frame keeps until the next round overwrites it.
                if (pending_.kind != camel::execute::detail::DeliveringRun::Kind::None) {
                    if (yieldPendingRun()) {
                        started_ = true;
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    pending_ = {};
                }
                for (;;) {
                    outcome_ = owner_->runLoop<false>(walk_, false);
                    started_ = true;
                    if (outcome_.answer == WalkAnswer::Blocked) {
                        // One of the loops this producer reads is still open and has no element
                        // yet: keep the walk where it stopped and answer Pending to the consumer.
                        return camel::core::exec::StreamAnswer::Pending;
                    }
                    if (outcome_.answer != WalkAnswer::Yielded || walk_.producing == nullptr) {
                        if (outcome_.answer != WalkAnswer::Yielded) {
                            // S6: a producer's fault ends its stream at the position it reached.
                            // Inside a fault boundary the stream answers Fault and the boundary
                            // turns it into the error element; outside one the located fault leaves
                            // to the report path rather than being read as a normal end.
                            Frame *exitFrame =
                                walk_.frame != nullptr ? walk_.frame : walk_.rootFrame;
                            const auto *faultProgram = walk_.closure;
                            if (exitFrame != nullptr &&
                                camel::execute::frameHasFaults(*exitFrame) &&
                                faultProgram != nullptr && walk_.runtimeGraph != nullptr) {
                                if (const auto *selected =
                                        camel::execute::selectCanonicalFrameFault(
                                            *exitFrame,
                                            *faultProgram,
                                            *walk_.runtimeGraph);
                                    selected != nullptr) {
                                    if (faultIsolationDepth() != 0) {
                                        fault_ = camel::execute::describeFrameFault(
                                            *context_,
                                            *selected);
                                        faulted_ = true;
                                        outcome_ = WalkOutcome{WalkAnswer::Done, NullSlot};
                                        started_ = true;
                                        return camel::core::exec::StreamAnswer::Fault;
                                    }
                                    throw camel::execute::reportFrameFault(*context_, *selected);
                                }
                            }
                            frames_->markNormalEnd();
                            return camel::core::exec::StreamAnswer::End;
                        }
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    pending_ =
                        camel::execute::detail::beginDeliveringRun(*walk_.frame, *walk_.producing);
                    if (pending_.kind == camel::execute::detail::DeliveringRun::Kind::None) {
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    if (yieldPendingRun()) {
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    pending_ = {};
                }
            } catch (const RuntimeFault &fault) {
                // The producer's round runs inside the consumer's pull, but a fault it raises is
                // the producer's: the place the program was standing is the producer's node, not
                // the consumer's node that asked for the element. Keep a place the fault already
                // names (a fault a construct placed itself), and otherwise put the producer's
                // cached origin on it so the report does not name the consumer's graph.
                fault_ = answerWalkFault(
                    *context_,
                    fault,
                    walk_.runtimeGraph,
                    walkFaultOrigin(walk_.runtimeGraph, walk_.faultNodeRef));
                faulted_ = true;
                outcome_ = WalkOutcome{WalkAnswer::Done, NullSlot};
                started_ = true;
                return camel::core::exec::StreamAnswer::Fault;
            } catch (const Diagnostic &fault) {
                if (faultIsolationDepth() != 0 && isIsolatedFault(fault)) {
                    fault_   = fault;
                    faulted_ = true;
                    outcome_ = WalkOutcome{WalkAnswer::Done, NullSlot};
                    started_ = true;
                    return camel::core::exec::StreamAnswer::Fault;
                }
                throw;
            }
        }
        bool done() const override {
            return faulted_ || (started_ && outcome_.answer == WalkAnswer::Done);
        }
        bool fault(Diagnostic &diagnosed) const override {
            if (!faulted_) {
                return false;
            }
            diagnosed = fault_;
            return true;
        }
        bool delivered(slot_t &element) const override {
            if (!started_ || outcome_.answer != WalkAnswer::Yielded) {
                return false;
            }
            element = outcome_.value.take();
            return true;
        }
        bool endedWith(slot_t &value) const override {
            if (faulted_ || !done() || walk_.producing == nullptr || walk_.frame == nullptr) {
                return false;
            }
            return camel::execute::endedWithRepetition(
                *walk_.frame,
                *walk_.producing,
                *walk_.plan,
                value);
        }

      private:
        /// One pull of an Arrived EACH over a counted space: each round's stream run is opened as
        /// the round ends, up to the window, and the live runs are read round-robin. A run that
        /// ends leaves the window and the next round's run takes its place.
        camel::core::exec::StreamAnswer resumeWindowed() {
            for (;;) {
                while (!exhausted_ && window_.active < camel::runtime::kEachRunWindow) {
                    const uint32_t slot = window_.freeSlot();
                    if (slot == UINT32_MAX) {
                        break;
                    }
                    outcome_ = owner_->runLoop<false>(walk_, false);
                    started_ = true;
                    if (outcome_.answer == WalkAnswer::Blocked) {
                        return camel::core::exec::StreamAnswer::Pending;
                    }
                    if (outcome_.answer != WalkAnswer::Yielded || walk_.producing == nullptr) {
                        exhausted_ = true;
                        break;
                    }
                    const uint32_t activation = walk_.producing->runCursorSlot + slot;
                    const camel::execute::detail::DeliveringRun run =
                        camel::execute::detail::beginDeliveringRunAt(
                            *walk_.frame,
                            *walk_.producing,
                            activation);
                    if (run.kind == camel::execute::detail::DeliveringRun::Kind::Stream) {
                        window_.open(slot, run);
                    }
                }
                while (window_.active > 0) {
                    const uint32_t slot = window_.nextActive();
                    if (slot == UINT32_MAX) {
                        break;
                    }
                    slot_t element = NullSlot;
                    if (camel::execute::detail::nextDeliveringRunElement(
                            *walk_.frame,
                            *walk_.producing,
                            window_.runs[slot],
                            element)) {
                        outcome_ = WalkOutcome{WalkAnswer::Yielded, element};
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    window_.drop(slot);
                }
                if (exhausted_) {
                    frames_->markNormalEnd();
                    outcome_ = WalkOutcome{WalkAnswer::Done, NullSlot};
                    return camel::core::exec::StreamAnswer::End;
                }
            }
        }

        /// Hands the next element of the round's run, or clears it when the run has no element
        /// left.
        bool yieldPendingRun() {
            slot_t element = NullSlot;
            if (!camel::execute::detail::nextDeliveringRunElement(
                    *walk_.frame,
                    *walk_.producing,
                    pending_,
                    element)) {
                pending_ = {};
                return false;
            }
            outcome_ = WalkOutcome{WalkAnswer::Yielded, element};
            noteDelivered();
            return true;
        }

        std::shared_ptr<NodeVMSchedPass> owner_;
        camel::core::context::Context *context_;
        NodeWalk walk_;
        /// The frames this consumption holds: the walk's, kept alive and traced for as long as the
        /// activity is, so a producer that stopped between two pulls keeps what it computed.
        std::unique_ptr<ActiveFrameStore> frames_;
        bool started_ = false;
        /// The outcome of the last pull is the activity's: `delivered` takes the element out of
        /// it, and a round's value a run takes the place of gives its reference back when the
        /// outcome is replaced.
        mutable WalkOutcome outcome_{WalkAnswer::Done, NullSlot};
        camel::execute::detail::DeliveringRun pending_{};
        camel::execute::detail::EachRunWindow window_;
        bool windowed_  = false;
        bool exhausted_ = false;
        bool faulted_   = false;
        Diagnostic fault_;
    };

    return std::make_unique<RegionWalkActivity>(
        std::move(owner),
        context_.get(),
        std::move(walk),
        std::move(frames));
}

std::unique_ptr<camel::core::exec::StreamActivity>
NodeVMSchedPass::openJoin(const ::Stream &recipe, std::shared_ptr<NodeVMSchedPass> owner) {
    GUARD(recipe.isJoin(), "A join's consumption is opened from a join recipe.");
    const camel::runtime::Program *program = recipe.program();
    GUARD(program != nullptr, "A join recipe names the program its graph is read in.");
    auto *graph = const_cast<camel::runtime::GCGraph *>(program->graph(recipe.graphId()));
    GUARD(graph != nullptr, "A join recipe names a graph its program no longer holds.");
    const auto heldPlan                  = graph->execPlan();
    const camel::runtime::ExecPlan &plan = *heldPlan;
    GUARD(
        recipe.construct() < plan.joins.size(),
        std::format(
            "A join recipe names the join {} of a plan that has {} of them.",
            recipe.construct(),
            plan.joins.size()));
    const camel::runtime::ExecJoin *join = &plan.joins[recipe.construct()];

    auto frames = std::make_unique<ActiveFrameStore>(true, &context_->frameActivities());
    frames->registerGcTracer();
    Frame *pooled = framePool_.acquire(graph->frameLayout());
    camel::execute::putRecipeCapturesBack(plan, *graph, *join, recipe.captures(), *pooled);
    Frame *held = frames->adopt(pooled);
    framePool_.release(pooled);

    /// One consumption of a join: it runs the segments in order, yields the elements of an array
    /// segment or of a stream segment's own consumption, and hands the last stream over to the
    /// consumer instead of keeping a frame per join in a recursive chain.
    class JoinWalkActivity final : public camel::core::exec::StreamActivity {
      public:
        JoinWalkActivity(
            std::shared_ptr<NodeVMSchedPass> owner, camel::core::context::Context *context,
            camel::runtime::GCGraph *graph, const camel::runtime::Program *program,
            const camel::runtime::ExecJoin *join, uint32_t joinIndex,
            std::unique_ptr<ActiveFrameStore> frames, Frame *frame)
            : owner_(std::move(owner)), context_(context), graph_(graph), join_(join),
              joinIndex_(joinIndex), planHolder_(graph->execPlan()), plan_(planHolder_.get()),
              frames_(std::move(frames)), frame_(frame) {
            // The join's segments run in the program the recipe names: the activity roots it for
            // as long as it runs them, and each segment walk roots its own closure with it.
            if (context_ != nullptr) {
                program_ = camel::runtime::ProgramHold(*context_, program);
            }
        }

        camel::core::exec::StreamAnswer resume() override {
            if (faulted_) {
                return camel::core::exec::StreamAnswer::End;
            }
            hasElement_ = false;
            finished_   = false;
            struct Depth {
                explicit Depth(NodeVMSchedPass &owner) : owner_(owner) {
                    ++owner_.currRecursionDepth_;
                }
                ~Depth() { --owner_.currRecursionDepth_; }
                NodeVMSchedPass &owner_;
            } depth(*owner_);
            try {
                for (;;) {
                    if (child_ != nullptr) {
                        const camel::core::exec::StreamAnswer childAnswer = child_->resume();
                        if (childAnswer == camel::core::exec::StreamAnswer::Fault) {
                            Diagnostic fault;
                            const bool hasFault = child_->fault(fault);
                            GUARD(
                                hasFault,
                                "A join's stream piece answered Fault without the diagnostic it "
                                "was carrying.");
                            return fail(fault);
                        }
                        if (std::unique_ptr<camel::core::exec::StreamActivity> handed =
                                child_->handover()) {
                            child_ = std::move(handed);
                            continue;
                        }
                        slot_t value = NullSlot;
                        if (child_->delivered(value)) {
                            element_    = value;
                            hasElement_ = true;
                            noteDelivered();
                            return camel::core::exec::StreamAnswer::Element;
                        }
                        if (!child_->done()) {
                            continue;
                        }
                        slot_t ended        = NullSlot;
                        hasPendingTerminal_ = child_->endedWith(ended);
                        pendingTerminal_    = ended;
                        child_.reset();
                    }
                    if (handoverChild_ != nullptr) {
                        return camel::core::exec::StreamAnswer::End;
                    }
                    if (array_ != nullptr) {
                        if (arrayIndex_ < array_->size()) {
                            element_ = camel::execute::loopRoundValue(array_, arrayIndex_, nullptr);
                            ++arrayIndex_;
                            hasElement_ = true;
                            noteDelivered();
                            return camel::core::exec::StreamAnswer::Element;
                        }
                        array_              = nullptr;
                        hasPendingTerminal_ = false;
                        pendingTerminal_    = NullSlot;
                    }
                    if (segment_ >= join_->segments.size()) {
                        finished_ = true;
                        frames_->markNormalEnd();
                        return camel::core::exec::StreamAnswer::End;
                    }
                    writeJoinTerminals(segment_);
                    const camel::runtime::ExecJoinSegment &segment = join_->segments[segment_];
                    if (segment.begin < segment.end) {
                        NodeWalk walk;
                        walk.runtimeGraph = graph_;
                        if (context_ != nullptr) {
                            walk.closure = program_.get();
                        }
                        walk.frame        = frame_;
                        walk.rootFrame    = frame_;
                        walk.position     = segment.begin;
                        walk.stopPosition = segment.end;
                        walk.started      = true;
                        // A segment stands where the join does, inside the arm or the repetition
                        // the join was written in: the walk starts on the scope that arm or round
                        // runs on, not at scope zero, or the rows the segment's positions hold
                        // there (a call's argument among them) would not be found.
                        walk.scope                       = plan_->scopeAtPosition(segment.begin);
                        const WalkOutcome segmentOutcome = owner_->runLoop<false>(walk, false);
                        // A segment's walk goes on past the node that faulted, so its frame can
                        // end carrying a fault instead of a value: the fault is the join's
                        // answer, not a result to spread. Inside a fault boundary the stream
                        // hands it on as Fault; outside one it leaves to the report path.
                        Frame *exitFrame = walk.frame != nullptr ? walk.frame : walk.rootFrame;
                        const camel::runtime::Program *faultProgram =
                            walk.closure != nullptr ? walk.closure : program_.get();
                        if (segmentOutcome.answer == WalkAnswer::Done && exitFrame != nullptr &&
                            faultProgram != nullptr && walk.runtimeGraph != nullptr &&
                            camel::execute::frameHasFaults(*exitFrame)) {
                            if (const auto *selected = camel::execute::selectCanonicalFrameFault(
                                    *exitFrame,
                                    *faultProgram,
                                    *walk.runtimeGraph);
                                selected != nullptr) {
                                throw camel::execute::describeFrameFault(*context_, *selected);
                            }
                        }
                    }
                    const slot_t result = frame_->get<slot_t>(segment.resultSlot);
                    const camel::core::type::Type *resultType =
                        frame_->typeAt<camel::core::type::Type>(segment.resultSlot);
                    ++segment_;
                    if (!segment.spread) {
                        element_            = result;
                        hasElement_         = true;
                        hasPendingTerminal_ = false;
                        pendingTerminal_    = NullSlot;
                        noteDelivered();
                        return camel::core::exec::StreamAnswer::Element;
                    }
                    const auto *object =
                        camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result);
                    const auto *stream = dynamic_cast<const ::Stream *>(object);
                    const bool isStream =
                        resultType != nullptr && resultType->code() == TypeCode::Stream;
                    if (isStream || stream != nullptr) {
                        GUARD(
                            stream != nullptr,
                            "A JOIN segment's result has a stream type but holds no stream value.");
                        if (stream->isSequence()) {
                            array_ = reinterpret_cast<::Array *>(stream->sequence());
                            camel::execute::requireFirstDimension(
                                array_,
                                static_cast<camel::source::origin_id_t>(join_->origin));
                            arrayIndex_ = 0;
                            continue;
                        }
                        std::unique_ptr<camel::core::exec::StreamActivity> opened =
                            camel::execute::openStreamActivity(*stream);
                        GUARD(opened != nullptr, "A join's stream piece opened no consumption.");
                        if (segment_ == join_->segments.size()) {
                            // The last segment is a stream: the consumer takes the child over and
                            // this activity ends (the chain costs one activity, not one frame per
                            // join). The child's terminal read reports the whole joined stream's
                            // count, so it carries the elements this join delivered before the
                            // child took over.
                            opened->addPriorRounds(deliveredRounds());
                            handoverChild_ = std::move(opened);
                            frames_->markNormalEnd();
                            return camel::core::exec::StreamAnswer::End;
                        }
                        child_ = std::move(opened);
                        continue;
                    }
                    const bool isArray =
                        resultType != nullptr && resultType->code() == TypeCode::Array;
                    if (!isArray) {
                        throwJoinSpreadResultNotArrayOrStream();
                    }
                    array_ = camel::core::rtdata::fromSlot<::Array *>(result);
                    camel::execute::requireFirstDimension(
                        array_,
                        static_cast<camel::source::origin_id_t>(join_->origin));
                    arrayIndex_ = 0;
                }
            } catch (const RuntimeFault &fault) {
                fault_ = answerWalkFault(*context_, fault, graph_, join_->origin);
                return fail(fault_);
            } catch (const Diagnostic &fault) {
                if (faultIsolationDepth() != 0 && isIsolatedFault(fault)) {
                    return fail(fault);
                }
                throw;
            }
        }
        bool done() const override { return faulted_ || (finished_ && !hasElement_); }
        bool fault(Diagnostic &diagnosed) const override {
            if (!faulted_) {
                return false;
            }
            diagnosed = fault_;
            return true;
        }
        bool delivered(slot_t &element) const override {
            if (!hasElement_) {
                return false;
            }
            element = element_;
            return true;
        }
        bool endedWith(slot_t &value) const override {
            if (faulted_ || !finished_ || hasElement_ || handoverChild_ != nullptr) {
                return false;
            }
            // The last segment was an array, a sequence or a single value: the joined stream's
            // terminal is the empty tuple. A last segment that is a stream is handed over to the
            // consumer, which reads that child's terminal with this join's delivered count added.
            Tuple *tuple = Tuple::create(0, camel::core::mm::autoSpace());
            tuple->setType(TupleType::create());
            value = toSlot(tuple);
            return true;
        }
        std::unique_ptr<camel::core::exec::StreamActivity> handover() override {
            return std::move(handoverChild_);
        }

      private:
        camel::core::exec::StreamAnswer fail(const Diagnostic &fault) {
            fault_      = fault;
            faulted_    = true;
            finished_   = false;
            hasElement_ = false;
            return camel::core::exec::StreamAnswer::Fault;
        }
        /// The terminal a segment before this one ended with goes into the gate a terminal port
        /// named: a gate with no input reads no value of its own, so the join writes it before the
        /// segment runs. A segment whose result was an array or a single value ends with the empty
        /// tuple; a gate of that type gets one made here.
        void writeJoinTerminals(std::size_t segment) {
            for (const auto &port : plan_->joinTerminals) {
                if (port.join != joinIndex_ || port.segment != segment) {
                    continue;
                }
                const Type *type      = frame_->typeAt<Type>(port.slot);
                const bool emptyTuple = type != nullptr && type->code() == TypeCode::Tuple &&
                                        static_cast<const TupleType *>(type)->size() == 0;
                slot_t value          = NullSlot;
                if (hasPendingTerminal_) {
                    value = pendingTerminal_;
                } else if (emptyTuple) {
                    Tuple *tuple = Tuple::create(0, camel::core::mm::autoSpace());
                    tuple->setType(TupleType::create());
                    value = toSlot(tuple);
                } else {
                    throw camel::core::error::RuntimeFault(
                        camel::core::error::RuntimeDiag::RuntimeError,
                        {"a JOIN terminal gate expects a value the previous segment did not end "
                         "with"});
                }
                frame_->set<slot_t>(port.slot, value);
            }
        }

        std::shared_ptr<NodeVMSchedPass> owner_;
        camel::core::context::Context *context_;
        camel::runtime::GCGraph *graph_;
        /// The program the join's recipe names, rooted by the activity for as long as it runs the
        /// join's segments: the recipe's value may be consumed after the run that made it ended.
        camel::runtime::ProgramHold program_;
        const camel::runtime::ExecJoin *join_;
        uint32_t joinIndex_ = 0;
        std::shared_ptr<const camel::runtime::ExecPlan> planHolder_;
        const camel::runtime::ExecPlan *plan_;
        std::unique_ptr<ActiveFrameStore> frames_;
        Frame *frame_;
        std::size_t segment_    = 0;
        ::Array *array_         = nullptr;
        std::size_t arrayIndex_ = 0;
        std::unique_ptr<camel::core::exec::StreamActivity> child_;
        std::unique_ptr<camel::core::exec::StreamActivity> handoverChild_;
        slot_t element_  = NullSlot;
        bool hasElement_ = false;
        bool finished_   = false;
        slot_t pendingTerminal_  = NullSlot;
        bool hasPendingTerminal_ = false;
        bool faulted_            = false;
        Diagnostic fault_;
    };

    return std::make_unique<JoinWalkActivity>(
        std::move(owner),
        context_.get(),
        graph,
        program,
        join,
        static_cast<uint32_t>(recipe.construct()),
        std::move(frames),
        held);
}

void NodeVMSchedPass::evalMarkedOperator(
    camel::core::OperId oper, camel::runtime::GCGraph *graph, gc_node_ref_t nodeRef,
    Frame &currFrame) {
    // The way the operator calls its function is its declaration's (OperatorSemantics::
    // elementCalls); NodeVM runs every call in order, whatever the calls leave open.
    const auto *calls = camel::core::OperatorTable::instance().elementCalls(oper);
    GUARD(calls != nullptr, "A marked operator declares how it calls its function.");
    if (calls->shape != camel::core::sem::ElementShape::Isolate) {
        const auto slot = dataIndexOf(graph, graph->normInputsOf(nodeRef).front());
        currFrame.get<Array *>(slot)->requireHostElements(oper);
    }
}



// Keep callback state out of call()'s recursive native frame, like marked-operator helpers.
slot_t NodeVMSchedPass::evalNativeOperator(
    camel::runtime::GCGraph *currRuntimeGraph, const camel::runtime::ExecNode &en,
    const camel::runtime::ExecPlan &plan, Frame &operatorFrame, operator_t opFunc) {
    Frame *currFrame = &operatorFrame;
    operIndices_.clear();
    for (gc_node_ref_t inputRef : en.normInputs())
        operIndices_.push_back(plan.dataIndexByRef[inputRef]);
    size_t normCnt = operIndices_.size();
    for (gc_node_ref_t inputRef : en.withInputs())
        operIndices_.push_back(plan.dataIndexByRef[inputRef]);

    const camel::core::OperId oper = en.bodyAs<GCOperBody>()->oper;
    const bool callsGraphs         = camel::core::OperatorTable::instance().callsGraphs(oper);
    // Nested calls reuse operIndices_. Keep this operator's views alive independently.
    std::vector<runtime_data_idx_t> ownedIndices;
    if (callsGraphs)
        ownedIndices = operIndices_;
    const auto &indices = callsGraphs ? ownedIndices : operIndices_;
    data_arr_t nargs{indices.data(), normCnt};
    data_arr_t wargs{indices.data() + normCnt, indices.size() - normCnt};
    FrameArgsView withView(*currFrame, wargs);
    FrameArgsView normView(*currFrame, nargs);
    withView.setResultType(en.node->dataType());
    normView.setResultType(withView.resultType());
    // What a pass recorded about this node (design principles 10.5); the operator's module reads
    // its own keys, the scheduler knows none.
    const camel::core::attr::AttrSetId attrs = currRuntimeGraph->nodeAttrs(en.ref);
    withView.setAttrs(attrs);
    normView.setAttrs(attrs);
    // And which node it is: the operator the node's URI names (camel/core/operator.h).
    setCallOperator(withView, normView, oper);

    if (camel::core::effect_trace::enabled()) [[unlikely]] {
        camel::core::effect_trace::setSite(currRuntimeGraph->nodeOrigin(en.ref));
    }
    camel::execute::FunctionInvoker invoker;
    if (callsGraphs) {
        invoker = [&](Function *function,
                      const camel::runtime::Program *closure,
                      std::span<const slot_t>
                          withArgs,
                      std::span<const slot_t>
                          normalArgs) {
            requireRecursionRoom(currRuntimeGraph);
            auto *target = closure->root();
            GUARD(target != nullptr, "NodeVM function-value call has no runtime graph.");
            Frame *frame = framePool_.acquire(target->frameLayout());
            bindMarkedFunctionFrame(frame, function, normalArgs, withArgs);
            const slot_t value = call(target, frame, closure);
            if (limitStop_) [[unlikely]] {
                // The function the operator called met a limit of the run and returned instead of
                // raising it: the marker leaves at once, at the call's return, so the operator
                // runs nothing more after it, and this activation's `call` turns it into the
                // report.
                throw camel::execute::LimitStop{};
            }
            return value;
        };
    }
    camel::execute::FunctionCallScope callScope(*context_, std::move(invoker));
    return (*opFunc)(withView, normView, *context_);
}

using camel::execute::makePass;

/// `std::nvm`: the reference executor a pipeline runs a program on, and the fallback pass of a
/// pipeline that produced no empty graph (AGENTS.md, "Pass Execution Model").
CAMEL_PASS_KERNEL(
    nodeVmKernel, "std:nvm",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        auto pass = std::make_unique<NodeVMSchedPass>(ctx);
        pass->setVirtualClock(args.getString("clock") == "virtual");
        return pass;
    });

namespace {

/// The reference executor's answer to `camel::execute::detail::graphCaller()`: a graph of a
/// program, run here, for a caller that holds no function value (a pass written in Camel).
slot_t callOnReferenceExecutor(
    const camel::core::context::context_ptr_t &ctx, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, std::span<const slot_t> arguments,
    std::span<const slot_t> withArguments, std::span<const slot_t> closure) {
    NodeVMSchedPass vm(ctx);
    return vm.callGraph(program, graph, arguments, withArguments, closure).take();
}

} // namespace

std::unique_ptr<camel::core::exec::StreamActivity>
openRegionOnReferenceExecutor(const ::Stream &recipe) {
    // The activity keeps the pass that opened it: a producer's walk suspends between two pulls, and
    // only the pass that ran it can run it on (`NodeVMSchedPass::openRegion`). The context is the
    // one the recipe's program is of, which is the only context the values it holds belong to.
    GUARD(recipe.program() != nullptr, "A region recipe names the program its graph is read in.");
    auto pass = std::make_shared<NodeVMSchedPass>(recipe.program()->context());
    return pass->openRegion(recipe, pass);
}

/// The runner's pass: one node VM pass, constructed with the caller's context and held for the
/// runner's lifetime.
struct NodeVMRunner::Impl {
    NodeVMSchedPass pass;
    explicit Impl(const camel::core::context::context_ptr_t &context) : pass(context) {}
};

NodeVMRunner::NodeVMRunner(const camel::core::context::context_ptr_t &ctx)
    : impl_(std::make_unique<Impl>(ctx)) {}

NodeVMRunner::~NodeVMRunner() = default;

camel::execute::CallResult NodeVMRunner::callFunction(
    ::Function *function, std::span<const slot_t> arguments,
    std::span<const slot_t> withArguments) {
    return impl_->pass.callFunction(function, arguments, withArguments);
}

camel::execute::CallResult NodeVMRunner::callGraph(
    const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
    std::span<const slot_t> arguments, std::span<const slot_t> withArguments,
    std::span<const slot_t> closure) {
    return impl_->pass.callGraph(program, graph, arguments, withArguments, closure);
}

// The caller this unit owns, registered by `camel_install_std()` walking the std block's
// registration table (src/stdlib/std/registrations.gen.cpp): the macro and the table are what say
// the slot is answered, so a static link that does not take this file leaves the table unable to
// link rather than a slot that stays empty. The slot the pipeline reads the caller back from is the
// kernel's (src/kernel/execute/graph_caller.cpp).
CAMEL_GRAPH_CALLER(callOnReferenceExecutor)
