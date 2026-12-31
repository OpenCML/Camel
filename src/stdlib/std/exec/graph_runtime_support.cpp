// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Shared GIR runtime execution helpers.
 *
 * The goal of this file is to consolidate execution semantics that should not
 * diverge between execution-oriented passes. It intentionally stays below pass
 * policy level and only provides graph-local mechanics.
 */

#include "camel/execute/graph_runtime_support.h"

#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/region_roots.h"

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/fill.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/view.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/env_table.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

using namespace camel::core::context;

namespace {

/// Bumped when a run begins (`RunPrograms::begin`): every bind an earlier run worked out is a miss
/// (`DirectInvokeBind`, further down).
std::atomic<uint64_t> directInvokeBindEpoch{1};

/// Whether a run that starts at `entry` may start: every graph it reaches along its call edges is
/// in the executable state (`GCGraph::executable`, graph.h) -- `entry` itself and, transitively,
/// the graphs it calls (`Program::dependencies`). A graph of the same program that this run does
/// not reach is data to it (a `Handle` the code reads), not code the run executes, so the writings
/// it holds do not decide whether this run may start.
///
/// One function for both entries: a program's run starts at `Program::root()`, and a call of a
/// function *value* starts at that function's graph. The rule is the same -- what a run executes
/// must have one writing per value -- and only the entry differs.
void checkRunnable(
    const camel::runtime::Program &program, const camel::runtime::GCGraph *entryGraph) {
    if (entryGraph == nullptr) {
        return;
    }
    const camel::runtime::GCGraph *entry = entryGraph;
    std::vector<const camel::runtime::GCGraph *> pending{entry};
    std::unordered_set<camel::runtime::GraphId> seen{entry->id()};
    while (!pending.empty()) {
        const camel::runtime::GCGraph *graph = pending.back();
        pending.pop_back();
        if (!graph->executable()) {
            throw std::logic_error(
                "Graph '" + graph->name() +
                "' has values with several writings and cannot be run; extract first.");
        }
        for (const camel::runtime::GCGraph *callee : program.dependencies(*graph)) {
            if (callee != nullptr && seen.insert(callee->id()).second) {
                pending.push_back(callee);
            }
        }
    }
}

} // namespace

namespace camel::execute {

const camel::runtime::Program &RunPrograms::of(const camel::runtime::GCGraph *graph) const {
    if (main_ != nullptr && main_->contains(graph)) {
        return *main_;
    }
    throw std::logic_error("A graph being run belongs to no program the run was started with.");
}

void RunPrograms::begin(
    camel::core::context::Context &context, const camel::runtime::Program *main) {
    beginAt(context, main, main != nullptr ? main->root() : nullptr);
}

void RunPrograms::beginAt(
    camel::core::context::Context &context, const camel::runtime::Program *main,
    const camel::runtime::GCGraph *entry) {
    end();
    if (main != nullptr) {
        checkRunnable(*main, entry);
    }
    std::lock_guard lock(mutex_);
    context_ = &context;
    main_    = main;
    // A new run: the graphs a bind remembered are this run's, and the ones from the last are going
    // back where a new graph can land (graph_runtime_support.cpp, `DirectInvokeBind`).
    directInvokeBindEpoch.fetch_add(1, std::memory_order_relaxed);
    context.enterRun();
    active_ = true;
    if (main != nullptr) {
        context.rootProgramForRun(main);
    }
}

void RunPrograms::end() {
    std::lock_guard lock(mutex_);
    if (context_ != nullptr) {
        if (main_ != nullptr) {
            context_->unrootProgramForRun(main_);
        }
        if (active_) {
            context_->leaveRun();
        }
    }
    active_ = false;
    main_    = nullptr;
    context_ = nullptr;
}

namespace {

using camel::runtime::gc_node_ref_t;

std::string formatRefList(std::span<const gc_node_ref_t> refs) {
    std::string out = "[";
    for (size_t i = 0; i < refs.size(); ++i) {
        if (i > 0) {
            out += ",";
        }
        out += std::to_string(refs[i]);
    }
    out += "]";
    return out;
}

std::string describeNode(const camel::runtime::GCGraph *graph, gc_node_ref_t ref) {
    const auto *node = graph->node(ref);
    if (!node) {
        return std::format("{}(null)", ref);
    }
    std::string extra;
    switch (graph->view().kindOf(ref)) {
    case camel::graph::NodeKind::Oper:
        extra = std::format(",op={}", graph->nodeBodyAs<camel::runtime::GCOperBody>(ref)->uri());
        break;
    case camel::graph::NodeKind::Func: {
        extra = std::format(",callee={}", camel::runtime::toText(graph->calleeIdOf(ref)));
    } break;
    default:
        break;
    }
    // The byte after `k=` is the trace's own column, compared line by line: it is the record's
    // stored number and not a question about the kind (the view has no number to answer it with),
    // so it stays a read of the payload's column, as the fvm's topology trace keeps its own.
    return std::format(
        "{}(k={}{} norm={} with={})",
        ref,
        static_cast<int>(node->kind),
        extra,
        formatRefList(graph->normInputsOf(ref)),
        formatRefList(graph->withInputsOf(ref)));
}

} // namespace

std::vector<ExecutionPredecessor>
executionPredecessorsOf(const camel::runtime::GCGraph &graph, gc_node_ref_t ref) {
    std::vector<ExecutionPredecessor> predecessors;
    const auto append = [&predecessors](gc_node_ref_t node, ExecutionPredecessor::Kind kind) {
        predecessors.push_back(ExecutionPredecessor{node, kind});
    };
    // The order the walk of computeExecutionOrder takes them in, which is also the order the plan
    // is laid out in: control inputs, then the data ports (normal role before context role,
    // docs/design/evaluation/evaluation.cn.md 2), then the statements of a sync chain, then what
    // only orders.
    for (gc_node_ref_t input : graph.normInputsOf(ref)) {
        append(input, ExecutionPredecessor::Kind::Data);
    }
    for (gc_node_ref_t input : graph.withInputsOf(ref)) {
        append(input, ExecutionPredecessor::Kind::Data);
    }
    // A sync edge carries "used" and an order at once (docs/design/evaluation/evaluation.cn.md 2):
    // the statement written before this one runs before it, exactly as a control input does.
    for (const gc_node_ref_t pred : graph.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
        append(pred, ExecutionPredecessor::Kind::Sync);
    }
    // An order edge only orders: neither end is made to run by it
    // (docs/design/evaluation/evaluation.cn.md 1).
    for (const gc_node_ref_t pred : graph.view().predecessors(ref, camel::graph::EdgeKind::Order)) {
        append(pred, ExecutionPredecessor::Kind::Order);
    }
    return predecessors;
}

std::vector<gc_node_ref_t> computeExecutionOrder(const camel::runtime::GCGraph *graph) {
    GUARD(graph != nullptr, "Runtime graph is null in execution topo construction.");
    GUARD(
        graph->hasNodePayload(),
        std::format("Runtime graph '{}' has no node payload.", graph->name()));

    std::vector<gc_node_ref_t> order;
    order.reserve(graph->nodeCount());
    std::unordered_map<gc_node_ref_t, uint8_t> state;
    state.reserve(graph->nodeCount());
    std::vector<gc_node_ref_t> stack;
    stack.reserve(graph->nodeCount());

    // Only what the exit depends on, and what the regions say runs, is laid out. A rewrite may
    // leave nodes nothing uses (the inner branch of an inlined callee whose result the caller's
    // body ignores); they still hang off live nodes as users. The branch handling below walks
    // users, so it has to know which of them are part of the execution.
    const gc_node_ref_t startRef = graph->exitNodeRef() != camel::runtime::kInvalidNodeRef
                                       ? graph->exitNodeRef()
                                       : graph->returnNodeRef();
    // Two sets, because the design keeps them apart (docs/design/graph-model/model.cn.md 6):
    //
    //   * `used` -- what the exit depends on. The walk from the exit along the edges that carry
    //     "used": data ports and sync edges. This is the set the region-result check below reads.
    //   * `live` -- what the execution holds. It starts as `used` and then takes the seed the
    //     design names: **the results of the regions**. A region runs because its owner runs, so
    //     its result is part of the execution whether or not anything downstream reads it.
    //
    // The members of a region are not seeds. They are the region's *range*: laid out below as the
    // arm's own piece because the arm runs, not because liveness reached them. Seeding them would
    // make the control edge from the branch to its arm the only reason an arm's statements are
    // laid out.
    std::vector<uint8_t> used(graph->nodeCount(), 0);
    std::vector<uint8_t> live(graph->nodeCount(), 0);
    const camel::runtime::ControlRegions seedRegions(*graph);
    const auto reachBack = [&](std::vector<gc_node_ref_t> &work, std::vector<uint8_t> &reached) {
        while (!work.empty()) {
            const gc_node_ref_t n = work.back();
            work.pop_back();
            if (!graph->containsNodeRef(n) || reached[n]) {
                continue;
            }
            reached[n] = 1;
            for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
                work.insert(work.end(), inputs.begin(), inputs.end());
            }
            // A sync edge carries "used" (docs/design/evaluation/evaluation.cn.md 2): the statement
            // written before this one in the same block is reachable exactly as a data port is.
            for (const gc_node_ref_t pred :
                 graph->view().predecessors(n, camel::graph::EdgeKind::Sync)) {
                work.push_back(pred);
            }
        }
    };
    // A passive debug observation: its result may be unused, but it still runs when its inputs
    // are already available and the region it stands in runs (design principles 3.1;
    // docs/design/evaluation/resources.cn.md 3). Its value is never the reason a computation runs.
    const auto isPassiveObservation = [&](gc_node_ref_t ref) {
        if (!graph->containsNodeRef(ref)) {
            return false;
        }
        if (!graph->view().isOperRecord(ref)) {
            return false;
        }
        return camel::core::OperatorTable::instance().isPassiveObservation(
            graph->view().operatorOf(ref));
    };
    {
        std::vector<gc_node_ref_t> fromExit{startRef};
        reachBack(fromExit, used);
        // A LOOP's `if` filter is read by the plan off its region, not through a With input, so
        // the walk from the exit does not reach it; yet only the rounds the filter keeps reach the
        // loop's value, so it is part of what the exit depends on. Seed such a result when its
        // owner is used, and repeat because a filter's value may read a loop the next seed reaches.
        for (bool grew = true; grew;) {
            grew = false;
            std::vector<gc_node_ref_t> filterSeeds;
            for (uint32_t r = 1; r < graph->regionCount(); ++r) {
                const camel::runtime::GCRegion *region = graph->region(r);
                if (region == nullptr || region->kind != camel::runtime::GCRegionKind::LoopFilter ||
                    region->result == camel::runtime::kInvalidNodeRef ||
                    !graph->containsNodeRef(region->result) || used[region->result]) {
                    continue;
                }
                const gc_node_ref_t owner = region->owner;
                if (owner == camel::runtime::kInvalidNodeRef || !graph->containsNodeRef(owner) ||
                    !used[owner]) {
                    continue;
                }
                filterSeeds.push_back(region->result);
            }
            if (!filterSeeds.empty()) {
                reachBack(filterSeeds, used);
                grew = true;
            }
        }
        live = used;
        // The writes a region owes are not seeded here: they reach the region's exit by the sync
        // edge laid when the graph was built (`Builder::layRegionWriteEdges`),
        // and the walk above follows sync edges like any other. What is
        // seeded below is only what the rule above names -- the results of the regions.
        // The seed is the region's result, and the rule above says why: a region runs because its
        // owner runs. So a region is seeded only once its owner is in the execution. Seeding every
        // region of the graph instead laid out the members of a region whose owner nothing reached,
        // and they ran with the ports the owner would have bound still empty: the body of a loop
        // that answers nothing ran before any round, and the element its round binds was read as a
        // null tuple (the member `h(x) = loop s = 0.0 for i in [1,2,3,4] do s + 2.0` transposes to).
        // The walk repeats because an owner may itself be a member of a region: what a
        // seed brings in can be the owner of another region.
        //
        // In `test/plans/feat/compile/transforms.plan.toml` no
        // entry needs more than one round -- a seeded result is one the exit walk already had, so
        // no seed brings in an owner the walk had not reached (the GUARD below is what keeps that
        // true: an owner in `used` with a result outside it is an error, not a seed). The
        // load-bearing half of this change is the owner-live condition, and this loop is defensive:
        // it is kept, and not deleted, so that a graph whose seed does bring in another region's
        // owner walks to the fixpoint instead of stopping one round short -- but it solves nothing
        // this tree can show today, and the count above is the reading, not a claim that it will
        // always be one.
        for (bool grew = true; grew;) {
            grew = false;
            std::vector<gc_node_ref_t> seeds;
            seeds.reserve(graph->regionCount());
            // Every control region in the walk order (position 0 is the body, which is not a
            // region).
            for (uint32_t at = 1; at < static_cast<uint32_t>(seedRegions.size()); ++at) {
                const camel::runtime::GCRegion *region = graph->region(seedRegions.regionAt(at));
                if (region == nullptr || region->result == camel::runtime::kInvalidNodeRef ||
                    !graph->containsNodeRef(region->result) || live[region->result]) {
                    continue;
                }
                // A passive observation is not a region result that makes its inputs run:
                // whether it runs is decided below from what the region already computes. Seeding
                // it here would pull its operand chain through the seed walk.
                if (isPassiveObservation(region->result)) {
                    continue;
                }
                const gc_node_ref_t owner = region->owner;
                if (owner == camel::runtime::kInvalidNodeRef || !graph->containsNodeRef(owner) ||
                    !live[owner]) {
                    continue;
                }
                if (region->kind == camel::runtime::GCRegionKind::JoinSegment) {
                    // A JOIN has no data edge to its segment: the activity reads the segment's
                    // result itself, so the exit walk cannot reach it. The owner is in the
                    // execution, and its segment runs because it does, so the result is used and
                    // its inputs are used too -- mark both, or the result is dropped from the
                    // order and the join has nothing to deliver.
                    std::vector<gc_node_ref_t> joinResult{region->result};
                    reachBack(joinResult, used);
                    joinResult = {region->result};
                    reachBack(joinResult, live);
                }
                seeds.push_back(region->result);
            }
            if (!seeds.empty()) {
                reachBack(seeds, live);
                grew = true;
            }
        }
    }

