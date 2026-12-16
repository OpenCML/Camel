// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "compile.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/trace.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/shaped_operators.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/operators.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/node_operator.h"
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
    layout.slots.reserve(normPorts.size() + withPorts.size());
    layout.types.reserve(normPorts.size() + withPorts.size());
    auto record = [&](const auto &ports) {
        for (auto portRef : ports) {
            const auto *port = targetRuntimeGraph->node(portRef);
            GUARD(port != nullptr, "FastVM direct-call port lookup resolved to null.");
            layout.slots.push_back(port->dataIndex);
            layout.types.push_back(port->dataType()->code());
        }
    };
    // The order the caller passes arguments in: norm ports, then with ports.
    record(normPorts);
    record(withPorts);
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

/// The places one region item covers in the plan's order, as [head, after): a non-branch item is
/// its node's place, and a branch item runs from the PICK's head place through its merge. The
/// plan's branch table answers where a branch begins: `topoIndexByRef` keeps the last place of a
/// node, which for a branch's PICK is the merge, not the head. `why` is filled only when the plan
/// cannot give the item a span the image may stand a chain boundary on.
struct PlanItemSpan {
    size_t head  = 0;
    size_t after = 0;
    std::string why;
};

static PlanItemSpan planItemSpan(const camel::runtime::ExecPlan &plan, uint32_t itemIndex) {
    if (itemIndex >= plan.items.size()) {
        return {
            0,
            0,
            std::format("item {} is past the plan's {} items", itemIndex, plan.items.size())};
    }
    const auto &item = plan.items[itemIndex];
    if (item.kind == camel::runtime::ExecPlan::ExecItemKind::Branch) {
        if (item.branch >= plan.branches.size()) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}) names branch {}, past the plan's {} branches",
                    itemIndex,
                    item.node,
                    item.branch,
                    plan.branches.size())};
        }
        const auto &branch = plan.branches[item.branch];
        if (item.node != branch.pick) {
            return {
                0,
                0,
                std::format(
                    "item {} names node {} but its branch's PICK is node {}",
                    itemIndex,
                    item.node,
                    branch.pick)};
        }
        if (branch.value >= plan.topoIndexByRef.size()) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's value node {} is past the order's {} nodes",
                    itemIndex,
                    item.node,
                    branch.value,
                    plan.topoIndexByRef.size())};
        }
        if (branch.head >= plan.topo.size() || branch.merge >= plan.topo.size()) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's head place {} or merge place {} is past the "
                    "order's {} places",
                    itemIndex,
                    item.node,
                    branch.head,
                    branch.merge,
                    plan.topo.size())};
        }
        if (branch.head >= branch.merge) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's head place {} is not before its merge place "
                    "{}",
                    itemIndex,
                    item.node,
                    branch.head,
                    branch.merge)};
        }
        if (plan.topo[branch.head] != branch.pick) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): the order's head place {} holds node {}, not the branch's "
                    "PICK",
                    itemIndex,
                    item.node,
                    branch.head,
                    plan.topo[branch.head])};
        }
        if (plan.topo[branch.merge] != branch.value) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): the order's merge place {} holds node {}, not the branch's "
                    "value node {}",
                    itemIndex,
                    item.node,
                    branch.merge,
                    plan.topo[branch.merge],
                    branch.value)};
        }
        if (plan.topoIndexByRef[branch.value] != branch.merge) {
            return {
                0,
                0,
                std::format(
                    "item {} (node {}): its branch's value node {} is placed last at {}, not at "
                    "its merge place {}",
                    itemIndex,
                    item.node,
                    branch.value,
                    plan.topoIndexByRef[branch.value],
                    branch.merge)};
        }
        return {branch.head, static_cast<size_t>(branch.merge) + 1, {}};
    }
    if (item.node >= plan.topoIndexByRef.size()) {
        return {
            0,
            0,
            std::format(
                "item {} names node {}, past the order's {} nodes",
                itemIndex,
                item.node,
                plan.topoIndexByRef.size())};
    }
    const size_t head = plan.topoIndexByRef[item.node];
    if (head >= plan.topo.size()) {
        return {
            0,
            0,
            std::format(
                "item {} (node {}) has place {}, past the order's {} places",
                itemIndex,
                item.node,
                head,
                plan.topo.size())};
    }
    if (plan.topo[head] != item.node) {
        return {
            0,
            0,
            std::format(
                "item {} (node {}): the order's place {} holds node {}",
                itemIndex,
                item.node,
                head,
                plan.topo[head])};
    }
    return {head, head + 1, {}};
}

