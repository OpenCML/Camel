// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "compile.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/trace.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_inputs.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/shaped_operators.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/operators.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "inline_operators_registry.h"
#include "runtime/graph_build.h"
#include "runtime/graph_validate.h"
#include "version_state.h"
#include <algorithm>
#include <iostream>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::type;
using data_idx_t = camel::runtime::gc_data_idx_t;

static data_idx_t
runtimeDataIndexOf(const camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    GUARD(node != nullptr, "FastVM runtime node lookup resolved to null.");
    return node->dataIndex;
}

/// Whether the plan's node at `position` has an input that may carry a failure. A node absent from
/// the plan answers yes: the instruction then keeps its gate, since only a plan that proves no
/// input is fallible may omit it.
static bool positionInputsMayHoldFailure(const camel::runtime::ExecPlan &plan, size_t position) {
    if (position >= plan.topo.size() || plan.graph == nullptr) {
        return true;
    }
    const camel::runtime::gc_node_ref_t node = plan.topo[position];
    if (node == camel::runtime::kInvalidNodeRef || plan.graph->node(node) == nullptr) {
        return true;
    }
    for (const auto inputs : {plan.graph->normInputsOf(node), plan.graph->withInputsOf(node)}) {
        for (const camel::runtime::gc_node_ref_t input : inputs) {
            if (camel::execute::inputMayHoldFailure(plan, input)) {
                return true;
            }
        }
    }
    return false;
}

/// Whether the plan has no rows at `position`: neither a reference action nor a slot row. A back
/// end runs the plan's rows at the node's position, so an instruction whose position has a row --
/// of either table the plan states them in -- must reach the boundary that runs it; one whose
/// position has none skips the boundary. A position with a slot row and no reference action (a
/// plain argument's Word row, say) is a position with rows.
static bool positionHasNoRows(const camel::runtime::ExecPlan &plan, size_t position) {
    return plan.refActionsAt(position).empty() && plan.slotRowSegmentsAt(position).empty();
}

/// Whether the callee has no counted formal whose incoming reference the caller's rows do not
/// take: a call's formal rows install the arguments (a Copy retains the reference, a Move hands it
/// over, a Word writes a plain word), so a caller that runs its rows fills the callee's frame.
/// The one path that does not run them -- a tail call's target frame, filled from the caller's
/// values -- takes the counted formals' references before the frame it leaves gives its slots back
/// (`holdIncomingFormal`), and this answer is what lets it skip that when the callee has none. A
/// callee whose plan is not readable keeps the rows.
static bool calleeHasNoIncomingRows(camel::runtime::GCGraph &callee) {
    const auto plan = callee.execPlan();
    return plan != nullptr && plan->refIncomingPositions.empty() &&
           plan->refEntryFormalGiveBacks.empty();
}

/// A graph whose exit turns faults into errors is a boundary, and a boundary is not tail called:
/// a tail call reuses its caller's activation, while a boundary is one call of its own -- the
/// frames a fault inside it unwinds are its own, and the value it hands on is boxed by its exit.
/// The execution plan answers that once, for a call of such a graph and for the body of one (it is
/// `directCallTailEligible`, camel/runtime/exec_plan.h, set where the plan is built in
/// std/exec/exec_plan.cpp), so the call emitted below takes the plan's answer as it stands and does
/// not read the callee's exit behaviour a second time.

/// Where a direct call's arguments go, and what the callee declares them to be. The two arrays are
/// written side by side into the call's bytecode (BytecodeHeader::directCallDstSlots and
/// directCallArgTypes), so the write that fills the callee's frame reads the declaration from the
/// layout instead of looking it up per call.
struct DirectCallLayout {
    std::vector<data_idx_t> slots;
    std::vector<camel::core::type::TypeCode> types;
};

static DirectCallLayout directCallLayoutOf(camel::runtime::GCGraph *targetRuntimeGraph) {
    GUARD(targetRuntimeGraph != nullptr, "FastVM direct-call target graph is null.");
    DirectCallLayout layout;
    const auto normPorts = targetRuntimeGraph->view().ports(camel::graph::PortGroup::Normal);
    const auto withPorts = targetRuntimeGraph->view().ports(camel::graph::PortGroup::Context);
    const auto capturePorts = targetRuntimeGraph->view().ports(camel::graph::PortGroup::Capture);
    layout.slots.reserve(normPorts.size() + withPorts.size() + capturePorts.size());
    layout.types.reserve(normPorts.size() + withPorts.size() + capturePorts.size());
    auto record = [&](const auto &ports) {
        for (auto portRef : ports) {
            const auto *port = targetRuntimeGraph->node(portRef);
            GUARD(port != nullptr, "FastVM direct-call port lookup resolved to null.");
            layout.slots.push_back(port->dataIndex);
            layout.types.push_back(port->dataType()->code());
        }
    };
    // The order the caller passes arguments in: ordinary ports, declared `with` ports, then capture
    // ports (`callPortCount`).
    record(normPorts);
    record(withPorts);
    record(capturePorts);
    return layout;
}

/// The instruction that runs a marked operator (camel/core/operator_table.h), by the way its
/// declaration says it calls its function (OperatorSemantics::elementCalls).
static std::optional<MarkOpCode> markOpCodeOf(camel::core::OperId id) {
    (void)id;
    // No element shape reaches a marked operator's own bytecode any more: the boundary is the
    // call, and the instruction set has nothing left for a shape to name.
    return std::nullopt;
}

/// The operators the bytecode runs as one instruction, by OperId. The names they are built from,
/// and the instruction each becomes, live in `inline_operators_registry.cpp`: the back end's one
/// spelling of an operator name, beside the instruction it reaches.
const std::unordered_map<camel::core::OperId, OpCode> &getSupportedInlineOperatorsMap() {
    return camel::fvm::inlineOperatorsByOperId();
}