    // A region that yields a value yields it to the node that reads it -- the owner of the region
    // -- and an owner the exit depends on is one whose reads the exit depends on. So the walk from
    // the exit has to have reached the result of every such region. A rewrite that drops the link
    // from a region result leaves the region computing a value nothing takes: the work is still
    // done, the value is thrown away, and nothing in the graph says so.
    //
    // The check reads `used`, not `live`: the region's result is now a seed of `live`, so asking
    // `live` here would answer itself and the sentence below would never fire.
    for (uint32_t r = 1; r < graph->regionCount(); ++r) {
        const camel::runtime::GCRegion *region = graph->region(r);
        if (region == nullptr || region->result == camel::runtime::kInvalidNodeRef) {
            continue;
        }
        // A passive observation may be the region's result without its value being demanded:
        // the region still exists for what its owner runs for, and the observation runs only if
        // its input is already available. Its lack of a use is not a dropped link.
        if (isPassiveObservation(region->result)) {
            continue;
        }
        const gc_node_ref_t owner = region->owner;
        if (owner == camel::runtime::kInvalidNodeRef || !graph->containsNodeRef(owner) ||
            !used[owner]) {
            continue;
        }
        GUARD(
            graph->containsNodeRef(region->result) && used[region->result],
            std::format(
                "Region {} yields node {} and its owner {} is in the execution, but that node is "
                "not: the value the region makes is read by nothing the exit depends on.",
                r,
                region->result,
                owner));
    }

    // The members of each arm region, nested branches included: the nodes whose control region lies
    // in a region are one range of the nodes sorted by the walk position of their control region
    // (in node order within a position). The range is read from membership, not from liveness: an
    // arm's range is the members of its region (docs/design/graph-model/model.cn.md 6), so a member
    // belongs to the piece its region is laid out as even when nothing reached it.
    const camel::runtime::ControlRegions regions(*graph);
    const auto isMember = [&](gc_node_ref_t n) {
        return graph->containsNodeRef(n) && graph->node(n) != nullptr && regions.controlOf(n) != 0;
    };
    std::vector<gc_node_ref_t> grouped;
    std::vector<uint32_t> groupStart;
    if (regions.any()) {
        groupStart.assign(regions.size() + 1, 0);
        for (gc_node_ref_t n = 0; n < live.size(); ++n) {
            if (isMember(n)) {
                ++groupStart[regions.tin(regions.controlOf(n)) + 1];
            }
        }
        for (size_t i = 1; i < groupStart.size(); ++i) {
            groupStart[i] += groupStart[i - 1];
        }
        grouped.resize(groupStart.back());
        std::vector<uint32_t> fill(groupStart.begin(), groupStart.end() - 1);
        for (gc_node_ref_t n = 0; n < live.size(); ++n) {
            if (isMember(n)) {
                grouped[fill[regions.tin(regions.controlOf(n))]++] = n;
            }
        }
    }
    const auto subtreeOf = [&](uint32_t region) {
        return std::span<const gc_node_ref_t>(grouped).subspan(
            groupStart[regions.tin(region)],
            groupStart[regions.last(region) + 1] - groupStart[regions.tin(region)]);
    };
    const auto ownOf = [&](uint32_t region) {
        return std::span<const gc_node_ref_t>(grouped).subspan(
            groupStart[regions.tin(region)],
            groupStart[regions.tin(region) + 1] - groupStart[regions.tin(region)]);
    };

    // The branch a node belongs to: the node is a PICK, or a member of one of its arms. Anything
    // else belongs to no branch and gets kInvalidNodeRef.
    const auto branchPieceOf = [&](gc_node_ref_t index) -> gc_node_ref_t {
        const auto *node = graph->node(index);
        if (node == nullptr) {
            return camel::runtime::kInvalidNodeRef;
        }
        gc_node_ref_t pick = camel::runtime::kInvalidNodeRef;
        if (graph->view().isBranchValue(index)) {
            pick = index;
        } else if (const uint32_t control = regions.controlOf(index); control != 0) {
            const camel::runtime::GCRegion *region = graph->region(control);
            if (region != nullptr && region->kind == camel::runtime::GCRegionKind::Arm) {
                pick = region->owner;
            }
        }
        return pick;
    };

    // The repetition a node belongs to: the node is a LOOP or an EACH, or a member of one of its
    // regions. Anything else belongs to no repetition and gets kInvalidNodeRef. `Annotate` kinds
    // are looked through by `regions.controlOf`, so a member of a loop that sits in an annotate
    // region answers with the loop, not with the annotate region.
    const auto repetitionPieceOf = [&](gc_node_ref_t index) -> gc_node_ref_t {
        const auto *node = graph->node(index);
        if (node == nullptr) {
            return camel::runtime::kInvalidNodeRef;
        }
        switch (graph->view().kindOf(index)) {
        case camel::graph::NodeKind::Loop:
        case camel::graph::NodeKind::Each:
        case camel::graph::NodeKind::Join:
            return index;
        default:
            break;
        }
        const uint32_t control = regions.controlOf(index);
        if (control == 0) {
            return camel::runtime::kInvalidNodeRef;
        }
        const camel::runtime::GCRegion *region = graph->region(control);
        if (region == nullptr) {
            return camel::runtime::kInvalidNodeRef;
        }
        const bool inRepetition = camel::runtime::isRepetitionRegionKind(region->kind) ||
                                  region->kind == camel::runtime::GCRegionKind::JoinSegment;
        return inRepetition ? region->owner : camel::runtime::kInvalidNodeRef;
    };