/// One region's chain runs, as the places the image's fork points stand on: the first place of
/// each chain's first item and the place after its last item's last place.
struct PlanChainRun {
    size_t head  = 0;
    size_t after = 0;
};
struct PlanRegionChains {
    size_t region = 0;
    std::vector<PlanChainRun> chains;
};

/// Reads the plan's chain answer back as the layout the image's fork points rely on, or names why
/// it is not one. The plan has already decided which chains a region has and in what order they
/// run; what the image needs that answer to be is: every region item's place is the one the plan's
/// order (and, for a branch, its head and merge) gives it, every chain is one run of the region's
/// items, and the chain runs follow one another in the plan's linear order. An empty answer is a
/// layout chain instructions can be placed on; otherwise the reading names the region, chain,
/// place and the two places that disagree, and the image writes no boundary it cannot trust.
static std::string planChainRuns(
    const camel::runtime::ExecPlan &plan, std::string_view graphName,
    std::vector<PlanRegionChains> &out) {
    const size_t regionItemCount = plan.regionItems.size();
    for (size_t r = 0; r < plan.regions.size(); ++r) {
        const auto &region = plan.regions[r];
        if (region.chainCount < 2) {
            continue;
        }
        const size_t firstChain = region.chainBegin;
        const size_t chainCount = region.chainCount;
        if (firstChain + chainCount >= plan.regionChainStarts.size()) {
            return std::format(
                "graph '{}', region {}: its {} chains from chain column {} do not fit the plan's "
                "{} chain starts",
                graphName,
                r,
                chainCount,
                firstChain,
                plan.regionChainStarts.size());
        }
        const size_t itemBegin = region.itemBegin;
        const size_t itemCount = region.itemCount;
        if (itemBegin + itemCount > regionItemCount) {
            return std::format(
                "graph '{}', region {}: its items {}..{} run past the plan's {} region items",
                graphName,
                r,
                itemBegin,
                itemBegin + itemCount,
                regionItemCount);
        }
        for (size_t place = 0; place < itemCount; ++place) {
            const uint32_t itemIndex = plan.regionItems[itemBegin + place];
            if (itemIndex >= plan.items.size()) {
                return std::format(
                    "graph '{}', region {}: item place {} names item {}, past the plan's {} items",
                    graphName,
                    r,
                    place,
                    itemIndex,
                    plan.items.size());
            }
        }
        std::vector<uint32_t> owner(itemCount, UINT32_MAX);
        std::vector<size_t> firstPlace(chainCount, 0), lastPlace(chainCount, 0);
        std::vector<uint32_t> firstNode(chainCount, 0), lastNode(chainCount, 0);
        PlanRegionChains regionChains;
        regionChains.region = r;
        regionChains.chains.resize(chainCount);
        for (size_t c = 0; c < chainCount; ++c) {
            const size_t column = firstChain + c;
            const uint32_t from = plan.regionChainStarts[column];
            const uint32_t to   = plan.regionChainStarts[column + 1];
            if (from > to) {
                return std::format(
                    "graph '{}', region {}, chain {} (chain column {}): its columns run from {} "
                    "back to {}",
                    graphName,
                    r,
                    c,
                    column,
                    from,
                    to);
            }
            if (to > plan.regionChains.size()) {
                return std::format(
                    "graph '{}', region {}, chain {} (chain column {}): its columns {}..{} run "
                    "past the plan's {} chain columns",
                    graphName,
                    r,
                    c,
                    column,
                    from,
                    to,
                    plan.regionChains.size());
            }
            if (from == to) {
                return std::format(
                    "graph '{}', region {}, chain {} (chain column {}): it holds no item, so the "
                    "region's {} chains are not laid one after another",
                    graphName,
                    r,
                    c,
                    column,
                    chainCount);
            }
            for (uint32_t k = from; k < to; ++k) {
                const size_t place = plan.regionChains[k];
                if (place >= itemCount) {
                    return std::format(
                        "graph '{}', region {}, chain {} (chain column {}): column {} names region "
                        "item place {}, past the region's {} items",
                        graphName,
                        r,
                        c,
                        column,
                        k,
                        place,
                        itemCount);
                }
                if (owner[place] != UINT32_MAX) {
                    return std::format(
                        "graph '{}', region {}, chain {} (chain column {}): item place {} is in "
                        "chain {} and again in chain {}; the chains do not hold the region's items "
                        "once each",
                        graphName,
                        r,
                        c,
                        column,
                        place,
                        owner[place],
                        c);
                }
                owner[place]             = static_cast<uint32_t>(c);
                const uint32_t itemIndex = plan.regionItems[itemBegin + place];
                const PlanItemSpan span  = planItemSpan(plan, itemIndex);
                if (!span.why.empty()) {
                    return std::format(
                        "graph '{}', region {}, chain {} (chain column {}), item place {}: {}",
                        graphName,
                        r,
                        c,
                        column,
                        place,
                        span.why);
                }
                if (k > from) {
                    const size_t previousAfter = regionChains.chains[c].after;
                    if (span.head < previousAfter) {
                        return std::format(
                            "graph '{}', region {}, chain {} (chain column {}): item place {} "
                            "(node {}) starts at place {}, but the item before it in the chain "
                            "(place {}, node {}) runs through place {}; the chain is not one run "
                            "of the plan's order",
                            graphName,
                            r,
                            c,
                            column,
                            place,
                            plan.items[itemIndex].node,
                            span.head,
                            lastPlace[c],
                            plan.items[plan.regionItems[itemBegin + lastPlace[c]]].node,
                            previousAfter - 1);
                    }
                }
                if (k == from) {
                    firstPlace[c]               = place;
                    firstNode[c]                = plan.items[itemIndex].node;
                    regionChains.chains[c].head = span.head;
                }
                lastPlace[c]                 = place;
                lastNode[c]                  = plan.items[itemIndex].node;
                regionChains.chains[c].after = span.after;
            }
        }
        for (size_t place = 0; place < itemCount; ++place) {
            if (owner[place] == UINT32_MAX) {
                const uint32_t itemIndex = plan.regionItems[itemBegin + place];
                return std::format(
                    "graph '{}', region {}: item place {} (node {}) is in none of its {} chains; "
                    "the chains do not hold the region's items",
                    graphName,
                    r,
                    place,
                    plan.items[itemIndex].node,
                    chainCount);
            }
        }
        for (size_t c = 0; c + 1 < chainCount; ++c) {
            const auto &current = regionChains.chains[c];
            const auto &nextRun = regionChains.chains[c + 1];
            if (current.head >= nextRun.head) {
                return std::format(
                    "graph '{}', region {}: chain {}'s first item (place {}, node {}) starts at "
                    "place {}, at or after chain {}'s first item (place {}, node {}) at place {}; "
                    "the chains are not laid in the plan's chain order",
                    graphName,
                    r,
                    c,
                    firstPlace[c],
                    firstNode[c],
                    current.head,
                    c + 1,
                    firstPlace[c + 1],
                    firstNode[c + 1],
                    nextRun.head);
            }
            if (current.after > nextRun.head) {
                return std::format(
                    "graph '{}', region {}: chain {}'s last item (place {}, node {}) runs through "
                    "place {}, after chain {}'s first item (place {}, node {}) starts at place {}; "
                    "chain {} and chain {} interleave in the plan's order",
                    graphName,
                    r,
                    c,
                    lastPlace[c],
                    lastNode[c],
                    current.after - 1,
                    c + 1,
                    firstPlace[c + 1],
                    firstNode[c + 1],
                    nextRun.head,
                    c,
                    c + 1);
            }
        }
        out.push_back(std::move(regionChains));
    }
    return {};
}