static bytecode_vec_t compileRuntimeGraph(
    const context_ptr_t &ctx, const camel::runtime::Program &program,
    camel::runtime::GCGraph *graph, const CompileStrategy &opt,
    std::unordered_map<size_t, camel::source::origin_id_t> *localPcOrigins,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *localPcNodes,
    std::vector<LoopPc> *localLoopPcs, std::vector<PcRowSites> *localPcRowSites,
    std::vector<RowSite> *localRowSites) {
    GUARD(graph != nullptr, "FastVM compile requires a non-null runtime graph.");
    GUARD(
        graph->hasNodePayload(),
        std::format("Runtime graph '{}' has no node payload.", graph->name()));

    const auto heldPlan = graph->execPlan();
    const auto &plan    = *heldPlan;

    // The scopes the plan's rows name (exec_plan.h, SlotRow::scope): an arm is
    // `1 + branch.armBegin + arm`, a repetition's entry, round and exit are three in a row after
    // the arms. A position's rows live in the segment of the path's innermost scope, so the scope
    // an instruction at a position runs under is the innermost arm range or round that holds it.
    const uint32_t planArmCount = static_cast<uint32_t>(plan.branchArmEntries.size());
    const auto loopRoundScopeOf = [&](size_t loopIndex) -> uint32_t {
        return 1u + planArmCount + 3u * static_cast<uint32_t>(loopIndex) + 1u;
    };
    const auto pathScopeAt = [&](size_t position) -> uint32_t {
        uint32_t scope = 0;
        size_t best    = 0;
        bool have      = false;
        for (const camel::runtime::ExecBranch &branch : plan.branches) {
            for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                const size_t entry = plan.branchArmEntries[branch.armBegin + arm];
                const size_t tail  = plan.branchArmTails[branch.armBegin + arm];
                if (position >= entry && position <= tail && position < branch.merge) {
                    if (!have || entry >= best) {
                        scope = 1u + branch.armBegin + arm;
                        best  = entry;
                        have  = true;
                    }
                }
            }
        }
        for (size_t li = 0; li < plan.loops.size(); ++li) {
            const camel::runtime::ExecLoop &loop = plan.loops[li];
            if (loop.guard) {
                continue;
            }
            if (position >= loop.begin && position <= loop.position) {
                if (!have || loop.begin >= best) {
                    scope = loopRoundScopeOf(li);
                    best  = loop.begin;
                    have  = true;
                }
            }
        }
        return scope;
    };
    // Whether the segment at (position, scope) has rows -- for a whole segment, or only those of
    // scope zero / of the arm's own scope. `slotRowSegment` answers a scope-zero segment for any
    // path, and the halves keep those rows on the instruction every path reaches.
    const auto wholeRowsAt = [&](size_t position) -> bool {
        return !plan.slotRowSegmentsAt(position).empty();
    };
    const auto segmentRowsAt = [&](size_t position, uint32_t scope) -> bool {
        return !plan.slotRowSegment(position, scope).empty();
    };
    // The rows an instruction runs, by its pc. The optimizer moves them with the instruction and
    // a JUMP that carries rows is not folded away (optimize.h).
    std::unordered_map<size_t, std::vector<RowSite>> rowSitesAt;
    const auto addRowSite =
        [&](size_t atPc, size_t position, uint32_t scope, uint8_t mode, bool hasRows) {
            rowSitesAt[atPc].push_back(
                RowSite{
                    .position = static_cast<uint32_t>(position),
                    .scope    = scope,
                    .mode     = mode,
                    .hasRows  = hasRows});
        };
    // A loop that delivers its product as a stream is not run where it stands: the image skips the
    // whole construct, writes the recipe of its product in the node's own slot (LBEG below, and
    // `FastVMSchedPass::openRegion` in gotovm.cpp), and the rounds run when a consumer pulls, in a
    // frame of the producer's own. Defining the stream executes nothing, so nothing here runs it.
    // The position-to-node side table: while --gc-check asks for the counted blocks, one row per
    // instruction that belongs to a node is written here, with what the plan says that node does to
    // the count, and the table is kept with the version's own state (fvm/version_state.h) -- not
    // in the plan, which is an immutable fact of the graph -- because the run reads it after this
    // compile is over, at the moment a box is made, and a local table would be gone by then. A
    // compile that is not asked for it writes nothing and allocates nothing for it.
    const bool anchorSitesWanted = camel::core::mm::allocatorChecks().printForeignResources;
    // The tables belong to the code entry made for this program's table, not to the version as a
    // whole: another program's entry is still running under its own pc numbering while this one
    // is rebuilt.
    auto &compileEntry = camel::runtime::fastVmCompileEntryOf(*graph, program, program.envTables());
    compileEntry.nodeAtPc.clear();
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *countedSites =
        anchorSitesWanted ? &compileEntry.nodeAtPc : nullptr;
    localPcNodes = countedSites;
    // The node of every instruction a node emits: a fault is recorded at that node, and a gate
    // skips the rest of a node whose value a fault took. The map is kept with the graph's version
    // state and the optimizer moves its keys with the instructions (same call that moves origins).
    compileEntry.faultNodeAtPc.clear();
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *faultNodes =
        &compileEntry.faultNodeAtPc;
    const auto &topoSortedIndices = plan.topo;
    const auto returnNodeRef      = graph->returnNodeRef();
    const auto *returnNode        = graph->returnNode();
    const camel::core::type::FunctionType *funcType = graph->view().funcType();
    const bool expectsValueReturn = camel::execute::exitValueType(*graph) != nullptr;
    const bool hasValueReturn     = returnNodeRef != camel::runtime::kInvalidNodeRef &&
                                    returnNode != nullptr && returnNode->dataIndex != 0;
    if (expectsValueReturn && !hasValueReturn) {
        throw std::runtime_error(
            std::format(
                "FastVM runtime compile requires a value return node in graph '{}'.",
                graph->name()));
    }
    if (!expectsValueReturn && returnNodeRef != camel::runtime::kInvalidNodeRef && returnNode &&
        returnNode->dataIndex != 0) {
        // Void-return graphs may still keep a non-observable value anchor as
        // output/exit plumbing. The VM ignores it and returns NullSlot.
    } else if (
        returnNodeRef != camel::runtime::kInvalidNodeRef && returnNode != nullptr &&
        returnNode->dataIndex == 0 && expectsValueReturn) {
        throw std::runtime_error(
            std::format(
                "FastVM runtime compile resolved return slot 0 in graph '{}' (ref={}, kind={}).",
                graph->name(),
                returnNodeRef,
                static_cast<int>(returnNode->kind)));
    }

    auto requireInputCount = [&](std::string_view nodeKind,
                                 camel::runtime::gc_node_ref_t nodeRef,
                                 std::string_view inputKind,
                                 size_t actual,
                                 size_t expectedAtLeast) {
        if (actual < expectedAtLeast) {
            throw std::runtime_error(
                std::format(
                    "FastVM runtime compile requires at least {} {} inputs for {} node ref {} "
                    "in graph '{}', but got {}.",
                    expectedAtLeast,
                    inputKind,
                    nodeKind,
                    nodeRef,
                    graph->name(),
                    actual));
        }
    };

    EXEC_WHEN_DEBUG({
        CAMEL_LOG_DEBUG_S("Topo", "Topologically sorted nodes for graph {}:", graph->name());
        for (auto nodeRef : topoSortedIndices) {
            const auto *node = graph->node(nodeRef);
            CAMEL_LOG_DEBUG_S(
                "Topo",
                "  ref={} kind={} slot={}",
                nodeRef,
                static_cast<int>(node ? node->kind : camel::runtime::GCNodeKind::Data),
                node ? node->dataIndex : 0);
        }
    });

    auto bytecodes = bytecode_vec_t();
    bytecodes.reserve(topoSortedIndices.size() * 3);
    // Every instruction a node emits carries the node, up to the end of the node's own bytecodes.
    // The arm jumps a branch head emits, the loop events and RETN are not a node's work and stay
    // unmarked: a gate reaches them as control, not as a value to skip.
    const auto mapFaultNode = [&](size_t start, size_t end, camel::runtime::gc_node_ref_t node) {
        for (size_t pc = start; pc < end; ++pc) {
            (*faultNodes)[pc] = node;
        }
    };
    std::unordered_set<camel::runtime::gc_node_ref_t> topoNodeSet(
        topoSortedIndices.begin(),
        topoSortedIndices.end());
    // By position of the plan: the jumps that land where an arm starts (pickTargetMap) and the
    // ones that land at a merge (joinTargetMap).
    unordered_map<size_t, vector<size_t>> pickTargetMap;
    unordered_map<size_t, vector<size_t>> joinTargetMap;
    // By loop of the plan: the pc after its LBEG (where a round starts) and the pc of its LTST.
    unordered_map<uint32_t, size_t> loopRoundStart, loopTestPc, loopFilterPc;
    // By loop of the plan: the atomic region whose resources the round locks, when the loop is an
    // EACH body with a direct `do atomic` child. The region is the graph's record; the plan's
    // regions refuse atomic blocks, so this is read where the loop is, not from a region chain.
    unordered_map<uint32_t, uint32_t> loopAtomicRegion;
    if (opt.emitForkPoints) {
        for (size_t loopIndex = 0; loopIndex < plan.loops.size(); ++loopIndex) {
            const auto &loop = plan.loops[loopIndex];
            if (loop.join == camel::runtime::ExecLoop::Join::Loop) {
                continue;
            }
            // An EACH has no body region in its plan record: the plan's loop entry asks for the
            // body's state count, which an EACH has none of. The body region is the graph's answer
            // for the repetition the plan names by its position.
            uint32_t bodyRegion = loop.bodyRegion;
            if (bodyRegion == 0 && loop.position < plan.topo.size()) {
                bodyRegion = graph->loopRegionOf(
                    plan.topo[loop.position],
                    camel::runtime::GCRegionKind::EachBody);
            }
            if (bodyRegion == 0) {
                continue;
            }
            for (uint32_t r = 1; r < graph->regionCount(); ++r) {
                const auto *record = graph->region(r);
                if (record != nullptr && record->kind == camel::runtime::GCRegionKind::Atomic &&
                    record->parent == bodyRegion) {
                    loopAtomicRegion[static_cast<uint32_t>(loopIndex)] = r;
                    break;
                }
            }
        }
    }

    // An arm runs from its entry to its tail and then must leave for the merge rather than fall
    // into the next arm: every arm whose tail is laid out before its merge gets a JUMP to the
    // merge, and an arm with nothing to run has the merge for its tail. The arm's nodes belong to
    // the arm: its exit stands at the place after the arm's tail, after the ENDCHAIN marks of the
    // chains that end with the arm and before the marks that open the next arm, so a chain taken
    // by a worker stops at its ENDCHAIN and never runs the exit, the owner that joined the chain
    // goes on at the pc after that ENDCHAIN and runs the exit, and a PICK that selects another arm
    // lands on that arm's own marks, not on the exit of the arm before it. An arm whose tail is the
    // place before the merge falls through to the merge and needs no jump. Keyed by the place the
    // exit stands at.
    unordered_map<size_t, vector<size_t>> armExitMerges;
    for (const camel::runtime::ExecBranch &branch : plan.branches) {
        for (const size_t tail : plan.armTailsOf(branch)) {
            if (tail <= branch.head || tail >= branch.merge || tail + 1 == branch.merge) {
                continue;
            }
            auto &merges = armExitMerges[tail + 1];
            if (std::find(merges.begin(), merges.end(), branch.merge) == merges.end()) {
                merges.push_back(branch.merge);
            }
        }
    }

    // The fork points of the image: the plan cuts a region's items into chains, and a region with
    // more than one chain is a place an idle thread can be given work (the single execution path's
    // first kind of fork point). The plan writes each chain's segment as a fact -- the head of its
    // first item and the place after its last item's span -- and the image stands its markers on
    // those places; no boundary is derived here.
    //
    // One fork point, in the order the design gives it: a fork for each chain the thread offers,
    // the thread's own chain, then for each offered chain its join, the chain, and the end of its
    // segment.
    //
    //   FORK B(k-1) .. FORK B1   ; pushed in the reverse of the order the chains are laid out, so
    //                            ; that the joins meet them in that order (last pushed, first met)
    //   <chain 0>                ; the chain the thread runs itself
    //   JOINCHAIN cont1 <chain 1> ENDCHAIN
    //   ...
    //   JOINCHAIN cont(k-1) <chain k-1> ENDCHAIN
    //   cont:                    ; where a thread whose chain was taken waits and goes on
    //
    // At P = 1 no marker is pushed, so a fork is straight through into chain 0, a join is straight
    // through into the chain it would have waited for, and ENDCHAIN ends nobody's segment: the
    // image runs the order the plan has. `emitForkPoints` is the request's, and it is the only
    // difference between the image the parallel scheduler compiles and the one std::fvm and
    // std::jit compile.
    struct ChainMark {
        OpCode op      = OpCode::FORK;
        size_t column  = 0; // the chain column this mark belongs to
        uint32_t depth = 0; // the region's nesting depth
        size_t region  = 0; // the region in the plan, for a stable order
    };
    unordered_map<size_t, vector<ChainMark>> chainMarksAt;
    // FORK instructions that name a chain whose head has not been reached yet. The target is the
    // pc just after all JOINCHAIN marks at that head: a thread that takes the chain starts its
    // segment there, with the join that offered it already answered.
    unordered_map<size_t, vector<size_t>> forkInstructions;
    // JOINCHAIN instructions by chain column: their target is the pc just after the chain's own
    // ENDCHAIN mark, so a thread that waited for a taken chain goes on where its segment ended.
    unordered_map<size_t, size_t> joinInstructions;

    if (opt.emitForkPoints && plan.regionsBuilt) {
        for (size_t r = 0; r < plan.regions.size(); ++r) {
            const auto &region = plan.regions[r];
            if (region.chainCount < 2) {
                continue;
            }
            const size_t firstChain = region.chainBegin;
            const size_t chainCount = region.chainCount;
            // A chain can be offered once every chain a chain edge into it leaves has finished.
            // The thread passes those chains' heads in the plan's chain order, so it can offer
            // the ready chains at the head of the first chain it runs while they are pending.
            // The markers stay on a stack: a chain offered later is joined later, so it is pushed
            // below the chains the thread will join first. That leaves a chain whose join comes
            // before a pending chain's only offerable while it can be pushed above it; a chain
            // that would have to go below a pending one runs in place on the thread. A region's
            // last chain is the tail chain: it is never offered and runs last on its own thread.
            const size_t tailChain = region.tailChain;
            vector<size_t> readyAt(chainCount, 0);
            for (uint32_t e = 0; e < region.chainEdgeCount; ++e) {
                const uint32_t from = plan.regionChainEdgeFrom[region.chainEdgeBegin + e];
                const uint32_t to   = plan.regionChainEdgeTo[region.chainEdgeBegin + e];
                if (from < chainCount && to < chainCount && from != to) {
                    readyAt[to] = std::max(readyAt[to], static_cast<size_t>(from) + 1);
                }
            }
            vector<uint8_t> offered(chainCount, 0);
            vector<size_t> pending; // pushed largest first, so the next join is at the back
            for (size_t h = 0; h < chainCount; ++h) {
                if (offered[h]) {
                    // Chain h was offered before its head and is the next one to join.
                    if (!pending.empty() && pending.back() == h) {
                        pending.pop_back();
                    }
                    continue;
                }
                // The thread reaches this head without waiting for a chain, so the chains it
                // can hand out here are the ready ones whose join precedes every pending join.
                const size_t top = pending.empty() ? chainCount + 1 : pending.back();
                for (size_t d = chainCount; d-- > h + 1;) {
                    if (d == tailChain || offered[d] || readyAt[d] > h || d >= top) {
                        continue;
                    }
                    offered[d] = 1;
                    pending.push_back(d);
                    chainMarksAt[plan.regionChainHeadPlaces[firstChain + h]].push_back(
                        {OpCode::FORK, firstChain + d, region.depth, r});
                }
            }
            for (size_t c = 1; c < chainCount; ++c) {
                if (!offered[c]) {
                    continue;
                }
                const size_t head  = plan.regionChainHeadPlaces[firstChain + c];
                const size_t after = plan.regionChainAfterPlaces[firstChain + c];
                chainMarksAt[head].push_back({OpCode::JOINCHAIN, firstChain + c, region.depth, r});
                chainMarksAt[after].push_back({OpCode::ENDCHAIN, firstChain + c, region.depth, r});
            }
        }
    }

    // The marks that stand before a place's first instruction. A place can be both the end of
    // one chain and the head of the next; the order there is what makes the thread that runs one
    // chain go on to join the next, while a worker that took the chain stops at its end:
    //
    //   ENDCHAIN ...   chain segments that end here, innermost first, so the marker of each
    //                  segment is the one on top of its stack when its end is met
    //   arm exit ...   the jump to its merge of each arm that ends at this place, after the chains
    //                  that end with the arm and before the marks that open the next arm
    //   JOINCHAIN ...  chains that start here, waiting for or running the next chain
    //   FORK ...       chains ready at a head the thread reaches itself, offered before it runs
    //                  the chain there; a chain the thread joins carries no FORK at its head
    //
    // A thread that waited for a taken chain goes to the pc just after that chain's own ENDCHAIN
    // (so an enclosing segment's ENDCHAIN at the same place still runs after it), and a worker
    // that took a chain starts just after the joins of its head. An arm's nodes belong to the arm:
    // its chain marks stop before the arm's exit, so a worker never runs the exit, and the arm's
    // exit stands before the next arm's marks, so a PICK that selects another arm never runs it.
    // Called at the top of the walk for each place, and once more after the last place: a fork
    // point at a region's exit stands before the exit's instruction, which is RETN's.
    //
    // Returns the pc a jump into this place lands on: after the arm exits and the chains that
    // stop here, before the joins and forks that open the chains starting here.
    const auto emitChainMarksAt = [&](size_t place) -> size_t {
        const auto found = chainMarksAt.find(place);
        const auto exits = armExitMerges.find(place);
        if (found == chainMarksAt.end() && exits == armExitMerges.end()) {
            return bytecodes.size();
        }
        vector<ChainMark> marks;
        if (found != chainMarksAt.end()) {
            marks = std::move(found->second);
        }
        const auto category = [](OpCode op) {
            return op == OpCode::ENDCHAIN ? 0 : op == OpCode::JOINCHAIN ? 1 : 2;
        };
        std::stable_sort(marks.begin(), marks.end(), [&](const ChainMark &a, const ChainMark &b) {
            const int ca = category(a.op);
            const int cb = category(b.op);
            if (ca != cb) {
                return ca < cb;
            }
            if (a.depth != b.depth) {
                // Ends are innermost first; joins and forks are outermost first.
                return a.op == OpCode::ENDCHAIN ? a.depth > b.depth : a.depth < b.depth;
            }
            if (a.region != b.region) {
                return a.region < b.region;
            }
            // Forks are offered in reverse chain order: the chain the thread joins first is pushed
            // last, so it is the one on top of the fork stack when its join is reached.
            return a.op == OpCode::FORK ? a.column > b.column : a.column < b.column;
        });

        vector<size_t> joins;
        for (const ChainMark &mark : marks) {
            if (mark.op != OpCode::ENDCHAIN) {
                continue;
            }
            appendBytecode(bytecodes, mark.op, 0, {0, 0}, {}, {}, false, {});
            // The chain this ENDCHAIN ends: a chain run inside another activation's scope (a call
            // of a taken chain) ends only its own segment, not the entry's.
            bytecodes[bytecodes.size() - 1].result = static_cast<data_idx_t>(mark.column + 1);
            const size_t cont                      = bytecodes.size();
            if (const auto join = joinInstructions.find(mark.column);
                join != joinInstructions.end()) {
                bytecodes[join->second].fastop[0] = as_index(cont);
            }
        }
        // The arm's own exit, after the chains that end with the arm and before the marks that
        // open the next arm (an arm chosen by the PICK lands on its own marks, not on this exit).
        if (exits != armExitMerges.end()) {
            for (const size_t merge : exits->second) {
                joinTargetMap[merge].push_back(bytecodes.size());
                appendBytecode(bytecodes, OpCode::JUMP, 0, {0});
            }
            armExitMerges.erase(exits);
        }
        const size_t marksEntryPc = bytecodes.size();
        for (const ChainMark &mark : marks) {
            if (mark.op != OpCode::JOINCHAIN) {
                continue;
            }
            const size_t index = bytecodes.size();
            appendBytecode(bytecodes, mark.op, 0, {0, 0}, {}, {}, false, {});
            // The chain this JOINCHAIN waits for, so the host waits for that chain's own task
            // even when an arm or merge made the joins and forks reach this thread in another
            // order.
            bytecodes[index].result       = static_cast<data_idx_t>(mark.column + 1);
            joinInstructions[mark.column] = index;
            joins.push_back(mark.column);
        }
        // A worker starts after every join mark at its head; a join at a shared place is the
        // offering's, not part of the segment that worker runs.
        for (const size_t column : joins) {
            for (const size_t index : forkInstructions[column]) {
                bytecodes[index].fastop[0] = as_index(bytecodes.size());
            }
            forkInstructions.erase(column);
        }
        // The entry of a chain whose head also opens a region: after its join marks and before the
        // forks that open the region.
        const size_t entryPc = bytecodes.size();
        for (const ChainMark &mark : marks) {
            if (mark.op != OpCode::FORK) {
                continue;
            }
            const size_t index = bytecodes.size();
            appendBytecode(bytecodes, mark.op, 0, {0, 0}, {}, {}, false, {});
            // The chain this FORK offers, so the hand-out knows which of the group's values the
            // offered chain reads and can mark them before it is taken (the plan's chain indexes
            // run over all regions; this one is the offered chain's).
            bytecodes[index].result = static_cast<data_idx_t>(mark.column + 1);
            if (joinInstructions.find(mark.column) != joinInstructions.end()) {
                bytecodes[index].fastop[0] = as_index(entryPc);
            } else {
                forkInstructions[mark.column].push_back(index);
            }
        }
        if (found != chainMarksAt.end()) {
            chainMarksAt.erase(found);
        }
        return marksEntryPc;
    };

    // The graph is the same for every place of the loop: ask its table once.
    const camel::runtime::EnvTable *table = program.enclosingTable(*graph);
    for (size_t i = 0; i < topoSortedIndices.size(); ++i) {
        const auto runtimeNodeIndex = topoSortedIndices[i];
        const auto *record          = graph->node(runtimeNodeIndex);
        GUARD(record != nullptr, "Runtime topo node is missing runtime metadata.");

        // Before this place's own instructions: the chain marks that stand at the boundary, and
        // the pcs that name this place (a fork naming the head of the chain it offers here, a join
        // naming the place it goes on at). An arm or merge jump lands on the marks too: an arm's
        // chains are offered at its entry, and a merge can be the end or the head of an enclosing
        // chain. It lands after the arm exits and chain ends of the place: an arm's exit is not
        // part of the arm before it and not part of the arm after it.
        const size_t marksEntryPc = emitChainMarksAt(i);

        size_t currIdx             = bytecodes.size();
        const auto nodeOrigin      = graph->view().originOf(runtimeNodeIndex);

        if (auto it = pickTargetMap.find(i); it != pickTargetMap.end()) {
            for (size_t jumpIndex : it->second) {
                auto &header     = bytecodes[jumpIndex];
                header.fastop[0] = as_index(marksEntryPc);
            }
            pickTargetMap.erase(it);
        }

        // The loops of the graph that start, test a round or end one here (ExecLoop). Their
        // instructions come before the node's own, in the order of the plan.
        if (!plan.loops.empty()) {
            for (const uint32_t code : plan.loopEventsAt(i)) {
                const uint32_t loopIndex = camel::runtime::execLoopIndexOf(code);
                const auto &loop         = plan.loops[loopIndex];
                const auto loopOrigin    = graph->view().originOf(plan.topo[loop.position]);
                const size_t eventPc     = bytecodes.size();
                switch (camel::runtime::execLoopEventOf(code)) {
                case camel::runtime::ExecLoopEvent::Begin:
                    appendBytecode(bytecodes, OpCode::LBEG, 0, {}, {}, {}, true, {.loop = &loop});
                    if (opt.emitForkPoints && loopIndex < plan.forkPoints.size() &&
                        plan.forkPoints[loopIndex].canSplit) {
                        bytecodes[eventPc].flags |= BytecodeHeader::kLoopCuttable;
                    }
                    loopRoundStart[loopIndex] = bytecodes.size();
                    if (auto atomic = loopAtomicRegion.find(loopIndex);
                        atomic != loopAtomicRegion.end()) {
                        appendBytecode(
                            bytecodes,
                            OpCode::ATOMICLOCK,
                            0,
                            {as_index(static_cast<size_t>(atomic->second))},
                            {},
                            {},
                            false,
                            {});
                    }
                    break;
                case camel::runtime::ExecLoopEvent::Test:
                    appendBytecode(bytecodes, OpCode::LTST, 0, {0}, {}, {}, true, {.loop = &loop});
                    loopTestPc[loopIndex] = eventPc;
                    if (loop.guard) {
                        // A round after the first starts past the guard when the space is counted:
                        // nothing is pulled for it there, and the ports a condition reads are bound
                        // where the round before it ends (loopEnd). A space that is pulled has its
                        // element only when the round asks for one, and the guard's test is what
                        // asks -- so such a round starts at the guard again, and the pull that
                        // finds nothing is what ends the repetition.
                        for (size_t parent = 0; parent < plan.loops.size(); ++parent) {
                            if (plan.loops[parent].guardIndex == loopIndex &&
                                plan.loops[parent].cursorSlot == UINT32_MAX) {
                                loopRoundStart[parent] = bytecodes.size();
                            }
                        }
                    }
                    break;
                case camel::runtime::ExecLoopEvent::Filter: {
                    // A marked LTST: the head test already pulled the element and bound the ports;
                    // this one only asks the filter and goes to the same End when it refuses.
                    auto *bc = appendBytecode(
                        bytecodes,
                        OpCode::LTST,
                        0,
                        {0},
                        {},
                        {},
                        true,
                        {.loop = &loop});
                    bc->flags |= BytecodeHeader::kLoopFilter;
                    loopFilterPc[loopIndex] = eventPc;
                    break;
                }
                case camel::runtime::ExecLoopEvent::End:
                    bytecodes[loopTestPc.at(loopIndex)].fastop[0] = as_index(eventPc);
                    if (auto filterPc = loopFilterPc.find(loopIndex);
                        filterPc != loopFilterPc.end()) {
                        bytecodes[filterPc->second].fastop[0] = as_index(eventPc);
                    }
                    // Its guard record, when it has one, stops to the same End.
                    if (loop.guardIndex != UINT32_MAX) {
                        bytecodes[loopTestPc.at(loop.guardIndex)].fastop[0] = as_index(eventPc);
                    }
                    if (auto atomic = loopAtomicRegion.find(loopIndex);
                        atomic != loopAtomicRegion.end()) {
                        appendBytecode(
                            bytecodes,
                            OpCode::ATOMICUNLOCK,
                            0,
                            {as_index(static_cast<size_t>(atomic->second))},
                            {},
                            {},
                            false,
                            {});
                    }
                    appendBytecode(
                        bytecodes,
                        OpCode::LEND,
                        0,
                        {as_index(loopRoundStart.at(loopIndex))},
                        {},
                        {},
                        true,
                        {.loop = &loop});
                    break;
                }
                if (localPcOrigins && loopOrigin != camel::source::kInvalidOriginId) {
                    (*localPcOrigins)[eventPc] = loopOrigin;
                }
            }
        }

        // The body tuple construction of a loop whose state is kept as its components is not run:
        // the loop reads the components themselves and nothing else reads the tuple
        // (ExecLoop::stateComponents, ExecPlan::elidedAt).
        if (!plan.elidedAt.empty() && plan.elidedAt[i]) {
            continue;
        }

        vector<data_idx_t> normOps, withOps;
        for (auto inputRef :
             graph->view().inputs(runtimeNodeIndex, camel::graph::PortGroup::Normal)) {
            normOps.push_back(runtimeDataIndexOf(graph, inputRef));
        }
        for (auto inputRef :
             graph->view().inputs(runtimeNodeIndex, camel::graph::PortGroup::Context)) {
            withOps.push_back(runtimeDataIndexOf(graph, inputRef));
        }

        // The four shaped operators emit from the shape their operator gives -- a conversion, a
        // clone, a construction, an access (camel/execute/shaped_operators.h, plan 2.3). This
        // compiler reads no node kind for them; the instruction each one becomes is this back
        // end's own, which is why the emission stays here and the operator supplies the shape.
        const auto emitShaped = [&](camel::execute::OperShape shape) {
            switch (shape) {
            case camel::execute::OperShape::Conversion: {
                requireInputCount("CAST", runtimeNodeIndex, "norm", normOps.size(), 1);
                Type *targetType = record->dataType();
                BytecodeExtra extra;
                extra.pType = targetType;
                appendBytecode(
                    bytecodes,
                    OpCode::CAST,
                    record->dataIndex,
                    {normOps.front()},
                    {},
                    {},
                    true,
                    extra);
                return;
            }

            case camel::execute::OperShape::Clone:
                requireInputCount("COPY", runtimeNodeIndex, "norm", normOps.size(), 1);
                appendBytecode(bytecodes, OpCode::COPY, record->dataIndex, {normOps.front()});
                return;

            case camel::execute::OperShape::Construction: {
                // The instruction reads the template as its one ordinary operand and the values
                // as its context operands, whichever way the node states them.
                const auto fill = camel::runtime::fillPayloadOf(*graph, runtimeNodeIndex);
                GUARD(fill.has_value(), "a construction must state its template and values.");
                std::vector<data_idx_t> templateOp{runtimeDataIndexOf(graph, fill->tmpl)};
                std::vector<data_idx_t> valueOps;
                valueOps.reserve(fill->values.size());
                for (const auto value : fill->values) {
                    valueOps.push_back(runtimeDataIndexOf(graph, value));
                }
                auto *bc = appendBytecode(
                    bytecodes,
                    OpCode::CONSTRUCT,
                    record->dataIndex,
                    {},
                    templateOp,
                    valueOps,
                    true,
                    {.pType = record->dataType()},
                    2);
                *reinterpret_cast<const std::vector<camel::runtime::gc_slot_idx_t> **>(
                    bc->extra2()) = camel::execute::internFillSlots(fill->slots);
                return;
            }

            case camel::execute::OperShape::Access: {
                requireInputCount("ACCS", runtimeNodeIndex, "norm", normOps.size(), 1);
                const auto sourceRef =
                    graph->view().inputs(runtimeNodeIndex, camel::graph::PortGroup::Normal).front();
                const auto *srcRecord = graph->node(sourceRef);
                const auto read       = camel::runtime::memberReadOf(*graph, runtimeNodeIndex);
                GUARD(read.has_value(), "ACCS must be a member read with a constant member.");
                GUARD(
                    srcRecord != nullptr && srcRecord->dataType() != nullptr,
                    "ACCS source node must exist.");
                GUARD(srcRecord->dataType()->isComposite(), "ACCS source node must be composite.");

                size_t index = 0;

                switch (srcRecord->dataType()->code()) {
                case TypeCode::Tuple: {
                    GUARD(
                        read->kind == camel::runtime::MemberKind::TupleIndex,
                        "ACCS tuple access must be numeric.");
                    index                 = read->place;
                    const auto &tupleType = tt::as_ptr<TupleType>(srcRecord->dataType());
                    if (index >= tupleType->size()) {
                        ctx->rtmDiags()
                            ->of(SemanticDiag::InvalidAccessIndex)
                            .commit(to_string(index));
                        index = 0;
                    }
                    break;
                }
                case TypeCode::Struct: {
                    GUARD(
                        read->kind == camel::runtime::MemberKind::StructKey,
                        "ACCS struct access must be keyed.");
                    const std::string &key = read->key;
                    const auto *structType =
                        tt::as_ptr<camel::core::type::StructType>(srcRecord->dataType());
                    const auto &optIndex = structType->findField(key);
                    if (!optIndex.has_value()) {
                        ctx->rtmDiags()->of(SemanticDiag::InvalidAccessIndex).commit(key);
                        index = 0;
                    } else {
                        index = optIndex.value();
                    }
                    break;
                }
                default:
                    throw std::runtime_error(
                        "Unsupported ACCS source node type.: the dispatch reached a case no handler "
                        "covers");
                }

                appendBytecode(
                    bytecodes,
                    OpCode::ACCS,
                    record->dataIndex,
                    {
                        normOps.front(),
                        as_index(index),
                    });
                return;
            }

            // No inline form stands for an entering, a refinement, a read of a last element, a read
            // of a length or a read of the emptiness: `inlineShapeOf` answers None for an OPER
            // node, so a call of any of them takes the branch below and its own kernel. The labels
            // complete the enum and reach the same return.
            case camel::execute::OperShape::Entering:
            case camel::execute::OperShape::Refining:
            case camel::execute::OperShape::LastElement:
            case camel::execute::OperShape::LengthOnly:
            case camel::execute::OperShape::Emptiness:
            case camel::execute::OperShape::None:
                return;
            }
        };

        // Which kind a node is, the view answers (`graph_view.h`): the same face this file asks
        // for an operator, a port and a region. A place holding no live node is the view's
        // nothing, and it takes the arm below that refuses an unsupported node -- `Bind` stands
        // for it there, the branch above having taken every real bind.
        const std::optional<camel::graph::NodeKind> nodeKind =
            graph->view().kindOfNode(runtimeNodeIndex);
        const camel::graph::NodeKind nodeKindOrBind =
            nodeKind.value_or(camel::graph::NodeKind::Bind);

        // The first instruction of the node's own emission: the loop events above may stand before
        // it. A position whose node emits no instruction (a port, a gate, a loop, a data node) has
        // no node pc here and carries no site of its own.
        const size_t nodePc = bytecodes.size();

        if (nodeKind == camel::graph::NodeKind::Bind) {
            // A bind is the CONSTRUCT instruction with no ordinary operand: its context operands
            // are the captured values and its extra operand names the target graph.
            const camel::runtime::GCGraph *target =
                program.calleeOf(table, *graph, runtimeNodeIndex);
            GUARD(target != nullptr, "a bind names a graph that is not in the program.");
            auto *bc = appendBytecode(
                bytecodes,
                OpCode::CONSTRUCT,
                record->dataIndex,
                {},
                {},
                withOps,
                true,
                {.pType = record->dataType()},
                2);
            *reinterpret_cast<const camel::execute::BindTarget **>(bc->extra2()) =
                camel::execute::internBindTarget(
                    camel::execute::BindTarget{&program, target->id(), target->closureTupleType()});
        } else if (
            const camel::execute::OperShape shape =
                camel::runtime::inlineShapeOf(*graph, runtimeNodeIndex);
            shape != camel::execute::OperShape::None) {
            emitShaped(shape);
        } else if (plan.step[i] == camel::runtime::ExecStep::BranchHead) {
            const camel::runtime::ExecBranch &branch = *plan.branchAtStep(i);
            // The head reads the selector alone of the normal inputs; the rest are the arms'
            // values.
            normOps.resize(1);
            const size_t pickPc = bytecodes.size();
            Bytecode *pickBc =
                appendBytecode(bytecodes, OpCode::PICK, branch.choiceSlot, {}, normOps, withOps);
            if (plan.armReleaseActions.empty()) {
                pickBc->flags |= BytecodeHeader::kNoArmRelease;
            }
            // The head's instruction runs the rows every path through the head runs; an arm's own
            // rows at the head run on that arm's entry jump.
            const uint32_t headScope = pathScopeAt(i);
            addRowSite(pickPc, i, headScope, kRowSiteWhole, segmentRowsAt(i, headScope));
            const size_t pickEnd = bytecodes.size();
            for (size_t armIndex = 0; armIndex < branch.armCount; ++armIndex) {
                const size_t jumpPc     = bytecodes.size();
                const uint32_t armScope = 1u + branch.armBegin + static_cast<uint32_t>(armIndex);
                const size_t armEntry   = plan.branchArmEntries[branch.armBegin + armIndex];
                pickTargetMap[armEntry].push_back(jumpPc);
                appendBytecode(bytecodes, OpCode::JUMP, 0, {0});
                if (segmentRowsAt(i, armScope)) {
                    addRowSite(jumpPc, i, armScope, kRowSiteScoped, true);
                }
            }
            if (localPcOrigins && nodeOrigin != camel::source::kInvalidOriginId) {
                (*localPcOrigins)[currIdx] = nodeOrigin;
            }
            if (localPcNodes) {
                (*localPcNodes)[currIdx] = runtimeNodeIndex;
            }
            mapFaultNode(currIdx, pickEnd, runtimeNodeIndex);

            continue;
        } else if (plan.step[i] == camel::runtime::ExecStep::BranchMerge) {
            const camel::runtime::ExecBranch &branch = *plan.branchAtStep(i);

            if (joinTargetMap.find(i) != joinTargetMap.end()) {
                for (const size_t jumpIdx : joinTargetMap[i]) {
                    bytecodes[jumpIdx].fastop[0] = as_index(marksEntryPc);
                }
                joinTargetMap.erase(i);
            }

            // The merge reads the arm taken from the choice slot and copies that arm's value.
            normOps.assign(1, static_cast<data_idx_t>(branch.choiceSlot));
            withOps.clear();
            for (const auto armValue : graph->view().armResultsOf(branch.pick)) {
                withOps.push_back(runtimeDataIndexOf(graph, armValue));
            }
            const size_t joinPc = bytecodes.size();
            Bytecode *joinBc = appendBytecode(
                bytecodes,
                OpCode::JOIN,
                record->dataIndex,
                {},
                normOps,
                withOps,
                true,
                {.pType = record->dataType()});
            if (positionHasNoRows(plan, i)) {
                joinBc->flags |= BytecodeHeader::kNoPositionRows;
            }
            if (!positionInputsMayHoldFailure(plan, i)) {
                joinBc->flags |= BytecodeHeader::kNoInputFailure;
            }
            // The merge's instruction runs the rows at the merge on the chosen arm's path: scope
            // zero's and the chosen arm's, the arm being the index the JOIN already reads from the
            // choice slot.
            addRowSite(joinPc, i, 0u, kRowSiteJoin, wholeRowsAt(i));
        } else if (
            const camel::runtime::PositionValue producedAtPosition =
                camel::runtime::positionValueAt(record->kind, plan.step[i]);
            producedAtPosition == camel::runtime::PositionValue::NoSlot) {
            // A PORT: the node runs nothing at its position and has no value of its own, so there
            // is no instruction of its own and no place of its own to name for a fault.
            continue;
        } else if (producedAtPosition == camel::runtime::PositionValue::Forwarded) {
            // A GATE: the value it hands on is its first normal input (design principles 3.1); the
            // inputs after it are the reads of the region's writes and are not what it produces.
            // The position emits no instruction of its own -- the value is the input's slot -- and
            // the origins and the place among faults named below are still this position's.
        } else
            switch (nodeKindOrBind) {

            case camel::graph::NodeKind::Call: {
                Bytecode *callBc = appendBytecode(
                    bytecodes,
                    OpCode::CALL,
                    record->dataIndex,
                    {},
                    normOps,
                    withOps);
                if (opt.enableTailCallDetection && plan.isTailCallAt(i)) {
                    callBc->flags |= BytecodeHeader::kTailCall;
                }
                if (plan.dropsCallResultAt(i)) {
                    callBc->flags |= BytecodeHeader::kDropsResult;
                }
                if (positionHasNoRows(plan, i)) {
                    callBc->flags |= BytecodeHeader::kNoPositionRows;
                }
                if (!positionInputsMayHoldFailure(plan, i)) {
                    callBc->flags |= BytecodeHeader::kNoInputFailure;
                }
                break;
            }

            case camel::graph::NodeKind::Func: {
                bool isTail              = plan.isTailCallAt(i);
                auto *targetRuntimeGraph = program.calleeOf(table, *graph, runtimeNodeIndex);
                GUARD(
                    targetRuntimeGraph != nullptr,
                    std::format(
                        "FastVM runtime compile cannot resolve direct runtime callee for node ref "
                        "{} "
                        "in graph '{}'.",
                        runtimeNodeIndex,
                        graph->name()));
                normOps.insert(normOps.end(), withOps.begin(), withOps.end());
                auto directCall = directCallLayoutOf(targetRuntimeGraph);
                GUARD(
                    normOps.size() == directCall.slots.size(),
                    std::format(
                        "FastVM direct-call arity mismatch for node ref {} in graph '{}': "
                        "callerArgs={}, calleePorts={}.",
                        runtimeNodeIndex,
                        graph->name(),
                        normOps.size(),
                        directCall.slots.size()));
                Bytecode *callBc = appendBytecode(
                    bytecodes,
                    (opt.enableTailCallDetection && isTail) ? OpCode::TAIL : OpCode::FUNC,
                    record->dataIndex,
                    {},
                    normOps,
                    directCall.slots,
                    true,
                    {.runtimeGraph = targetRuntimeGraph},
                    BytecodeHeader::directCallExtraWordCount(),
                    directCall.types);
                if (plan.dropsCallResultAt(i)) {
                    callBc->flags |= BytecodeHeader::kDropsResult;
                }
                if (positionHasNoRows(plan, i)) {
                    callBc->flags |= BytecodeHeader::kNoPositionRows;
                }
                if (!positionInputsMayHoldFailure(plan, i)) {
                    callBc->flags |= BytecodeHeader::kNoInputFailure;
                }
                if (calleeHasNoIncomingRows(*targetRuntimeGraph)) {
                    callBc->flags |= BytecodeHeader::kNoCalleeFormals;
                }
                break;
            }

            case camel::graph::NodeKind::Oper: {
                // The operator the node names, as the view hands it out: the record's own field.
                const camel::core::OperId operId = graph->view().operatorOf(runtimeNodeIndex);
                // The plan names the operator: an update node whose storage must not be reused runs
                // the plain form of the operator it names, and the copying form of an operator that
                // has an in-place one runs it where the plan handed over the value it was given
                // (docs/design/values/semantics.cn.md 2).
                const std::string uri = plan.operatorUriFor(runtimeNodeIndex);

                // An inline opcode writes its result and runs none of the count rows the plan lays
                // at the node's position (`runNode`). Count mode frees a value when its count
                // reaches zero, so there a position with rows goes through OPER, which runs them;
                // a skipped row was an over-return: the value's base and copies stayed in its slot
                // and the frame's end gave them to the value the slot held then. The checks that
                // read the counts need the rows as well (`--gc-check counts`, `--gc-check
                // foreign`). In the marking collector a count does not own the value's lifetime,
                // and the inline operators (scalar arithmetic and the array length) answer an
                // uncounted value, so the rows at their positions only give back counts the
                // collector does not read; there the operator can stay inline.
                const bool countRowsMustRun =
                    camel::core::mm::collectorMode() == camel::core::mm::CollectorMode::Count ||
                    camel::core::mm::allocatorChecks().checkCounts ||
                    camel::core::mm::allocatorChecks().printForeignResources;
                if (opt.enableInlineOperators &&
                    (!countRowsMustRun || positionHasNoRows(plan, i))) {
                    const auto &inlineOpMap = getSupportedInlineOperatorsMap();
                    auto it                 = inlineOpMap.find(operId);
                    if (it != inlineOpMap.end() && it->second == OpCode::LEN) {
                        if (opt.enableInlineArrayOperators) {
                            requireInputCount("OPER", runtimeNodeIndex, "norm", normOps.size(), 1);
                            appendBytecode(
                                bytecodes,
                                it->second,
                                record->dataIndex,
                                {normOps.front()});
                            break;
                        }
                    } else if (it != inlineOpMap.end()) {
                        requireInputCount("OPER", runtimeNodeIndex, "norm", normOps.size(), 2);
                        appendBytecode(
                            bytecodes,
                            it->second,
                            record->dataIndex,
                            {
                                normOps.front(),
                                normOps.back(),
                            });
                        break;
                    }
                }

                if (camel::core::OperatorTable::instance().isMarked(operId)) {
                    const std::optional<MarkOpCode> markOp = markOpCodeOf(operId);
                    if (!markOp) {
                        // A marked operator the bytecode set cannot express: a compiler defect.
                        ctx->rtmDiags()
                            ->of(RuntimeDiag::PassInternalError)
                            .commit(
                                "std::fvm",
                                "the marked operator '" + uri + "' has no bytecode of its own");
                        break;
                    }

                    appendBytecode(
                        bytecodes,
                        OpCode::SCHD,
                        record->dataIndex,
                        {},
                        normOps,
                        withOps,
                        true,
                        {
                            .mark = *markOp,
                        });
                    break;
                }

                const auto opFunc = ctx->execMgr().find(uri);

                if (!opFunc) {
                    // The graph names an operator no loaded module implements: a compiler defect,
                    // and the node can get no bytecode.
                    ctx->rtmDiags()
                        ->of(RuntimeDiag::PassInternalError)
                        .commit("std::fvm", "the operator '" + uri + "' has no implementation");
                    break;
                }

                auto *native = appendBytecode(
                    bytecodes,
                    OpCode::OPER,
                    record->dataIndex,
                    {},
                    normOps,
                    withOps,
                    true,
                    {
                        .func = camel::profile::profiledOperator(uri, *opFunc),
                    },
                    3);
                *native->extra2() = graph->view().operatorOf(runtimeNodeIndex);
                if (opt.emitWaits && camel::core::OperatorTable::instance().arrivesLater(operId)) {
                    native->flags |= BytecodeHeader::kArrivesLater;
                }
                // What a pass recorded about this node (design principles 10.5); native_call hands
                // it to the operator through its ArgsView.
                *native->operAttrs() = graph->nodeAttrs(runtimeNodeIndex);
                break;
            }

            case camel::graph::NodeKind::Loop:
                // The rounds are the instructions of the events of the plan (LBEG, LTST, LEND),
                // which were emitted before the node; the LOOP node has no instruction of its own.
                break;

            case camel::graph::NodeKind::Each:
                // The same shape as Loop: an EACH's rounds are the instructions of its plan's
                // events, emitted before the node, and the node itself has no instruction. It is
                // the entry in this switch that says the bytecode generation knows the kind; what a
                // round does -- where its element comes from, whether a condition skips it -- is
                // the plan's, not this file's.
                break;

            case camel::graph::NodeKind::Data: {
                // A DATA node's value stands in its slot when the frame is made: the position emits
                // no instruction of its own, and the origins and the place among faults named below
                // are still this position's own.
                break;
            }

            default:
                // The number printed here is the record's own byte, not the view's word: this arm
                // is the one the view has no word for -- a place holding no live node, or a kind
                // this file writes no instruction for.
                GUARD(
                    false,
                    std::format(
                        "Unsupported node type encountered in runtime bytecode generation: {}",
                        static_cast<int>(record->kind)));
            }

        // The node's own instruction (not the loop events that may stand before it) runs the rows
        // of its position. A node that emits no instruction has no instruction to run them, and
        // the table places no rows there. A position that is an event of the round this
        // instruction stands in is the loop's own: the driver runs the rows of the round's head,
        // test and end at the moment of the event (loop_frame.h), and the instruction runs none.
        if (bytecodes.size() > nodePc && plan.step[i] != camel::runtime::ExecStep::BranchMerge) {
            const uint32_t scope = pathScopeAt(i);
            bool eventRows       = false;
            for (size_t li = 0; li < plan.loops.size() && !eventRows; ++li) {
                const camel::runtime::ExecLoop &loop = plan.loops[li];
                if (loop.guard || loopRoundScopeOf(li) != scope) {
                    continue;
                }
                eventRows = i == loop.begin || i == loop.testAt ||
                            (loop.hasFilter && i == loop.condEnd) || i == loop.position;
            }
            // A position's segments name the path's innermost scopes. The instruction runs the
            // segment of the scope it stands on (`pathScopeAt`, or the scope-zero segment when the
            // rows are common); at a branch head or a merge the other scopes are the arms' rows the
            // PICK's jumps and the JOIN run. A position the path that leaves a repetition also
            // walks through (the condition's positions before the test) has the exit scope's
            // segment beside the round's: its rows are the rows every path through the position
            // runs, which the instruction's own segment already holds, and the rows the exit scope
            // owns, which the stop runs (`loopTest` runs the rows the exit scope owns at the
            // positions before the test). Emission asserts exactly that: every row of every
            // segment at a node instruction is a row the instruction runs, or a leave-path row of
            // a repetition's exit scope the stop runs. Any other row would be a row no path runs,
            // which the plan refuses at its build (`rows-segment-paths`).
            if (plan.slotRowRefusal.empty() && !eventRows) {
                const auto holds = [](std::span<const camel::runtime::ExecPlan::SlotRow> rows,
                                      const camel::runtime::ExecPlan::SlotRow &row) -> bool {
                    for (const camel::runtime::ExecPlan::SlotRow &other : rows) {
                        if (other.kind == row.kind && other.from.kind == row.from.kind &&
                            other.from.index == row.from.index && other.to.kind == row.to.kind &&
                            other.to.index == row.to.index &&
                            other.portsOffset == row.portsOffset &&
                            other.portCount == row.portCount &&
                            other.unpackCopies == row.unpackCopies && other.scope == row.scope) {
                            return true;
                        }
                    }
                    return false;
                };
                const auto ownRows = plan.slotRowSegment(i, scope);
                for (const auto &segment : plan.slotRowSegmentsAt(i)) {
                    for (uint32_t r = segment.begin; r < segment.end; ++r) {
                        const camel::runtime::ExecPlan::SlotRow &row = plan.slotRows[r];
                        if (holds(ownRows, row)) {
                            continue;
                        }
                        bool leaveRuns = false;
                        for (size_t li = 0; li < plan.loops.size() && !leaveRuns; ++li) {
                            const camel::runtime::ExecLoop &loop = plan.loops[li];
                            if (loop.guard || loopRoundScopeOf(li) + 1u != row.scope) {
                                continue;
                            }
                            leaveRuns = i >= loop.begin && i <= loop.testAt &&
                                        holds(plan.slotRowSegment(i, row.scope), row);
                        }
                        GUARD(
                            leaveRuns,
                            std::format(
                                "A node instruction carries a row that no path through it runs: "
                                "position={} scope={} other={}.",
                                i,
                                scope,
                                row.scope));
                    }
                }
            }
            const bool rows = !eventRows && segmentRowsAt(i, scope);
            addRowSite(nodePc, i, scope, kRowSiteWhole, rows);
        }

        if (localPcOrigins && nodeOrigin != camel::source::kInvalidOriginId) {
            (*localPcOrigins)[currIdx] = nodeOrigin;
        }
        if (localPcNodes) {
            (*localPcNodes)[currIdx] = runtimeNodeIndex;
        }
        mapFaultNode(currIdx, bytecodes.size(), runtimeNodeIndex);
    }

    // A fork point at the last item of a region that also ends the graph: its exit instruction is
    // RETN, so the mark stands just before it.
    emitChainMarksAt(topoSortedIndices.size());
    GUARD(
        chainMarksAt.empty() && forkInstructions.empty() && armExitMerges.empty(),
        "A chain mark or arm exit names a place the walk never reaches: the fork point would run "
        "wrong.");

    appendBytecode(
        bytecodes,
        OpCode::RETN,
        0,
        {static_cast<data_idx_t>(hasValueReturn ? runtimeDataIndexOf(graph, returnNodeRef) : 0)});

    GUARD(
        pickTargetMap.empty(),
        "Some PICK nodes have unmatched control outputs without corresponding JOIN nodes.");
    GUARD(
        joinTargetMap.empty(),
        "Some JOIN nodes have unmatched JUMP instructions without corresponding targets.");

    BytecodeOptimizer optimizer(opt.optimizationStrategies);
    optimizer.optimize(bytecodes, 0, localPcOrigins, faultNodes, &rowSitesAt);

    // The row sites the instructions still carry, in pc order: the flat array is what an image
    // keeps, and a pc's entry names its run in it.
    if (localPcRowSites != nullptr || localRowSites != nullptr) {
        std::vector<size_t> sitePcs;
        sitePcs.reserve(rowSitesAt.size());
        for (const auto &[pc, sites] : rowSitesAt) {
            if (!sites.empty()) {
                sitePcs.push_back(pc);
            }
        }
        std::sort(sitePcs.begin(), sitePcs.end());
        if (localPcRowSites != nullptr) {
            localPcRowSites->assign(bytecodes.size(), PcRowSites{});
        }
        if (localRowSites != nullptr) {
            localRowSites->clear();
        }
        for (const size_t pc : sitePcs) {
            GUARD(pc < bytecodes.size(), "A row site names an instruction the optimizer removed.");
            const std::vector<RowSite> &sites = rowSitesAt[pc];
            const uint32_t begin =
                localRowSites != nullptr ? static_cast<uint32_t>(localRowSites->size()) : 0u;
            if (localRowSites != nullptr) {
                localRowSites->insert(localRowSites->end(), sites.begin(), sites.end());
            }
            if (localPcRowSites != nullptr) {
                (*localPcRowSites)[pc] = PcRowSites{begin, static_cast<uint32_t>(sites.size())};
            }
        }
    }

    if (anchorSitesWanted) {
        // Read back out of the table the run will read: what is printed here and what the anchor
        // asks about later are one table, not a copy of one.
        std::vector<std::pair<size_t, camel::runtime::gc_node_ref_t>> sites(
            countedSites->begin(),
            countedSites->end());
        std::sort(sites.begin(), sites.end());
        for (const auto &[pc, ref] : sites) {
            const size_t position =
                ref < plan.topoIndexByRef.size() ? plan.topoIndexByRef[ref] : plan.topo.size();
            // The holds are refHoldsAt, the plan's only column of them: a second column at the
            // value's own position would disagree for a value a CALL or a CONSTRUCT makes.
            const uint32_t taken =
                position < plan.refHoldsAt.size() ? plan.refHoldsAt[position] : 0;
            const uint32_t given =
                position < plan.refGiveBackAt.size() ? plan.refGiveBackAt[position] : 0;
            const bool produces =
                position < plan.refProducedAt.size() && plan.refProducedAt[position] != 0;
            if (taken == 0 && given == 0 && !produces) {
                continue;
            }
            // A diagnostic and not the program's output: the log's RefSites scope, written to
            // stderr with every other log line and off unless a threshold or --log-include asks
            // for it, so a program's stdout is the program's own: the compiler's dump never lands among the
            // program's lines, which every plan that reads a program's output would otherwise have to skip.
            // A reading of the plan's reference sites, on the run's tracing channel
            // (`--trace plan`, `include/camel/core/trace.h`) and not on a log scope: one kind of reading has one
            // way to ask for it, not a log threshold, a log scope and an environment variable.
            camel::core::trace(camel::core::TraceArea::Plan)
                << std::format(
                       "PLAN_REF_SITES {} at {} node {} +{} -{} {}\n",
                   graph->name(),
                   pc,
                   ref,
                   taken,
                   given,
                   produces ? "produces" : "no-row");
        }
    }

    // Where the loops' three events ended up, read back out of the image the optimizer left. A pc
    // taken while the image was being written names a different instruction afterwards: the
    // optimizer runs for this compile (OptimizationStrategyCode::All, fastvm.cpp) and its
    // strategies move and remove instructions (optimize.cpp: moveup, removeop). `localPcOrigins` is
    // rewritten for exactly that reason; this table has no rewriting, so the events are found again
    // by their own opcodes, in the order they now sit in, and the loop each belongs to is the
    // plan's own `ExecLoop` the instruction carries.
    if (localLoopPcs != nullptr) {
        std::vector<LoopPc> loopPcs(plan.loops.size());
        std::vector<bool> begun(plan.loops.size(), false);
        std::vector<bool> ended(plan.loops.size(), false);
        for (size_t pc = 0; pc < bytecodes.size();) {
            const Bytecode &bc = bytecodes[pc];
            const size_t next  = pc + bc.opsize;
            if (bc.opcode == OpCode::LBEG || bc.opcode == OpCode::LEND) {
                const auto *loop      = bc.loopPayload();
                const size_t position = static_cast<size_t>(loop - plan.loops.data());
                if (position < loopPcs.size()) {
                    LoopPc &lp      = loopPcs[position];
                    lp.loopPosition = static_cast<uint32_t>(position);
                    if (bc.opcode == OpCode::LBEG) {
                        lp.beginPc      = pc;
                        lp.roundStartPc = next;
                        begun[position] = true;
                    } else {
                        lp.lendPc       = pc;
                        lp.afterLendPc  = next;
                        ended[position] = true;
                    }
                }
            }
            pc = next;
        }
        localLoopPcs->clear();
        localLoopPcs->reserve(loopPcs.size());
        for (size_t i = 0; i < loopPcs.size(); ++i) {
            // A loop whose events are not both in this image has no pc to hand out, and is left out
            // rather than given a placeholder. Two records are not repetitions on their own and are
            // meant to be left out: the guard record an EACH with a condition stands in front of
            // its condition (`ExecLoop::guard`) carries one Test event and no Begin or End, and a
            // record that does not deliver a stream is never asked for its places.
            //
            // A repetition that delivers its rounds as a stream is asked for them: the run skips
            // the whole construct to the place after its End and enters its rounds at the place
            // they start (`gotovm.cpp`, `label_LBEG` and `openRegion`), so the places are what a
            // consumer of that stream reads the repetition through. The plan writes the three
            // events of every repetition and the emission above writes each of them, so a
            // delivering repetition without both is an image this compiler did not mean to make.
            // The check is here, in the build that ships, rather than left to the run's own lookup,
            // which can only report the missing place where the construct is already executing.
            if (plan.loops[i].delivers && !plan.loops[i].guard) {
                GUARD(
                    begun[i] && ended[i],
                    std::format(
                        "The image of graph '{}' has no places for the loop at position {}, which "
                        "delivers its rounds as a stream (begin {}, end {}).",
                        graph->name(),
                        i,
                        static_cast<bool>(begun[i]),
                        static_cast<bool>(ended[i])));
            }
            if (begun[i] && ended[i]) {
                localLoopPcs->push_back(loopPcs[i]);
            }
        }
    }

    return bytecodes;
}