    // ---- Passive observations: what the layout already holds, and what to leave out ----------
    //
    // A passive observation runs only when its value inputs are already computed and the region it
    // stands in already runs; it never forces either (design principles 3.1;
    // docs/design/evaluation/resources.cn.md 3). `base` is the set the layout would hold without
    // any passive observation contributing a root: what the exit, the used walk, the region results
    // and the members of regions whose owners are in the layout bring in, with the operands those
    // nodes read. A passive node enters `base` only when something already in it reads the node's
    // value.
    std::vector<uint8_t> base(graph->nodeCount(), 0);
    std::vector<gc_node_ref_t> baseWork;
    const auto addBase = [&](gc_node_ref_t ref) {
        if (ref == camel::runtime::kInvalidNodeRef || !graph->containsNodeRef(ref) ||
            base[ref] != 0) {
            return;
        }
        if (!graph->view().contains(ref)) {
            return;
        }
        base[ref] = 1;
        baseWork.push_back(ref);
    };
    addBase(startRef);
    for (gc_node_ref_t n = 0; n < static_cast<gc_node_ref_t>(graph->nodeCount()); ++n) {
        if (graph->node(n) == nullptr) {
            continue;
        }
        const camel::graph::NodeKind kind = graph->view().kindOf(n);
        if (live[n] != 0 || kind == camel::graph::NodeKind::Data ||
            kind == camel::graph::NodeKind::Port) {
            addBase(n);
        }
    }
    std::vector<uint8_t> regionExpanded(graph->regionCount(), 0);
    size_t processedBase = 0;
    for (bool grew = true; grew;) {
        const size_t before = baseWork.size();
        for (uint32_t r = 1; r < graph->regionCount(); ++r) {
            if (regionExpanded[r] != 0) {
                continue;
            }
            const camel::runtime::GCRegion *region = graph->region(r);
            if (region == nullptr || region->owner == camel::runtime::kInvalidNodeRef ||
                region->owner >= base.size() || base[region->owner] == 0) {
                continue;
            }
            regionExpanded[r] = 1;
            for (gc_node_ref_t n : subtreeOf(r)) {
                // A passive observation is not a member the region makes run; it is added only
                // when a node that is in the layout reads it.
                if (!isPassiveObservation(n)) {
                    addBase(n);
                }
            }
        }
        for (; processedBase < baseWork.size(); ++processedBase) {
            const gc_node_ref_t n = baseWork[processedBase];
            for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
                for (gc_node_ref_t input : inputs) {
                    addBase(input);
                }
            }
            for (const gc_node_ref_t pred :
                 graph->view().predecessors(n, camel::graph::EdgeKind::Sync)) {
                addBase(pred);
            }
            // A branch member a walk asks for brings its branch with it; a repetition member
            // brings its owner only when the repetition already runs (the same rules as visit).
            const gc_node_ref_t branch = branchPieceOf(n);
            if (branch != camel::runtime::kInvalidNodeRef && branch != n) {
                addBase(branch);
            }
            const gc_node_ref_t repetition = repetitionPieceOf(n);
            if (repetition != camel::runtime::kInvalidNodeRef && repetition != n &&
                repetition < live.size() && live[repetition] != 0) {
                addBase(repetition);
            }
        }
        grew = baseWork.size() != before;
    }
    // A passive node in `base` is read by something the layout already holds, so its value is
    // demanded and it runs normally. The others become active only where their region already
    // runs and every value input is already in `base`: the observation itself adds no input to the
    // layout, and a chain of observations becomes active in value order.
    std::vector<uint8_t> activeObservation(graph->nodeCount(), 0);
    for (gc_node_ref_t n = 0; n < static_cast<gc_node_ref_t>(graph->nodeCount()); ++n) {
        if (base[n] != 0 && isPassiveObservation(n)) {
            activeObservation[n] = 1;
        }
    }
    for (bool activated = true; activated;) {
        activated = false;
        for (gc_node_ref_t n = 0; n < static_cast<gc_node_ref_t>(graph->nodeCount()); ++n) {
            if (base[n] != 0 || !isPassiveObservation(n)) {
                continue;
            }
            const uint32_t control = regions.controlOf(n);
            bool regionRuns        = control == 0;
            if (!regionRuns) {
                const camel::runtime::GCRegion *region = graph->region(control);
                regionRuns = region != nullptr &&
                             region->owner != camel::runtime::kInvalidNodeRef &&
                             region->owner < base.size() && base[region->owner] != 0;
            }
            if (!regionRuns) {
                continue;
            }
            bool inputsAvailable = true;
            for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
                for (gc_node_ref_t input : inputs) {
                    if (input != camel::runtime::kInvalidNodeRef && graph->containsNodeRef(input) &&
                        base[input] == 0) {
                        inputsAvailable = false;
                    }
                }
            }
            if (!inputsAvailable) {
                continue;
            }
            activeObservation[n] = 1;
            addBase(n);
            activated = true;
        }
    }
    for (gc_node_ref_t n = 0; n < static_cast<gc_node_ref_t>(graph->nodeCount()); ++n) {
        if (activeObservation[n] != 0) {
            live[n] = 1;
        }
    }
    // An inactive observation is left out of the layout together with the part of its operand
    // chain that nothing in `base` holds. The graph keeps them for encoding; only the visit skips
    // them. An input that is in `base` is computed for another reason and stays.
    std::vector<uint8_t> retained(graph->nodeCount(), 0);
    std::vector<gc_node_ref_t> retainedWork;
    const auto retain = [&](gc_node_ref_t ref) {
        if (ref == camel::runtime::kInvalidNodeRef || !graph->containsNodeRef(ref) ||
            ref >= base.size() || base[ref] != 0 || retained[ref] != 0) {
            return;
        }
        retained[ref] = 1;
        retainedWork.push_back(ref);
    };
    for (gc_node_ref_t n = 0; n < static_cast<gc_node_ref_t>(graph->nodeCount()); ++n) {
        if (isPassiveObservation(n) && activeObservation[n] == 0) {
            retain(n);
        }
    }
    while (!retainedWork.empty()) {
        const gc_node_ref_t n = retainedWork.back();
        retainedWork.pop_back();
        for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
            for (gc_node_ref_t input : inputs) {
                retain(input);
            }
        }
    }

    // The owner of a region (a PICK or a LOOP) takes the wait an order edge brings into it, so its
    // live order predecessors outside the region are laid out before it. One rule for both owners;
    // `inside` says which nodes are the region's own.
    const auto liveOrderPredsOutside = [&](gc_node_ref_t owner, const auto &inside) {
        std::vector<gc_node_ref_t> preds;
        for (const gc_node_ref_t pred :
             graph->view().predecessors(owner, camel::graph::EdgeKind::Order)) {
            if (pred < live.size() && live[pred] != 0 && !inside(pred)) {
                preds.push_back(pred);
            }
        }
        return preds;
    };
    std::function<void(gc_node_ref_t)> visit = [&](gc_node_ref_t index) {
        if (!graph->containsNodeRef(index) || retained[index] != 0) {
            return;
        }
        // A branch is one piece: the head of the PICK, the arms its regions hold, and the PICK
        // again where the arms meet (it takes the place of the merge). A back end jumps into an
        // arm at the entry the plan gives it and lands on the merge at the end, so both ends have
        // to be in the plan whenever the branch is -- an arm with no member of its own has its
        // range fall back to the merge (BranchArmEntries), and a merge nothing
        // reads is in the plan because the branch it closes is. Nothing reaches the two by an edge
        // (docs/design/graph-model/model.cn.md 6), so the piece is laid out as a whole here:
        // whoever asks for the PICK, for its merge or for a member of one of its arms gets all of
        // it.
        if (const gc_node_ref_t piece = branchPieceOf(index);
            piece != camel::runtime::kInvalidNodeRef && piece != index && state[piece] == 0) {
            visit(piece);
            if (state[index] == 2) {
                return;
            }
        }
        // A repetition is one piece for a reason the branch rule above does not cover: no edge
        // orders a node of a loop against the other nodes of the same loop, so one member can be
        // reached from outside the repetition -- by the write a statement after the loop owes its
        // region, by the value the exit takes from what a round made, by an order edge from the
        // statement written next. Laid out there, that member stood alone where its reader was, and
        // the loop's own inputs followed it: its sequence and its first state, and the port its
        // rounds are counted in, which is a with input of the node and no node of a region. The
        // port then stood between the loop's nodes and the loop, and the plan refused a loop whose
        // nodes are not one contiguous range in the execution order (ExecPlan's loop tables): a
        // round begins at the first of the loop's nodes and the node ends it, so anything else in
        // between runs as part of every round.
        //
        // So whoever asks for a member gets the whole repetition, the way a branch hands out its
        // arms: the owner is laid out first, the member asked for is laid out inside it, and what
        // the owner lays out is the one range the plan is about. The owner reads what its regions
        // read from outside first (the LOOP and EACH cases below), so nothing of another piece
        // lands between the range and the node that ends a round. The owner is laid out only where
        // the execution holds it: a member a rewrite left with a reader outside its region does not
        // make the repetition run, and `live` is what the walk holds -- the owner is in it whenever
        // something reads what the repetition answers.
        if (const gc_node_ref_t piece = repetitionPieceOf(index);
            piece != camel::runtime::kInvalidNodeRef && piece != index && state[piece] == 0 &&
            piece < live.size() && live[piece] != 0) {
            visit(piece);
            if (state[index] == 2) {
                return;
            }
        }
        if (state[index] == 2) {
            return;
        }
        if (state[index] == 1) {
            const auto *cycleNode = graph->node(index);
            std::string stackDump;
            std::string detailDump;
            for (gc_node_ref_t ref : stack) {
                if (!stackDump.empty()) {
                    stackDump += " -> ";
                }
                stackDump += std::to_string(ref);
                if (const auto *node = graph->node(ref); node != nullptr) {
                    if (!detailDump.empty()) {
                        detailDump += " | ";
                    }
                    detailDump += describeNode(graph, ref);
                }
            }
            if (!stackDump.empty()) {
                stackDump += " -> ";
            }
            stackDump += std::to_string(index);
            // `kind=` prints the record's stored number, the column a cycle report has always
            // carried; it is not a question the view answers (it has no number for a kind).
            throw std::runtime_error(
                std::format(
                    "Cycle detected while building runtime execution topo in graph '{}' at node "
                    "ref {}. kind={} normInputs={} withInputs={} stack=[{}] "
                    "details=[{}].",
                    graph->name(),
                    index,
                    cycleNode ? static_cast<int>(cycleNode->kind) : -1,
                    cycleNode ? graph->normInputsOf(index).size() : 0,
                    cycleNode ? graph->withInputsOf(index).size() : 0,
                    stackDump,
                    detailDump));
        }
        state[index] = 1;
        stack.push_back(index);

        // Schedulers run a taken arm as the range of its region and skip everything else between
        // the PICK and its merge, so each arm is laid out as one piece, one after the other, and
        // what an arm reads from outside the branch comes before the PICK: it runs whether the
        // arm is taken or not.
        if (graph->view().isBranchValue(index)) {
            const gc_node_ref_t pick = index;
            const auto arms          = regions.armsOf(pick);
            for (uint32_t arm : arms) {
                if (arm == 0) {
                    continue;
                }
                for (gc_node_ref_t n : subtreeOf(arm)) {
                    for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
                        for (gc_node_ref_t input : inputs) {
                            if (input != pick && !regions.inBranch(input, pick)) {
                                visit(input);
                            }
                        }
                    }
                }
            }
            // The statement written directly before the branch is a statement of the block too, so
            // it is laid out before the arms (docs/design/graph-model/model.cn.md 5.3).
            for (const gc_node_ref_t pred :
                 graph->view().predecessors(index, camel::graph::EdgeKind::Sync)) {
                if (!regions.inBranch(pred, pick)) {
                    visit(pred);
                }
            }
            for (gc_node_ref_t pred : liveOrderPredsOutside(index, [&](gc_node_ref_t n) {
                     return regions.inBranch(n, pick);
                 })) {
                visit(pred);
            }
            // The selector and the values the cases compare with, then a value an arm gives that
            // is computed outside the branch: all of them are computed before the branch starts.
            const auto normals = graph->normInputsOf(index);
            if (!normals.empty()) {
                visit(normals.front());
            }
            for (gc_node_ref_t input : graph->withInputsOf(index)) {
                visit(input);
            }
            for (size_t k = 1; k < normals.size(); ++k) {
                if (!regions.inBranch(normals[k], pick)) {
                    visit(normals[k]);
                }
            }
            // Where the arm is chosen: the branch is in the order here, ahead of its arms, and
            // again where the arms meet (below, with every other node).
            order.push_back(index);
            for (size_t k = 0; k < arms.size(); ++k) {
                if (arms[k] == 0) {
                    continue;
                }
                if (k + 1 < normals.size() && regions.inBranch(normals[k + 1], pick)) {
                    visit(normals[k + 1]);
                }
                // The nodes of the arm itself first, then those of the branches inside it.
                for (gc_node_ref_t n : ownOf(arms[k])) {
                    visit(n);
                }
                for (gc_node_ref_t n : subtreeOf(arms[k])) {
                    visit(n);
                }
            }
        }

        // A loop is laid out as one piece too: what its regions read from outside, the first
        // values of its state, then the nodes of the condition, then those of the body, then the
        // LOOP node, which ends a round.
        if (graph->view().kindOf(index) == camel::graph::NodeKind::Loop) {
            const auto loopParts = regions.loopPartsOf(index);
            // A loop is laid out as the condition, the filter and the body: the filter sits
            // between the condition and the body, and is part of the loop's range.
            const std::array<uint32_t, 3> parts{
                loopParts[0],
                regions.loopFilterOf(index),
                loopParts[1]};
            const auto inLoop = [&](gc_node_ref_t input) {
                const uint32_t control = regions.controlOf(input);
                for (uint32_t part : parts) {
                    if (part != 0 && regions.within(control, part)) {
                        return true;
                    }
                }
                return false;
            };
            for (uint32_t part : parts) {
                if (part == 0) {
                    continue;
                }
                for (gc_node_ref_t n : subtreeOf(part)) {
                    for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
                        for (gc_node_ref_t input : inputs) {
                            if (!inLoop(input)) {
                                visit(input);
                            }
                        }
                    }
                }
            }
            // A member is laid out by the walk of its predecessors as well, and the edges that
            // order it after a node outside the region do not make that node a member: the sync
            // edge to the statement written before it in the same block, and an order edge. A node
            // a member runs after has to run before it, so it runs before the first round: laid out
            // behind the member instead, it would stand between the loop's nodes and the LOOP node,
            // and the plan refuses a loop whose nodes are not one range (ExecPlan's loop tables).
            // The data ports above are the third kind and are read there. `runsAfterOf` is the one
            // that says which two kinds order a node; the walk's own rule still decides whether the
            // node it names runs at all, so only a node the layout holds is visited.
            for (uint32_t part : parts) {
                if (part == 0) {
                    continue;
                }
                for (gc_node_ref_t n : subtreeOf(part)) {
                    for (const gc_node_ref_t pred : graph->runsAfterOf(n)) {
                        if (!inLoop(pred) && pred < live.size() && live[pred] != 0) {
                            visit(pred);
                        }
                    }
                }
            }
            // What a part ends with (the last write it makes) is ordered by the region.
            // The statement written directly before the loop is one of the block's statements, and
            // the loop reads it from outside: it belongs before the first round, not after it.
            for (const gc_node_ref_t pred :
                 graph->view().predecessors(index, camel::graph::EdgeKind::Sync)) {
                if (!inLoop(pred)) {
                    visit(pred);
                }
            }
            // An order edge into the loop is a wait the loop itself carries: a splice writes the
            // call's predecessors on a body whose entry root is a loop, and the rule is that the
            // owner of a region takes the incoming wait (draft_inline.cpp, addSpliceOrderEdges).
            // It runs before the loop's first round, exactly as the statement above does. Left to
            // the walk below, which visits what only orders *after* the piece, it landed between
            // the body's range and the LOOP, and buildLoopTables requires that range to end at the
            // LOOP: an inlined body that starts with a loop aborted the plan with "The nodes of a
            // loop are not one range in the execution order", and a release build, which compiles
            // that check out, ran the loop table it would have stopped.
            for (gc_node_ref_t pred : liveOrderPredsOutside(index, inLoop)) {
                visit(pred);
            }
            for (gc_node_ref_t input : graph->normInputsOf(index)) {
                visit(input);
            }
            for (gc_node_ref_t input : graph->withInputsOf(index)) {
                if (!inLoop(input)) {
                    visit(input);
                }
            }
            for (uint32_t part : parts) {
                if (part == 0) {
                    continue;
                }
                for (gc_node_ref_t n : ownOf(part)) {
                    visit(n);
                }
                for (gc_node_ref_t n : subtreeOf(part)) {
                    visit(n);
                }
            }
        }

        // An EACH is one piece for the same reason: its condition's, key's and body's nodes are
        // one range ending at the node (buildExecPlan requires that range), so what any of those
        // regions reads from outside -- and the round port, which is the node's with input and no
        // node of a region -- is laid out before the range, never between the range and the node.
        // The condition's and key's nodes come first: a round runs the `if` before the body it
        // decides on, and the plan's Test fires where those nodes have run
        // (ExecLoop::condEnd); a keyed EACH reads its key in that same place.
        if (graph->view().kindOf(index) == camel::graph::NodeKind::Each) {
            const uint32_t body = regions.eachBodyOf(index);
            const uint32_t cond = regions.eachCondOf(index);
            // Each key region is part of the piece too: a keyed EACH's plan range covers the
            // condition, the keys and the body in one unbroken span. Without the keys here their
            // nodes are laid out as ordinary With inputs after the round port, and the round port
            // (no node of any region) stands inside the range the plan refuses.
            std::vector<uint32_t> parts;
            if (cond != 0) {
                parts.push_back(cond);
            }
            for (const uint32_t region : graph->view().regionsOwnedBy(index)) {
                if (region != 0 && region != cond && region != body) {
                    const camel::runtime::GCRegion *part = graph->region(region);
                    if (part != nullptr && part->kind == camel::runtime::GCRegionKind::EachKey) {
                        parts.push_back(region);
                    }
                }
            }
            if (body != 0) {
                parts.push_back(body);
            }
            const auto inPart = [&](gc_node_ref_t input) {
                const uint32_t control = regions.controlOf(input);
                for (const uint32_t part : parts) {
                    if (part != 0 && regions.within(control, part)) {
                        return true;
                    }
                }
                return false;
            };
            for (const uint32_t part : parts) {
                if (part == 0) {
                    continue;
                }
                for (gc_node_ref_t n : subtreeOf(part)) {
                    for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
                        for (gc_node_ref_t input : inputs) {
                            if (!inPart(input)) {
                                visit(input);
                            }
                        }
                    }
                }
            }
            // The same for the edges that order a member after a node of somebody else without
            // making it a member, for the reason the LOOP case above writes out: a node a member
            // runs after runs before the range the EACH's part is laid out as, and only a node the
            // layout holds is visited.
            for (const uint32_t part : parts) {
                if (part == 0) {
                    continue;
                }
                for (gc_node_ref_t n : subtreeOf(part)) {
                    for (const gc_node_ref_t pred : graph->runsAfterOf(n)) {
                        if (!inPart(pred) && pred < live.size() && live[pred] != 0) {
                            visit(pred);
                        }
                    }
                }
            }
            for (const gc_node_ref_t pred :
                 graph->view().predecessors(index, camel::graph::EdgeKind::Sync)) {
                if (!inPart(pred)) {
                    visit(pred);
                }
            }
            // An order edge into the EACH is a wait the EACH carries, as the LOOP case above
            // reads it: what it orders outside the condition and body runs before the range the
            // two are laid out as, never between that range and the EACH node.
            for (gc_node_ref_t pred : liveOrderPredsOutside(index, inPart)) {
                visit(pred);
            }
            for (gc_node_ref_t input : graph->normInputsOf(index)) {
                visit(input);
            }
            for (gc_node_ref_t input : graph->withInputsOf(index)) {
                if (!inPart(input)) {
                    visit(input);
                }
            }
            for (const uint32_t part : parts) {
                if (part == 0) {
                    continue;
                }
                for (gc_node_ref_t n : ownOf(part)) {
                    visit(n);
                }
                for (gc_node_ref_t n : subtreeOf(part)) {
                    visit(n);
                }
            }
        }

        // A JOIN is one piece for the same reason: its segments are its nodes, in the order of
        // their indices, and the JOIN node follows them. What a segment reads from outside -- and
        // what orders it after a node that is not a member -- is laid out before the first segment,
        // so nothing of another piece stands between the segments and the node.
        if (graph->view().kindOf(index) == camel::graph::NodeKind::Join) {
            const std::vector<uint32_t> segments = graph->view().regionsOwnedBy(index);
            const auto inJoin                    = [&](gc_node_ref_t input) {
                const uint32_t control = regions.controlOf(input);
                for (uint32_t segment : segments) {
                    if (segment != 0 && regions.within(control, segment)) {
                        return true;
                    }
                }
                return false;
            };
            for (uint32_t segment : segments) {
                if (segment == 0) {
                    continue;
                }
                for (gc_node_ref_t n : subtreeOf(segment)) {
                    for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
                        for (gc_node_ref_t input : inputs) {
                            if (!inJoin(input)) {
                                visit(input);
                            }
                        }
                    }
                }
            }
            for (uint32_t segment : segments) {
                if (segment == 0) {
                    continue;
                }
                for (gc_node_ref_t n : subtreeOf(segment)) {
                    for (const gc_node_ref_t pred : graph->runsAfterOf(n)) {
                        if (!inJoin(pred) && pred < live.size() && live[pred] != 0) {
                            visit(pred);
                        }
                    }
                }
            }
            for (const gc_node_ref_t pred :
                 graph->view().predecessors(index, camel::graph::EdgeKind::Sync)) {
                if (!inJoin(pred)) {
                    visit(pred);
                }
            }
            for (gc_node_ref_t pred : liveOrderPredsOutside(index, inJoin)) {
                visit(pred);
            }
            for (uint32_t segment : segments) {
                if (segment == 0) {
                    continue;
                }
                for (gc_node_ref_t n : ownOf(segment)) {
                    visit(n);
                }
                for (gc_node_ref_t n : subtreeOf(segment)) {
                    visit(n);
                }
            }
        }

        // Everything that orders another node after this one, read from the one function that
        // says what it is (executionPredecessorsOf): the control inputs, the data ports, the
        // statement a sync edge writes before this one -- which is live whenever the node is, the
        // liveness walk above following it -- and the order edges.
        //
        // An order edge orders two nodes that both run; it does not make either of them run
        // (docs/design/evaluation/evaluation.cn.md 2 and 2; design principles 3.1: a node runs iff
        // a node of its region that runs uses it). A predecessor that the layout does not hold
        // anyway is a node nothing reaches, so its order says nothing and is not visited: no other
        // edge is followed from it. Region membership decides *when* a node runs, never *whether*
        // -- it is read above, to lay the plan out arm by arm, and it does not seed this walk.
        for (const ExecutionPredecessor &predecessor : executionPredecessorsOf(*graph, index)) {
            const bool onlyOrders = predecessor.kind == ExecutionPredecessor::Kind::Order;
            if (onlyOrders && (predecessor.node >= live.size() || live[predecessor.node] == 0)) {
                continue;
            }
            visit(predecessor.node);
        }

        state[index] = 2;
        stack.pop_back();
        order.push_back(index);
    };

    // Execution reachability must start from the control-complete exit when it
    // exists. For sync/effectful graphs the returned value is often forwarded
    // from a trailing GATE whose norm input is the value and whose ctrl input
    // encodes the side-effect chain. Starting from returnNodeRef alone drops
    // that control suffix and causes schedulers to compile only the returned
    // constant while silently skipping the observable work.
    // The program's value is not a statement. The exit forwards the value the last statement makes,
    // and the writes it waits for arrive through a gate, so a walk from the exit alone reaches that
    // value -- and everything the last statements read -- before it reaches the block itself. Laid
    // out that way, a value written beside one statement and used by a later one comes out ahead of
    // every effect of the block: a reader asking what has run at a position finds the value ready
    // with no statement that makes it, the declaration lifted above its use. So the skeleton is
    // laid out first -- the statements of the block in the order they are written, found by
    // following the exit down to the sync chain and that chain back to its first statement -- and
    // the value chains follow it by the walk below, each just before the statement that reads it.
    // The edges are read through executionPredecessorsOf, the one place in this file that asks the
    // graph for them: a walk of its own would be a second reading of the same edge kinds.
    const auto waitsOf = [graph](gc_node_ref_t ref) {
        std::vector<gc_node_ref_t> waits;
        for (const ExecutionPredecessor &pred : executionPredecessorsOf(*graph, ref)) {
            if (pred.kind == ExecutionPredecessor::Kind::Sync) {
                waits.push_back(pred.node);
            }
        }
        return waits;
    };
    if (startRef != camel::runtime::kInvalidNodeRef) {
        std::vector<gc_node_ref_t> skeleton;
        std::vector<uint8_t> onSkeleton(graph->nodeCount(), 0);
        gc_node_ref_t at = startRef;
        for (size_t step = 0; at != camel::runtime::kInvalidNodeRef && step < graph->nodeCount();
             ++step) {
            const std::vector<gc_node_ref_t> waits = waitsOf(at);
            if (!waits.empty()) {
                // The block's own order: each statement's sync input is the statement written
                // before it (docs/design/evaluation/evaluation.cn.md 2), so the chain ends at the
                // block's first statement. What the exit waits on is a statement of the block only
                // when that statement has one written before it: a wait nothing of the block
                // precedes is the region exit's use of the write it owes, which says the write
                // finishes before the exit and nothing about the block's other statements (design
                // principles 3.4, 11.1). Laid out by that wait, a block of statements that run in
                // the order of their dependencies comes out in written order instead, and one value
                // written beside a statement jumps ahead of the statements it is used after.
                const gc_node_ref_t tail =
                    waits.size() == 1 ? waits.front() : camel::runtime::kInvalidNodeRef;
                if (tail == camel::runtime::kInvalidNodeRef || waitsOf(tail).empty()) {
                    break;
                }
                for (gc_node_ref_t n = tail;
                     n != camel::runtime::kInvalidNodeRef && onSkeleton[n] == 0;) {
                    onSkeleton[n] = 1;
                    skeleton.push_back(n);
                    const std::vector<gc_node_ref_t> before = waitsOf(n);
                    n = before.size() == 1 ? before.front() : camel::runtime::kInvalidNodeRef;
                }
                break;
            }
            // Above the block the exit forwards one thing at a time (the value, the gate that
            // carries the writes): a node with a single data input is on the way down, anything
            // else is not the skeleton and the walk stays as it was.
            std::vector<gc_node_ref_t> inputs;
            for (const ExecutionPredecessor &pred : executionPredecessorsOf(*graph, at)) {
                if (pred.kind == ExecutionPredecessor::Kind::Data) {
                    inputs.push_back(pred.node);
                }
            }
            if (inputs.size() != 1) {
                break;
            }
            at = inputs.front();
        }
        for (auto it = skeleton.rbegin(); it != skeleton.rend(); ++it) {
            visit(*it);
        }
        visit(startRef);
    }
    // What runs is what the exit reaches along the edges that carry "used" -- data ports and sync
    // edges -- and nothing else (design principles 3.1: a node executes iff a node that executes
    // uses it; 3.4: a sync block does not inherit inward, so a region's membership says *when* a
    // node of the region runs, never *whether* it runs). The region's result is part of the walk
    // above because a region that runs makes its value; its members are not, and seeding them here
    // would make a control edge from the branch the only reason an arm's statements are laid out.
    //
    // This sweep is the walk's last resort: it is what lays a node out when nothing the exit
    // depends on leads to it, and the case that makes it load-bearing is the effect nothing reads,
    // kept in the execution by the write it makes to a resource outside the program (3.1's other
    // root of a region, camel/runtime/region_roots.h; `println` in a function that is not `sync`,
    // whose exit is the value it returns and which therefore orders no statement after any other).
    //
    // Node order is all this sweep has, and it says nothing about regions: a member of a control
    // region laid out here lands wherever its node id puts it. That is not the order a round runs
    // the region in, and for a loop it is not one range at all -- `let n = loop k = 0 while k < 2
    // do { k + 1 }` followed by a statement has the condition's port and its `lt` in the regions
    // and the literal `2` it compares against in none, so node order interleaves `[port, 2, lt]`
    // and
    // `[port, 1, add]`, and ExecPlan's loop tables refuse the plan ("The nodes
    // of a loop are not one range in the execution order"). The owner lays its region out as one
    // range (the PICK and LOOP cases above), so a member waits for it: the owner is in `live`
    // whenever the seed reached the value the effect reads, and it is right here that the walk
    // would otherwise get ahead of it.
    for (gc_node_ref_t n = 0; n < live.size(); ++n) {
        if (!live[n] || state[n] == 2) {
            continue;
        }
        const uint32_t control = seedRegions.controlOf(n);
        if (control != 0) {
            const camel::runtime::GCRegion *region = graph->region(control);
            const gc_node_ref_t owner =
                region != nullptr ? region->owner : camel::runtime::kInvalidNodeRef;
            if (owner != camel::runtime::kInvalidNodeRef && owner < live.size() &&
                live[owner] != 0 && state[owner] != 2) {
                continue;
            }
        }
        visit(n);
    }
    // A member the owner's visit did not reach -- an owner the execution does not hold, or a region
    // whose membership the piece did not cover -- is still laid out rather than dropped: a node the
    // walk holds runs, and losing it would silently drop the work it does.
    for (gc_node_ref_t n = 0; n < live.size(); ++n) {
        if (live[n] && state[n] != 2) {
            visit(n);
        }
    }
    return order;
}