static bytecode_vec_t compileRuntimeGraph(
    const context_ptr_t &ctx, const camel::runtime::Program &program,
    camel::runtime::GCGraph *graph, const CompileStrategy &opt,
    std::unordered_map<size_t, camel::source::origin_id_t> *localPcOrigins,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *localPcNodes,
    std::vector<LoopPc> *localLoopPcs) {
    GUARD(graph != nullptr, "FastVM compile requires a non-null runtime graph.");
    GUARD(
        graph->hasNodePayload(),
        std::format("Runtime graph '{}' has no node payload.", graph->name()));

    const auto &plan = graph->execPlan();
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
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *countedSites =
        anchorSitesWanted ? &camel::runtime::fastVmStateOf(*graph).nodeAtPc : nullptr;
    localPcNodes = countedSites;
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
    std::unordered_set<camel::runtime::gc_node_ref_t> topoNodeSet(
        topoSortedIndices.begin(),
        topoSortedIndices.end());
    // By position of the plan: the jumps that land where an arm starts (pickTargetMap) and the
    // ones that land at a merge (joinTargetMap).
    unordered_map<size_t, vector<size_t>> pickTargetMap;
    unordered_map<size_t, vector<size_t>> joinTargetMap;
    // By loop of the plan: the pc after its LBEG (where a round starts) and the pc of its LTST.
    unordered_map<uint32_t, size_t> loopRoundStart, loopTestPc;

    // An arm runs from its entry to its tail and then must leave for the merge rather than fall
    // into the next arm: every arm tail laid out between its head and merge gets a JUMP to the
    // merge after it (the one before the merge itself is folded away by the optimizer). An arm
    // with nothing to run has the merge for its tail. Keyed by the position of the tail.
    unordered_map<size_t, vector<size_t>> armExitMerges;
    for (const camel::runtime::ExecBranch &branch : plan.branches) {
        for (const size_t tail : plan.armTailsOf(branch)) {
            if (tail <= branch.head || tail >= branch.merge) {
                continue;
            }
            auto &merges = armExitMerges[tail];
            if (std::find(merges.begin(), merges.end(), branch.merge) == merges.end()) {
                merges.push_back(branch.merge);
            }
        }
    }

    // The fork points of the image: the plan cuts a region's items into chains, and a region with
    // more than one chain is a place an idle thread can be given work (the single execution path's
    // first kind of fork point). The plan already lays the chains out one after another in its own
    // linear order, so the image needs nothing from here but the boundaries.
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
        OpCode op = OpCode::FORK;
        /// The place whose pc the instruction names (FORK: the chain's head; JOINCHAIN: where a
        /// thread goes on). The pc is not known until the walk reaches that place.
        std::optional<size_t> targetPlace;
    };
    unordered_map<size_t, vector<ChainMark>> chainMarksAt;
    unordered_map<size_t, vector<size_t>> chainMarksNamed; // place -> instructions naming it
    if (opt.emitForkPoints && plan.regionsBuilt) {
        // The plan has laid its chains out one after another in its linear order, and the image's
        // fork points are those boundaries read back. Read them back once, refuse the image a
        // boundary the plan's own items do not support (region, chain, place and the two places
        // that disagree are named), and place a marker only on what the reading returned: no
        // region is skipped and no boundary is guessed.
        vector<PlanRegionChains> regionChains;
        const std::string refusal = planChainRuns(plan, graph->name(), regionChains);
        GUARD(
            refusal.empty(),
            std::format("The plan's chains are not the image's fork points: {}.", refusal));
        for (const auto &region : regionChains) {
            const auto &runs = region.chains;
            // The chain laid out first is the thread's own; the others are offered, the last one
            // pushed first.
            for (size_t c = runs.size(); c-- > 1;) {
                chainMarksAt[runs[0].head].push_back({OpCode::FORK, runs[c].head});
            }
            for (size_t c = 1; c < runs.size(); ++c) {
                chainMarksAt[runs[c].head].push_back({OpCode::JOINCHAIN, runs[c].after});
                chainMarksAt[runs[c].after].push_back({OpCode::ENDCHAIN, std::nullopt});
            }
        }
    }

    // The marks that stand before a place's first instruction, and the pcs that name that place.
    // Called at the top of the walk for each place, and once more after the last place: a fork
    // point at a region's exit stands before the exit's instruction, which is RETN's.
    const auto emitChainMarksAt = [&](size_t place) {
        if (auto marks = chainMarksAt.find(place); marks != chainMarksAt.end()) {
            for (const ChainMark &mark : marks->second) {
                const size_t index = bytecodes.size();
                appendBytecode(bytecodes, mark.op, 0, {0, 0}, {}, {}, false, {});
                if (mark.targetPlace) {
                    chainMarksNamed[*mark.targetPlace].push_back(index);
                }
            }
            chainMarksAt.erase(marks);
        }
        if (auto named = chainMarksNamed.find(place); named != chainMarksNamed.end()) {
            // After the marks above, so a chain's head is the instruction a thread starts at and
            // not the join that waits for it.
            for (const size_t index : named->second) {
                bytecodes[index].fastop[0] = as_index(bytecodes.size());
            }
            chainMarksNamed.erase(named);
        }
    };

    for (size_t i = 0; i < topoSortedIndices.size(); ++i) {
        const auto runtimeNodeIndex = topoSortedIndices[i];
        const auto *record          = graph->node(runtimeNodeIndex);
        GUARD(record != nullptr, "Runtime topo node is missing runtime metadata.");

        // Before this place's own instructions: the chain marks that stand at the boundary, and
        // the pcs that name this place (a fork naming the head of the chain it offers here, a join
        // naming the place it goes on at).
        emitChainMarksAt(i);

        size_t currIdx             = bytecodes.size();
        const auto nodeOrigin      = graph->view().originOf(runtimeNodeIndex);

        if (auto it = pickTargetMap.find(i); it != pickTargetMap.end()) {
            for (size_t jumpIndex : it->second) {
                auto &header     = bytecodes[jumpIndex];
                header.fastop[0] = as_index(bytecodes.size());
            }
            pickTargetMap.erase(it);
        }

        // The loops of the graph that start, test a round or end one here (ExecLoop). Their
        // instructions come before the node's own, in the order of the plan.
        if (!plan.loops.empty()) {
            for (const uint32_t code : plan.loopEventsAt(i)) {
                const auto &loop      = plan.loops[code / 3];
                const auto loopOrigin = graph->view().originOf(plan.topo[loop.position]);
                const size_t eventPc  = bytecodes.size();
                switch (static_cast<camel::runtime::ExecLoopEvent>(code % 3)) {
                case camel::runtime::ExecLoopEvent::Begin:
                    appendBytecode(bytecodes, OpCode::LBEG, 0, {}, {}, {}, true, {.loop = &loop});
                    loopRoundStart[code / 3] = bytecodes.size();
                    break;
                case camel::runtime::ExecLoopEvent::Test:
                    appendBytecode(bytecodes, OpCode::LTST, 0, {0}, {}, {}, true, {.loop = &loop});
                    loopTestPc[code / 3] = eventPc;
                    if (loop.guard) {
                        // A round after the first starts past the guard when the space is counted:
                        // nothing is pulled for it there, and the ports a condition reads are bound
                        // where the round before it ends (loopEnd). A space that is pulled has its
                        // element only when the round asks for one, and the guard's test is what
                        // asks -- so such a round starts at the guard again, and the pull that
                        // finds nothing is what ends the repetition.
                        for (size_t parent = 0; parent < plan.loops.size(); ++parent) {
                            if (plan.loops[parent].guardIndex == code / 3 &&
                                plan.loops[parent].cursorSlot == UINT32_MAX) {
                                loopRoundStart[parent] = bytecodes.size();
                            }
                        }
                    }
                    break;
                case camel::runtime::ExecLoopEvent::End:
                    bytecodes[loopTestPc.at(code / 3)].fastop[0] = as_index(eventPc);
                    // Its guard record, when it has one, stops to the same End.
                    if (loop.guardIndex != UINT32_MAX) {
                        bytecodes[loopTestPc.at(loop.guardIndex)].fastop[0] = as_index(eventPc);
                    }
                    appendBytecode(
                        bytecodes,
                        OpCode::LEND,
                        0,
                        {as_index(loopRoundStart.at(code / 3))},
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

        if (nodeKind == camel::graph::NodeKind::Bind) {
            // A bind is the CONSTRUCT instruction with no ordinary operand: its context operands
            // are the captured values and its extra operand names the target graph.
            const camel::runtime::GCGraph *target = program.calleeOf(*graph, runtimeNodeIndex);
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
            appendBytecode(bytecodes, OpCode::PICK, branch.choiceSlot, {}, normOps, withOps);
            for (size_t armIndex = 0; armIndex < branch.armCount; ++armIndex) {
                pickTargetMap[plan.armEntriesOf(branch)[armIndex]].push_back(bytecodes.size());
                appendBytecode(bytecodes, OpCode::JUMP, 0, {0});
            }
            if (localPcOrigins && nodeOrigin != camel::source::kInvalidOriginId) {
                (*localPcOrigins)[currIdx] = nodeOrigin;
            }
            if (localPcNodes) {
                (*localPcNodes)[currIdx] = runtimeNodeIndex;
            }

            continue;
        } else if (plan.step[i] == camel::runtime::ExecStep::BranchMerge) {
            const camel::runtime::ExecBranch &branch = *plan.branchAtStep(i);

            if (joinTargetMap.find(i) != joinTargetMap.end()) {
                for (const size_t jumpIdx : joinTargetMap[i]) {
                    bytecodes[jumpIdx].fastop[0] = as_index(bytecodes.size());
                }
                joinTargetMap.erase(i);
            }

            // The merge reads the arm taken from the choice slot and copies that arm's value.
            normOps.assign(1, static_cast<data_idx_t>(branch.choiceSlot));
            withOps.clear();
            for (const auto armValue : graph->view().armResultsOf(branch.pick)) {
                withOps.push_back(runtimeDataIndexOf(graph, armValue));
            }
            appendBytecode(
                bytecodes,
                OpCode::JOIN,
                record->dataIndex,
                {},
                normOps,
                withOps,
                true,
                {.pType = record->dataType()});
        } else
            switch (nodeKindOrBind) {

            case camel::graph::NodeKind::Call:
                appendBytecode(bytecodes, OpCode::CALL, record->dataIndex, {}, normOps, withOps);
                break;

            case camel::graph::NodeKind::Func: {
                bool isTail              = plan.isTailCallAt(i);
                auto *targetRuntimeGraph = program.calleeOf(*graph, runtimeNodeIndex);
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
                break;
            }

            case camel::graph::NodeKind::Oper: {
                // The operator the node names, as the view hands it out: the record's own field.
                const camel::core::OperId operId = graph->view().operatorOf(runtimeNodeIndex);
                // The plan names the operator: an update node whose storage must not be reused runs
                // the plain form of the operator it names, and the copying form of an operator that
                // has an in-place one runs it where the plan handed over the value it was given
                // (docs/design/arrays-memory/README.cn.md 4.3.1).
                const std::string uri = plan.operatorUriFor(runtimeNodeIndex);

                if (opt.enableInlineOperators) {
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
                // What a pass recorded about this node (design principles 9.6); native_call hands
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

            case camel::graph::NodeKind::Data:
                [[fallthrough]];
            case camel::graph::NodeKind::Gate: {
                // The value a GATE hands on is its first normal input (design principles 3.1);
                // the inputs after it are the reads of the region's writes and are not what it
                // produces. The node emits no instruction of its own: the value is the input's
                // slot.
                break;
            }

            case camel::graph::NodeKind::Port:
                continue;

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

        if (localPcOrigins && nodeOrigin != camel::source::kInvalidOriginId) {
            (*localPcOrigins)[currIdx] = nodeOrigin;
        }
        if (localPcNodes) {
            (*localPcNodes)[currIdx] = runtimeNodeIndex;
        }

        if (auto exits = armExitMerges.find(i); exits != armExitMerges.end()) {
            for (const auto mergePosition : exits->second) {
                joinTargetMap[mergePosition].push_back(bytecodes.size());
                appendBytecode(bytecodes, OpCode::JUMP, 0, {0});
            }
        }
    }

    // A fork point at the last item of a region that also ends the graph: its exit instruction is
    // RETN, so the mark stands just before it.
    emitChainMarksAt(topoSortedIndices.size());
    GUARD(
        chainMarksAt.empty() && chainMarksNamed.empty(),
        "A chain mark names a place the walk never reaches: the fork point would run wrong.");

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
    optimizer.optimize(bytecodes, 0, localPcOrigins);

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
    std::vector<LoopPc> *localLoopPcs) {
    return compileRuntimeGraph(
        ctx,
        program,
        graph,
        opt,
        localPcOrigins,
        localPcNodes,
        localLoopPcs);
}

LinkedBytecodeResult compileAndLink(
    context_ptr_t ctx, const camel::runtime::Program &program, camel::runtime::GCGraph *entry,
    const CompileStrategy &opt) {
    return compileAndLinkFrom(
        std::move(ctx),
        program,
        entry,
        opt,
        [](camel::runtime::GCGraph *) { return std::optional<size_t>{}; },
        0);
}

LinkedBytecodeResult compileAndLinkFrom(
    context_ptr_t ctx, const camel::runtime::Program &program, camel::runtime::GCGraph *entry,
    const CompileStrategy &opt, const KnownEntryPc &known, size_t baseOffset,
    bool registerOrigins) {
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
        registerOrigins);
}

LinkedBytecodeResult compileAndLinkGraphs(
    context_ptr_t ctx, const camel::runtime::Program &program,
    std::span<camel::runtime::GCGraph *const> uniqueGraphs, const CompileStrategy &opt,
    const KnownEntryPc &known, size_t baseOffset, bool registerOrigins) {
    bytecode_vec_t linked;
    std::vector<BytecodeIndex> graphs;
    std::unordered_map<camel::runtime::GCGraph *, size_t> offsetMap;
    // By graph: where each of its loops' three events sits, absolute in the image `linked` builds.
    std::unordered_map<camel::runtime::GCGraph *, std::vector<LoopPc>> loopPcs;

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
        bytecode_vec_t codes;
        try {
            codes =
                compile(ctx, program, runtimeGraph, opt, &localPcOrigins, nullptr, &localLoopPcs);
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

        // Where the table's own pc numbering starts in the image this run executes. Set from the
        // table rather than from the flag, so the two cannot describe different things: a graph
        // the compile was not asked to lay out keeps an empty table and no entry pc at all.
        auto &versionState = camel::runtime::fastVmStateOf(*runtimeGraph);
        if (!versionState.nodeAtPc.empty()) {
            versionState.countedEntryPc = start;
        }

        linked.insert(linked.end(), codes.begin(), codes.end());
        if (auto sourceContext = registerOrigins && ctx ? ctx->sourceContext() : nullptr) {
            // The graph's table, addressed by the pc the image gives it: `start` is where this
            // graph's first instruction sits, so the row a frame's pc asks for is the one the
            // compiler emitted for that instruction.
            std::unordered_map<size_t, camel::source::origin_id_t> pcOrigins;
            pcOrigins.reserve(localPcOrigins.size());
            for (const auto &[localPc, origin] : localPcOrigins) {
                pcOrigins.emplace(start + localPc, origin);
            }
            sourceContext->debugMap().setPcOrigins(runtimeGraph->id(), std::move(pcOrigins));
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
            setFuncExtraTargetPc(&bc, it != offsetMap.end() ? it->second : *known(target));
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
        .codes     = std::move(linked),
        .graphs    = std::move(graphs),
        .offsetMap = std::move(offsetMap),
        .loopPcs   = std::move(loopPcs),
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