bytecode_vec_t compile(
    const context_ptr_t &ctx, const camel::runtime::Program &program,
    camel::runtime::GCGraph *graph, const CompileStrategy &opt,
    std::unordered_map<size_t, camel::source::origin_id_t> *localPcOrigins,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *localPcNodes,
    std::vector<LoopPc> *localLoopPcs, std::vector<PcRowSites> *localPcRowSites,
    std::vector<RowSite> *localRowSites) {
    return compileRuntimeGraph(
        ctx,
        program,
        graph,
        opt,
        localPcOrigins,
        localPcNodes,
        localLoopPcs,
        localPcRowSites,
        localRowSites);
}

LinkedBytecodeResult compileAndLink(
    context_ptr_t ctx, const camel::runtime::Program &program, camel::runtime::GCGraph *entry,
    const CompileStrategy &opt, camel::source::code_image_id_t image) {
    return compileAndLinkFrom(
        std::move(ctx),
        program,
        entry,
        opt,
        [](camel::runtime::GCGraph *) { return std::optional<size_t>{}; },
        0,
        image);
}

LinkedBytecodeResult compileAndLinkFrom(
    context_ptr_t ctx, const camel::runtime::Program &program, camel::runtime::GCGraph *entry,
    const CompileStrategy &opt, const KnownEntryPc &known, size_t baseOffset,
    camel::source::code_image_id_t image) {
    std::vector<camel::runtime::GCGraph *> uniqueGraphs =
        camel::runtime::collectReachableGraphs(program, entry);
    reverse(uniqueGraphs.begin(), uniqueGraphs.end());
    return compileAndLinkGraphs(
        std::move(ctx),
        program,
        uniqueGraphs,
        opt,
        known,
        baseOffset,
        image);
}