gc_node_ref_t resolveRuntimeForwardedValueRef(camel::runtime::GCGraph *graph, gc_node_ref_t ref) {
    GUARD(graph != nullptr, "Runtime forwarded-value resolution requires a graph.");

    // The walk is `camel/runtime/graph.h#valueBehindGates`: a gate hands on its **first** ordinary
    // input (design principles 3.1) and the inputs after it are the reads the region's writes are
    // held by. Reading the inputs again here is what made a body returning `x + 1` hand on the
    // value of its last write instead (`test/cases/compile/diag_json/dropped_effects_forward.cml`),
    // and a second copy of the reading is what drifts from the one every other walker of a graph
    // asks
    // (`camel::runtime::resolveRuntimeTailValueRef` asks it already).
    return camel::runtime::valueBehindGates(*graph, ref);
}

bool runtimeNodeOutputsContain(
    const camel::runtime::GCGraph *graph, gc_node_ref_t nodeRef, gc_node_ref_t targetRef) {
    if (!graph || targetRef == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    auto contains = [targetRef](std::span<const gc_node_ref_t> refs) {
        return std::find(refs.begin(), refs.end(), targetRef) != refs.end();
    };
    return contains(graph->view().users(nodeRef, camel::graph::PortGroup::Normal)) ||
           contains(graph->view().users(nodeRef, camel::graph::PortGroup::Context));
}

bool runtimeArmEndsWithValue(
    camel::runtime::GCGraph *graph, gc_node_ref_t armTailRef, gc_node_ref_t valueRef) {
    GUARD(graph != nullptr, "Runtime arm-tail check requires a graph.");
    if (armTailRef == valueRef) {
        return true;
    }
    // What a node runs after: the values it reads and the statements it waits for. A forwarding
    // GATE that hands the arm's value on waits for the statements written after the value in the
    // arm, and those are the "something happens after the value" this check looks for.
    const auto inputsOf = [graph](gc_node_ref_t ref) {
        std::vector<gc_node_ref_t> inputs;
        for (const auto group : {graph->normInputsOf(ref), graph->withInputsOf(ref)}) {
            inputs.insert(inputs.end(), group.begin(), group.end());
        }
        for (const camel::graph::NodeRef pred :
             graph->view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
            inputs.push_back(pred);
        }
        return inputs;
    };
    // Whether `ref` runs after the value: the value is among its transitive inputs.
    std::unordered_map<gc_node_ref_t, bool> afterValue;
    const auto runsAfterValue = [&](gc_node_ref_t ref) {
        if (auto it = afterValue.find(ref); it != afterValue.end()) {
            return it->second;
        }
        std::unordered_set<gc_node_ref_t> seen{ref};
        std::vector<gc_node_ref_t> work{ref};
        bool found = false;
        while (!work.empty() && !found) {
            const gc_node_ref_t current = work.back();
            work.pop_back();
            for (gc_node_ref_t input : inputsOf(current)) {
                if (input == valueRef) {
                    found = true;
                } else if (seen.insert(input).second) {
                    work.push_back(input);
                }
            }
        }
        afterValue.emplace(ref, found);
        return found;
    };

    std::unordered_set<gc_node_ref_t> seen{armTailRef};
    std::vector<gc_node_ref_t> work{armTailRef};
    while (!work.empty()) {
        const gc_node_ref_t current = work.back();
        work.pop_back();
        const auto *node = graph->node(current);
        GUARD(node != nullptr, "Runtime arm-tail check resolved to null.");
        if (graph->view().kindOf(current) != camel::graph::NodeKind::Gate) {
            if (runsAfterValue(current)) {
                return false; // something other than forwarding happens after the value
            }
            continue;
        }
        for (gc_node_ref_t input : inputsOf(current)) {
            if (input != valueRef && seen.insert(input).second) {
                work.push_back(input);
            }
        }
    }
    return true;
}

std::vector<gc_node_ref_t>
collectRuntimeTailBranchArmValues(camel::runtime::GCGraph *graph, gc_node_ref_t tailBranchRef) {
    GUARD(graph != nullptr, "Runtime tail-branch collection requires a graph.");
    std::vector<gc_node_ref_t> values;
    std::vector<gc_node_ref_t> joins{tailBranchRef};
    const camel::runtime::ControlRegions regions(*graph);
    while (!joins.empty()) {
        const gc_node_ref_t joinRef = joins.back();
        joins.pop_back();
        const gc_node_ref_t branch = graph->view().branchOf(joinRef);
        for (gc_node_ref_t armRef : graph->view().armResultsOf(joinRef)) {
            const gc_node_ref_t value = resolveRuntimeForwardedValueRef(graph, armRef);
            const auto *node =
                value != camel::runtime::kInvalidNodeRef ? graph->node(value) : nullptr;
            if (!node || std::find(values.begin(), values.end(), value) != values.end()) {
                continue;
            }
            // A value computed outside the branch is not the arm's: a call there runs whichever
            // arm is taken.
            if (branch == camel::runtime::kInvalidNodeRef || !regions.inBranch(value, branch)) {
                continue;
            }
            // The arm does something after producing the value (an effect the forwarding
            // GATEs wait on): a call there is not a tail call, and a merge there is not in
            // tail position.
            if (!runtimeArmEndsWithValue(graph, armRef, value)) {
                continue;
            }
            values.push_back(value);
            if (graph->view().isBranchValue(value)) {
                joins.push_back(value);
            }
        }
    }
    return values;
}

bool hasOnlyTrivialRuntimeTailSuffixAfter(
    const camel::runtime::GCGraph *graph, std::span<const gc_node_ref_t> topoOrder,
    size_t anchorIndex) {
    GUARD(graph != nullptr, "Runtime tail-suffix check requires a graph.");
    for (size_t i = anchorIndex + 1; i < topoOrder.size(); ++i) {
        const auto *node = graph->node(topoOrder[i]);
        GUARD(node != nullptr, "Runtime tail-suffix lookup resolved to null.");
        if (graph->view().kindOf(topoOrder[i]) != camel::graph::NodeKind::Gate) {
            return false;
        }
    }
    return true;
}

RuntimeBranchArmRegion collectRuntimeBranchArmRegion(
    camel::runtime::GCGraph *graph, gc_node_ref_t pickIndex, size_t armIndex) {
    GUARD(graph != nullptr, "Runtime branch region collection requires a graph.");
    GUARD(graph->node(pickIndex) != nullptr, "Runtime PICK record is missing.");
    GUARD(
        graph->view().isBranchValue(pickIndex),
        "Runtime branch region collection requires a PICK node.");

    const camel::runtime::ControlRegions regions(*graph);
    const auto arms = regions.armsOf(pickIndex);
    GUARD(
        armIndex < arms.size() && arms[armIndex] != 0,
        std::format(
            "Graph '{}': arm {} of branch {} has no region.",
            graph->name(),
            armIndex,
            pickIndex));
    const uint32_t armRegion = arms[armIndex];
    const gc_node_ref_t branchValue = pickIndex;

    std::vector<uint8_t> member(graph->nodeCount(), 0);
    for (gc_node_ref_t n = 0; n < graph->nodeCount(); ++n) {
        if (!graph->containsNodeRef(n)) {
            continue;
        }
        member[n] = regions.within(regions.controlOf(n), armRegion);
    }
    const auto joinInputs = graph->view().armResultsOf(pickIndex);
    const camel::runtime::ExecPlan &plan = camel::runtime::execPlanAtVersion(*graph->frameLayout());
    RuntimeBranchArmRegion arm{
        .tailIndex =
            armIndex < joinInputs.size() ? joinInputs[armIndex] : graph->region(armRegion)->result,
        .joinIndex   = branchValue,
        .topoIndices = {},
        .positions   = {},
    };
    // In the order the nodes depend on one another: from the tail, then the nodes nothing in the
    // arm depends on (effects).
    std::vector<uint8_t> visited(graph->nodeCount(), 0);
    std::function<void(gc_node_ref_t)> visit = [&](gc_node_ref_t n) {
        if (n >= member.size() || !member[n] || visited[n]) {
            return;
        }
        visited[n] = 1;
        for (auto inputs : {graph->normInputsOf(n), graph->withInputsOf(n)}) {
            for (gc_node_ref_t input : inputs) {
                visit(input);
            }
        }
        arm.topoIndices.push_back(n);
        arm.positions.push_back(
            n < plan.topoIndexByRef.size() ? plan.topoIndexByRef[n]
                                           : camel::runtime::ExecPlan::kNotInPlan);
    };
    visit(arm.tailIndex);
    for (gc_node_ref_t n = 0; n < member.size(); ++n) {
        visit(n);
    }
    return arm;
}

BranchArmEntries::BranchArmEntries(
    const camel::runtime::GCGraph &graph, std::span<const gc_node_ref_t> topoOrder) {
    const camel::runtime::ControlRegions regions(graph);
    if (!regions.any()) {
        return;
    }
    // The first node of each arm in the range its PICK jumps over, whatever it does: an interpreter
    // resumes the arm at this position and runs the events of the loops that start there before the
    // node, so the first round of a loop can begin at a position whose node is only a port or a
    // constant that does nothing by itself (a loop in an arm). The nodes of the regions inside an
    // arm are its nodes too, so a node of a deeper region contributes to every arm around it.
    // A node of an arm laid out before its PICK was needed by code outside the branch and runs
    // whether the arm is taken or not: it is no part of the range the PICK jumps over, which
    // starts after the head and ends at the merge. An arm with nothing in that range resumes at
    // the merge.
    // A branch is in the order twice: where its arm is chosen, and where the arms meet.
    std::unordered_map<gc_node_ref_t, size_t> headAt, mergeAt;
    std::vector<gc_node_ref_t> heads;
    for (size_t i = 0; i < topoOrder.size(); ++i) {
        const gc_node_ref_t ref = topoOrder[i];
        if (!graph.view().isBranchValue(ref)) {
            continue;
        }
        if (mergeAt.emplace(ref, i).second) {
            headAt.emplace(ref, i);
            heads.push_back(ref);
        } else {
            mergeAt[ref] = i;
        }
    }
    for (gc_node_ref_t ref : heads) {
        const size_t head  = headAt.at(ref);
        const size_t merge = mergeAt.at(ref);
        const auto arms    = regions.armsOf(ref);
        GUARD(
            arms.size() >= graph.armCountOf(ref),
            std::format("Graph '{}': branch {} has arms without a region.", graph.name(), ref));
        auto &entries = entries_[ref];
        auto &tails   = tails_[ref];
        entries.assign(graph.armCountOf(ref), static_cast<uint32_t>(merge));
        tails.assign(graph.armCountOf(ref), static_cast<uint32_t>(merge));
        for (size_t i = head + 1; i < merge; ++i) {
            const gc_node_ref_t at = topoOrder[i];
            const int64_t arm      = regions.armOf(regions.controlOf(at), ref);
            if (arm < 0) {
                continue;
            }
            const size_t k = static_cast<size_t>(arm);
            if (entries[k] == merge) {
                entries[k] = static_cast<uint32_t>(i);
            }
            tails[k] = static_cast<uint32_t>(i);
        }
    }
}

const camel::runtime::ExecBranch *
runtimeBranchOf(const camel::runtime::ExecPlan &plan, gc_node_ref_t pickRef) {
    return plan.branchOfNode(pickRef);
}

slot_t mergeRuntimeBranch(
    const camel::runtime::GCGraph &graph, const camel::runtime::ExecBranch &branch,
    const camel::runtime::GCNode &node, Frame &frame) {
    const auto armResults = graph.view().armResultsOf(branch.pick);
    const int32_t chosen  = frame.get<int32_t>(branch.choiceSlot);
    GUARD(
        chosen >= 0 && static_cast<size_t>(chosen) < armResults.size(),
        "The branch's chosen arm is out of range at its merge.");
    if (node.dataIndex == 0) {
        return NullSlot;
    }
    if (node.dataType() == camel::core::type::Type::Void()) {
        frame.set(node.dataIndex, NullSlot);
        return NullSlot;
    }
    const slot_t result = frame.get<slot_t>(graph.node(armResults[chosen])->dataIndex);
    frame.set(node.dataIndex, result);
    return result;
}

namespace {

/// The arm a PICK takes: `norm` and `with` are its inputs, `slotOf` gives the data slot of a node.
template <typename SlotOf>
size_t selectBranchArm(
    std::span<const gc_node_ref_t> norm, std::span<const gc_node_ref_t> with, SlotOf slotOf,
    Frame *frame) {
    GUARD(frame != nullptr, "Runtime branch selection requires a frame.");
    GUARD(norm.size() == 1, "Runtime PICK must have exactly one norm input.");

    const auto condIndex = slotOf(norm.front());
    if (with.empty()) {
        return frame->get<bool>(condIndex) ? 0 : 1;
    }

    const camel::core::type::TypeCode condType = frame->codeAt(condIndex);
    if (camel::core::type::isGCTraced(condType)) {
        camel::core::type::Type *condTypePtr = frame->typeAt<camel::core::type::Type>(condIndex);
        camel::core::rtdata::Object *condData =
            frame->get<camel::core::rtdata::Object *>(condIndex);
        for (size_t i = 0; i < with.size(); ++i) {
            camel::core::rtdata::Object *caseData =
                frame->get<camel::core::rtdata::Object *>(slotOf(with[i]));
            if (condData->equals(caseData, condTypePtr, false)) {
                return i;
            }
        }
        return with.size();
    }

    const slot_t condData = frame->get<slot_t>(condIndex);
    for (size_t i = 0; i < with.size(); ++i) {
        if (condData == frame->get<slot_t>(slotOf(with[i]))) {
            return i;
        }
    }
    return with.size();
}

} // namespace

size_t selectRuntimeBranchArm(
    camel::runtime::GCGraph *graph, gc_node_ref_t pickRef, Frame *frame, bool parallelChains) {
    GUARD(graph != nullptr, "Runtime branch selection requires a graph.");
    // The selector is the first normal input; the others are the values the arms hand on.
    const size_t chosen = selectBranchArm(
        graph->normInputsOf(pickRef).first(1),
        graph->withInputsOf(pickRef),
        [&](gc_node_ref_t ref) {
            const auto *node = graph->node(ref);
            GUARD(node != nullptr, "Runtime PICK operand node is missing.");
            return node->dataIndex;
        },
        frame);
    const camel::runtime::ExecPlan &plan = camel::runtime::execPlanAtVersion(*frame->frameLayout());
    if (const camel::runtime::ExecBranch *branch = plan.branchOfNode(pickRef)) {
        camel::runtime::releaseUnselectedArmRefs(plan, frame, *branch, chosen, parallelChains);
    }
    return chosen;
}

size_t selectRuntimeBranchArm(
    const camel::runtime::ExecPlan &plan, const camel::runtime::ExecNode &pick, Frame *frame,
    bool parallelChains) {
    const size_t chosen = selectBranchArm(
        pick.normInputs(),
        pick.withInputs(),
        [&](gc_node_ref_t ref) { return plan.dataIndexByRef[ref]; },
        frame);
    if (const camel::runtime::ExecBranch *branch = plan.branchOfNode(pick.ref)) {
        camel::runtime::releaseUnselectedArmRefs(plan, frame, *branch, chosen, parallelChains);
    }
    return chosen;
}

/// The rule is stated where it is declared (`retainBorrowedGraphReturn`, graph_runtime_support.h);
/// this is its one implementation. The value the graph returns is the plan's tail value or, for a
/// tail branch, the result of the chosen arm; what is borrowed is the plan's `refBorrowedAt` fact.
void retainBorrowedGraphReturn(camel::runtime::GCGraph *graph, Frame *frame, slot_t result) {
    if (graph == nullptr || frame == nullptr || result == NullSlot) {
        return;
    }
    const camel::runtime::ExecPlan &plan = camel::runtime::execPlanAtVersion(*frame->frameLayout());
    if (plan.refBorrowedAt.empty() || !plan.tailReturnMayBeBorrowed) {
        return;
    }
    gc_node_ref_t value = resolveRuntimeForwardedValueRef(graph, plan.tailValueRef);
    if (value == camel::runtime::kInvalidNodeRef || value >= plan.refBorrowedAt.size()) {
        return;
    }
    for (;;) {
        const camel::runtime::ExecBranch *branch = plan.branchOfNode(value);
        if (branch == nullptr) {
            break;
        }
        const auto armResults = graph->view().armResultsOf(branch->pick);
        const int32_t chosen  = frame->get<int32_t>(branch->choiceSlot);
        if (chosen < 0 || static_cast<size_t>(chosen) >= armResults.size()) {
            return;
        }
        const gc_node_ref_t armValue = armResults[static_cast<size_t>(chosen)];
        if (armValue == camel::runtime::kInvalidNodeRef || armValue >= graph->nodeCount()) {
            return;
        }
        value = resolveRuntimeForwardedValueRef(graph, armValue);
        if (value == camel::runtime::kInvalidNodeRef || value >= plan.refBorrowedAt.size()) {
            return;
        }
    }
    if (plan.refBorrowedAt[value] == 0) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result);
    if (object == nullptr) {
        return;
    }
    if (frame->holdsCounts()) {
        camel::core::rtdata::retainTracedCount(object);
    } else {
        camel::core::rtdata::retainCountNow(object);
    }
}

slot_t readRuntimeGraphReturn(camel::runtime::GCGraph *graph, Frame *frame) {
    GUARD(graph != nullptr, "Runtime graph return read requires a graph.");
    GUARD(frame != nullptr, "Runtime graph return read requires a frame.");

    if (const auto *funcType = graph->funcType();
        funcType == nullptr || !funcType->hasExitType() ||
        funcType->loweredExitType() == camel::core::type::Type::Void()) {
        return NullSlot;
    }

    const auto returnKind    = graph->returnKind();
    const auto returnNodeRef = graph->returnNodeRef();
    const auto *returnNode   = graph->returnNode();
    // A graph that declares a value and has no node to take it from hands nothing on while saying
    // it does: a caller can only read that as 0, which no program asked for. The front end rejects
    // the body that writes such a function (`SemanticDiag::BodyGivesNoValue`, where the declared
    // type meets a body that gives nothing), and std::fvm refuses to compile the graph, so a graph
    // here is the compiler's own defect -- not an answer of 0 (design principles 3.1, 10.6).
    GUARD(
        returnKind != camel::runtime::GCReturnKind::None &&
            returnNodeRef != camel::runtime::kInvalidNodeRef && returnNode != nullptr,
        "Graph '" + graph->name() +
            "' declares a value and has no value return node: the front end rejects a body that "
            "gives none, so this graph was built by the compiler itself.");

    if (returnKind == camel::runtime::GCReturnKind::Self) {
        GUARD(returnNode->dataIndex != 0, "Runtime graph return slot resolved to slot 0.");
        const slot_t result = frame->get<slot_t>(returnNode->dataIndex);
        retainBorrowedGraphReturn(graph, frame, result);
        return result;
    }

    gc_node_ref_t currentIndex = resolveRuntimeForwardedValueRef(graph, returnNodeRef);
    if (currentIndex == camel::runtime::kInvalidNodeRef) {
        return NullSlot;
    }

    const auto *current = graph->node(currentIndex);
    GUARD(current != nullptr, "Runtime graph return forwarding chain resolved to null.");
    GUARD(current->dataIndex != 0, "Runtime graph return forwarding chain resolved to slot 0.");
    const slot_t result = frame->get<slot_t>(current->dataIndex);
    retainBorrowedGraphReturn(graph, frame, result);
    return result;
}