LinkedBytecodeResult compileAndLinkGraphs(
    context_ptr_t ctx, const camel::runtime::Program &program,
    std::span<camel::runtime::GCGraph *const> uniqueGraphs, const CompileStrategy &opt,
    const KnownEntryPc &known, size_t baseOffset, camel::source::code_image_id_t image) {
    bytecode_vec_t linked;
    std::vector<BytecodeIndex> graphs;
    std::unordered_map<camel::runtime::GCGraph *, size_t> offsetMap;
    // By graph: where each of its loops' three events sits, absolute in the image `linked` builds.
    std::unordered_map<camel::runtime::GCGraph *, std::vector<LoopPc>> loopPcs;
    // The row sites of the image this compile links: by absolute pc, and the flat sites they name.
    std::vector<PcRowSites> pcRowSites;
    std::vector<RowSite> rowSites;

    for (auto *runtimeGraph : uniqueGraphs) {
        GUARD(runtimeGraph != nullptr, "Reachable runtime graph set contains null.");
        if (known(runtimeGraph)) {
            continue;
        }
        // A generic declaration leaves a placeholder graph behind while its instances are the
        // graphs that are built. When a call site folds the call to a constant, nothing else
        // builds the placeholder, and it reaches this pass with no node at all: it has no
        // bytecode and no call it can serve, so it is skipped rather than reported as an
        // internal error.
        if (runtimeGraph->view().nodeSlotCount() == 0) {
            continue;
        }
        camel::runtime::validateGraphForEdit(
            program,
            runtimeGraph,
            camel::runtime::GraphValidationTier::Values);
        size_t start = baseOffset + linked.size();
        std::unordered_map<size_t, camel::source::origin_id_t> localPcOrigins;
        std::vector<LoopPc> localLoopPcs;
        std::vector<PcRowSites> localPcRowSites;
        std::vector<RowSite> localRowSites;
        bytecode_vec_t codes;
        try {
            codes = compile(
                ctx,
                program,
                runtimeGraph,
                opt,
                &localPcOrigins,
                nullptr,
                &localLoopPcs,
                &localPcRowSites,
                &localRowSites);
        } catch (const std::bad_alloc &) {
            throw std::runtime_error(
                std::format(
                    "FastVM compile ran out of memory while compiling graph '{}'.",
                    runtimeGraph->name()));
        }

        offsetMap[runtimeGraph] = start;
        graphs.push_back({start, codes.size(), runtimeGraph});

        // The base the pcs were compiled against: the image is one array, the loop pcs are read
        // from it by the scheduler too.
        for (LoopPc &lp : localLoopPcs) {
            lp.beginPc += start;
            lp.roundStartPc += start;
            lp.lendPc += start;
            lp.afterLendPc += start;
        }
        if (!localLoopPcs.empty()) {
            loopPcs[runtimeGraph] = std::move(localLoopPcs);
        }

        // The row sites, made absolute and laid into the image's arrays. The flat array grows by
        // this graph's sites; the pc table covers every pc the image has so far.
        if (pcRowSites.size() < start + localPcRowSites.size()) {
            pcRowSites.resize(start + localPcRowSites.size());
        }
        const uint32_t siteBase = static_cast<uint32_t>(rowSites.size());
        rowSites.insert(rowSites.end(), localRowSites.begin(), localRowSites.end());
        for (size_t localPc = 0; localPc < localPcRowSites.size(); ++localPc) {
            if (localPcRowSites[localPc].count == 0) {
                continue;
            }
            pcRowSites[start + localPc] = PcRowSites{
                siteBase + localPcRowSites[localPc].begin,
                localPcRowSites[localPc].count};
        }

        // Where the table's own pc numbering starts in the image this run executes. Set from the
        // table rather than from the flag, so the two cannot describe different things: a graph
        // the compile was not asked to lay out keeps an empty table and no entry pc at all.
        auto &compileEntry =
            camel::runtime::fastVmCompileEntryOf(*runtimeGraph, program, program.envTables());
        if (!compileEntry.nodeAtPc.empty() || !compileEntry.faultNodeAtPc.empty()) {
            compileEntry.countedEntryPc = start;
        } else {
            compileEntry.countedEntryPc = 0;
        }

        linked.insert(linked.end(), codes.begin(), codes.end());
        if (auto sourceContext = image != camel::source::kInvalidCodeImageId && ctx
                                     ? ctx->sourceContext()
                                     : nullptr) {
            // The rows of the graph's range in the image this compile lays out: `start` is where
            // this graph's first instruction sits and `codes.size()` is how far the range runs, so
            // the row a frame's pc asks for is the one the compiler emitted for that instruction.
            // The range is registered whole, empty rows or not (DebugMap::setPcOrigins): a pc in
            // it is answered from this image and not from a row an earlier image left there.
            std::unordered_map<size_t, camel::source::origin_id_t> pcOrigins;
            pcOrigins.reserve(localPcOrigins.size());
            for (const auto &[localPc, origin] : localPcOrigins) {
                pcOrigins.emplace(start + localPc, origin);
            }
            sourceContext->debugMap()
                .setPcOrigins(image, runtimeGraph->id(), start, codes.size(), std::move(pcOrigins));
        }
    }

    size_t scanIndex    = 0;
    size_t currGraphIdx = 0;
    size_t currGraphEnd = graphs.empty() ? 0 : graphs[0].length;

    while (scanIndex < linked.size()) {
        if (scanIndex >= currGraphEnd && currGraphIdx + 1 < graphs.size()) {
            currGraphIdx++;
            currGraphEnd += graphs[currGraphIdx].length;
        }

        Bytecode &bc              = linked[scanIndex];
        const BytecodeIndex &info = graphs[currGraphIdx];

        switch (bc.opcode) {
        case OpCode::TAIL:
        case OpCode::FUNC: {
            auto *target = getFuncExtraRuntimeGraph(&bc);
            GUARD(
                target != nullptr,
                std::format(
                    "FastVM linker cannot resolve runtime graph for bytecode at pc {}.",
                    baseOffset + scanIndex));
            auto it = offsetMap.find(target);
            if (it != offsetMap.end()) {
                setFuncExtraTargetPc(&bc, it->second);
            } else if (const std::optional<size_t> earlier = known(target); earlier.has_value()) {
                setFuncExtraTargetPc(&bc, *earlier);
            } else {
                throw std::runtime_error(
                    std::format(
                        "FastVM linker cannot locate the bytecode of callee graph '{}' for the "
                        "call "
                        "at pc {}: it is neither in the reachable closure nor in the earlier "
                        "image.",
                        target->name(),
                        baseOffset + scanIndex));
            }
        } break;
        case OpCode::LTST:
        case OpCode::LEND:
        case OpCode::FORK:
        case OpCode::JOINCHAIN:
        case OpCode::JUMP: {
            // Graph-relative before, absolute from here on .
            setJumpTargetPc(&bc, getJumpTargetPc(&bc) + offsetMap.at(info.runtimeGraph));
        } break;
        default:
            break;
        }

        scanIndex += bc.opsize;
    }

    return {
        .codes      = std::move(linked),
        .graphs     = std::move(graphs),
        .offsetMap  = std::move(offsetMap),
        .loopPcs    = std::move(loopPcs),
        .pcRowSites = std::move(pcRowSites),
        .rowSites   = std::move(rowSites),
    };
}