const std::vector<camel::runtime::gc_slot_idx_t> *
internFillSlots(std::span<const camel::runtime::gc_slot_idx_t> slots) {
    static std::mutex lock;
    static std::map<
        std::vector<camel::runtime::gc_slot_idx_t>,
        std::unique_ptr<std::vector<camel::runtime::gc_slot_idx_t>>>
        tables;
    std::vector<camel::runtime::gc_slot_idx_t> key(slots.begin(), slots.end());
    std::lock_guard guard(lock);
    auto it = tables.find(key);
    if (it == tables.end()) {
        auto owned = std::make_unique<std::vector<camel::runtime::gc_slot_idx_t>>(key);
        it         = tables.emplace(std::move(key), std::move(owned)).first;
    }
    return it->second.get();
}

const BindTarget *internBindTarget(const BindTarget &target) {
    static std::mutex lock;
    static std::map<
        std::tuple<const camel::runtime::Program *, camel::runtime::GraphId>,
        std::unique_ptr<BindTarget>>
        tables;
    std::lock_guard guard(lock);
    const auto key = std::make_tuple(target.program, target.graph);
    auto it        = tables.find(key);
    if (it == tables.end()) {
        it = tables.emplace(key, std::make_unique<BindTarget>(target)).first;
    }
    return it->second.get();
}

Function *makeBoundFunction(
    const BindTarget &target, camel::core::context::Frame &frame,
    std::span<const camel::runtime::gc_data_idx_t> valueSlots) {
    auto *targetGraph = target.program != nullptr ? target.program->graph(target.graph) : nullptr;
    const camel::runtime::EnvTable *table =
        target.program != nullptr && targetGraph != nullptr
            ? camel::runtime::holderTableOf(*target.program, targetGraph)
            : nullptr;
    auto *function = Function::create(
        targetGraph,
        target.closureType,
        camel::core::mm::autoSpace(),
        table);
    GUARD(function != nullptr, "a bind's function value is null.");
    if (!valueSlots.empty()) {
        Tuple *closure = function->tuple();
        GUARD(closure != nullptr, "a bind's closure storage is null.");
        const auto *tupleType = function->tupleType();
        // The captures are read from the frame as they are written: the closure is the target and
        // the writer a construction uses fills it, so neither gathers an array of captures. Filling
        // stores and retains only, so no collection point falls between reading a capture and the
        // caller writing the result slot: a result slot that is also a capture's source still
        // reads the value from before the bind.
        camel::core::rtdata::writeRuntimeFillSlots(
            closure,
            tupleType,
            valueSlots.size(),
            [](size_t k) { return k; },
            [&frame, valueSlots](size_t k) { return frame.get<slot_t>(valueSlots[k]); });
    }
    return function;
}

/// The bind a direct invoke makes: which slot of the caller's frame goes into which slot of the
/// callee's. Nothing in it is a value -- it is the caller graph's argument records, the callee
/// graph's port records and the call node, and a call node sits in one graph and reaches one callee
/// -- so a call node that runs again (a round of a repetition, a call body under one) binds its
/// arguments from this instead of reading the two graphs' records again.
struct DirectInvokeBind {
    /// The run it was worked out in: a run's graphs go back when it ends, and the next run's graphs
    /// can live where they lived, so an entry from another run is not this run's edge.
    uint64_t epoch                        = 0;
    const camel::runtime::GCGraph *caller = nullptr;
    gc_node_ref_t node                    = camel::runtime::kInvalidNodeRef;
    const camel::runtime::GCGraph *target = nullptr;
    /// (the caller's slot, the callee's slot), in argument order.
    std::vector<std::pair<camel::runtime::gc_data_idx_t, camel::runtime::gc_data_idx_t>> slots;
};

/// A few of them, because one graph can hold several call nodes and a round runs them in turn; the
/// lookup is pointer compares on the hit that matters, and an entry that is not it answers "not me"
/// at the first compare. The entries outnumber the call nodes a body usually has, so the ones a
/// round runs in turn are all in it.
thread_local std::array<DirectInvokeBind, 8> directInvokeBinds;
thread_local size_t nextDirectInvokeBind = 0;

void fillFrameForDirectInvoke(
    Frame *from, Frame *dest, camel::runtime::GCGraph *callerGraph, gc_node_ref_t callNodeIndex) {
    if (from == nullptr || dest == nullptr) {
        throw std::runtime_error("Frame pointer is null in runtime direct invoke binding.");
    }
    if (callerGraph == nullptr) {
        throw std::runtime_error("Caller runtime graph is null in runtime direct invoke binding.");
    }
    auto *targetGraph = dest->graph();
    if (targetGraph == nullptr) {
        throw std::runtime_error(
            "Destination frame is missing runtime graph in runtime direct invoke binding.");
    }
    if (callerGraph->node(callNodeIndex) == nullptr) {
        throw std::runtime_error("Direct invoke call node record is null.");
    }

    // A call that has bound this edge before binds it from what it worked out then: the shift loop
    // below runs twice -- once for the arguments in the normal ports, once for the ones the closure
    // carries -- and every record it reads is the graphs', not the frames'. A round of a repetition
    // asks for the same edge once per round, so this is the difference between reading two graphs'
    // records per call and reading them once per call node.
    const uint64_t epoch = directInvokeBindEpoch.load(std::memory_order_relaxed);
    for (const DirectInvokeBind &bind : directInvokeBinds) {
        if (bind.epoch != epoch || bind.caller != callerGraph || bind.node != callNodeIndex ||
            bind.target != targetGraph) {
            continue;
        }
        static constexpr size_t kInlineBound = 16;
        std::array<slot_t, kInlineBound> inlineBound;
        std::vector<slot_t> heapBound;
        slot_t *bound = inlineBound.data();
        if (bind.slots.size() > kInlineBound) {
            heapBound.resize(bind.slots.size());
            bound = heapBound.data();
        }
        // All arguments are read before the first parameter is written (see below).
        for (size_t i = 0; i < bind.slots.size(); ++i) {
            bound[i] = from->get<slot_t>(bind.slots[i].first);
        }
        for (size_t i = 0; i < bind.slots.size(); ++i) {
            dest->set(bind.slots[i].second, bound[i]);
        }
        return;
    }

    const auto callerNormInputs = callerGraph->normInputsOf(callNodeIndex);
    const auto targetNormPorts  = targetGraph->normPorts();
    CAMEL_LOG_INFO_S(
        "GraphExec",
        "Direct invoke bind: caller='{}' node={} target='{}' callerNorm={} callerWith={} "
        "targetNorm={} targetWith={} targetClosure={}",
        callerGraph->name(),
        callNodeIndex,
        targetGraph->name(),
        callerNormInputs.size(),
        callerGraph->withInputsOf(callNodeIndex).size(),
        targetNormPorts.size(),
        targetGraph->withPorts().size(),
        targetGraph->closureNodes().size());
    if (callerNormInputs.size() != targetNormPorts.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime direct invoke norm-arity mismatch: caller graph '{}' node {} has {} args, "
                "target graph '{}' has {} norm ports.",
                callerGraph->name(),
                callNodeIndex,
                callerNormInputs.size(),
                targetGraph->name(),
                targetNormPorts.size()));
    }
    const auto callerWithInputs = callerGraph->withInputsOf(callNodeIndex);
    // The context ports are the declared `with` ports then the capture ports (`callPortCount`): a
    // direct call hands the captures as its trailing context arguments.
    const size_t targetContextPorts = callPortCount(*targetGraph) - targetNormPorts.size();
    if (callerWithInputs.size() != targetContextPorts) {
        throw std::runtime_error(
            std::format(
                "Runtime direct invoke with-arity mismatch: caller graph '{}' node {} has {} "
                "context args, target graph '{}' has {} context ports.",
                callerGraph->name(),
                callNodeIndex,
                callerWithInputs.size(),
                targetGraph->name(),
                targetContextPorts));
    }

    // All arguments are read before the first parameter is written. A self tail call refills
    // the frame it runs in (from == dest), and an argument may be a parameter of that frame, or
    // a GATE forwarding one, which shares the parameter's slot: `r(a, b) = ... r(0, a)` binds
    // b to the old a. Writing in argument order stored 0 into a first and then read it for b.
    static constexpr size_t kInlineArgs = 16;
    const size_t argCount               = callerNormInputs.size() + callerWithInputs.size();
    using Staged = std::pair<decltype(camel::runtime::GCNode::dataIndex), slot_t>;
    std::array<Staged, kInlineArgs> inlineStaged;
    std::vector<Staged> heapStaged;
    Staged *staged = inlineStaged.data();
    if (argCount > kInlineArgs) {
        heapStaged.resize(argCount);
        staged = heapStaged.data();
    }
    size_t stagedCount = 0;
    // The entry this call works the edge out into, taken before the first record is read and left
    // invalid until the edge is known in full: a throw below must not leave half an edge under a
    // key that a later call would then hit.
    DirectInvokeBind &bind = directInvokeBinds[nextDirectInvokeBind];
    nextDirectInvokeBind   = (nextDirectInvokeBind + 1) % directInvokeBinds.size();
    bind.epoch             = 0;
    bind.slots.clear();
    const auto stage = [&](std::span<const gc_node_ref_t> args,
                           size_t firstPort,
                           const char *what) {
        for (size_t i = 0; i < args.size(); ++i) {
            const auto *argRecord  = callerGraph->node(args[i]);
            const auto *portRecord = targetGraph->node(callPortAt(*targetGraph, firstPort + i));
            if (argRecord == nullptr || portRecord == nullptr) {
                throw std::runtime_error(what);
            }
            bind.slots.emplace_back(argRecord->dataIndex, portRecord->dataIndex);
            staged[stagedCount++] = {
                portRecord->dataIndex,
                from->get<slot_t>(argRecord->dataIndex)};
        }
    };
    stage(callerNormInputs, 0, "Runtime direct invoke norm argument/port record is null.");
    stage(
        callerWithInputs,
        targetNormPorts.size(),
        "Runtime direct invoke with argument/port record is null.");
    for (size_t i = 0; i < stagedCount; ++i) {
        dest->set(staged[i].first, staged[i].second);
    }
    // The edge is known: it can answer the next call. One entry gives way; the others hold the
    // call nodes a body runs.
    bind.caller = callerGraph;
    bind.node   = callNodeIndex;
    bind.target = targetGraph;
    bind.epoch  = directInvokeBindEpoch.load(std::memory_order_relaxed);
}