std::string opCodeToString(const Bytecode &bc, const context_ptr_t &context) {
    if (hasDynamicOperands(bc.opcode)) {
        std::string operandStr;

        if (bc.opcode == OpCode::FUNC || bc.opcode == OpCode::TAIL) {
            const auto srcArgs  = bc.directCallSrcArgs();
            const auto dstSlots = bc.directCallDstSlots();
            operandStr          = "(";

            for (size_t j = 0; j < srcArgs.size(); j++) {
                operandStr += std::to_string(srcArgs[j]);
                if (j + 1 < srcArgs.size())
                    operandStr += ", ";
            }

            operandStr += ") => (";

            for (size_t j = 0; j < dstSlots.size(); ++j) {
                operandStr += std::to_string(dstSlots[j]);
                if (j + 1 < dstSlots.size()) {
                    operandStr += ", ";
                }
            }

            operandStr += ")";
            operandStr += " -> ";
            operandStr += std::to_string(getFuncExtraTargetPc(&bc));
        } else {
            size_t normCnt = bc.fastop[0];
            size_t withCnt = bc.fastop[1];
            operandStr     = "(";

            for (size_t j = 0; j < normCnt; j++) {
                operandStr += std::to_string(bc.operands()[j]);
                if (j + 1 < normCnt)
                    operandStr += ", ";
            }

            operandStr += ") <";

            for (size_t j = 0; j < withCnt; j++) {
                operandStr += std::to_string(bc.operands()[normCnt + j]);
                if (j + 1 < withCnt)
                    operandStr += ", ";
            }

            operandStr += ">";
        }

        const std::string extraInfo =
            bc.hasExtraWord() ? (bc.opcode == OpCode::OPER
                                     ? context->execMgr().getNameOfAnOperator(bc.extra()->func)
                                     : bc.extra()->toString(bc.opcode))
                              : "";
        return std::format("{} | {} | {}", bc.toString(), operandStr, extraInfo);
    } else {
        return std::format(
            "{} | {}",
            bc.toString(),
            bc.hasExtraWord() ? bc.extra()->toString(bc.opcode) : "");
    }
}