bool holdClosureCapture(
    const camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t port, slot_t value) {
    if (graph == nullptr || value == ::NullSlot || value == ::DeadSlot ||
        value == camel::core::mm::kDebugUninitializedSlot) {
        return false;
    }
    // The plan is borrowed from the graph version's own record: this runs per captured value of a
    // call, so it must not ask the fact store for the plan again.
    const auto *layout = graph->frameLayout();
    if (layout == nullptr) {
        return false;
    }
    const camel::runtime::ExecPlan &heldPlan = camel::runtime::execPlanAtVersion(*layout);
    if (port >= heldPlan.refBorrowedAt.size() || heldPlan.refBorrowedAt[port] == 0) {
        return false;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object == nullptr) {
        return false;
    }
    return camel::core::rtdata::retainTracedCount(object);
}

StagedIndirectCall stageIndirectCall(
    Frame *from, camel::runtime::GCGraph *callerGraph, gc_node_ref_t callNodeIndex,
    camel::runtime::GCGraph *targetGraph, bool holdClosureCaptures) {
    if (from == nullptr) {
        throw std::runtime_error("Frame pointer is null in runtime indirect call binding.");
    }
    if (callerGraph == nullptr) {
        throw std::runtime_error("Caller runtime graph is null in runtime indirect call binding.");
    }
    if (targetGraph == nullptr) {
        throw std::runtime_error("Target runtime graph is null in runtime indirect call binding.");
    }
    if (callerGraph->node(callNodeIndex) == nullptr) {
        throw std::runtime_error("Indirect call node record is null.");
    }

    StagedIndirectCall staged;
    const auto callerNormInputs = callerGraph->normInputsOf(callNodeIndex);
    const auto targetNormPorts  = targetGraph->normPorts();
    if (callerNormInputs.size() != targetNormPorts.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call norm-arity mismatch: caller graph '{}' node {} has {} args, "
                "target graph '{}' has {} norm ports.",
                callerGraph->name(),
                callNodeIndex,
                callerNormInputs.size(),
                targetGraph->name(),
                targetNormPorts.size()));
    }
    const auto callerWithInputs   = callerGraph->withInputsOf(callNodeIndex);
    const auto targetClosureNodes = targetGraph->closureNodes();
    staged.writes.reserve(
        callerNormInputs.size() + callerWithInputs.size() + targetClosureNodes.size());
    for (size_t i = 0; i < callerNormInputs.size(); ++i) {
        const auto *argRecord  = callerGraph->node(callerNormInputs[i]);
        const auto *portRecord = targetGraph->node(targetNormPorts[i]);
        if (argRecord == nullptr || portRecord == nullptr) {
            throw std::runtime_error("Runtime indirect call norm argument/port record is null.");
        }
        staged.writes.emplace_back(portRecord->dataIndex, from->get<slot_t>(argRecord->dataIndex));
    }

    if (callerWithInputs.empty()) {
        throw std::runtime_error(
            "CALL node must have function input in runtime indirect call binding.");
    }
    const auto *calleeRecord = callerGraph->node(callerWithInputs.front());
    if (calleeRecord == nullptr) {
        throw std::runtime_error("Indirect call callee record is null.");
    }
    Function *func = from->get<Function *>(calleeRecord->dataIndex);
    if (func == nullptr) {
        throw std::runtime_error("Indirect call callee slot resolved to null Function.");
    }
    CAMEL_LOG_INFO_S(
        "GraphExec",
        "Indirect call bind: caller='{}' node={} target='{}' callerNorm={} callerWith={} "
        "targetNorm={} targetWith={} targetClosure={}",
        callerGraph->name(),
        callNodeIndex,
        targetGraph->name(),
        callerNormInputs.size(),
        callerWithInputs.size(),
        targetNormPorts.size(),
        targetGraph->withPorts().size(),
        targetClosureNodes.size());

    // Indirect calls reserve with-input slot 0 for the callee function object itself. The
    // shared rule reads the callee function type from that value and names how many explicit
    // with-inputs are declared `with` formals (handed off) and how many are captures; all of
    // them are copied into the target's with-ports before closure tuple materialization.
    const auto targetWithPorts = targetGraph->withPorts();
    const camel::core::type::Type *calleeType =
        callerGraph->view().typeOf(callerWithInputs.front());
    const auto *calleeSignature =
        calleeType != nullptr && calleeType->code() == camel::core::type::TypeCode::Function
            ? static_cast<const camel::core::type::FunctionType *>(calleeType)
            : nullptr;
    const auto withArguments =
        camel::runtime::indirectCallWithArguments(*callerGraph, callNodeIndex, calleeSignature);
    if (withArguments.supplied != targetWithPorts.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call with-arity mismatch: caller graph '{}' node {} has {} "
                "explicit with args, target graph '{}' has {} with ports.",
                callerGraph->name(),
                callNodeIndex,
                withArguments.supplied,
                targetGraph->name(),
                targetWithPorts.size()));
    }
    const size_t targetDeclaredWiths = camel::runtime::declaredWithPorts(*targetGraph);
    if (withArguments.handedOff != targetDeclaredWiths) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call with-handoff mismatch: caller graph '{}' node {} hands off "
                "{} declared with formals, target graph '{}' declares {}.",
                callerGraph->name(),
                callNodeIndex,
                withArguments.handedOff,
                targetGraph->name(),
                targetDeclaredWiths));
    }
    for (size_t i = 0; i < targetWithPorts.size(); ++i) {
        const auto *argRecord  = callerGraph->node(callerWithInputs[i + 1]);
        const auto *portRecord = targetGraph->node(targetWithPorts[i]);
        if (argRecord == nullptr || portRecord == nullptr) {
            throw std::runtime_error("Runtime indirect call with argument/port record is null.");
        }
        staged.writes.emplace_back(portRecord->dataIndex, from->get<slot_t>(argRecord->dataIndex));
    }

    Tuple *closure = func ? func->tuple() : nullptr;
    if (targetClosureNodes.empty()) {
        return staged;
    }
    if (closure == nullptr) {
        throw std::runtime_error("Indirect call closure tuple is null.");
    }
    if (closure->size() != targetClosureNodes.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call closure-arity mismatch: target graph '{}' expects {}, "
                "callee closure provides {}.",
                targetGraph->name(),
                targetClosureNodes.size(),
                closure->size()));
    }
    for (size_t i = 0; i < targetClosureNodes.size(); ++i) {
        const auto *closureRecord = targetGraph->node(targetClosureNodes[i]);
        if (closureRecord == nullptr) {
            throw std::runtime_error("Runtime indirect call closure node record is null.");
        }
        const slot_t value = closure->get<slot_t>(i);
        staged.writes.emplace_back(closureRecord->dataIndex, value);
        if (holdClosureCaptures && from->holdsCounts() &&
            holdClosureCapture(targetGraph, targetClosureNodes[i], value)) {
            staged.ownsClosureCaptures = true;
        }
    }
    return staged;
}

void fillFrameFromStagedIndirectCall(Frame *dest, const StagedIndirectCall &staged) {
    if (dest == nullptr) {
        throw std::runtime_error("Frame pointer is null in runtime indirect call binding.");
    }
    for (const auto &[slot, value] : staged.writes) {
        dest->set(slot, value);
    }
    if (staged.ownsClosureCaptures) {
        dest->markClosureCapturesOwned();
    }
}

void fillFrameForIndirectCall(
    Frame *from, Frame *dest, camel::runtime::GCGraph *callerGraph, gc_node_ref_t callNodeIndex) {
    if (from == nullptr || dest == nullptr) {
        throw std::runtime_error("Frame pointer is null in runtime indirect call binding.");
    }
    if (callerGraph == nullptr) {
        throw std::runtime_error("Caller runtime graph is null in runtime indirect call binding.");
    }
    auto *targetGraph = dest->graph();
    if (targetGraph == nullptr) {
        throw std::runtime_error(
            "Destination frame is missing runtime graph in runtime indirect call binding.");
    }
    const StagedIndirectCall staged =
        stageIndirectCall(from, callerGraph, callNodeIndex, targetGraph);
    fillFrameFromStagedIndirectCall(dest, staged);
}

} // namespace camel::execute
