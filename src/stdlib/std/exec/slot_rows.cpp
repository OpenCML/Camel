// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The slot table: the rows of one graph (docs/internals/slot-ownership.cn.md).
 */

#include "camel/runtime/exec_plan.h"
#include "slot_rows_internal.h"

#include "camel/core/mm.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/exec_plan_store.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/storage_reuse.h"

#include "camel/execute/fork_points.h"

#include "camel/core/context/frame.h"
#include "camel/core/context/unreturned_copies.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/ref.h"

#include "camel/execute/fault_inputs.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/observer.h"
#include "camel/execute/shaped_operators.h"
#include "camel/facts/arrangeable.h"
#include "camel/facts/control_regions.h"
#include "camel/facts/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/profile.h"
#include "camel/runtime/control_regions.h"
#include "camel/utils/type.h"
#include "runtime/graph_build.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::runtime {

using View     = camel::graph::GraphView;
using ViewKind = camel::graph::NodeKind;

/// A node that only carries a value on: a merge hands on the value of the arm that ran, a GATE
/// passes its input through, and a port hands on what it was given (an exit port, its input's
/// value). It produces nothing of its own, so a reference to what it "holds" is a reference to the
/// value behind it. The three graph kinds are the fact themselves: a program cannot name a merge,
/// a GATE or a port. Every operator's answer is a value of its own, so no operator is a carrier.
bool forwardsItsValue(const View &graph, gc_node_ref_t at) {
    const ViewKind kind = graph.kindOf(at);
    if (kind == ViewKind::Gate || kind == ViewKind::Port) {
        return true;
    }
    if (kind == ViewKind::Pick) {
        return graph.isBranchValue(at);
    }
    return false;
}

/// The data predecessors of `at` whose values it reads **as values**: all of them. A region's exit
/// `GATE` takes the writes the region owes through sync edges (`Builder::layRegionWriteEdges`,
/// design principles 3.1), so its data input is the value it forwards and nothing else: the gate
/// waits on the writes, which is what makes them live, and hands nothing of theirs on, so no
/// write is a use of the value it makes.
std::vector<gc_node_ref_t> dataPredecessorsReadAsValues(const GCGraph &graph, gc_node_ref_t at) {
    std::vector<gc_node_ref_t> read;
    for (const camel::execute::ExecutionPredecessor &predecessor :
         camel::execute::executionPredecessorsOf(graph, at)) {
        if (predecessor.kind != camel::execute::ExecutionPredecessor::Kind::Data ||
            predecessor.node >= graph.nodeCount()) {
            continue;
        }
        read.push_back(predecessor.node);
    }
    return read;
}

/// Whether the count applies to the value the node makes: its type is one the count owns
/// (`isCountedType`). Only such a value has rows: the plan lays them out where a back end runs
/// them, and the run would skip a row of any other value (the slot's type is the one the plan
/// asked about, `isCountedType`), so a row for a value the count owns nothing of is not laid at
/// all -- it would be read and skipped at every position it sits in.
bool valueIsCounted(const View &graph, gc_node_ref_t value) noexcept {
    return isCountedType(graph.typeOf(value));
}

/// The ports of a repetition's filter region: the element ports and the state values, in the
/// order and shape the body's ports have. Empty when the repetition has no filter.
std::vector<gc_node_ref_t>
loopFilterPorts(const GCGraph &graph, const ExecPlan &plan, const ExecLoop &loop) {
    if (!loop.hasFilter || loop.position >= plan.topo.size()) {
        return {};
    }
    const gc_node_ref_t loopNode = plan.topo[loop.position];
    if (loopNode >= graph.nodeCount()) {
        return {};
    }
    const View &view = graph.view();
    for (const camel::graph::RegionId owned : view.regionsOwnedBy(loopNode)) {
        if (view.region(owned).kind == camel::graph::RegionKind::LoopFilter) {
            const auto parameters = view.regionParameters(owned);
            return std::vector<gc_node_ref_t>(parameters.begin(), parameters.end());
        }
    }
    return {};
}

/// Whether the rows of a plain repetition are written: a `for` whose body gives nothing (its result
/// is not a counted value), carrying no condition, no collection and no state beyond a few values,
/// no keyed parts, record or delivery, over a counted space, standing at the top level -- not
/// inside a branch arm or another repetition, with no repetition in its body. A filter is answered
/// where the filter's region is the region between the test and the body, its ports first in it,
/// and the body straight after. A repetition that collects with no state is answered with these
/// rows as well:
/// its value is the array the rounds fill, so the body's result is a value the rows install and the
/// space, the filter and a condition are the same as a plain repetition's. A repetition that
/// collects with a state is the collecting table's to answer: only its order and space are checked
/// here. The rest of the repetitions are refused by name until their rows are written.
const char *loopPlainRefusal(const GCGraph &graph, const ExecPlan &plan, const ExecLoop &loop) {
    const size_t count = plan.topo.size();
    if (loop.hasCond && loop.collectionCount == 0) {
        return "loop-plain-cond";
    }
    if (!loop.iterates && loop.collectionCount == 0) {
        return "loop-plain-nonfor";
    }
    if (loop.bodyPortCount != 0) {
        return "loop-plain-bodyports";
    }
    if (loop.guard) {
        return "loop-plain-guard";
    }
    if (loop.handsOutARun) {
        // A plain repetition whose body hands out a run collects the runs' elements into one
        // array: its value is the tuple of that array. A run with no collection, or with several,
        // is not this shape.
        if (loop.collectionCount != 1) {
            return "loop-plain-run";
        }
        if (loop.bodyResultNode >= graph.nodeCount() || loop.bodyResultSlot <= 0) {
            return "loop-plain-run";
        }
    }
    if (loop.hasSpaceCap) {
        return "loop-plain-spacecap";
    }
    if (loop.position >= count || loop.begin > loop.testAt ||
        (loop.collectionCount == 0 && loop.testAt != loop.begin) || loop.testAt >= loop.position ||
        plan.topo[loop.position] >= graph.nodeCount()) {
        return "loop-plain-order";
    }
    if (graph.normInputsOf(plan.topo[loop.position]).empty()) {
        return "loop-plain-order";
    }
    if (loop.collectionCount == 0 && loop.stateCount == 0 && loop.bodyResultSlot > 0 &&
        loop.bodyResultNode != kInvalidNodeRef &&
        valueIsCounted(graph.view(), loop.bodyResultNode)) {
        return "loop-plain-bodyvalue";
    }
    if (loop.collectionCount == 0 &&
        graph.view().regionParameters(loop.bodyRegion).size() > 1u + loop.stateCount) {
        return "loop-plain-bodyports";
    }
    if (loop.hasFilter && (loop.collectionCount == 0 || loop.stateCount <= 1)) {
        // A filter's region stands between the test and the body, with the same ports the body
        // has (the element, then the state value) first in it and at least one node after them:
        // the filter's own nodes run on the round's paths and read its ports there. A collecting
        // repetition with a state answers its filter's ports and order in its own table.
        const std::vector<gc_node_ref_t> filterPorts = loopFilterPorts(graph, plan, loop);
        if (filterPorts.size() != (loop.stateCount == 1 ? 2u : 1u)) {
            return "loop-plain-filterports";
        }
        if (loop.condEnd <= loop.testAt || loop.condEnd >= loop.position) {
            return "loop-plain-filterorder";
        }
        const gc_node_ref_t filterElement = filterPorts.front();
        const uint32_t elementPos         = filterElement < plan.topoIndexByRef.size()
                                                ? plan.topoIndexByRef[filterElement]
                                                : 0xFFFFFFFFu;
        uint32_t statePos                 = 0xFFFFFFFFu;
        if (loop.stateCount == 1) {
            const gc_node_ref_t filterState = filterPorts[1];
            statePos = filterState < plan.topoIndexByRef.size() ? plan.topoIndexByRef[filterState]
                                                                : 0xFFFFFFFFu;
        }
        if (elementPos != loop.testAt ||
            (loop.stateCount == 1 &&
             (statePos != loop.testAt + 1 || loop.condEnd < loop.testAt + 3)) ||
            (loop.stateCount == 0 && loop.condEnd < loop.testAt + 2)) {
            return "loop-plain-filterorder";
        }
    }
    return nullptr;
}
/// A repetition that collects with a state: the body's result is the tuple (next states..., the
/// values of this round) and each collection array is the repetition's own frame-tail slot. The
/// table writes its rows when the space is counted (an array or a stream, not a space of several
/// sequences), the body is straight at the top level, and the body's result is the construction of
/// exactly those members; the state is one value, or -- when the loop's value wraps its state -- k
/// values the state slot holds as one tuple. A condition is answered where the condition's region
/// stands before the test, and a filter where its region stands between the test and the body with
/// the body's ports first in it: the round's head hands the state to the condition and copies each
/// value of the state -- a tuple's values one by one -- for the filter, and a round either one
/// refuses writes nothing. Anything else is refused by name, so the reading says which shape the
/// graphs wait for.
const char *loopCollectRefusal(const GCGraph &graph, const ExecPlan &plan, const ExecLoop &loop) {
    const size_t count = plan.topo.size();
    if (loop.guard) {
        return "loop-collect-guard";
    }
    if (loop.handsOutARun) {
        return "loop-collect-run";
    }
    if (loop.hasSpaceCap) {
        return "loop-collect-spacecap";
    }
    if (loop.position >= count || loop.begin > loop.testAt || loop.testAt >= loop.position ||
        plan.topo[loop.position] >= graph.nodeCount()) {
        return "loop-collect-order";
    }
    if (!loop.hasCond && loop.testAt != loop.begin) {
        return "loop-collect-order";
    }
    // The space first, then the state's first values: the condition's result and the filter's are
    // the loop's own, computed in its own regions, and are no normal input of its node. A
    // repetition with no space (a `while` head) hands its rounds the state values alone.
    const size_t lead = loop.iterates ? 1u : 0u;
    if (graph.normInputsOf(plan.topo[loop.position]).size() != lead + loop.stateCount) {
        return "loop-collect-inputs";
    }
    if (loop.bodyPortCount != 0) {
        return "loop-collect-bodyports";
    }
    if (graph.view().regionParameters(loop.bodyRegion).size() != lead + loop.stateCount) {
        return "loop-collect-bodyports";
    }
    if (loop.collectionSlotList.size() != loop.collectionCount || loop.stateSlot <= 0 ||
        loop.bodyResultSlot <= 0) {
        return "loop-collect-slots";
    }
    if (loop.hasFilter && !loop.iterates) {
        return "loop-collect-filterports";
    }
    if (loop.hasFilter) {
        // A filter's region stands between the test and the body -- after the condition when the
        // loop has one -- with the body's ports first in it (the element, then the k state values)
        // and at least one node after them. The filter's nodes run on the round's paths and read
        // its ports there; the state the filter reads is a copy that comes back before its last
        // node has run, so a round the filter refuses leaves the state where it was and collects
        // nothing. A state of several values is one tuple between rounds; the filter reads a copy
        // of each member and the test hands the state to the body after it.
        const std::vector<gc_node_ref_t> filterPorts = loopFilterPorts(graph, plan, loop);
        if (filterPorts.size() != 1u + loop.stateCount) {
            return "loop-collect-filterports";
        }
        if (loop.condEnd <= loop.testAt || loop.condEnd >= loop.position) {
            return "loop-collect-filterorder";
        }
        const gc_node_ref_t filterElement = filterPorts.front();
        const uint32_t elementPos         = filterElement < plan.topoIndexByRef.size()
                                                ? plan.topoIndexByRef[filterElement]
                                                : 0xFFFFFFFFu;
        if (elementPos != loop.testAt || loop.condEnd < loop.testAt + 2 + loop.stateCount) {
            return "loop-collect-filterorder";
        }
        for (size_t j = 0; j < loop.stateCount; ++j) {
            const gc_node_ref_t filterState = filterPorts[1 + j];
            const uint32_t statePos         = filterState < plan.topoIndexByRef.size()
                                                  ? plan.topoIndexByRef[filterState]
                                                  : 0xFFFFFFFFu;
            if (statePos != loop.testAt + 1 + j) {
                return "loop-collect-filterorder";
            }
        }
    }
    return nullptr;
}
/// A repetition whose rounds join their results into the node's own value, one result per round
/// at the round's place: the value's slot is the array the rounds write. Written when the space
/// is one sequence, the body is straight at the top level, there is no key, filter, delivery or
/// spread, and the value is counted (a walk whose body gives nothing fills nothing). A round that
/// keeps its result when the condition holds (`keep`) is written too: the condition's rows stand
/// before the test that pulls the element, and the rounds that fail the condition install nothing.
/// The arrived each writes the same rows: only the numbering of the kept results differs, and its
/// condition filters the rounds the same way.
/// Anything else is refused by name, so the reading says which shape the graphs wait for.
const char *
eachPositionRefusal(const GCGraph &graph, const ExecPlan &plan, const ExecLoop &loop, bool keep) {
    const size_t count = plan.topo.size();
    if (loop.batched) {
        // A batched EACH's round writes a batch's rows through the loop's own value; the slot rows
        // written here fill one value per round. The rows for this shape are not written.
        return "batched-each";
    }
    if (loop.keyed) {
        // A keyed each's rounds join by position into a map or a stream the runtime makes: the
        // keyed rows below answer it where the space, the key and condition regions and the
        // body's ports have the shape they read. Anything else is a shape they do not answer.
        if (keep || loop.hasCond || loop.hasFilter || loop.terminalRecord || loop.handsOutARun ||
            loop.guard || loop.stateCount != 0 || loop.collectionCount != 0 ||
            loop.keyedSources.empty() || loop.keyedKeys.empty() || loop.slots == nullptr ||
            loop.bodyPortsOffset == 0) {
            return "each-keyed-form";
        }
        return nullptr;
    }
    if (loop.hasCond && !keep) {
        return "each-position-cond";
    }
    if (loop.hasFilter) {
        return "each-position-filter";
    }
    if (loop.terminalRecord) {
        return "each-position-terminal";
    }
    if (!loop.iterates) {
        return "each-position-nonfor";
    }
    if (loop.guard) {
        return "each-position-guard";
    }
    if (loop.handsOutARun) {
        // A round that hands out a run: the run is the body's result and the collection takes its
        // elements one by one. The run must be a value the rows can spread: a counted value in the
        // body's result slot, or a constant.
        if (loop.bodyResultNode >= graph.nodeCount() || loop.bodyResultSlot <= 0) {
            return "each-position-run";
        }
    }
    if (loop.position >= count || loop.begin > loop.testAt || loop.testAt >= loop.position ||
        plan.topo[loop.position] >= graph.nodeCount()) {
        return "each-position-order";
    }
    // The test of a plain each stands at the body's start; a kept each tests after its condition
    // and before the body that region's ports open.
    if ((!keep && loop.testAt != loop.begin) || (keep && loop.testAt != loop.condEnd)) {
        return "each-position-order";
    }
    const auto norm = graph.normInputsOf(plan.topo[loop.position]);
    if (norm.empty()) {
        return "each-position-order";
    }
    const camel::core::type::Type *spaceType =
        graph.view().typeOf(valueBehindGates(graph, norm[0]));
    const size_t bodyPorts = graph.view().regionParameters(loop.bodyRegion).size();
    if (spaceType != nullptr && spaceType->code() == camel::core::type::TypeCode::Tuple) {
        // A space written as several sequences: the round's number and the round's index are
        // its first two ports, then one per stream component the run pulls. The counted
        // components are read by the body at the round's number, so a space with no stream
        // (nothing the run pulls) is not this shape.
        if (loop.cursorSlot == UINT32_MAX || bodyPorts != 2u + loop.cursorCount) {
            return "each-position-space";
        }
        return nullptr;
    }
    if (bodyPorts != 1 && !(bodyPorts == 2 && loop.indexPortSlot != 0)) {
        return "each-position-ports";
    }
    return nullptr;
}
/// ---- The slot rows (docs/internals/slot-ownership.cn.md)
/// ---------------------------
///
/// Whether a fork group's record of a value is answered by the branch arms that make or take it
/// instead of by the group's chains: a value an arm makes lives in its slot on that arm's path
/// only, so its return at the graph's end would ask every chain to hold a slot only one arm fills.
/// The arm installs it at the merge, and the rows give its reference back there. The check judges
/// the same question for itself instead of reading this answer: a table that judged it wrongly
/// would otherwise be the only word on it.
bool forkRecordAnsweredByItsArm(
    const ExecPlan &plan, const ExecPlan::ForkShared &shared, size_t count) {
    if (shared.value >= plan.topoIndexByRef.size()) {
        return false;
    }
    const uint32_t madeAt = plan.topoIndexByRef[shared.value];
    bool inArm            = false;
    bool atMerge          = false;
    for (const ExecBranch &branch : plan.branches) {
        if (shared.returnAt == branch.merge) {
            atMerge = true;
        }
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t entry = plan.branchArmEntries[branch.armBegin + arm];
            const uint32_t tail  = plan.branchArmTails[branch.armBegin + arm];
            if (madeAt >= entry && madeAt <= tail && madeAt < branch.merge) {
                inArm = true;
            }
        }
    }
    if (shared.returnAt == count) {
        return inArm;
    }
    if (!atMerge) {
        return false;
    }
    // A record that returns where a branch meets: when the value is made in an arm, or is a
    // formal or a capture that arrives full and an arm takes in, the arms decide what the slot
    // holds at the merge; the check reads the arms as agreeing or disagreeing there, not the
    // chains as keeping one shared slot.
    if (inArm) {
        return true;
    }
    const gc_data_idx_t slot =
        shared.value < plan.dataIndexByRef.size() ? plan.dataIndexByRef[shared.value] : 0;
    for (const gc_data_idx_t formalSlot : plan.slotFormalSlots) {
        if (formalSlot == slot) {
            return true;
        }
    }
    return false;
}
/// A JOIN keeps a recipe in its own slot and hands out its segments' values in order; the
/// segments run in a frame of their own, whose slots are the recipe's captures (the graph's
/// parameters and the values the segments read from outside the join) and the values the segments
/// make. The captures are full on the main frame's path too, and a value a segment makes lives in a
/// slot the main frame's path leaves empty, so the walk below carries the segments' rows in
/// position order: nothing else runs in the segments' frame. The shapes the rows do not write yet
/// are refused by name, so the reading says which ones the graphs wait for.
const char *joinRefusal(const GCGraph &graph, const ExecPlan &plan) {
    const size_t count = plan.topo.size();
    // A join whose range lies inside one segment of another runs when that segment runs: the
    // segment's own walk meets it and keeps its recipe in the segment's frame. Any other overlap
    // of two joins is a shape the rows do not write.
    const auto inOneSegment = [](const ExecJoin &inner, const ExecJoin &outer) {
        if (inner.begin < outer.begin || inner.position >= outer.position) {
            return false;
        }
        for (const ExecJoinSegment &segment : outer.segments) {
            if (segment.begin != UINT32_MAX && inner.begin >= segment.begin &&
                inner.position < segment.end) {
                return true;
            }
        }
        return false;
    };
    for (const ExecJoin &join : plan.joins) {
        if (join.position >= count || join.begin > join.position || join.slot == 0) {
            return "join-slots";
        }
        for (const ExecJoin &other : plan.joins) {
            if (&other == &join || !(join.begin < other.position && other.begin < join.position)) {
                continue;
            }
            if (!inOneSegment(join, other) && !inOneSegment(other, join)) {
                return "join-nested";
            }
        }
        // A repetition whose round holds the join: the round's rows would read the join's captures
        // from a frame the round's own recipe keeps, and those rows are not written yet.
        for (const ExecLoop &loop : plan.loops) {
            if (loop.begin <= join.begin && join.position <= loop.position) {
                return "join-loop";
            }
        }
        for (const ExecJoinSegment &segment : join.segments) {
            if (segment.begin == UINT32_MAX) {
                continue; // a result made before the join: the segment owns no node
            }
            if (segment.begin > segment.end || segment.end > join.position ||
                segment.resultSlot == 0) {
                return "join-slots";
            }
        }
    }
    return nullptr;
}
/// The name of the construct that keeps a graph out of the new table, or nullptr when the walk
/// below answers for all of it. The names are the construct's own word, so the all-cases reading
/// can group the graphs by what stopped them: `loop`, `join`, `no-slot`, `branch-result`,
/// `result-not-slot`.
const char *slotRowsRefusalOf(
    const GCGraph &graph, const ExecPlan &plan, const ValueUses &uses,
    const runtime::CalleeGraphOf &calleeOf) {
    const size_t count     = plan.topo.size();
    const size_t nodeCount = graph.nodeCount();
    if (!plan.joins.empty()) {
        if (const char *why = joinRefusal(graph, plan); why != nullptr) {
            return why;
        }
    }
    if (!plan.loops.empty()) {
        // A repetition's rows: the plain one is answered for now -- a `for` whose body gives
        // nothing, with at most one state value, a condition or a filter where the filter's region
        // stands between the test and the body, standing at the top level -- and a collecting one
        // is answered with its own rows, with or without a state of one or more values. The name
        // is the shape of the first one the table does not answer, in the order, so the reading
        // says which shape the graphs wait for: a repetition whose rounds join (`each-*`), one
        // that keeps a record, a keyed loop, one whose state is kept per component, one that
        // delivers, one that collects in a shape its rows do not write, and a plain one the table
        // cannot write yet.
        for (const ExecLoop &loop : plan.loops) {
            if (loop.guard) {
                // The record a kept each writes of its condition for the guard pass is the same
                // repetition once more: it stands after the real ones and names no rows of its own.
                continue;
            }
            if (loop.join != ExecLoop::Join::Loop) {
                if (loop.delivers) {
                    // A repetition whose own value is a stream hands each round's result to its
                    // consumer as the round ends: the rows are the delivering repetition's, written
                    // below, and an each writes them the same way as a loop. A keyed each's value
                    // is a stream or a map the runtime makes, written by the keyed rows below.
                    continue;
                }
                switch (loop.join) {
                case ExecLoop::Join::Position: {
                    // An `each` whose rounds fill the node's own value by position is answered;
                    // its rows are written below with the other repetitions'.
                    if (const char *why = eachPositionRefusal(graph, plan, loop, false)) {
                        return why;
                    }
                    continue;
                }
                case ExecLoop::Join::Keep: {
                    // An `each` whose rounds keep the results the condition passes fill the node's
                    // own value the same way: the rounds that fail the condition install nothing,
                    // so their rows are the condition's own and the body's, under the round's
                    // scope.
                    if (const char *why = eachPositionRefusal(graph, plan, loop, true)) {
                        return why;
                    }
                    continue;
                }
                case ExecLoop::Join::Arrived: {
                    // An `each arrived` numbers the kept results by the order the rounds finish
                    // instead of their place in the space: the shape and the rows are those of a
                    // kept each, an `if` filtering the rounds the same way.
                    if (const char *why = eachPositionRefusal(graph, plan, loop, true)) {
                        return why;
                    }
                    continue;
                }
                default:
                    break;
                }
                return "each";
            }
            if (loop.terminalRecord) {
                return "loop-terminal";
            }
            if (loop.keyed) {
                return "loop-keyed";
            }
            if (loop.stateComponents) {
                // A repetition whose state is its body's components: the rows below answer it and
                // refuse the shapes they do not answer by name.
                continue;
            }
            if (loop.delivers) {
                // A repetition that delivers its rounds as a stream: the rows below answer it
                // where they can, with or without a condition, and refuse the rest by name.
                continue;
            }
            if (loop.collectionCount != 0 && loop.stateCount != 0) {
                if (const char *why = loopCollectRefusal(graph, plan, loop)) {
                    return why;
                }
            }
            if (const char *why = loopPlainRefusal(graph, plan, loop)) {
                return why;
            }
        }
    }
    for (const ExecBranch &branch : plan.branches) {
        // The branch's own node and its arms must all be in the order with a slot to install
        // into and a place to install it; a branch whose value has no slot is not answered here.
        const gc_node_ref_t pick = branch.value;
        if (pick >= nodeCount || branch.head >= branch.merge || branch.merge >= count) {
            return "no-slot";
        }
        if (valueIsCounted(graph.view(), pick) &&
            (pick >= plan.dataIndexByRef.size() || plan.dataIndexByRef[pick] == 0)) {
            return "no-slot";
        }
        if (branch.armCount == 0 ||
            branch.armBegin + branch.armCount > plan.branchArmEntries.size() ||
            graph.view().armResultsOf(pick).size() < branch.armCount) {
            return "no-slot";
        }
        const auto armResults = graph.view().armResultsOf(pick);
        for (size_t a = 0; a < branch.armCount && a < armResults.size(); ++a) {
            const gc_node_ref_t armResult = armResults[a];
            if (armResult >= nodeCount) {
                return "no-slot";
            }
            size_t counted = 0;
            // What the arm hands on is the value the gate chain in front of it reaches: a gate
            // over a branch's value hands on the branch's own slot, not the values the arms read
            // (slot-ownership.cn.md §4, "每条臂在臂末把自己的结果移动或复制进去"), and the rows
            // below install the branch's value. Only a value whose carriers really carry several
            // values is more than one value.
            const gc_node_ref_t behind = valueBehindGates(graph, armResult);
            if (behind < nodeCount && graph.view().isBranchValue(behind)) {
                counted = valueIsCounted(graph.view(), behind) ? 1 : 0;
            } else {
                const std::vector<gc_node_ref_t> *values = nullptr;
                if (!uses.incomingCarried[armResult].empty()) {
                    values = &uses.incomingCarried[armResult];
                } else if (!uses.carried[armResult].empty()) {
                    values = &uses.carried[armResult];
                }
                if (values != nullptr) {
                    for (const gc_node_ref_t value : *values) {
                        if (value < nodeCount && valueIsCounted(graph.view(), value)) {
                            ++counted;
                        }
                    }
                }
            }
            if (counted > 1) {
                return "branch-result";
            }
        }
    }
    for (size_t idx = 0; idx < count; ++idx) {
        const gc_node_ref_t at = plan.topo[idx];
        if (at >= nodeCount) {
            return "no-slot";
        }
        const GCNode *node = graph.node(at);
        if (node == nullptr) {
            return "no-slot";
        }
        const camel::graph::NodeKind kind = graph.view().kindOf(at);
        switch (kind) {
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Gate:
        case camel::graph::NodeKind::Port:
            break;
        case camel::graph::NodeKind::Oper:
            if (nodeOperatorOf(graph, at) == NodeOperator::Fill) {
                // A construction is answered for: its members are installed into the aggregate at
                // the member slots, its template is a constant it is cloned from. A construction
                // whose template is not a constant, or whose slot list is not one constant per
                // value, is not.
                const auto payload = runtime::fillPayloadOf(graph, at);
                if (!payload.has_value()) {
                    return "fill";
                }
                const auto fillNorm = graph.normInputsOf(at);
                if (fillNorm.empty() ||
                    graph.view().kindOf(fillNorm.front()) != camel::graph::NodeKind::Data) {
                    return "fill";
                }
                break;
            }
            // A part of a packed call's value that stands for a `var` argument is a member read
            // like any other: the table's carries make it a value of its own (above), so the check
            // on the counts below answers it with the others.
            break;
        case camel::graph::NodeKind::Bind:
            break;
        case camel::graph::NodeKind::Func:
        case camel::graph::NodeKind::Call:
            break;
        case camel::graph::NodeKind::Pick:
            // The branch's own value: the arms fill its slot at the merge and its uses are the
            // branch's rows, so the node itself asks for no row of its own.
            break;
        case camel::graph::NodeKind::Loop:
        case camel::graph::NodeKind::Each:
            // The repetition's own node: its rows are written from the loop table, and the node
            // itself asks for no row of its own.
            break;
        case camel::graph::NodeKind::Join:
            // The join's own node: its recipe and its segments' rows are written from the join
            // table, and the node itself asks for no row of its own.
            break;
        }
        const bool made     = !uses.carried[at].empty() && uses.carried[at].front() == at;
        const bool incoming = !uses.incomingCarried[at].empty() &&
                              uses.incomingCarried[at].front() == at &&
                              uses.incomingFormal[at] != 0;
        if ((made || incoming) && valueIsCounted(graph.view(), at)) {
            const gc_data_idx_t slot =
                at < plan.dataIndexByRef.size() ? plan.dataIndexByRef[at] : 0;
            if (slot == 0) {
                return "no-slot";
            }
        }
    }
    // The graph's result: a constant is the program's, so the caller takes its own reference as a
    // copy; a result that is neither made nor a formal has no slot for the caller to take.
    if (plan.tailValueRef != kInvalidNodeRef && plan.tailValueRef < nodeCount &&
        valueIsCounted(graph.view(), plan.tailValueRef)) {
        const gc_node_ref_t tail = plan.tailValueRef;
        bool kept                = uses.keptByProgram[tail] != 0;
        for (const gc_node_ref_t value : uses.carried[tail]) {
            kept = kept || uses.keptByProgram[value] != 0;
        }
        for (const gc_node_ref_t value : uses.incomingCarried[tail]) {
            kept = kept || uses.keptByProgram[value] != 0;
        }
        if (!kept && !graph.view().isBranchValue(tail) &&
            graph.view().kindOf(tail) != camel::graph::NodeKind::Data) {
            return "result-not-slot";
        }
    }
    return nullptr;
}

/// The new table of the redo (docs/internals/slot-ownership.cn.md), computed beside
/// the old rows and read by nothing but the static check yet.
///
/// Straight-line graphs, branches, joins, packed calls and some repetitions so far: anything with
/// a loop or an each whose shape the rows do not write, or a construction whose template is not a
/// constant or whose slot list is not one constant per value is refused by name and keeps an empty
/// table. For the rest the rows are the spec's rows:
///   * a value made in this graph fills its own slot (`Make`); a formal port, a `with` port and a
///     capture port arrive full; a branch's value is full at the merge, its arms having
///     installed their results there; a part of a packed call's value is a member read of it, its
///     own value at its own position; a join's terminal gate is full at the end of the segment
///     that hands the terminal out;
///   * every slot the node at a position reads is a `Read` row (the check asks it is full, and
///     asks a read is answered for the values the rows place: a slot a row makes or moves a value
///     into; a port, a repetition's state or item and a join's gate arrive from their construct);
///   * an install -- a call's formal argument, a branch arm's result, a closure's capture (a `Bind`
///     node's input), a member of a construction, the operand an in-place update takes -- is a
///     `Move` at the value's last use and a `Copy` before it; a constant argument is the one `Copy`
///     a constant lays down (only a copy);
///   * a read at the value's last use, a value nothing reads at its producing position, and an
///     in-place operand that is read at the same position, are a `Drop` after the node;
///   * a value a branch holds is either kept full on every path (copies in the arms) or emptied on
///     every path: moved or dropped at its last use in the arm that uses it, dropped at the head
///     of an arm that does not;
///   * the graph's result is a `Move` into the caller at the graph's end (position `topo.size()`);
///     a counted constant the graph returns is a `Copy` from the constant, which the program owns.
/// Within one position the rows are laid out reads, copies, moves, makes, drops: what the node
/// reads happens before what it takes, and what it makes or gives back after.
void planSlotRows(
    const GCGraph &graph, ExecPlan &plan, const ValueUses &uses,
    const runtime::CalleeGraphOf &calleeOf) {
    const size_t count     = plan.topo.size();
    const size_t nodeCount = graph.nodeCount();
    plan.slotRowSegments.clear();
    plan.slotRows.clear();
    plan.slotFormalSlots.clear();
    plan.slotRowRefusal.clear();
    // The table's own view of the carries, laid beside the walk's. The walk folds a part of a
    // packed call's value that stands for a `var` argument into the caller's place: the reference
    // rows' view of where the argument's value is. In the rows below the part is what a member read
    // is (slot-ownership.cn.md §3, "从容器读出的成员 | 读取处加一"): a value of its own at the
    // position it is read, with its own slot, and the place is the caller's and moves into the call
    // like any other argument. So the chains over a part are laid again from the parts. A join's
    // terminal gate has no input of its own: the join writes the terminal the segment before it
    // ended with into the gate's slot before the segment that reads it runs, so the gate is where
    // that value is full, and its readers read the gate's slot.
    ValueUses tableUses = uses;
    std::vector<uint32_t> terminalFillAt(nodeCount, UINT32_MAX);
    for (const ExecPlan::ExecJoinTerminal &terminal : plan.joinTerminals) {
        if (terminal.slot == 0 || terminal.join >= plan.joins.size() || terminal.segment == 0 ||
            terminal.segment > plan.joins[terminal.join].segments.size()) {
            continue;
        }
        const ExecJoin &join          = plan.joins[terminal.join];
        const ExecJoinSegment handing = join.segments[terminal.segment - 1];
        if (handing.begin == UINT32_MAX || handing.begin >= handing.end) {
            continue;
        }
        for (uint32_t atHand = handing.begin; atHand < handing.end; ++atHand) {
            const gc_node_ref_t port = plan.topo[atHand];
            if (port >= nodeCount || port >= plan.dataIndexByRef.size() ||
                plan.dataIndexByRef[port] != terminal.slot ||
                graph.view().kindOf(port) != camel::graph::NodeKind::Gate ||
                !dataPredecessorsReadAsValues(graph, port).empty()) {
                continue;
            }
            tableUses.carried[port].assign(1, port);
            tableUses.further[port].clear();
            tableUses.incomingCarried[port].clear();
            terminalFillAt[port] = handing.end - 1;
            break;
        }
    }
    for (size_t idx = 0; idx < count; ++idx) {
        if (plan.step[idx] == ExecStep::BranchHead) {
            continue; // the branch is read and written once, at its merge
        }
        const gc_node_ref_t at = plan.topo[idx];
        if (at >= nodeCount) {
            continue;
        }
        const GCNode *node = graph.node(at);
        if (node == nullptr || (graph.view().contains(at) &&
                                graph.view().kindOf(at) == camel::graph::NodeKind::Data)) {
            continue;
        }
        if (uses.incomingFormal[at] || uses.externalValue[at]) {
            continue; // a formal or capture port: seeded before the fold, not this graph's value
        }
        if (calleeOf && runtime::handedBackPlaceOf(graph, at, calleeOf).has_value()) {
            // The walk folded the part into its place, and what the walk keeps for a tail it read
            // as the place's: the part is kept by the program exactly when what it folded to was.
            bool kept = uses.keptByProgram[at] != 0;
            for (const gc_node_ref_t value : uses.carried[at]) {
                kept = kept || uses.keptByProgram[value] != 0;
            }
            for (const gc_node_ref_t value : uses.incomingCarried[at]) {
                kept = kept || uses.keptByProgram[value] != 0;
            }
            tableUses.carried[at].assign(1, at);
            tableUses.further[at].clear();
            tableUses.incomingCarried[at].clear();
            if (kept) {
                tableUses.keptByProgram[at] = 1;
            }
            continue;
        }
        if (!forwardsItsValue(graph.view(), at)) {
            continue; // a producer carries itself from the copy
        }
        std::vector<gc_node_ref_t> carries;
        std::vector<gc_node_ref_t> furthers;
        std::vector<gc_node_ref_t> incoming;
        for (const gc_node_ref_t predecessor : dataPredecessorsReadAsValues(graph, at)) {
            if (predecessor >= nodeCount) {
                continue;
            }
            for (const gc_node_ref_t value : tableUses.carried[predecessor]) {
                if (std::find(carries.begin(), carries.end(), value) == carries.end()) {
                    carries.push_back(value);
                }
            }
            for (const gc_node_ref_t value : tableUses.further[predecessor]) {
                if (std::find(furthers.begin(), furthers.end(), value) == furthers.end()) {
                    furthers.push_back(value);
                }
            }
            for (const gc_node_ref_t value : tableUses.incomingCarried[predecessor]) {
                if (std::find(incoming.begin(), incoming.end(), value) == incoming.end()) {
                    incoming.push_back(value);
                }
            }
        }
        tableUses.carried[at]         = std::move(carries);
        tableUses.further[at]         = std::move(furthers);
        tableUses.incomingCarried[at] = std::move(incoming);
    }
    if (const char *refusal = slotRowsRefusalOf(graph, plan, tableUses, calleeOf);
        refusal != nullptr) {
        plan.slotRowRefusal = refusal;
        return;
    }
    const auto &carried         = tableUses.carried;
    const auto &further         = tableUses.further;
    const auto &incomingCarried = tableUses.incomingCarried;
    const auto &incomingFormal  = tableUses.incomingFormal;
    using Row                   = ExecPlan::SlotRow;
    using Kind                  = ExecPlan::SlotRowKind;
    using Holder                = ExecPlan::SlotHolderKind;
    const auto holderRef        = [](Holder kind, uint32_t index) {
        return ExecPlan::SlotRef{.kind = kind, .index = index};
    };
    const auto slotRef = [](gc_data_idx_t slot) {
        return ExecPlan::SlotRef{.kind = Holder::FrameSlot, .index = static_cast<uint32_t>(slot)};
    };
    // The slots a frame begins with full: the formals the caller hands over (ordinary, `with` and,
    // for a direct call, capture ports), and the captures an indirect call copies in from the
    // function value. The copy is this frame's own reference, so each of them is dropped, moved or
    // returned by the rules any other slot follows. Every other counted slot is empty at entry.
    for (const gc_node_ref_t port : graph.normPorts()) {
        if (port < nodeCount && incomingFormal[port] != 0 && valueIsCounted(graph.view(), port) &&
            plan.dataIndexByRef[port] != 0) {
            plan.slotFormalSlots.push_back(plan.dataIndexByRef[port]);
        }
    }
    const size_t declaredWith = declaredWithPorts(graph);
    const auto withPorts      = graph.withPorts();
    for (size_t at = 0; at < withPorts.size(); ++at) {
        const gc_node_ref_t port = withPorts[at];
        if (port < nodeCount && valueIsCounted(graph.view(), port) &&
            (at < declaredWith || tableUses.externalValue[port] != 0) &&
            plan.dataIndexByRef[port] != 0) {
            plan.slotFormalSlots.push_back(plan.dataIndexByRef[port]);
        }
    }
    for (const gc_node_ref_t port : graph.closureNodes()) {
        if (port < nodeCount && valueIsCounted(graph.view(), port) &&
            plan.dataIndexByRef[port] != 0) {
            plan.slotFormalSlots.push_back(plan.dataIndexByRef[port]);
        }
    }
    std::vector<uint8_t> arrivesFull(nodeCount, 0);
    for (size_t value = 0; value < nodeCount; ++value) {
        if (!incomingCarried[value].empty() && incomingCarried[value].front() == value &&
            (incomingFormal[value] != 0 || tableUses.externalValue[value] != 0)) {
            arrivesFull[value] = 1;
        }
    }

    // The values an edge hands to the node that reads it: the same precedence the uses walk uses.
    const auto valuesOnEdge = [&](gc_node_ref_t pred) -> const std::vector<gc_node_ref_t> * {
        if (!further[pred].empty()) {
            return &further[pred];
        }
        if (!incomingCarried[pred].empty()) {
            return &incomingCarried[pred];
        }
        if (!carried[pred].empty()) {
            return &carried[pred];
        }
        return nullptr;
    };
    const auto constantBehind = [&](auto &&self, gc_node_ref_t at) -> gc_node_ref_t {
        if (at >= nodeCount) {
            return kInvalidNodeRef;
        }
        const GCNode *node = graph.node(at);
        if (node == nullptr) {
            return kInvalidNodeRef;
        }
        if (node->kind == GCNodeKind::Data) {
            return at;
        }
        if (!forwardsItsValue(graph.view(), at)) {
            return kInvalidNodeRef;
        }
        gc_node_ref_t found = kInvalidNodeRef;
        for (const gc_node_ref_t predecessor : dataPredecessorsReadAsValues(graph, at)) {
            if (predecessor >= nodeCount || !further[predecessor].empty() ||
                !carried[predecessor].empty() || !incomingCarried[predecessor].empty()) {
                return kInvalidNodeRef;
            }
            const gc_node_ref_t constant = self(self, predecessor);
            if (constant == kInvalidNodeRef) {
                return kInvalidNodeRef;
            }
            if (found != kInvalidNodeRef && found != constant) {
                return kInvalidNodeRef;
            }
            found = constant;
        }
        return found;
    };

    struct Use {
        uint32_t position = 0;
        bool install      = false;
        // A place the reference comes back at, written where a fork group's chains meet: it is a
        // use that reads nothing and installs nothing, and it is the value's last use when nothing
        // after the group reads it.
        bool release = false;
        // A round's result that is a run the collection takes element by element: the install is
        // a `Spread` of the run into the holder, not a copy or move of the whole value.
        // `spreadCopies` is set when the run the round hands out is not the round's own (a formal,
        // a capture, a value of an enclosing frame or of an enclosing repetition): its members are
        // copied and the run is kept.
        bool spread       = false;
        bool spreadCopies = false;
        ExecPlan::SlotRef target;
        uint32_t scope = 0;
        /// A use inside a repetition's body of a value the repetition does not make: the body
        /// reads it or copies it at `bodyScope`, the slot stays full through the rounds, and the
        /// reference comes back on the path that leaves the repetition, at `bodyDropAt` under
        /// `bodyDropScope`, when the last use on that path is this one.
        uint32_t bodyScope     = 0;
        uint32_t bodyDropAt    = 0;
        uint32_t bodyDropScope = 0;
    };
    std::vector<std::vector<Use>> usesOf(nodeCount);
    std::vector<std::vector<Row>> readsAt(count + 1);
    std::vector<std::vector<Row>> copiesAt(count + 1);
    std::vector<std::vector<Row>> unpacksAt(count + 1);
    std::vector<std::vector<Row>> spreadsAt(count + 1);
    std::vector<std::vector<Row>> movesAt(count + 1);
    std::vector<std::vector<Row>> makesAt(count + 1);
    std::vector<std::vector<Row>> dropsAt(count + 1);
    // A row at a branch's head or merge that belongs to one arm carries that arm's scope: the
    // check runs it only on the path that takes the arm. The scope number is one plus the arm's
    // place in the plan's arm table (1 + branch.armBegin + arm); zero is a row every path runs.
    const auto armScope = [&](size_t branch, size_t arm) {
        return 1u + plan.branches[branch].armBegin + static_cast<uint32_t>(arm);
    };
    const auto noteAt = [&](gc_node_ref_t pred,
                            bool install,
                            const ExecPlan::SlotRef &target,
                            uint32_t position,
                            uint32_t scope,
                            bool spread       = false,
                            bool spreadCopies = false) {
        const gc_node_ref_t behind =
            pred < nodeCount ? valueBehindGates(graph, pred) : kInvalidNodeRef;
        if (behind < nodeCount && graph.view().isBranchValue(behind)) {
            // A branch's own node carries the value its arms installed at the merge: a reader or a
            // taker of the branch reads or takes that slot, not the values the arms read. A gate
            // that forwards the branch's value (the exit gate of the region an arm ends in) reads
            // that same slot, so the use belongs to the branch's node.
            if (valueIsCounted(graph.view(), behind)) {
                usesOf[behind].push_back(
                    Use{.position     = position,
                        .install      = install,
                        .spread       = spread,
                        .spreadCopies = spreadCopies,
                        .target       = target,
                        .scope        = scope});
            }
            return;
        }
        const std::vector<gc_node_ref_t> *values = valuesOnEdge(pred);
        if (values == nullptr) {
            const gc_node_ref_t constant = constantBehind(constantBehind, pred);
            if (constant != kInvalidNodeRef && valueIsCounted(graph.view(), constant) && install) {
                if (spread) {
                    // A constant run is spread the same way: the constant pool keeps its own
                    // reference and the holder takes the elements' references.
                    spreadsAt[position].push_back(
                        Row{.kind = Kind::Spread,
                            .from = holderRef(Holder::Constant, static_cast<uint32_t>(constant)),
                            .to   = target,
                            .unpackCopies = true,
                            .scope        = scope});
                } else {
                    // A constant is the program's: a copy is the only way it reaches a holder.
                    copiesAt[position].push_back(
                        Row{.kind  = Kind::Copy,
                            .from  = holderRef(Holder::Constant, static_cast<uint32_t>(constant)),
                            .to    = target,
                            .scope = scope});
                }
            }
            return;
        }
        for (const gc_node_ref_t value : *values) {
            if (value >= nodeCount || !valueIsCounted(graph.view(), value)) {
                continue;
            }
            usesOf[value].push_back(
                Use{.position     = position,
                    .install      = install,
                    .spread       = spread,
                    .spreadCopies = spreadCopies,
                    .target       = target,
                    .scope        = scope});
        }
    };

    for (size_t position = 0; position < count; ++position) {
        const gc_node_ref_t at = plan.topo[position];
        const GCNode *node     = graph.node(at);
        if (node == nullptr) {
            continue;
        }
        const camel::graph::NodeKind kind = graph.view().kindOf(at);
        const auto noteEdge =
            [&](gc_node_ref_t pred, bool install, const ExecPlan::SlotRef &target) {
                noteAt(pred, install, target, static_cast<uint32_t>(position), 0);
            };
        switch (kind) {
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Gate:
        case camel::graph::NodeKind::Port:
            break;
        case camel::graph::NodeKind::Oper: {
            if (nodeOperatorOf(graph, at) == NodeOperator::Fill) {
                // A construction installs each member into the aggregate it makes, at the member
                // slot the construction states. The template is the constant the aggregate is
                // cloned from and is not a use; the `with` arguments state the member slots and
                // are constants too. The aggregate itself is made here (the Make row below) and
                // owns the one reference its members are counted under.
                const auto payload = runtime::fillPayloadOf(graph, at);
                if (payload.has_value()) {
                    const auto norm = graph.normInputsOf(at);
                    size_t k        = 0;
                    for (size_t at1 = 1; at1 < norm.size(); ++at1) {
                        noteEdge(
                            norm[at1],
                            true,
                            holderRef(Holder::Aggregate, payload->slotOf(k++)));
                    }
                }
                break;
            }
            // An in-place operand is installed into the operator. The plan can also answer that
            // the update copies: the held value stays where it is and the update only reads it.
            const bool transfers =
                position < plan.refTransfersOperandAt.size() &&
                plan.refTransfersOperandAt[position] != 0 &&
                !(position < plan.storageReuseAt.size() &&
                  plan.storageReuseAt[position] == camel::runtime::StorageReuse::Copy);
            const auto norm = graph.normInputsOf(at);
            for (size_t at1 = 0; at1 < norm.size(); ++at1) {
                if (transfers && at1 == 0) {
                    noteEdge(
                        norm[at1],
                        true,
                        holderRef(Holder::Operator, static_cast<uint32_t>(at)));
                } else {
                    noteEdge(norm[at1], false, {});
                }
            }
            for (const gc_node_ref_t arg : graph.withInputsOf(at)) {
                noteEdge(arg, false, {});
            }
            break;
        }
        case camel::graph::NodeKind::Bind: {
            uint32_t ordinal = 0;
            for (const gc_node_ref_t pred : graph.normInputsOf(at)) {
                noteEdge(pred, true, holderRef(Holder::Aggregate, ordinal++));
            }
            for (const gc_node_ref_t pred : graph.withInputsOf(at)) {
                noteEdge(pred, true, holderRef(Holder::Aggregate, ordinal++));
            }
            break;
        }
        case camel::graph::NodeKind::Func:
        case camel::graph::NodeKind::Call: {
            // Every argument -- a normal one, a `with` formal, a capture of a direct call -- is an
            // install into the callee's formal; for an indirect call the callee's captures are
            // copies it takes from the function value at its own entry. The function value of an
            // indirect call is the one argument that is only read.
            const auto norm  = graph.normInputsOf(at);
            const auto with  = graph.withInputsOf(at);
            uint32_t ordinal = 0;
            for (const gc_node_ref_t arg : norm) {
                noteEdge(arg, true, holderRef(Holder::CalleeFormal, ordinal++));
            }
            if (kind == camel::graph::NodeKind::Call) {
                if (!with.empty()) {
                    noteEdge(with.front(), false, {}); // the function value is read
                }
                for (size_t at1 = 1; at1 < with.size(); ++at1) {
                    noteEdge(with[at1], true, holderRef(Holder::CalleeFormal, ordinal++));
                }
            } else {
                for (const gc_node_ref_t arg : with) {
                    noteEdge(arg, true, holderRef(Holder::CalleeFormal, ordinal++));
                }
            }
            break;
        }
        default:
            break;
        }
    }

    // A JOIN's rows: the recipe is made in the join's slot where the join stands, the graph's
    // parameters and every value the segments read from outside the join are read there (the
    // recipe keeps its own copies; the frame gives its reference back at the value's last use), and
    // the segments' rows run in position order as any other rows do. A segment's result the segment
    // itself makes is read out where the segment ends and the frame gives its reference back there;
    // a result that is a parameter or a value the segments read from outside gives nothing of its
    // own. The frame the segments run in holds the captures and the values they make, so the
    // captures are full on the main path as well and the made values sit in slots the main path
    // leaves empty: the walk carries both with one state.
    {
        const auto slotValueOf = [&](gc_data_idx_t slot) -> gc_node_ref_t {
            if (slot <= 0) {
                return kInvalidNodeRef;
            }
            for (size_t position = 0; position < count; ++position) {
                const gc_node_ref_t at = plan.topo[position];
                if (at >= nodeCount || at >= plan.dataIndexByRef.size() ||
                    plan.dataIndexByRef[at] != slot || !valueIsCounted(graph.view(), at)) {
                    continue;
                }
                const gc_node_ref_t value = valueBehindGates(graph, at);
                if (value >= nodeCount || value >= plan.dataIndexByRef.size() ||
                    plan.dataIndexByRef[value] != slot || !valueIsCounted(graph.view(), value)) {
                    continue;
                }
                if ((!carried[value].empty() && carried[value].front() == value) ||
                    arrivesFull[value] != 0 || graph.view().isBranchValue(value)) {
                    return value;
                }
            }
            return kInvalidNodeRef;
        };
        const auto joinCapture = [&](const ExecJoin &join, gc_node_ref_t value) {
            if (value >= nodeCount || !valueIsCounted(graph.view(), value)) {
                return;
            }
            const gc_data_idx_t slot =
                value < plan.dataIndexByRef.size() ? plan.dataIndexByRef[value] : 0;
            if (slot <= 0) {
                return;
            }
            for (const Use &use : usesOf[value]) {
                if (use.position == join.position && use.scope == 0 && !use.install) {
                    return;
                }
            }
            usesOf[value].push_back(Use{.position = join.position, .install = false});
        };
        for (const ExecJoin &join : plan.joins) {
            for (const gc_node_ref_t port : graph.normPorts()) {
                joinCapture(join, port);
            }
            for (const gc_node_ref_t port : graph.withPorts()) {
                joinCapture(join, port);
            }
            for (const gc_data_idx_t slot : join.inputSlots) {
                if (slot <= 0) {
                    continue; // a constant of the static area: the recipe keeps it, no frame cell
                }
                // The capture is the recipe's own copy of a value the count owns: a slot the
                // segments read that holds no counted value has nothing to copy, and the rows
                // below write none of it (`joinCapture`). A slot whose counted value the walk does
                // not place is still a shape the rows do not answer.
                gc_node_ref_t slotNode = kInvalidNodeRef;
                for (size_t position = 0; position < count; ++position) {
                    const gc_node_ref_t at = plan.topo[position];
                    if (at < nodeCount && at < plan.dataIndexByRef.size() &&
                        plan.dataIndexByRef[at] == slot) {
                        slotNode = at;
                        break;
                    }
                }
                if (slotNode == kInvalidNodeRef) {
                    plan.slotRowRefusal = "join-inputs";
                    plan.slotRows.clear();
                    return;
                }
                if (!valueIsCounted(graph.view(), slotNode)) {
                    continue;
                }
                const gc_node_ref_t value = slotValueOf(slot);
                if (value == kInvalidNodeRef) {
                    plan.slotRowRefusal = "join-inputs";
                    plan.slotRows.clear();
                    return;
                }
                joinCapture(join, value);
            }
            for (const ExecJoinSegment &segment : join.segments) {
                if (segment.begin == UINT32_MAX) {
                    continue; // a result made before the join is one of its captures
                }
                const gc_node_ref_t result = slotValueOf(segment.resultSlot);
                if (result == kInvalidNodeRef || arrivesFull[result] != 0) {
                    continue;
                }
                uint32_t madeAt =
                    result < plan.topoIndexByRef.size() ? plan.topoIndexByRef[result] : UINT32_MAX;
                for (const ExecBranch &branch : plan.branches) {
                    if (branch.value == result) {
                        madeAt = branch.merge; // a branch's value is full where the arms meet
                    }
                }
                if (madeAt == UINT32_MAX || madeAt < segment.begin || madeAt >= segment.end) {
                    if (madeAt >= join.begin && madeAt < join.position) {
                        // A segment's result the segment before it made: the segment that made the
                        // value gives it back at its own end, and the later segment reads an empty
                        // slot. The rows do not answer for that shape yet.
                        plan.slotRowRefusal = "join-refs";
                        plan.slotRows.clear();
                        return;
                    }
                    continue;
                }
                bool already = false;
                for (const Use &use : usesOf[result]) {
                    if (use.position == segment.end && use.scope == 0 && !use.install) {
                        already = true;
                        break;
                    }
                }
                if (!already) {
                    usesOf[result].push_back(Use{.position = segment.end, .install = false});
                }
            }
        }
    }

    // A branch's edges: the selector is read where the arm is chosen and each arm installs its
    // result into the branch's slot where the arms meet, on the path that takes it. The branch's
    // own node is not an operator and makes nothing at either of its positions.
    for (size_t b = 0; b < plan.branches.size(); ++b) {
        const ExecBranch &branch = plan.branches[b];
        const auto norm          = graph.normInputsOf(branch.pick);
        if (!norm.empty()) {
            noteAt(norm.front(), false, {}, branch.head, 0);
        }
        for (const gc_node_ref_t input : graph.withInputsOf(branch.pick)) {
            noteAt(input, false, {}, branch.head, 0);
        }
        const auto armResults = graph.view().armResultsOf(branch.pick);
        const gc_data_idx_t resultSlot =
            branch.value < plan.dataIndexByRef.size() ? plan.dataIndexByRef[branch.value] : 0;
        if (resultSlot == 0 || !valueIsCounted(graph.view(), branch.value)) {
            // The branch holds no counted value: its arms' results go back where they are made (or
            // belong to a constant), and nothing is installed at the merge.
            continue;
        }
        for (size_t a = 0; a < branch.armCount && a < armResults.size(); ++a) {
            noteAt(armResults[a], true, slotRef(resultSlot), branch.merge, armScope(b, a));
        }
    }

    // A fork group's shared values: the chains of the group read them, so none of those uses is
    // the value's last one. The reference comes back where the group's chains meet: the graph's
    // end for the top-level group, the branch's merge (on the arm holding the group) for a group
    // of an arm's chains. Where the program goes on reading the value, or returns it, that place
    // is not its last use and the row written there is dropped by the placement below.
    for (const ExecPlan::ForkShared &shared : plan.forkShared) {
        const gc_node_ref_t value = shared.value;
        if (value >= nodeCount || !valueIsCounted(graph.view(), value)) {
            continue;
        }
        if (shared.loopIndex != UINT32_MAX || shared.returnAt > count) {
            continue; // a repetition body's group is not answered here (refused above)
        }
        // A value a branch arm makes lives in its slot on that arm's path only: the fork walk reads
        // its uses through the branch's own value, and a return at the graph's end would ask every
        // arm to hold a slot only one of them ever fills. The arm installs it at the merge, and the
        // placement below gives its reference back there.
        if (forkRecordAnsweredByItsArm(plan, shared, count)) {
            continue;
        }
        uint32_t scope = 0;
        if (shared.returnAt != count) {
            // The arm's scope: the head place of the group's first chain says which arm holds it.
            uint32_t place = UINT32_MAX;
            if (shared.chainCount > 0) {
                const uint32_t chain = plan.forkSharedChains[shared.chainBegin];
                if (chain < plan.regionChainHeadPlaces.size()) {
                    place = plan.regionChainHeadPlaces[chain];
                }
            }
            bool inArm = false;
            for (size_t b = 0; b < plan.branches.size() && !inArm; ++b) {
                const ExecBranch &branch = plan.branches[b];
                if (branch.merge != shared.returnAt || place == UINT32_MAX) {
                    continue;
                }
                for (uint32_t arm = 0; arm < branch.armCount && !inArm; ++arm) {
                    const uint32_t entry = plan.branchArmEntries[branch.armBegin + arm];
                    const uint32_t tail  = plan.branchArmTails[branch.armBegin + arm];
                    if (place >= entry && place <= tail) {
                        scope = armScope(b, arm);
                        inArm = true;
                    }
                }
            }
            if (!inArm) {
                // A fork group's shared value comes back where the arms of its branch meet, and
                // the place its head stands at has to be on one of those arms' paths: a return
                // with no arm to take it has no row the walk can write, and the check would see
                // only a full slot no path gives back.
                plan.slotRowRefusal = "fork-shared-arm";
                plan.slotRows.clear();
                return;
            }
        }
        usesOf[value].push_back(Use{.position = shared.returnAt, .release = true, .scope = scope});
    }

    // The rows of the repetitions: the space is read every round on the round path and comes back
    // on the path that leaves the repetition; its element is made into the body's port, and the
    // port's uses are the walk's (the branch rules of slot-ownership.cn.md §4 apply in a body as
    // they do anywhere). A repetition keeps three scopes, after the branch arms: the entry, the
    // round and the exit, `1 + armCount + 3 * loop`, `+ 1`, `+ 2`
    // (ExecPlan::SlotRow::scope), so a row of the entry runs on every path that takes the
    // repetition, a row of the round on the paths a round runs, and a row of the exit on the path
    // that leaves it. A value a repetition keeps full around its rounds -- its element and its
    // state ports -- is placed by the walk with the arm/loop scopes set on its uses by the block
    // that writes the port, and those values keep no place in `slotOf`: the repetition's own rows
    // make them.
    std::vector<uint8_t> loopPortMark(nodeCount, 0);
    // The values some repetition reads as its space: the repetition's own rows read the space
    // and give it back, so what makes the value hands it over and puts no row of its own.
    std::vector<uint8_t> loopIterableOf(nodeCount, 0);
    for (const ExecLoop &other : plan.loops) {
        if (other.iterableSlot <= 0 || other.position >= count) {
            continue;
        }
        const auto otherNorm = graph.normInputsOf(plan.topo[other.position]);
        if (otherNorm.empty()) {
            continue;
        }
        const gc_node_ref_t space = valueBehindGates(graph, otherNorm.front());
        if (space < nodeCount && valueIsCounted(graph.view(), space)) {
            loopIterableOf[space] = 1;
        }
    }
    std::vector<gc_node_ref_t> loopOwnedValues;
    // The values a repetition keeps around its rounds -- its element, its state ports -- are
    // placed by the walk with the rules of §4, the same walk the other values get, so a branch in
    // the body reads them the way it reads any value. The entry rows and the round and exit rows
    // of a repetition carry the scopes `1 + armCount + 3 * loop` (the entry), `+ 1` (the round)
    // and `+ 2` (the exit): a row of the entry moment runs where the repetition is entered, before
    // either path starts.
    struct PortPlace {
        gc_node_ref_t value = kInvalidNodeRef;
        gc_data_idx_t slot  = 0;
        uint32_t from       = 0;
        uint32_t to         = 0;
        uint32_t dropAt     = 0;
        uint32_t dropScope  = 0;
        uint32_t usedScope  = 0;
    };
    std::vector<PortPlace> portPlaces;
    // A repetition's value is its own reference: the path that leaves gives it back when no row
    // reads it, unless it is the graph's result -- the caller takes that over, so the result leaves
    // the frame at the graph's end the way any other value's does.
    const auto settleUnusedValue =
        [&](const ExecLoop &loop, gc_node_ref_t loopNode, uint32_t exitScope, bool alwaysDrop) {
            if (loopNode == plan.tailValueRef) {
                loopPortMark[loopNode] = 1;
                loopOwnedValues.push_back(loopNode);
                movesAt[count].push_back(
                    Row{.kind = Kind::Move,
                        .from = slotRef(loop.stateSlot),
                        .to   = holderRef(Holder::Return, 0)});
                return;
            }
            if (alwaysDrop || loopIterableOf[loopNode] == 0) {
                dropsAt[loop.position].push_back(
                    Row{.kind = Kind::Drop, .from = slotRef(loop.stateSlot), .scope = exitScope});
            }
            loopPortMark[loopNode] = 1;
            loopOwnedValues.push_back(loopNode);
        };
    {
        const uint32_t armCount = static_cast<uint32_t>(plan.branchArmEntries.size());
        for (size_t li = 0; li < plan.loops.size(); ++li) {
            const ExecLoop &loop         = plan.loops[li];
            if (loop.guard) {
                // The kept each's guard record stands after the real repetitions and names no
                // rows: the condition's rows are the walk's, under the repetition's own scopes.
                continue;
            }
            const uint32_t entryScope    = 1u + armCount + 3u * static_cast<uint32_t>(li);
            const uint32_t roundScope    = entryScope + 1u;
            const uint32_t exitScope     = roundScope + 1u;
            const uint32_t testPos       = loop.testAt;
            const gc_node_ref_t loopNode = plan.topo[loop.position];
            const auto norm              = graph.normInputsOf(loopNode);
            // The operands a region hands the state port: an operand of the region's fill
            // installs the state into that member, an in-place operand of an operator
            // installs it into the operator, and any other operand is a read. A call or a
            // `with` argument that takes the state port hands it to someone else.
            const auto scanStatePort = [&](gc_node_ref_t portNode,
                                           uint32_t from,
                                           uint32_t to,
                                           std::vector<Use> &found,
                                           bool &ok) {
                for (uint32_t pos = from; pos < to && ok; ++pos) {
                    const gc_node_ref_t at = plan.topo[pos];
                    if (at >= nodeCount) {
                        continue;
                    }
                    const camel::graph::NodeKind kind = graph.view().kindOf(at);
                    if (kind == camel::graph::NodeKind::Data ||
                        kind == camel::graph::NodeKind::Gate ||
                        kind == camel::graph::NodeKind::Port ||
                        kind == camel::graph::NodeKind::Pick ||
                        kind == camel::graph::NodeKind::Bind) {
                        continue;
                    }
                    if (kind == camel::graph::NodeKind::Loop) {
                        // A repetition inside this one reads its space and its first states with
                        // its own rows: its state that is this port is a use at its entry.
                        continue;
                    }
                    const auto operands = graph.normInputsOf(at);
                    if (kind == camel::graph::NodeKind::Call ||
                        kind == camel::graph::NodeKind::Func) {
                        // A call hands its arguments to the callee's formals, as the rows
                        // of any counted value do; the function value of an indirect call
                        // is only read.
                        const auto with        = graph.withInputsOf(at);
                        uint32_t ordinal       = 0;
                        const auto noteInstall = [&](gc_node_ref_t arg) {
                            if (arg < nodeCount && valueBehindGates(graph, arg) == portNode) {
                                found.push_back(
                                    Use{.position = pos,
                                        .install  = true,
                                        .target   = holderRef(Holder::CalleeFormal, ordinal)});
                            }
                            ++ordinal;
                        };
                        const auto noteRead = [&](gc_node_ref_t arg) {
                            if (arg < nodeCount && valueBehindGates(graph, arg) == portNode) {
                                Use use{.position = pos};
                                found.push_back(use);
                            }
                        };
                        for (const gc_node_ref_t pred : operands) {
                            noteInstall(pred);
                        }
                        for (size_t at1 = 0; at1 < with.size(); ++at1) {
                            if (kind == camel::graph::NodeKind::Call && at1 == 0) {
                                noteRead(with[at1]);
                            } else {
                                noteInstall(with[at1]);
                            }
                        }
                        continue;
                    }
                    for (const gc_node_ref_t arg : graph.withInputsOf(at)) {
                        if (arg < nodeCount && valueBehindGates(graph, arg) == portNode) {
                            ok = false;
                        }
                    }
                    if (ok && kind != camel::graph::NodeKind::Oper) {
                        for (const gc_node_ref_t pred : operands) {
                            if (pred < nodeCount && valueBehindGates(graph, pred) == portNode) {
                                ok = false;
                            }
                        }
                        continue;
                    }
                    const bool isFill = ok && nodeOperatorOf(graph, at) == NodeOperator::Fill;
                    std::optional<runtime::FillPayload> payload;
                    if (isFill) {
                        payload = runtime::fillPayloadOf(graph, at);
                    }
                    const bool transfers =
                        pos < plan.refTransfersOperandAt.size() &&
                        plan.refTransfersOperandAt[pos] != 0 &&
                        !(pos < plan.storageReuseAt.size() &&
                          plan.storageReuseAt[pos] == camel::runtime::StorageReuse::Copy);
                    for (size_t at1 = 0; at1 < operands.size() && ok; ++at1) {
                        const gc_node_ref_t pred = operands[at1];
                        if (pred >= nodeCount || valueBehindGates(graph, pred) != portNode) {
                            continue;
                        }
                        Use use{.position = pos};
                        if (isFill) {
                            if (!payload.has_value() || at1 == 0) {
                                ok = false;
                                break;
                            }
                            use.install = true;
                            use.target  = holderRef(Holder::Aggregate, payload->slotOf(at1 - 1));
                        } else if (transfers && at1 == 0) {
                            use.install = true;
                            use.target  = holderRef(Holder::Operator, static_cast<uint32_t>(at));
                        }
                        found.push_back(use);
                    }
                }
            };
            // A branch arm whose result is the port itself installs it into the branch's slot
            // where the arms meet, on that arm's path: the port's last use on that path, or
            // one of its uses when the branch's value is read again after the arms meet.
            const auto scanArmInstalls =
                [&](gc_node_ref_t portNode, uint32_t from, uint32_t to, std::vector<Use> &found) {
                    for (size_t b = 0; b < plan.branches.size(); ++b) {
                        const ExecBranch &branch = plan.branches[b];
                        if (branch.merge < from || branch.merge > to || branch.value >= nodeCount ||
                            branch.value >= plan.dataIndexByRef.size() ||
                            plan.dataIndexByRef[branch.value] == 0 ||
                            !valueIsCounted(graph.view(), branch.value)) {
                            continue;
                        }
                        const auto armResults = graph.view().armResultsOf(branch.pick);
                        for (uint32_t arm = 0; arm < branch.armCount && arm < armResults.size();
                             ++arm) {
                            if (armResults[arm] < nodeCount &&
                                valueBehindGates(graph, armResults[arm]) == portNode) {
                                found.push_back(
                                    Use{.position = branch.merge,
                                        .install  = true,
                                        .target   = slotRef(plan.dataIndexByRef[branch.value]),
                                        .scope    = armScope(b, arm)});
                            }
                        }
                    }
                };

            const gc_node_ref_t iterableNode = valueBehindGates(graph, norm.front());
            // Where this repetition stands: in an arm of a branch, inside another repetition's
            // body, or at the top of the path. A node that runs before the repetition and outside
            // the arm or the enclosing repetition runs on every path, so a row that puts
            // something in place for the rounds stands at the repetition's entry instead.
            bool inArm        = false;
            uint32_t armStart = 0;
            for (const ExecBranch &branch : plan.branches) {
                for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                    const uint32_t entry = plan.branchArmEntries[branch.armBegin + arm];
                    const uint32_t tail  = plan.branchArmTails[branch.armBegin + arm];
                    if (entry < branch.merge && entry <= loop.begin && loop.begin <= tail &&
                        (!inArm || entry > armStart)) {
                        inArm    = true;
                        armStart = entry;
                    }
                }
            }
            bool nested          = false;
            uint32_t outerTestAt = 0;
            for (const ExecLoop &other : plan.loops) {
                if (&other == &loop) {
                    continue;
                }
                if (other.begin < loop.begin && loop.position < other.position &&
                    (!nested || other.testAt < outerTestAt)) {
                    nested      = true;
                    outerTestAt = other.testAt;
                }
            }
            uint32_t ownStart = inArm ? armStart : 0;
            if (nested && outerTestAt + 1 > ownStart) {
                ownStart = outerTestAt + 1;
            }
            // A keyed EACH reads one sequence per source: its own `keyedSources` name the slots,
            // the first of which is the space of any other repetition. Every source is read at the
            // test and given back the same way.
            const size_t spaceCount = loop.keyed && !loop.keyedSources.empty()
                                          ? std::min(loop.keyedSources.size(), norm.size())
                                          : 1u;
            for (size_t space = 0; space < spaceCount; ++space) {
                const gc_node_ref_t spaceNode =
                    space == 0 ? iterableNode : valueBehindGates(graph, norm[space]);
                const gc_data_idx_t spaceSlot =
                    loop.keyed
                        ? (space < loop.keyedSources.size() ? loop.keyedSources[space].slot : 0)
                        : loop.iterableSlot;
                if (spaceNode >= nodeCount || !valueIsCounted(graph.view(), spaceNode) ||
                    spaceSlot <= 0) {
                    continue;
                }
                readsAt[testPos].push_back(
                    Row{.kind = Kind::Read, .from = slotRef(spaceSlot), .scope = roundScope});
                const bool spaceHeld = !usesOf[spaceNode].empty() || spaceNode == plan.tailValueRef;
                if (spaceHeld) {
                    // The space is read outside the repetition too, or is the graph's result: its
                    // reference belongs to that value's place, so the walk places its other uses
                    // and the repetition's read at the test keeps it full through the rounds. A
                    // read the body does is a use of the outer value at loop.position: the
                    // reference comes back where the last use on the leaving path stands, at the
                    // repetition's end when that is the body's last read.
                    if (spaceNode != plan.tailValueRef) {
                        usesOf[spaceNode].push_back(
                            Use{.position      = loop.position,
                                .bodyScope     = roundScope,
                                .bodyDropAt    = loop.position,
                                .bodyDropScope = exitScope});
                    }
                } else {
                    // The space comes back on the path that leaves the repetition that reads it
                    // last: a second repetition over the same array still reads it after the first
                    // one has left, so the first one's leaving path keeps it full.
                    bool lastReader = true;
                    for (size_t other = 0; other < plan.loops.size(); ++other) {
                        if (other == li || plan.loops[other].position <= loop.position) {
                            continue;
                        }
                        const gc_node_ref_t otherNode = plan.topo[plan.loops[other].position];
                        const auto otherNorm          = graph.normInputsOf(otherNode);
                        if (!otherNorm.empty() &&
                            valueBehindGates(graph, otherNorm.front()) == spaceNode) {
                            lastReader = false;
                            break;
                        }
                    }
                    // A space the frame holds before a repetition this one stands inside of is kept
                    // full through that repetition's rounds: its reference comes back on the path
                    // that leaves the outermost such repetition, not on this one's leaving path,
                    // which runs inside that repetition's round. Only the repetition that reads the
                    // space last keeps it for the enclosing one: when a later repetition reads the
                    // same space, that reader gives it back and this one leaves it full, as at the
                    // top of a path.
                    const uint32_t spaceMadeAt = spaceNode < plan.topoIndexByRef.size()
                                                     ? plan.topoIndexByRef[spaceNode]
                                                     : UINT32_MAX;
                    size_t keeper              = plan.loops.size();
                    for (size_t other = 0; other < plan.loops.size(); ++other) {
                        const ExecLoop &around = plan.loops[other];
                        if (&around == &loop || around.begin >= loop.begin ||
                            loop.position >= around.position) {
                            continue;
                        }
                        if (spaceMadeAt != UINT32_MAX && spaceMadeAt >= around.begin) {
                            continue;
                        }
                        if (keeper == plan.loops.size() ||
                            around.begin < plan.loops[keeper].begin) {
                            keeper = other;
                        }
                    }
                    if (lastReader && keeper != plan.loops.size()) {
                        dropsAt[plan.loops[keeper].position].push_back(
                            Row{.kind  = Kind::Drop,
                                .from  = slotRef(spaceSlot),
                                .scope = 1u + armCount + 3u * static_cast<uint32_t>(keeper) + 2u});
                    } else if (lastReader) {
                        // A repetition inside an arm whose space is full where the arms begin gives
                        // the space back where the arms meet, on each arm's path: the arm that runs
                        // the repetition would otherwise empty it on its leaving path while the
                        // other arms still hold it, and the arms would meet on different states.
                        // The branch that stands outermost around the repetition with the space
                        // already held at its head is where that happens; a space the arm itself
                        // makes is held on that arm's path alone and comes back on the repetition's
                        // leaving path, as at the top of a path.
                        uint32_t armMergeAt = 0;
                        if (inArm) {
                            const uint32_t spacePos = spaceNode < plan.topoIndexByRef.size()
                                                          ? plan.topoIndexByRef[spaceNode]
                                                          : UINT32_MAX;
                            if (spacePos != UINT32_MAX) {
                                for (const ExecBranch &branch : plan.branches) {
                                    if (spacePos > branch.head || branch.merge <= loop.position) {
                                        continue;
                                    }
                                    bool holds = false;
                                    for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                                        const uint32_t entry =
                                            plan.branchArmEntries[branch.armBegin + arm];
                                        const uint32_t tail =
                                            plan.branchArmTails[branch.armBegin + arm];
                                        if (entry < branch.merge && entry <= loop.begin &&
                                            loop.begin <= tail) {
                                            holds = true;
                                            break;
                                        }
                                    }
                                    if (holds && branch.merge > armMergeAt) {
                                        armMergeAt = branch.merge;
                                    }
                                }
                            }
                        }
                        if (armMergeAt > 0) {
                            dropsAt[armMergeAt].push_back(
                                Row{.kind = Kind::Drop, .from = slotRef(spaceSlot)});
                        } else {
                            // The path that leaves runs the repetition's first position and then
                            // the positions before the test: the row that gives the space back
                            // stands on the first position, so the leaving path gives it back
                            // whichever region the test follows.
                            dropsAt[loop.begin].push_back(
                                Row{.kind  = Kind::Drop,
                                    .from  = slotRef(spaceSlot),
                                    .scope = exitScope});
                        }
                    }
                    loopOwnedValues.push_back(spaceNode);
                }
            }
            // A keyed EACH's value is the map or stream the runtime fills, written by the keyed
            // rows below: its sources are its space, not the recipe's.
            if (loop.delivers && !loop.keyed) {
                // A repetition that delivers its rounds hands a run to the consumer: the frame
                // writes the run's recipe into the repetition's own slot where the repetition
                // stands and runs no round of its own, and the rounds run when a consumer asks.
                // The rows are the slot made on the path that leaves the repetition (this frame
                // has no round to run, so no row runs on both paths), the values the recipe keeps
                // read and given back there -- the graph's parameters -- the space and the body's
                // outer values written above, and the value placed by the walk below. The body's
                // and the condition's own nodes ask for no row here: this frame runs neither.
                const auto refuseDeliver = [&](const char *why) {
                    plan.slotRowRefusal = why;
                    plan.slotRows.clear();
                };
                if (loop.position >= count || loop.begin > loop.testAt ||
                    loop.testAt >= loop.position || plan.topo[loop.position] >= graph.nodeCount()) {
                    refuseDeliver("loop-deliver-order");
                    return;
                }
                if (loop.guard) {
                    refuseDeliver("loop-deliver-guard");
                    return;
                }
                if (loop.handsOutARun && loop.stateCount != 0) {
                    // A repetition that hands out a run: the body's result is the whole run the
                    // consumer's rounds are, and a state that travels with it lives in a state
                    // tuple the rows do not write yet. Without a state the run changes no row:
                    // the recipe, the captures, the space and the values the body reads from
                    // outside are those of any delivering repetition, and the run itself is
                    // the consumer's value, made and given back in its own frame.
                    refuseDeliver("loop-deliver-run");
                    return;
                }
                if (loop.hasFilter &&
                    !(loop.stateCount == 0 ||
                      (loop.collectionCount == 0 && loop.join == ExecLoop::Join::Loop))) {
                    // A delivering repetition with a filter: the refused rounds are the consumer's
                    // to run, and the recipe keeps the filter's nodes. A repetition that collects
                    // nothing reads its filter's nodes the way the body's are read; the other
                    // shapes are not written yet.
                    refuseDeliver("loop-deliver-filter");
                    return;
                }
                const bool tupleStreams =
                    loop.iterates && loop.cursorSlot != UINT32_MAX &&
                    graph.view().typeOf(iterableNode) != nullptr &&
                    graph.view().typeOf(iterableNode)->code() == camel::core::type::TypeCode::Tuple;
                // The body's ports before its state's: its first port (the element, or the round's
                // number when the space is several sequences one of which is a stream), an EACH's
                // index when it has one, and then one port per stream component the run pulls.
                size_t bodyLead = 0;
                if (loop.iterates) {
                    if (tupleStreams) {
                        bodyLead = loop.join != ExecLoop::Join::Loop ? 2u : 1u;
                        bodyLead += loop.cursorCount;
                    } else {
                        bodyLead =
                            1u + (loop.join != ExecLoop::Join::Loop && loop.indexPortSlot != 0
                                      ? 1u
                                      : 0u);
                    }
                }
                const size_t lead = loop.iterates ? 1u : 0u;
                // An EACH over a range names the interval's two bounds as its normal inputs after
                // the space: the space is the pair of them, and the frame writes no row for an
                // integer it does not count.
                const size_t bounds =
                    loop.join != ExecLoop::Join::Loop && loop.intervalIterates ? 2u : 0u;
                if (norm.size() < lead + bounds + loop.stateCount ||
                    norm.size() - lead - bounds - loop.stateCount > 1) {
                    refuseDeliver("loop-deliver-inputs");
                    return;
                }
                const size_t bound = norm.size() - lead - bounds - loop.stateCount;
                if ((bound != 0) != loop.hasSpaceCap) {
                    refuseDeliver("loop-deliver-inputs");
                    return;
                }
                // The values the recipe keeps and the frame holds: read once where the repetition
                // stands, and given back on the path that leaves it. The space is the one the
                // repetition's own rows above read and give back, so it is not taken twice.
                // The state's first values are the repetition's own: the state's rows write their
                // holder, so the recipe's captures do not take them a second time.
                const auto isStateInitial = [&](gc_node_ref_t value) {
                    for (size_t j = 0; j < loop.stateCount; ++j) {
                        if (lead + bound + j < norm.size() &&
                            valueBehindGates(graph, norm[lead + bound + j]) == value) {
                            return true;
                        }
                    }
                    return false;
                };
                const auto capture = [&](const gc_node_ref_t value) {
                    if (value >= nodeCount || value == iterableNode || isStateInitial(value) ||
                        !valueIsCounted(graph.view(), value)) {
                        return;
                    }
                    // A value the frame does not hold in a slot of its own -- a constant of the
                    // static area, whose index names no frame cell -- is kept by the holder the
                    // recipe names for it, and the frame writes no row for it.
                    const gc_data_idx_t slot =
                        value < plan.dataIndexByRef.size() ? plan.dataIndexByRef[value] : 0;
                    if (slot <= 0) {
                        return;
                    }
                    for (const Use &use : usesOf[value]) {
                        if (use.position == loop.position && use.scope == exitScope &&
                            !use.install) {
                            return;
                        }
                    }
                    usesOf[value].push_back(
                        Use{.position = loop.position,
                            .install  = false,
                            .target   = {},
                            .scope    = exitScope});
                };
                // A state the count owns is a value like any other, and this repetition's node slot
                // is the recipe of the sequence it delivers: the state is kept in the round's value
                // slot (the body's result slot) while the rounds run. It starts there from the
                // first value the recipe keeps (a constant from the holder the recipe names, a
                // frame value from the recipe's capture), the round moves it into the condition's
                // port (when there is one) and from there into the body's state port, the body's
                // result is the next state and is made in the round's value slot, and the path that
                // leaves gives the state the rounds left back to the frame. The condition's uses
                // of the state are not its last ones: they read, and copy where they install.
                //
                // A head that declares several state values holds them in one tuple (slot-ownership
                // §5): the states are its members, the round's head unpacks the tuple into the
                // ports -- in the round the tuple is the members' only holder, so they move out of
                // it -- the body's result makes the next tuple in the round's value slot, and the
                // path that leaves gives the tuple back to the frame. A first value two members
                // share reaches the earlier member by copy and leaves its own slot for the later
                // one; a value the body or the condition reads keeps its slot for the rounds.
                bool stateCounted = false;
                if (loop.stateCount > 1 && loop.collectionCount == 0) {
                    for (size_t j = 0; j < loop.stateCount; ++j) {
                        if (valueIsCounted(
                                graph.view(),
                                valueBehindGates(graph, norm[lead + bound + j]))) {
                            stateCounted = true;
                        }
                    }
                }
                if (loop.stateComponents) {
                    // A delivering repetition whose rounds hand out the state the head declares:
                    // each state value keeps a slot of its own, and one value tuple in the state
                    // slot holds them. That tuple is made where the repetition starts and brought
                    // up to date from the components a round writes, so a round hands the one
                    // tuple out; the node's slot is the recipe on the path that leaves this
                    // frame, so no row makes the value there. The body's component nodes are the
                    // values a round hands out, and the body's state ports are the state it read.
                    const size_t stateCount   = loop.stateCount;
                    const size_t collectCount = loop.collectionCount;
                    const auto bodyPorts      = graph.view().regionParameters(loop.bodyRegion);
                    if (loop.hasFilter) {
                        refuseDeliver("loop-components-filter");
                        return;
                    }
                    if (stateCount < 2 || collectCount != 0 || loop.join != ExecLoop::Join::Loop ||
                        loop.stateSlots == nullptr || loop.bodyResultNode >= nodeCount ||
                        loop.stateSlot <= 0 || bodyLead != (lead ? 1u : 0u)) {
                        refuseDeliver("loop-components-shape");
                        return;
                    }
                    if (bodyPorts.size() != stateCount + (lead ? 1u : 0u)) {
                        refuseDeliver("loop-components-ports");
                        return;
                    }
                    const gc_node_ref_t fillNode = loop.elidedFillNode != kInvalidNodeRef
                                                       ? loop.elidedFillNode
                                                       : loop.bodyResultNode;
                    std::optional<runtime::FillPayload> fill;
                    if (fillNode < nodeCount &&
                        graph.view().kindOf(fillNode) == camel::graph::NodeKind::Oper &&
                        nodeOperatorOf(graph, fillNode) == NodeOperator::Fill) {
                        fill = runtime::fillPayloadOf(graph, fillNode);
                    }
                    if (!fill.has_value() || fill->fillKind != runtime::GCFillKind::Tuple ||
                        fill->size() != stateCount || fillNode >= plan.topoIndexByRef.size()) {
                        refuseDeliver("loop-components-fill");
                        return;
                    }
                    const uint32_t fillPos = plan.topoIndexByRef[fillNode];
                    const auto members     = graph.normInputsOf(fillNode);
                    std::vector<uint8_t> counted(stateCount, 0);
                    std::vector<gc_node_ref_t> statePort(stateCount, kInvalidNodeRef);
                    std::vector<gc_node_ref_t> initial(stateCount, kInvalidNodeRef);
                    std::vector<gc_data_idx_t> statePortSlot(stateCount, 0);
                    std::vector<gc_data_idx_t> homeSlot(stateCount, 0);
                    std::vector<gc_node_ref_t> component(stateCount, kInvalidNodeRef);
                    std::vector<uint32_t> componentPos(stateCount, UINT32_MAX);
                    for (size_t j = 0; j < stateCount; ++j) {
                        statePort[j]        = bodyPorts[(lead ? 1u : 0u) + j];
                        homeSlot[j]         = loop.stateSlots[j];
                        const size_t normAt = lead + bound + j;
                        initial[j] = normAt < norm.size() ? valueBehindGates(graph, norm[normAt])
                                                          : kInvalidNodeRef;
                        statePortSlot[j] = statePort[j] < plan.dataIndexByRef.size()
                                               ? plan.dataIndexByRef[statePort[j]]
                                               : 0;
                        counted[j]       = valueIsCounted(graph.view(), statePort[j]) ? 1 : 0;
                        for (size_t other = 0; other < j; ++other) {
                            if (counted[j] && homeSlot[j] == homeSlot[other]) {
                                refuseDeliver("loop-components-slots");
                                return;
                            }
                        }
                        if (homeSlot[j] == 0 || homeSlot[j] == loop.stateSlot ||
                            (counted[j] && (homeSlot[j] < 0 || statePortSlot[j] <= 0 ||
                                            statePortSlot[j] == homeSlot[j]))) {
                            refuseDeliver("loop-components-slots");
                            return;
                        }
                    }
                    // The component of member j is the body node the elided FILL installs there;
                    // the body makes it where it runs, in the slot the state keeps between rounds.
                    for (size_t k = 0; k < fill->size() && k + 1 < members.size(); ++k) {
                        const size_t j           = fill->slotOf(k);
                        const gc_node_ref_t node = valueBehindGates(graph, members[k + 1]);
                        if (j >= stateCount || node >= nodeCount ||
                            node >= plan.topoIndexByRef.size() ||
                            node >= plan.dataIndexByRef.size() ||
                            graph.view().kindOf(node) == camel::graph::NodeKind::Port ||
                            graph.view().kindOf(node) == camel::graph::NodeKind::Gate ||
                            plan.dataIndexByRef[node] != homeSlot[j]) {
                            refuseDeliver("loop-components-fill");
                            return;
                        }
                        component[j]    = node;
                        componentPos[j] = plan.topoIndexByRef[node];
                    }
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (component[j] >= nodeCount) {
                            refuseDeliver("loop-components-fill");
                            return;
                        }
                        if (!counted[j]) {
                            continue;
                        }
                        for (const Use &use : usesOf[component[j]]) {
                            if (use.position == fillPos ||
                                (use.position >= ownStart && use.position <= loop.position &&
                                 use.position < plan.elidedAt.size() &&
                                 plan.elidedAt[use.position] != 0)) {
                                continue;
                            }
                            if (use.release || use.position <= componentPos[j] ||
                                use.position > loop.position) {
                                refuseDeliver("loop-components-use");
                                return;
                            }
                            if (use.install) {
                                copiesAt[use.position].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(homeSlot[j]),
                                        .to    = use.target,
                                        .scope = roundScope});
                            } else {
                                readsAt[use.position].push_back(
                                    Row{.kind  = Kind::Read,
                                        .from  = slotRef(homeSlot[j]),
                                        .scope = roundScope});
                            }
                        }
                        // The state's next value is a branch's value: the arms install it into
                        // the branch's slot (the slot the state keeps) where they meet.
                        bool branchValue = false;
                        for (const ExecBranch &branch : plan.branches) {
                            if (branch.value == component[j] &&
                                branch.value < plan.dataIndexByRef.size() &&
                                plan.dataIndexByRef[branch.value] == homeSlot[j]) {
                                branchValue = true;
                                break;
                            }
                        }
                        if (!branchValue && (graph.view().constantOf(component[j]).has_value() ||
                                             carried[component[j]].empty() ||
                                             carried[component[j]].front() != component[j] ||
                                             arrivesFull[component[j]] != 0)) {
                            refuseDeliver("loop-components-constant");
                            return;
                        }
                    }
                    // The entry: the state's first values into the components' slots and the one
                    // value tuple into the state slot, before the test. A first value of a
                    // counted type keeps a holder the entry writes -- a constant from the holder
                    // the recipe names, a frame value copied out of the recipe's capture, the
                    // later member of a value two states share moved out of its slot, and that
                    // slot's reference given back on the path that leaves. A first value the body
                    // or the condition reads is held for the rounds by the walk's own rows.
                    std::vector<uint8_t> initFirst(stateCount, 0);
                    std::vector<uint8_t> initLast(stateCount, 0);
                    std::vector<uint8_t> initOuter(stateCount, 0);
                    std::vector<gc_data_idx_t> initSlot(stateCount, 0);
                    std::vector<uint32_t> initPos(stateCount, UINT32_MAX);
                    std::vector<uint8_t> initMade(stateCount, 0);
                    std::vector<uint8_t> initConstant(stateCount, 0);
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (!counted[j]) {
                            continue;
                        }
                        const gc_node_ref_t init = initial[j];
                        if (init >= nodeCount) {
                            refuseDeliver("loop-components-init");
                            return;
                        }
                        initConstant[j] = graph.view().constantOf(init).has_value() ? 1 : 0;
                        initSlot[j] =
                            init < plan.dataIndexByRef.size() ? plan.dataIndexByRef[init] : 0;
                        initPos[j]  = init < plan.topoIndexByRef.size() ? plan.topoIndexByRef[init]
                                                                        : UINT32_MAX;
                        initMade[j] = !carried[init].empty() && carried[init].front() == init &&
                                              arrivesFull[init] == 0
                                          ? 1
                                          : 0;
                        bool enclosingPort = false;
                        if (graph.view().kindOf(init) == camel::graph::NodeKind::Port) {
                            for (const ExecLoop &around : plan.loops) {
                                if (&around == &loop || around.begin > loop.begin ||
                                    around.position < loop.position) {
                                    continue;
                                }
                                for (const gc_node_ref_t port :
                                     graph.view().regionParameters(around.bodyRegion)) {
                                    if (port == init) {
                                        enclosingPort = true;
                                    }
                                }
                            }
                        }
                        const bool initIsSpace = loop.iterableSlot > 0 && init == iterableNode;
                        initOuter[j] = !initConstant[j] && (!usesOf[init].empty() || initIsSpace ||
                                                            enclosingPort)
                                           ? 1
                                           : 0;
                        const bool incoming = arrivesFull[init] != 0 || enclosingPort;
                        if (!initConstant[j] && (initSlot[j] <= 0 || (!initMade[j] && !incoming))) {
                            refuseDeliver("loop-components-init");
                            return;
                        }
                        if (initPos[j] == UINT32_MAX || initPos[j] >= loop.begin) {
                            refuseDeliver("loop-components-init");
                            return;
                        }
                        if (initMade[j] && !initOuter[j] && initPos[j] < ownStart) {
                            refuseDeliver("loop-components-init");
                            return;
                        }
                    }
                    // The members that take the same first value: the earlier ones copy it from
                    // the recipe, the last moves it out of its slot. A value the body or the
                    // condition reads keeps its slot for the rounds, so it cannot move out.
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (!counted[j] || initConstant[j]) {
                            continue;
                        }
                        initFirst[j] = 1;
                        initLast[j]  = 1;
                        for (size_t other = 0; other < stateCount; ++other) {
                            if (other == j || initial[other] != initial[j]) {
                                continue;
                            }
                            if (other < j) {
                                initFirst[j] = 0;
                            } else {
                                initLast[j] = 0;
                            }
                        }
                        if (initOuter[j] && !(initFirst[j] && initLast[j])) {
                            refuseDeliver("loop-components-init");
                            return;
                        }
                    }
                    makesAt[loop.begin].push_back(
                        Row{.kind  = Kind::Make,
                            .to    = slotRef(loop.stateSlot),
                            .scope = entryScope});
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (!counted[j]) {
                            continue;
                        }
                        const auto target = slotRef(homeSlot[j]);
                        if (initConstant[j]) {
                            copiesAt[loop.begin].push_back(
                                Row{.kind = Kind::Copy,
                                    .from = holderRef(
                                        Holder::Constant,
                                        static_cast<uint32_t>(initial[j])),
                                    .to    = target,
                                    .scope = entryScope});
                            continue;
                        }
                        if (!initOuter[j] && initFirst[j]) {
                            if (initMade[j]) {
                                makesAt[initPos[j]].push_back(
                                    Row{.kind = Kind::Make, .to = slotRef(initSlot[j])});
                            }
                            loopPortMark[initial[j]] = 1;
                            loopOwnedValues.push_back(initial[j]);
                        }
                        if (!initOuter[j] && initFirst[j] && initLast[j]) {
                            dropsAt[loop.position].push_back(
                                Row{.kind  = Kind::Drop,
                                    .from  = slotRef(initSlot[j]),
                                    .scope = exitScope});
                        }
                        if (initLast[j] && !initFirst[j]) {
                            movesAt[loop.begin].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(initSlot[j]),
                                    .to    = target,
                                    .scope = entryScope});
                        } else {
                            copiesAt[loop.begin].push_back(
                                Row{.kind = Kind::Copy,
                                    .from = holderRef(
                                        Holder::Capture,
                                        static_cast<uint32_t>(initSlot[j])),
                                    .to    = target,
                                    .scope = entryScope});
                        }
                    }
                    // A condition: the state moves to the condition's ports at the head of the
                    // round and from them to the body's ports at the test. The path that takes
                    // no round never moves it, so the slot the state keeps still holds the value
                    // the exit hands on. The condition reads its ports and copies where it
                    // installs; those ports are the repetition's own.
                    std::vector<gc_node_ref_t> condPort(stateCount, kInvalidNodeRef);
                    std::vector<gc_data_idx_t> condSlot(stateCount, 0);
                    if (loop.hasCond) {
                        for (size_t j = 0; j < stateCount; ++j) {
                            condSlot[j] = loop.slots[stateCount + j];
                            if (condSlot[j] <= 0 || condSlot[j] == loop.stateSlot ||
                                condSlot[j] == homeSlot[j] || condSlot[j] == statePortSlot[j]) {
                                refuseDeliver("loop-components-slots");
                                return;
                            }
                            for (size_t other = 0; other < j; ++other) {
                                if (condSlot[j] == condSlot[other]) {
                                    refuseDeliver("loop-components-slots");
                                    return;
                                }
                            }
                            for (uint32_t at = loop.begin;
                                 at < loop.testAt && at < plan.topo.size();
                                 ++at) {
                                const gc_node_ref_t node = plan.topo[at];
                                if (node < nodeCount &&
                                    graph.view().kindOf(node) == camel::graph::NodeKind::Port &&
                                    node < plan.dataIndexByRef.size() &&
                                    plan.dataIndexByRef[node] == condSlot[j]) {
                                    condPort[j] = node;
                                }
                            }
                            if (condPort[j] == kInvalidNodeRef) {
                                refuseDeliver("loop-components-slots");
                                return;
                            }
                        }
                        for (size_t j = 0; j < stateCount; ++j) {
                            if (!counted[j]) {
                                continue;
                            }
                            movesAt[loop.begin].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(homeSlot[j]),
                                    .to    = slotRef(condSlot[j]),
                                    .scope = roundScope});
                            std::vector<Use> condUses;
                            bool condUsesOk = true;
                            scanStatePort(
                                condPort[j],
                                loop.begin + 1,
                                loop.testAt,
                                condUses,
                                condUsesOk);
                            if (!condUsesOk) {
                                refuseDeliver("loop-components-use");
                                return;
                            }
                            for (const Use &use : condUses) {
                                if (use.release || use.position <= loop.begin ||
                                    use.position >= loop.testAt) {
                                    continue;
                                }
                                if (use.install) {
                                    copiesAt[use.position].push_back(
                                        Row{.kind  = Kind::Copy,
                                            .from  = slotRef(condSlot[j]),
                                            .to    = use.target,
                                            .scope = roundScope});
                                } else {
                                    readsAt[use.position].push_back(
                                        Row{.kind  = Kind::Read,
                                            .from  = slotRef(condSlot[j]),
                                            .scope = roundScope});
                                }
                            }
                            loopPortMark[condPort[j]] = 1;
                            loopOwnedValues.push_back(condPort[j]);
                        }
                    }
                    // Each round: the component moves to the body's state port at the head, the
                    // body node writes the next component into the slot the state keeps, and
                    // the state ports' uses follow the round's branch rules.
                    const uint32_t bodyFrom = loop.testAt + 1;
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (counted[j] && loop.hasCond) {
                            movesAt[loop.testAt].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(condSlot[j]),
                                    .to    = slotRef(statePortSlot[j]),
                                    .scope = roundScope});
                        }
                        if (counted[j] && !loop.hasCond && homeSlot[j] != statePortSlot[j]) {
                            movesAt[testPos].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(homeSlot[j]),
                                    .to    = slotRef(statePortSlot[j]),
                                    .scope = roundScope});
                        }
                        const gc_node_ref_t port = statePort[j];
                        if (counted[j]) {
                            std::vector<Use> bodyUses;
                            bool bodyUsesOk = true;
                            scanStatePort(port, bodyFrom, loop.position, bodyUses, bodyUsesOk);
                            if (!bodyUsesOk) {
                                refuseDeliver("loop-components-use");
                                return;
                            }
                            scanArmInstalls(port, bodyFrom, loop.position, bodyUses);
                            for (const Use &use : bodyUses) {
                                usesOf[port].push_back(use);
                            }
                            portPlaces.push_back(
                                PortPlace{
                                    .value     = port,
                                    .slot      = statePortSlot[j],
                                    .from      = bodyFrom,
                                    .to        = loop.position,
                                    .dropAt    = testPos,
                                    .dropScope = roundScope,
                                    .usedScope = roundScope});
                        }
                        loopPortMark[port] = 1;
                        loopOwnedValues.push_back(port);
                    }
                    for (size_t j = 0; j < stateCount; ++j) {
                        bool branchValue = false;
                        for (const ExecBranch &branch : plan.branches) {
                            if (branch.value == component[j] &&
                                branch.value < plan.dataIndexByRef.size() &&
                                plan.dataIndexByRef[branch.value] == homeSlot[j]) {
                                branchValue = true;
                                break;
                            }
                        }
                        if (counted[j] && !branchValue) {
                            makesAt[componentPos[j]].push_back(
                                Row{.kind  = Kind::Make,
                                    .to    = slotRef(homeSlot[j]),
                                    .scope = roundScope});
                        }
                        loopPortMark[component[j]] = 1;
                        loopOwnedValues.push_back(component[j]);
                    }
                    loopPortMark[loop.bodyResultNode] = 1;
                    loopOwnedValues.push_back(loop.bodyResultNode);
                    if (fillNode != loop.bodyResultNode) {
                        loopPortMark[fillNode] = 1;
                        loopOwnedValues.push_back(fillNode);
                    }
                    // The constructions the plan elides (the body's result and, for a collection
                    // kept last-only, the tuple of state components it installs there) are not
                    // run and make nothing: no rows for their slots, and the uses they would
                    // make of the state components do not happen.
                    for (size_t at = 0; at < plan.elidedAt.size() && at < plan.topo.size(); ++at) {
                        if (at < ownStart || at > loop.position || plan.elidedAt[at] == 0) {
                            continue;
                        }
                        const gc_node_ref_t node = plan.topo[at];
                        if (node < nodeCount && loopPortMark[node] == 0) {
                            loopPortMark[node] = 1;
                            loopOwnedValues.push_back(node);
                        }
                    }
                    // Each round's end: the components a round wrote become the tuple's members,
                    // and the components' own slots keep them for the round after. The value the
                    // node is on the path that leaves is the recipe, so the tuple the entry made
                    // is not made again.
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (counted[j]) {
                            copiesAt[loop.position].push_back(
                                Row{.kind  = Kind::Copy,
                                    .from  = slotRef(homeSlot[j]),
                                    .to    = holderRef(Holder::Aggregate, static_cast<uint32_t>(j)),
                                    .scope = roundScope});
                        }
                    }
                    // The path that leaves the repetition: the counted components moved into the
                    // members of the tuple the entry made.
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (counted[j]) {
                            movesAt[loop.position].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(homeSlot[j]),
                                    .to    = holderRef(Holder::Aggregate, static_cast<uint32_t>(j)),
                                    .scope = exitScope});
                        }
                    }
                }
                // A head whose states are all immediates holds a tuple the count owns nothing of:
                // no slot row is laid for it or its ports, and the rounds run without a reference
                // to hand over.
                const bool stateTuple = !loop.stateComponents && loop.stateCount > 1 &&
                                        loop.collectionCount == 0 && stateCounted;
                if (stateTuple) {
                    const size_t k                 = loop.stateCount;
                    const gc_data_idx_t home       = loop.roundValueSlot;
                    const gc_node_ref_t resultNode = loop.bodyResultNode;
                    const uint32_t resultPos       = resultNode < plan.topoIndexByRef.size()
                                                         ? plan.topoIndexByRef[resultNode]
                                                         : UINT32_MAX;
                    const auto bodyPorts           = graph.view().regionParameters(loop.bodyRegion);
                    if (home <= 0 || home != loop.bodyResultSlot || loop.stateSlot <= 0 ||
                        resultNode >= nodeCount || resultPos == UINT32_MAX ||
                        resultPos <= loop.testAt || resultPos >= loop.position || loop.begin == 0 ||
                        bodyPorts.size() != bodyLead + k || loop.slots == nullptr ||
                        loop.bodyPortsOffset < k) {
                        refuseDeliver("loop-deliver-state-slots");
                        return;
                    }
                    if (loopIterableOf[loopNode] != 0) {
                        // The value is some repetition's space: the rounds run when that consumer
                        // asks, and the state the rounds carry is kept for them. The rows that hold
                        // and give that state back where the consumer runs the rounds are not
                        // written yet.
                        refuseDeliver("loop-deliver-consumed");
                        return;
                    }
                    // The tuple's own slots: the round's value slot and the ports the states move
                    // through. No two of them share a slot, and a port is no first value's frame
                    // slot: the state is in one place at a time, and a frame value keeps its own.
                    std::vector<gc_data_idx_t> bodyState(k, 0);
                    std::vector<gc_node_ref_t> bodyPortNode(k, kInvalidNodeRef);
                    std::vector<gc_data_idx_t> condState(k, 0);
                    std::vector<gc_node_ref_t> condPortNode(k, kInvalidNodeRef);
                    for (size_t j = 0; j < k; ++j) {
                        const gc_node_ref_t portNode = bodyPorts[bodyLead + j];
                        bodyPortNode[j]              = portNode;
                        bodyState[j]                 = portNode < plan.dataIndexByRef.size()
                                                           ? plan.dataIndexByRef[portNode]
                                                           : 0;
                        if (bodyState[j] <= 0 || bodyState[j] == home ||
                            loop.slots[loop.bodyPortsOffset + bodyLead + j] != bodyState[j]) {
                            refuseDeliver("loop-deliver-state-ports");
                            return;
                        }
                    }
                    if (loop.hasCond) {
                        for (size_t j = 0; j < k; ++j) {
                            condState[j] = loop.slots[k + j];
                            if (condState[j] <= 0 || condState[j] == home) {
                                refuseDeliver("loop-deliver-state-ports");
                                return;
                            }
                            for (uint32_t pos = loop.begin; pos < loop.testAt; ++pos) {
                                const gc_node_ref_t at = plan.topo[pos];
                                if (at < nodeCount && at < plan.dataIndexByRef.size() &&
                                    plan.dataIndexByRef[at] == condState[j] &&
                                    graph.view().kindOf(at) == camel::graph::NodeKind::Port) {
                                    condPortNode[j] = at;
                                    break;
                                }
                            }
                            if (condPortNode[j] == kInvalidNodeRef) {
                                refuseDeliver("loop-deliver-state-ports");
                                return;
                            }
                        }
                    }
                    // The first values: a value of a counted type keeps a holder the state's rows
                    // write -- a constant stays with the holder the recipe names, a frame value is
                    // made where its node runs (when the count makes it), copied out of the
                    // recipe's capture, and given back on the path that leaves. An immediate value
                    // has no holder to write about. A first value the body or the condition reads
                    // is held for the rounds by the walk's own rows, and one that is the space is
                    // read and given back by the space's rows.
                    std::vector<gc_node_ref_t> initials(k, kInvalidNodeRef);
                    std::vector<gc_data_idx_t> initSlot(k, 0);
                    std::vector<uint32_t> initPos(k, UINT32_MAX);
                    std::vector<uint8_t> countedInit(k, 0);
                    std::vector<uint8_t> constantInit(k, 0);
                    std::vector<uint8_t> madeInit(k, 0);
                    std::vector<uint8_t> outerHeldInit(k, 0);
                    for (size_t j = 0; j < k; ++j) {
                        initials[j]     = valueBehindGates(graph, norm[lead + bound + j]);
                        countedInit[j]  = valueIsCounted(graph.view(), initials[j]) ? 1 : 0;
                        constantInit[j] = graph.view().constantOf(initials[j]).has_value() ? 1 : 0;
                        initSlot[j]     = initials[j] < plan.dataIndexByRef.size()
                                              ? plan.dataIndexByRef[initials[j]]
                                              : 0;
                        initPos[j]      = initials[j] < plan.topoIndexByRef.size()
                                              ? plan.topoIndexByRef[initials[j]]
                                              : UINT32_MAX;
                        madeInit[j]     = !carried[initials[j]].empty() &&
                                                  carried[initials[j]].front() == initials[j] &&
                                                  arrivesFull[initials[j]] == 0
                                              ? 1
                                              : 0;
                        bool enclosingPort = false;
                        if (graph.view().kindOf(initials[j]) == camel::graph::NodeKind::Port) {
                            for (const ExecLoop &around : plan.loops) {
                                if (&around == &loop || around.begin > loop.begin ||
                                    around.position < loop.position) {
                                    continue;
                                }
                                for (const gc_node_ref_t port :
                                     graph.view().regionParameters(around.bodyRegion)) {
                                    if (port == initials[j]) {
                                        enclosingPort = true;
                                    }
                                }
                            }
                        }
                        const bool incomingInitial = arrivesFull[initials[j]] != 0 || enclosingPort;
                        if (!countedInit[j]) {
                            continue;
                        }
                        if (!constantInit[j] &&
                            (initSlot[j] <= 0 || (!madeInit[j] && !incomingInitial))) {
                            refuseDeliver("loop-deliver-state-init");
                            return;
                        }
                        if (initPos[j] == UINT32_MAX || initPos[j] >= loop.begin) {
                            refuseDeliver("loop-deliver-state-slots");
                            return;
                        }
                        const bool initIsSpace =
                            loop.iterableSlot > 0 && initials[j] == iterableNode;
                        outerHeldInit[j] = !constantInit[j] && (!usesOf[initials[j]].empty() ||
                                                                initIsSpace || enclosingPort)
                                               ? 1
                                               : 0;
                        if (madeInit[j] && !outerHeldInit[j] && initPos[j] < ownStart) {
                            // The first value is made on a path the repetition's round does not
                            // take: its Make would run where the rounds do not.
                            refuseDeliver("loop-deliver-state-init");
                            return;
                        }
                    }
                    for (size_t j = 0; j < k; ++j) {
                        for (size_t other = 0; other < k; ++other) {
                            if (other != j && bodyState[j] == bodyState[other]) {
                                refuseDeliver("loop-deliver-state-ports");
                                return;
                            }
                            if (loop.hasCond &&
                                ((other != j && condState[j] == condState[other]) ||
                                 condState[j] == bodyState[other] ||
                                 (other != j && bodyState[j] == condState[other]))) {
                                refuseDeliver("loop-deliver-state-ports");
                                return;
                            }
                            if (initSlot[j] > 0 &&
                                (initSlot[j] == bodyState[other] ||
                                 (loop.hasCond && initSlot[j] == condState[other]))) {
                                refuseDeliver("loop-deliver-state-ports");
                                return;
                            }
                        }
                    }
                    // The members that take the same first value: the earlier ones copy it from
                    // the recipe, the last moves it out of its slot, and its slot is then empty
                    // and gives nothing back. A value the body reads keeps its slot for the
                    // rounds, so it cannot move out of it.
                    std::vector<uint8_t> firstOf(k, 1);
                    std::vector<uint8_t> lastOf(k, 1);
                    for (size_t j = 0; j < k; ++j) {
                        if (!countedInit[j] || constantInit[j]) {
                            continue;
                        }
                        for (size_t other = 0; other < k; ++other) {
                            if (other == j || initials[other] != initials[j]) {
                                continue;
                            }
                            if (other < j) {
                                firstOf[j] = 0;
                            } else {
                                lastOf[j] = 0;
                            }
                        }
                        if (outerHeldInit[j] && !(firstOf[j] != 0 && lastOf[j] != 0)) {
                            refuseDeliver("loop-deliver-state-init");
                            return;
                        }
                    }
                    // The tuple the rounds start from: made at the repetition's entry, with each
                    // first value written to its member -- a constant from its holder, a frame
                    // value from the recipe's capture, the later member of a shared value moved out
                    // of its slot. The path that leaves gives the tuple back.
                    const uint32_t entryPos = loop.begin;
                    makesAt[entryPos].push_back(
                        Row{.kind = Kind::Make, .to = slotRef(home), .scope = entryScope});
                    for (size_t j = 0; j < k; ++j) {
                        if (!countedInit[j]) {
                            continue;
                        }
                        const uint32_t at = initPos[j];
                        const auto member = holderRef(Holder::Aggregate, static_cast<uint32_t>(j));
                        if (constantInit[j]) {
                            copiesAt[entryPos].push_back(
                                Row{.kind = Kind::Copy,
                                    .from = holderRef(
                                        Holder::Constant,
                                        static_cast<uint32_t>(initials[j])),
                                    .to    = member,
                                    .scope = entryScope});
                            continue;
                        }
                        if (!outerHeldInit[j]) {
                            if (firstOf[j]) {
                                if (madeInit[j]) {
                                    makesAt[at].push_back(
                                        Row{.kind = Kind::Make, .to = slotRef(initSlot[j])});
                                }
                                loopPortMark[initials[j]] = 1;
                                loopOwnedValues.push_back(initials[j]);
                            }
                            if (firstOf[j] && lastOf[j]) {
                                dropsAt[loop.position].push_back(
                                    Row{.kind  = Kind::Drop,
                                        .from  = slotRef(initSlot[j]),
                                        .scope = exitScope});
                            }
                        }
                        if (lastOf[j] && !firstOf[j]) {
                            // The move leaves the slot: the Make and the copies at the first
                            // member's position have run by here.
                            if (at == entryPos) {
                                refuseDeliver("loop-deliver-state-slots");
                                return;
                            }
                            movesAt[entryPos].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(initSlot[j]),
                                    .to    = member,
                                    .scope = entryScope});
                        } else {
                            copiesAt[entryPos].push_back(
                                Row{.kind = Kind::Copy,
                                    .from = holderRef(
                                        Holder::Capture,
                                        static_cast<uint32_t>(initSlot[j])),
                                    .to    = member,
                                    .scope = entryScope});
                        }
                    }
                    // The round's head: the tuple moves out into the condition's ports, or into
                    // the body's when there is no condition. The condition's uses of a state are
                    // not its last ones: they read, and copy where they install. The condition
                    // hands each state to the body's port, and the body's uses are the rows a
                    // body's uses of a state get. A port the body does not read comes back at
                    // the test. A filter's state ports take their own copies of the state before
                    // the body's ports do: from the tuple when there is no condition (the tuple
                    // stays full for the body), from the condition's ports when there is one.
                    const uint32_t handoverAt = loop.hasFilter ? loop.condEnd : loop.testAt;
                    const uint32_t bodyFrom   = loop.hasFilter ? loop.condEnd + 1 : loop.testAt + 1;
                    if (loop.hasFilter) {
                        const std::vector<gc_node_ref_t> filterPorts =
                            loopFilterPorts(graph, plan, loop);
                        std::vector<gc_data_idx_t> filterStateSlots(k, 0);
                        std::vector<size_t> filterStates;
                        const uint32_t portsAt =
                            static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                        uint32_t portCount = 0;
                        for (size_t j = 0; j < k; ++j) {
                            if (!countedInit[j]) {
                                continue;
                            }
                            const gc_node_ref_t filterState =
                                filterPorts.size() > 1 + j ? filterPorts[1 + j] : kInvalidNodeRef;
                            if (filterState == kInvalidNodeRef ||
                                !valueIsCounted(graph.view(), filterState)) {
                                refuseDeliver("loop-deliver-filter");
                                return;
                            }
                            const gc_data_idx_t filterStateSlot =
                                filterState < plan.dataIndexByRef.size()
                                    ? plan.dataIndexByRef[filterState]
                                    : 0;
                            if (filterStateSlot <= 0 || filterStateSlot == home ||
                                filterStateSlot == bodyState[j] ||
                                (loop.hasCond && filterStateSlot == condState[j])) {
                                refuseDeliver("loop-deliver-filter-ports");
                                return;
                            }
                            for (size_t other = 0; other < k; ++other) {
                                if (other != j &&
                                    (filterStateSlot == bodyState[other] ||
                                     (loop.hasCond && filterStateSlot == condState[other]))) {
                                    refuseDeliver("loop-deliver-filter-ports");
                                    return;
                                }
                            }
                            filterStateSlots[j] = filterStateSlot;
                            filterStates.push_back(j);
                            if (!loop.hasCond) {
                                plan.slotRowUnpackPorts.push_back(slotRef(filterStateSlot));
                                ++portCount;
                            }
                        }
                        if (!loop.hasCond && portCount != 0) {
                            unpacksAt[loop.testAt].push_back(
                                Row{.kind         = Kind::Unpack,
                                    .from         = slotRef(home),
                                    .portsOffset  = portsAt,
                                    .portCount    = portCount,
                                    .unpackCopies = true,
                                    .scope        = roundScope});
                        }
                        for (const size_t j : filterStates) {
                            const gc_node_ref_t filterState = filterPorts[1 + j];
                            if (loop.hasCond) {
                                copiesAt[loop.testAt].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(condState[j]),
                                        .to    = slotRef(filterStateSlots[j]),
                                        .scope = roundScope});
                            }
                            std::vector<Use> filterUses;
                            bool filterUsesOk = true;
                            scanStatePort(
                                filterState,
                                loop.testAt + 1,
                                loop.condEnd,
                                filterUses,
                                filterUsesOk);
                            if (!filterUsesOk) {
                                refuseDeliver("loop-deliver-filter-use");
                                return;
                            }
                            scanArmInstalls(filterState, loop.testAt + 1, loop.condEnd, filterUses);
                            for (const Use &use : filterUses) {
                                usesOf[filterState].push_back(use);
                            }
                            portPlaces.push_back(
                                PortPlace{
                                    .value     = filterState,
                                    .slot      = filterStateSlots[j],
                                    .from      = loop.testAt + 1,
                                    .to        = loop.condEnd - 1,
                                    .dropAt    = loop.condEnd - 1,
                                    .dropScope = roundScope,
                                    .usedScope = roundScope,
                                });
                            loopPortMark[filterState] = 1;
                            loopOwnedValues.push_back(filterState);
                        }
                    }
                    if (loop.hasCond) {
                        const uint32_t portsAt =
                            static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                        uint32_t portCount = 0;
                        for (size_t j = 0; j < k; ++j) {
                            if (countedInit[j]) {
                                plan.slotRowUnpackPorts.push_back(slotRef(condState[j]));
                                ++portCount;
                            }
                        }
                        unpacksAt[loop.begin].push_back(
                            Row{.kind         = Kind::Unpack,
                                .from         = slotRef(home),
                                .portsOffset  = portsAt,
                                .portCount    = portCount,
                                .unpackCopies = false,
                                .scope        = roundScope});
                        for (size_t j = 0; j < k; ++j) {
                            if (!countedInit[j]) {
                                continue;
                            }
                            std::vector<Use> condUses;
                            bool condUsesOk = true;
                            scanStatePort(
                                condPortNode[j],
                                loop.begin + 1,
                                loop.testAt,
                                condUses,
                                condUsesOk);
                            if (!condUsesOk) {
                                refuseDeliver("loop-deliver-state-use");
                                return;
                            }
                            for (const Use &use : condUses) {
                                if (use.install) {
                                    copiesAt[use.position].push_back(
                                        Row{.kind  = Kind::Copy,
                                            .from  = slotRef(condState[j]),
                                            .to    = use.target,
                                            .scope = roundScope});
                                } else {
                                    readsAt[use.position].push_back(
                                        Row{.kind  = Kind::Read,
                                            .from  = slotRef(condState[j]),
                                            .scope = roundScope});
                                }
                            }
                            if (condState[j] != bodyState[j]) {
                                movesAt[handoverAt].push_back(
                                    Row{.kind  = Kind::Move,
                                        .from  = slotRef(condState[j]),
                                        .to    = slotRef(bodyState[j]),
                                        .scope = roundScope});
                            }
                        }
                    } else {
                        const uint32_t portsAt =
                            static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                        uint32_t portCount = 0;
                        for (size_t j = 0; j < k; ++j) {
                            if (countedInit[j]) {
                                plan.slotRowUnpackPorts.push_back(slotRef(bodyState[j]));
                                ++portCount;
                            }
                        }
                        unpacksAt[handoverAt].push_back(
                            Row{.kind         = Kind::Unpack,
                                .from         = slotRef(home),
                                .portsOffset  = portsAt,
                                .portCount    = portCount,
                                .unpackCopies = false,
                                .scope        = roundScope});
                    }
                    for (size_t j = 0; j < k; ++j) {
                        if (!countedInit[j]) {
                            continue;
                        }
                        // The body's state port: placed by the walk under the round's scope, so
                        // a branch in the body reads it the way it reads any value.
                        portPlaces.push_back(
                            PortPlace{
                                .value     = bodyPortNode[j],
                                .slot      = bodyState[j],
                                .from      = bodyFrom,
                                .to        = loop.position,
                                .dropAt    = handoverAt,
                                .dropScope = roundScope,
                                .usedScope = roundScope,
                            });
                    }
                    // The round's end: the body's result is the next state tuple, made in the
                    // round's value slot -- the slot the next round starts from.
                    makesAt[resultPos].push_back(
                        Row{.kind = Kind::Make, .to = slotRef(home), .scope = roundScope});
                    // The path that leaves: the tuple the rounds left comes back to the frame.
                    if (loopIterableOf[loopNode] == 0) {
                        dropsAt[loop.position].push_back(
                            Row{.kind = Kind::Drop, .from = slotRef(home), .scope = exitScope});
                    }
                    for (size_t j = 0; j < k; ++j) {
                        loopPortMark[bodyPortNode[j]] = 1;
                        loopOwnedValues.push_back(bodyPortNode[j]);
                        if (condPortNode[j] != kInvalidNodeRef) {
                            loopPortMark[condPortNode[j]] = 1;
                            loopOwnedValues.push_back(condPortNode[j]);
                        }
                    }
                    loopPortMark[resultNode] = 1;
                    loopOwnedValues.push_back(resultNode);
                }
                for (size_t j = 0; j < loop.stateCount && !stateTuple && !loop.stateComponents;
                     ++j) {
                    const gc_node_ref_t initial = valueBehindGates(graph, norm[lead + bound + j]);
                    if (!valueIsCounted(graph.view(), initial)) {
                        continue;
                    }
                    // The states of a repetition with several of them, or with a collection, are
                    // not answered here: a state that is a constant of the static area keeps its
                    // holder and has no slot rows, so it leaves no gap in the table.
                    const gc_data_idx_t initSlot0 =
                        initial < plan.dataIndexByRef.size() ? plan.dataIndexByRef[initial] : 0;
                    if (loop.stateCount != 1 || loop.collectionCount != 0) {
                        if (initSlot0 > 0) {
                            refuseDeliver("loop-deliver-states");
                            return;
                        }
                        continue;
                    }
                    const gc_data_idx_t home       = loop.roundValueSlot;
                    const gc_node_ref_t resultNode = loop.bodyResultNode;
                    const uint32_t initPos         = initial < plan.topoIndexByRef.size()
                                                         ? plan.topoIndexByRef[initial]
                                                         : UINT32_MAX;
                    const uint32_t resultPos       = resultNode < plan.topoIndexByRef.size()
                                                         ? plan.topoIndexByRef[resultNode]
                                                         : UINT32_MAX;
                    const auto bodyPorts           = graph.view().regionParameters(loop.bodyRegion);
                    // The body's result may be the element itself: the round hands out the value
                    // the space read at the test, and that value is the next state too. The
                    // element's slot is the round's value slot, made at the test by the
                    // repetition's element rows; no node of the body makes it.
                    const bool elementResult = loop.iterates && !loop.hasFilter && bodyLead == 1 &&
                                               bodyPorts.size() == 2 &&
                                               resultNode == bodyPorts.front() &&
                                               resultNode < plan.dataIndexByRef.size() &&
                                               plan.dataIndexByRef[resultNode] == home;
                    if (home <= 0 || home != loop.bodyResultSlot || loop.stateSlot <= 0 ||
                        resultNode >= nodeCount || resultPos == UINT32_MAX ||
                        (resultPos <= loop.testAt &&
                         !(elementResult && resultPos == loop.testAt)) ||
                        resultPos >= loop.position || bodyPorts.size() != bodyLead + 1 ||
                        initPos == UINT32_MAX || initPos >= loop.begin ||
                        loop.testAt < loop.begin || loop.testAt > loop.position) {
                        refuseDeliver("loop-deliver-state-slots");
                        return;
                    }
                    // The value is some repetition's space: the rounds run when that consumer asks,
                    // and the state they carry stays in the round's value slot for them. The loop's
                    // own slot is the sequence recipe, made on the leaving path, so the consumer's
                    // space rows read the recipe, and the state in the round's value slot is given
                    // back on the path that leaves the consumer that reads the value last -- the
                    // same path the space comes back on.
                    const bool consumedAsSpace = loopIterableOf[loopNode] != 0;
                    const bool constantInitial = graph.view().constantOf(initial).has_value();
                    const gc_data_idx_t initSlot =
                        initial < plan.dataIndexByRef.size() ? plan.dataIndexByRef[initial] : 0;
                    const bool madeInitial     = !carried[initial].empty() &&
                                                 carried[initial].front() == initial &&
                                                 arrivesFull[initial] == 0;
                    const bool incomingInitial = arrivesFull[initial] != 0;
                    if (!constantInitial && (initSlot <= 0 || (!madeInitial && !incomingInitial))) {
                        refuseDeliver("loop-deliver-state-init");
                        return;
                    }
                    const gc_node_ref_t bodyStatePort = bodyPorts.back();
                    const gc_data_idx_t bodyStateSlot = bodyStatePort < plan.dataIndexByRef.size()
                                                            ? plan.dataIndexByRef[bodyStatePort]
                                                            : 0;
                    gc_node_ref_t condStatePort       = kInvalidNodeRef;
                    gc_data_idx_t condStateSlot       = 0;
                    if (bodyStateSlot <= 0 || bodyStateSlot == home || bodyStateSlot == initSlot) {
                        refuseDeliver("loop-deliver-state-ports");
                        return;
                    }
                    if (loop.hasCond) {
                        condStateSlot = loop.slots[loop.stateCount];
                        if (condStateSlot <= 0 || condStateSlot == home ||
                            condStateSlot == bodyStateSlot || condStateSlot == initSlot) {
                            refuseDeliver("loop-deliver-state-ports");
                            return;
                        }
                        for (uint32_t pos = loop.begin; pos < loop.testAt; ++pos) {
                            const gc_node_ref_t at = plan.topo[pos];
                            if (at < nodeCount && at < plan.dataIndexByRef.size() &&
                                plan.dataIndexByRef[at] == condStateSlot &&
                                graph.view().kindOf(at) == camel::graph::NodeKind::Port) {
                                condStatePort = at;
                                break;
                            }
                        }
                        if (condStatePort == kInvalidNodeRef) {
                            refuseDeliver("loop-deliver-state-ports");
                            return;
                        }
                    }
                    // The state's first value: a constant is copied out of the holder the recipe
                    // names; a frame value is made where its node runs (when the count makes it),
                    // copied out of the recipe's capture, and given back to the recipe on the
                    // path that leaves the repetition. A first value the body reads is held for
                    // the rounds by the walk's own rows, and one that is the space is read and
                    // given back by the space's rows: neither is given back here.
                    const bool initIsSpace = loop.iterableSlot > 0 && initial == iterableNode;
                    const bool outerHeld =
                        !constantInitial && (!usesOf[initial].empty() || initIsSpace);
                    if (!constantInitial && !outerHeld && madeInitial && initPos < ownStart) {
                        refuseDeliver("loop-deliver-state-init");
                        return;
                    }
                    if (constantInitial) {
                        copiesAt[loop.begin].push_back(
                            Row{.kind = Kind::Copy,
                                .from = holderRef(Holder::Constant, static_cast<uint32_t>(initial)),
                                .to   = slotRef(home),
                                .scope = entryScope});
                    } else {
                        if (!outerHeld) {
                            if (madeInitial) {
                                makesAt[initPos].push_back(
                                    Row{.kind = Kind::Make, .to = slotRef(initSlot)});
                            }
                            dropsAt[loop.position].push_back(
                                Row{.kind  = Kind::Drop,
                                    .from  = slotRef(initSlot),
                                    .scope = exitScope});
                            loopPortMark[initial] = 1;
                            loopOwnedValues.push_back(initial);
                        }
                        copiesAt[loop.begin].push_back(
                            Row{.kind = Kind::Copy,
                                .from = holderRef(Holder::Capture, static_cast<uint32_t>(initSlot)),
                                .to   = slotRef(home),
                                .scope = entryScope});
                    }
                    // The round's head moves the state into the condition's port, the condition's
                    // uses read it (a copy where they install), and the condition moving on hands
                    // it to the body's state port. Without a condition the state goes from the
                    // round's value slot to the body's state port directly.
                    if (loop.hasCond) {
                        movesAt[loop.begin].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(home),
                                .to    = slotRef(condStateSlot),
                                .scope = roundScope});
                        std::vector<Use> condUses;
                        bool condUsesOk = true;
                        scanStatePort(
                            condStatePort,
                            loop.begin + 1,
                            loop.testAt,
                            condUses,
                            condUsesOk);
                        if (!condUsesOk) {
                            refuseDeliver("loop-deliver-state-use");
                            return;
                        }
                        for (const Use &use : condUses) {
                            if (use.install) {
                                copiesAt[use.position].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(condStateSlot),
                                        .to    = use.target,
                                        .scope = roundScope});
                            } else {
                                readsAt[use.position].push_back(
                                    Row{.kind  = Kind::Read,
                                        .from  = slotRef(condStateSlot),
                                        .scope = roundScope});
                            }
                        }
                    }
                    if (loop.hasFilter) {
                        // The filter: the state goes back to its round slot right after the
                        // condition (the condition's port is then empty), and the filter's own
                        // state port takes a copy of it. A round the filter refuses leaves the
                        // state where the round found it; a kept round hands it to the body's
                        // port where the filter's value comes out.
                        if (loop.hasCond) {
                            copiesAt[loop.testAt].push_back(
                                Row{.kind  = Kind::Copy,
                                    .from  = slotRef(condStateSlot),
                                    .to    = slotRef(home),
                                    .scope = roundScope});
                            dropsAt[loop.testAt].push_back(
                                Row{.kind  = Kind::Drop,
                                    .from  = slotRef(condStateSlot),
                                    .scope = roundScope});
                        }
                        const std::vector<gc_node_ref_t> filterPorts =
                            loopFilterPorts(graph, plan, loop);
                        const gc_node_ref_t filterState =
                            filterPorts.size() > 1 ? filterPorts[1] : kInvalidNodeRef;
                        if (filterState == kInvalidNodeRef ||
                            !valueIsCounted(graph.view(), filterState)) {
                            refuseDeliver("loop-deliver-filter");
                            return;
                        }
                        const gc_data_idx_t filterStateSlot =
                            filterState < plan.dataIndexByRef.size()
                                ? plan.dataIndexByRef[filterState]
                                : 0;
                        if (filterStateSlot <= 0 || filterStateSlot == home ||
                            filterStateSlot == bodyStateSlot || filterStateSlot == condStateSlot ||
                            filterStateSlot == loop.stateSlot || filterStateSlot == initSlot) {
                            refuseDeliver("loop-deliver-filter-ports");
                            return;
                        }
                        copiesAt[loop.testAt].push_back(
                            Row{.kind  = Kind::Copy,
                                .from  = slotRef(loop.hasCond ? condStateSlot : home),
                                .to    = slotRef(filterStateSlot),
                                .scope = roundScope});
                        std::vector<Use> filterUses;
                        bool filterUsesOk = true;
                        scanStatePort(
                            filterState,
                            loop.testAt + 1,
                            loop.condEnd,
                            filterUses,
                            filterUsesOk);
                        if (!filterUsesOk) {
                            refuseDeliver("loop-deliver-filter-use");
                            return;
                        }
                        scanArmInstalls(filterState, loop.testAt + 1, loop.condEnd, filterUses);
                        for (const Use &use : filterUses) {
                            usesOf[filterState].push_back(use);
                        }
                        portPlaces.push_back(
                            PortPlace{
                                .value     = filterState,
                                .slot      = filterStateSlot,
                                .from      = loop.testAt + 1,
                                .to        = loop.condEnd - 1,
                                .dropAt    = loop.condEnd - 1,
                                .dropScope = roundScope,
                                .usedScope = roundScope,
                            });
                        loopPortMark[filterState] = 1;
                        loopOwnedValues.push_back(filterState);
                        if (home != bodyStateSlot) {
                            movesAt[loop.condEnd].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(home),
                                    .to    = slotRef(bodyStateSlot),
                                    .scope = roundScope});
                        }
                    } else if (loop.hasCond) {
                        movesAt[loop.testAt].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(condStateSlot),
                                .to    = slotRef(bodyStateSlot),
                                .scope = roundScope});
                    } else if (home != bodyStateSlot) {
                        movesAt[loop.testAt].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(home),
                                .to    = slotRef(bodyStateSlot),
                                .scope = roundScope});
                    }
                    // The body's state port: the walk places its uses under the round's scope with
                    // the branch rules of §4, so a branch in the body reads it the way it reads
                    // any value, and a port nothing reads comes back at the test.
                    portPlaces.push_back(
                        PortPlace{
                            .value     = bodyStatePort,
                            .slot      = bodyStateSlot,
                            .from      = loop.hasFilter ? loop.condEnd + 1 : loop.testAt + 1,
                            .to        = loop.position,
                            .dropAt    = loop.hasFilter ? loop.condEnd : loop.testAt,
                            .dropScope = roundScope,
                            .usedScope = roundScope,
                        });
                    // The round's end: the body's result is the next state, made in the round's
                    // value slot -- the slot the next round starts from. A result the body's own
                    // nodes install there needs no make: a branch's arms install it at their merge,
                    // and a forwarded value is there where it is made.
                    const bool resultMade =
                        !elementResult && resultNode < nodeCount && !carried[resultNode].empty() &&
                        carried[resultNode].front() == resultNode && arrivesFull[resultNode] == 0 &&
                        !graph.view().isBranchValue(resultNode);
                    if (resultMade) {
                        makesAt[resultPos].push_back(
                            Row{.kind = Kind::Make, .to = slotRef(home), .scope = roundScope});
                    }
                    if (elementResult) {
                        // The space's read at the test fills the round's value slot: the element
                        // is the round's value and the next state, and the repetition's rows keep
                        // it for the round's head and give it back where the repetition leaves.
                        makesAt[loop.testAt].push_back(
                            Row{.kind = Kind::Make, .to = slotRef(home), .scope = roundScope});
                    }
                    // The path that leaves: the state the rounds left comes back to the frame --
                    // or, when the value is a consumer's space, stays full through the consumer's
                    // rounds and is given back on the path that leaves the consumer that reads the
                    // value last.
                    if (!consumedAsSpace) {
                        dropsAt[loop.position].push_back(
                            Row{.kind = Kind::Drop, .from = slotRef(home), .scope = exitScope});
                    } else {
                        size_t consumer     = plan.loops.size();
                        uint32_t consumerAt = 0;
                        for (size_t oi = 0; oi < plan.loops.size(); ++oi) {
                            const ExecLoop &other = plan.loops[oi];
                            if (&other == &loop || other.iterableSlot <= 0 ||
                                other.position >= count) {
                                continue;
                            }
                            const auto otherNorm = graph.normInputsOf(plan.topo[other.position]);
                            if (otherNorm.empty() ||
                                valueBehindGates(graph, otherNorm.front()) != loopNode) {
                                continue;
                            }
                            if (consumer == plan.loops.size() || other.position > consumerAt) {
                                consumer   = oi;
                                consumerAt = other.position;
                            }
                        }
                        if (consumer == plan.loops.size() || consumerAt + 1 >= dropsAt.size()) {
                            refuseDeliver("loop-deliver-consumed");
                            return;
                        }
                        dropsAt[consumerAt].push_back(
                            Row{.kind = Kind::Drop,
                                .from = slotRef(home),
                                .scope =
                                    1u + armCount + 3u * static_cast<uint32_t>(consumer) + 2u});
                    }
                    loopPortMark[bodyStatePort] = 1;
                    loopOwnedValues.push_back(bodyStatePort);
                    loopPortMark[resultNode] = 1;
                    loopOwnedValues.push_back(resultNode);
                    if (condStatePort != kInvalidNodeRef) {
                        loopPortMark[condStatePort] = 1;
                        loopOwnedValues.push_back(condStatePort);
                    }
                }
                for (const gc_node_ref_t port : graph.normPorts()) {
                    capture(port);
                }
                for (const gc_node_ref_t port : graph.withPorts()) {
                    capture(port);
                }
                // The condition's nodes: this frame has no round of its own, so none of them is
                // the walk's to place. The body's nodes are the walk's for a repetition that does
                // not hand out a run: its round runs in this frame when the consumer drives it
                // (the checker walks that round), so a value the body makes and a use the body has
                // in it need their rows where they stand. A repetition handing out a run per round
                // hands its body to the consumer's frame, and there the body's nodes stay with the
                // repetition's own rows. The body's result is the one the repetition hands out: it
                // is made in the round and read out where the repetition stands, and the walk
                // places it like any other value the round makes (the install note above is its
                // use). A port of the body is not the round's to make: the element, and a state
                // the state rows own, are the repetition's own rows, so a result that names one
                // of them stays with them.
                bool bodyPortResult = false;
                for (const gc_node_ref_t port : graph.view().regionParameters(loop.bodyRegion)) {
                    if (port == loop.bodyResultNode) {
                        bodyPortResult = true;
                        break;
                    }
                }
                // A repetition whose body declares more than the element and the round's index
                // walks a space written as several sequences (`for (x, y) in (a, b)`): the round
                // binds one port per sequence, and the rows make only the single element port
                // (`element` above), so such a body stays with the repetition's own rows.
                const bool bodyRunsHere  = !loop.handsOutARun && loop.bodyPortCount <= 2;
                const uint32_t bodyFirst = loop.hasFilter ? loop.condEnd + 1 : loop.testAt + 1;
                for (uint32_t at = loop.begin; at < loop.position; ++at) {
                    if (bodyRunsHere && at >= bodyFirst) {
                        continue; // the round runs these nodes; the walk places them
                    }
                    const gc_node_ref_t nodeAt = plan.topo[at];
                    if (nodeAt < nodeCount && loopPortMark[nodeAt] == 0 &&
                        !(nodeAt == loop.bodyResultNode && !bodyPortResult)) {
                        loopPortMark[nodeAt] = 1;
                        loopOwnedValues.push_back(nodeAt);
                    }
                }
            }
            const auto ports = graph.view().regionParameters(loop.bodyRegion);
            // The kept each's condition ports: the round binds them from its element and its round
            // number at the repetition's head, before the condition's nodes read them. They are the
            // repetition's own values like the body's ports, not the graph's to place.
            std::vector<gc_node_ref_t> condPorts;
            if (loop.join != ExecLoop::Join::Loop && loop.hasCond && loop.condPortCount != 0 &&
                loop.slots != nullptr) {
                for (uint32_t j = 0; j < loop.condPortCount; ++j) {
                    const gc_data_idx_t slot = loop.slots[j];
                    if (slot <= 0) {
                        continue;
                    }
                    bool found = false;
                    for (uint32_t at = loop.begin; at < loop.condEnd; ++at) {
                        const gc_node_ref_t nodeAt = plan.topo[at];
                        if (nodeAt < nodeCount &&
                            graph.view().kindOf(nodeAt) == camel::graph::NodeKind::Port &&
                            nodeAt < plan.dataIndexByRef.size() &&
                            plan.dataIndexByRef[nodeAt] == slot) {
                            condPorts.push_back(nodeAt);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        // The kept each's condition port is a port of the round: without its port
                        // node the rounds have no place to bind the value to, and the condition's
                        // reads would have no row.
                        plan.slotRowRefusal = "each-position-cond";
                        plan.slotRows.clear();
                        return;
                    }
                }
                for (const gc_node_ref_t port : condPorts) {
                    loopPortMark[port] = 1;
                    loopOwnedValues.push_back(port);
                }
            }
            if (ports.empty() && !loop.delivers) {
                continue;
            }
            if (!loop.keyed && (loop.join != ExecLoop::Join::Loop ||
                                (loop.collectionCount != 0 && loop.stateCount == 0))) {
                // An EACH installs the round's result into the value's elements at the round's
                // end, and so does a collecting repetition with no state: the value's slot is the
                // array the rounds fill, and the install is a use of the body's result the
                // general walk places, under the round's scope. Noted before the outer values are
                // collected, because the result may be a value the body does not make.
                if (valueIsCounted(graph.view(), loopNode) && loop.stateSlot > 0 &&
                    loop.bodyResultNode < nodeCount) {
                    // A repetition whose value is the tuple of the arrays it collects keeps each
                    // array in the frame's collection slot: the round's result is installed into
                    // that array's elements. An EACH, and a collecting repetition whose value is
                    // the array itself, keeps it in the value's slot.
                    gc_data_idx_t collectSlot = loop.stateSlot;
                    if (loop.join == ExecLoop::Join::Loop && loop.collectionCount != 0 &&
                        loop.collectionSlotList.size() == loop.collectionCount &&
                        loop.collectionSlotList[0] > 0) {
                        collectSlot = loop.collectionSlotList[0];
                    }
                    bool runCopies = false;
                    if (loop.handsOutARun) {
                        // A round that hands out a run: the run's members become the collection's
                        // elements. The run's slot empties when the run is the round's own; a run
                        // the round only reads (a formal, a capture, a value of an enclosing frame
                        // or of an enclosing repetition) is kept and its members copied.
                        const gc_node_ref_t run = loop.bodyResultNode;
                        const gc_node_ref_t element =
                            ports.empty() ? kInvalidNodeRef : ports.front();
                        bool fresh = run == element;
                        if (!fresh && constantBehind(constantBehind, run) == kInvalidNodeRef) {
                            const uint32_t runAt = run < plan.topoIndexByRef.size()
                                                       ? plan.topoIndexByRef[run]
                                                       : UINT32_MAX;
                            fresh = runAt >= loop.begin && runAt < loop.position &&
                                    incomingFormal[run] == 0 &&
                                    graph.view().kindOf(run) != camel::graph::NodeKind::Port;
                            for (const gc_node_ref_t capture : graph.closureNodes()) {
                                if (capture == run) {
                                    fresh = false;
                                }
                            }
                        }
                        runCopies = !fresh;
                    }
                    noteAt(
                        loop.bodyResultNode,
                        true,
                        holderRef(Holder::Element, static_cast<uint32_t>(collectSlot)),
                        loop.position,
                        roundScope,
                        loop.handsOutARun,
                        runCopies);
                }
            }
            // A counted value the body reads that the body does not make there -- a formal, a
            // capture, a value of the enclosing function or one of the repetition's own inputs:
            // every round reads it, so the slot stays full through the rounds. Every use of it
            // inside the repetition reads it or copies it (an install in the body copies: moving
            // would empty the slot for the rounds after), and the walk below places such a value:
            // the marked uses keep the slot full, and the reference comes back on the path that
            // leaves the repetition when the last use on that path is there, or at the later use
            // that follows it.
            {
                const gc_node_ref_t element = ports.empty() ? kInvalidNodeRef : ports.front();
                const gc_node_ref_t statePort =
                    loop.stateCount == 1 && ports.size() >= 2 ? ports[1] : kInvalidNodeRef;
                const auto scopeOfPosition = [&](uint32_t position) -> uint32_t {
                    for (size_t other = 0; other < plan.loops.size(); ++other) {
                        const ExecLoop &at = plan.loops[other];
                        if (position > at.begin && position < at.position) {
                            return 1u + armCount + 3u * static_cast<uint32_t>(other) + 1u;
                        }
                    }
                    return 0;
                };
                // A value that is full when a round begins: it is made before the repetition
                // stands, or it is a parameter of a repetition this one stands inside of, or
                // the frame begins with it (a formal the caller hands over, a capture the call
                // copies in). A port's node stands in the execution order where its first reader
                // needs it, which is inside the repetition for a capture a nested region reads,
                // so a formal or a capture is answered by what it is and not by where it stands.
                const auto heldFromOutside = [&](gc_node_ref_t v) -> bool {
                    if (v < nodeCount && incomingFormal[v] != 0) {
                        return true;
                    }
                    for (const gc_node_ref_t capture : graph.closureNodes()) {
                        if (capture == v) {
                            return true;
                        }
                    }
                    const uint32_t madeAt =
                        v < plan.topoIndexByRef.size() ? plan.topoIndexByRef[v] : UINT32_MAX;
                    if (madeAt == UINT32_MAX || madeAt < loop.begin) {
                        return true;
                    }
                    if (graph.view().kindOf(v) != camel::graph::NodeKind::Port) {
                        return false;
                    }
                    for (const ExecLoop &around : plan.loops) {
                        if (&around == &loop || around.begin > loop.begin ||
                            around.position < loop.position) {
                            continue;
                        }
                        for (const gc_node_ref_t port :
                             graph.view().regionParameters(around.bodyRegion)) {
                            if (valueBehindGates(graph, port) == v) {
                                return true;
                            }
                        }
                    }
                    return false;
                };
                for (gc_node_ref_t v = 0; v < nodeCount; ++v) {
                    if (v == element || v == statePort || v == plan.tailValueRef ||
                        loopPortMark[v] != 0 || !valueIsCounted(graph.view(), v)) {
                        continue;
                    }
                    if (!heldFromOutside(v)) {
                        continue; // made inside the body: its rows belong to the round
                    }
                    if (v >= plan.dataIndexByRef.size() || plan.dataIndexByRef[v] == 0) {
                        continue; // no frame slot: the walk writes no row for it
                    }
                    for (Use &use : usesOf[v]) {
                        if (use.release || use.position <= loop.begin ||
                            use.position > loop.position) {
                            continue;
                        }
                        if (use.bodyScope == 0) {
                            use.bodyScope =
                                use.scope != 0 ? use.scope : scopeOfPosition(use.position);
                        }
                        // The reference comes back when the outermost repetition that keeps it
                        // full leaves. A use an inner repetition marked keeps the inner round's
                        // scope; the drop moves out to this one, and a later outer repetition
                        // moves it out again: the rows are written inner first.
                        use.bodyDropAt    = loop.position;
                        use.bodyDropScope = exitScope;
                    }
                }
            }
            if (loop.keyed) {
                // A keyed EACH: the space is one or more sources whose elements the runtime groups
                // by a key computed for each element, and the body runs once per key with the key
                // and one whole-element substream per source. The sources are read at the test and
                // given back as any space is (written above). An element is made into its key or
                // condition region's port at the region's start and the region's nodes read it;
                // the body's key port and substream ports are made at the body's start. The
                // runtime reads the key region's result out of its slot and keeps the group's key
                // and the substreams' elements itself, so a key the count owns is a shape these
                // rows do not answer. The value is the runtime's own map or stream, made on the
                // path that leaves the repetition; a value nothing reads comes back there.
                if (loop.hasCond || loop.hasFilter || loop.terminalRecord || loop.handsOutARun ||
                    loop.guard || loop.stateCount != 0 || loop.collectionCount != 0 ||
                    loop.keyedSources.empty() || loop.keyedKeys.empty() || loop.slots == nullptr ||
                    loop.bodyPortsOffset == 0 ||
                    loop.bodyPortCount != 1 + static_cast<uint32_t>(loop.keyedSources.size())) {
                    plan.slotRowRefusal = "each-keyed-form";
                    plan.slotRows.clear();
                    return;
                }
                const auto regionPort = [&](const ExecEachKeyedRegion &region) -> const char * {
                    if (region.begin >= region.end || region.end > loop.position ||
                        region.portOffset >= loop.bodyPortsOffset) {
                        return "each-keyed-region";
                    }
                    const gc_data_idx_t portSlot = loop.slots[region.portOffset];
                    if (portSlot <= 0) {
                        return "each-keyed-region";
                    }
                    const gc_node_ref_t portNode = plan.topo[region.begin];
                    if (portNode >= nodeCount ||
                        graph.view().kindOf(portNode) != camel::graph::NodeKind::Port ||
                        portNode >= plan.dataIndexByRef.size() ||
                        plan.dataIndexByRef[portNode] != portSlot) {
                        return "each-keyed-region";
                    }
                    // The region's result the runtime reads out of its slot: a result the count
                    // owns has no rows that give it back.
                    for (uint32_t at = region.begin; at < region.end; ++at) {
                        const gc_node_ref_t nodeAt = plan.topo[at];
                        if (nodeAt < nodeCount && nodeAt < plan.dataIndexByRef.size() &&
                            plan.dataIndexByRef[nodeAt] == region.resultSlot &&
                            valueIsCounted(graph.view(), nodeAt)) {
                            return "each-keyed-key";
                        }
                    }
                    if (!valueIsCounted(graph.view(), portNode)) {
                        return nullptr;
                    }
                    makesAt[region.begin].push_back(
                        Row{.kind = Kind::Make, .to = slotRef(portSlot), .scope = roundScope});
                    portPlaces.push_back(
                        PortPlace{
                            .value     = portNode,
                            .slot      = portSlot,
                            .from      = region.begin + 1,
                            .to        = region.end - 1,
                            .dropAt    = region.begin,
                            .dropScope = roundScope,
                            .usedScope = roundScope,
                        });
                    loopPortMark[portNode] = 1;
                    loopOwnedValues.push_back(portNode);
                    return nullptr;
                };
                for (const ExecEachKeyedRegion &region : loop.keyedKeys) {
                    if (const char *why = regionPort(region)) {
                        plan.slotRowRefusal = why;
                        plan.slotRows.clear();
                        return;
                    }
                }
                for (const ExecEachKeyedRegion &region : loop.keyedConds) {
                    if (const char *why = regionPort(region)) {
                        plan.slotRowRefusal = why;
                        plan.slotRows.clear();
                        return;
                    }
                }
                if (!loop.keyedConds.empty() &&
                    loop.keyedConds.size() != loop.keyedSources.size()) {
                    plan.slotRowRefusal = "each-keyed-region";
                    plan.slotRows.clear();
                    return;
                }
                // The body's ports: the key and one substream per source, made at the body's
                // start. A stream the body reads as a repetition's space is that repetition's
                // space: the space's rows read it at the test and give it back where it leaves,
                // and the port's rows put no drop of their own (the walk knows a port that is a
                // space). Any other use empties the port at its last use.
                for (size_t j = 0; j < loop.bodyPortCount; ++j) {
                    const gc_data_idx_t portSlot = loop.slots[loop.bodyPortsOffset + j];
                    if (portSlot <= 0 || j >= ports.size()) {
                        plan.slotRowRefusal = "each-keyed-slots";
                        plan.slotRows.clear();
                        return;
                    }
                    const gc_node_ref_t portNode = ports[j];
                    if (portNode >= nodeCount || !valueIsCounted(graph.view(), portNode)) {
                        continue;
                    }
                    makesAt[loop.testAt].push_back(
                        Row{.kind = Kind::Make, .to = slotRef(portSlot), .scope = roundScope});
                    portPlaces.push_back(
                        PortPlace{
                            .value     = portNode,
                            .slot      = portSlot,
                            .from      = loop.testAt + 1,
                            .to        = loop.position,
                            .dropAt    = loop.testAt,
                            .dropScope = roundScope,
                            .usedScope = roundScope,
                        });
                    loopPortMark[portNode] = 1;
                    loopOwnedValues.push_back(portNode);
                }
                // The value: the map the groups fill or the stream the rounds hand out, made on the
                // path that leaves the repetition.
                if (valueIsCounted(graph.view(), loopNode)) {
                    if (loop.stateSlot <= 0) {
                        plan.slotRowRefusal = "each-keyed-slots";
                        plan.slotRows.clear();
                        return;
                    }
                    makesAt[loop.position].push_back(
                        Row{.kind = Kind::Make, .to = slotRef(loop.stateSlot), .scope = exitScope});
                    if (usesOf[loopNode].empty()) {
                        settleUnusedValue(loop, loopNode, exitScope, false);
                    } else {
                        arrivesFull[loopNode] = 1;
                    }
                }
                continue;
            }
            if (loop.delivers) {
                // The value: a repetition whose rounds hand out a run spreads each run into the
                // value's elements, so the value's own slot is there before the tests; any other
                // delivering repetition's value is the recipe of the sequence, made on the path
                // that leaves the repetition. A value with no reader comes back on that path; a
                // value the walk places is full from there.
                if (valueIsCounted(graph.view(), loopNode)) {
                    if (loop.stateSlot <= 0) {
                        plan.slotRowRefusal = "loop-deliver-slots";
                        plan.slotRows.clear();
                        return;
                    }
                    // A repetition whose state is its components made its one value tuple in
                    // the state slot where it starts, and that slot is the recipe's on the path
                    // that leaves: the make at the exit would be a second value's.
                    if (!loop.stateComponents) {
                        makesAt[loop.handsOutARun ? loop.begin : loop.position].push_back(
                            Row{.kind  = Kind::Make,
                                .to    = slotRef(loop.stateSlot),
                                .scope = loop.handsOutARun ? entryScope : exitScope});
                    }
                    if (usesOf[loopNode].empty()) {
                        settleUnusedValue(loop, loopNode, exitScope, false);
                    } else {
                        arrivesFull[loopNode] = 1;
                    }
                }
                continue;
            }
            if (loop.join != ExecLoop::Join::Loop) {
                // An EACH whose rounds fill the node's own value: the value's slot is the array
                // the rounds write. It is made on the entry path before the test, and every
                // round's result is installed into its elements at the round's end -- the use the
                // walk places. When the last round ends the slot is full: the value never left
                // it, so the path that leaves moves nothing. A value nothing reads comes back on
                // the path that leaves the repetition.
                if (valueIsCounted(graph.view(), loopNode)) {
                    const bool bodyConstant =
                        loop.bodyResultNode < nodeCount &&
                        constantBehind(constantBehind, loop.bodyResultNode) != kInvalidNodeRef;
                    if (loop.stateSlot <= 0 || (loop.bodyResultSlot <= 0 && !bodyConstant)) {
                        plan.slotRowRefusal = "each-position-slots";
                        plan.slotRows.clear();
                        return;
                    }
                    makesAt[loop.begin].push_back(
                        Row{.kind  = Kind::Make,
                            .to    = slotRef(loop.stateSlot),
                            .scope = entryScope});
                    if (usesOf[loopNode].empty()) {
                        settleUnusedValue(loop, loopNode, exitScope, false);
                    } else {
                        arrivesFull[loopNode] = 1;
                    }
                }
            } else if (loop.collectionCount != 0 && loop.stateCount == 0) {
                // A repetition that collects with no state: the value is the tuple of the arrays
                // the rounds fill. Each array is one of the repetition's own frame-tail slots: made
                // on the entry path before the test, the round's result installed into its elements
                // where the round ends (the use noted above, a run spread into them). The path that
                // leaves makes the value tuple in the state slot and moves the arrays into its
                // members. A repetition whose value is the array itself keeps the array in its
                // state slot instead and makes it on the entry path. A value nothing reads comes
                // back on the path that leaves the repetition; a value a repetition iterates stays
                // full for its rounds and is placed by the walk. The space, the filter and a
                // condition are the plain rows' above.
                if (valueIsCounted(graph.view(), loopNode)) {
                    if (loop.stateSlot <= 0) {
                        plan.slotRowRefusal = "loop-collect-slots";
                        plan.slotRows.clear();
                        return;
                    }
                    const bool holdsSlots = loop.collectionSlotList.size() == loop.collectionCount;
                    if (holdsSlots && loop.collectionCount == 1 && loop.collectionSlotList[0] > 0 &&
                        loop.collectionSlotList[0] != loop.stateSlot) {
                        makesAt[loop.begin].push_back(
                            Row{.kind  = Kind::Make,
                                .to    = slotRef(loop.collectionSlotList[0]),
                                .scope = entryScope});
                        makesAt[loop.position].push_back(
                            Row{.kind  = Kind::Make,
                                .to    = slotRef(loop.stateSlot),
                                .scope = exitScope});
                        movesAt[loop.position].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(loop.collectionSlotList[0]),
                                .to    = holderRef(Holder::Aggregate, 0),
                                .scope = exitScope});
                    } else if (!holdsSlots && loop.collectionCount == 1) {
                        makesAt[loop.begin].push_back(
                            Row{.kind  = Kind::Make,
                                .to    = slotRef(loop.stateSlot),
                                .scope = entryScope});
                    } else {
                        plan.slotRowRefusal = "loop-collect-slots";
                        plan.slotRows.clear();
                        return;
                    }
                    if (usesOf[loopNode].empty()) {
                        settleUnusedValue(loop, loopNode, exitScope, false);
                    } else {
                        arrivesFull[loopNode] = 1;
                    }
                }
            } else if (loop.collectionCount != 0 && !loop.stateComponents) {
                // A repetition that collects: the body's result is the tuple (next states..., the
                // values this round collects) and every collection array is one of the
                // repetition's own frame-tail slots. The state is one value, or the tuple of k
                // values the loop's value wraps, in the state slot between rounds: the entry puts
                // the first state there (for a tuple, makes it there with the k first values in
                // it) and makes a fresh array in each collection slot, the round's head moves the
                // one value to the body's state port -- or unpacks the tuple into the k state
                // ports -- and the round's end unpacks the body's result into the state ports and
                // the arrays' elements and moves the next state back (for a tuple, makes it again
                // in the state slot). The path that leaves makes the repetition's value -- the
                // state and the arrays together -- in the state slot, and moves the state and the
                // arrays into its members.
                const auto refuse = [&](const char *why) {
                    plan.slotRowRefusal = why;
                    plan.slotRows.clear();
                };
                const size_t stateCount = loop.stateCount;
                const bool stateTupled  = stateCount > 1;
                // The body's ports are the element (when the head names a space) and then the k
                // state values; a `while` head hands the rounds the state values alone.
                const size_t lead = loop.iterates ? 1u : 0u;
                std::vector<gc_node_ref_t> statePort(stateCount, kInvalidNodeRef);
                std::vector<gc_node_ref_t> initial(stateCount, kInvalidNodeRef);
                if (ports.size() != lead + stateCount) {
                    refuse("loop-collect-slots");
                    return;
                }
                for (size_t j = 0; j < stateCount; ++j) {
                    statePort[j] = ports[lead + j];
                    initial[j]   = norm.size() >= lead + 1 + j
                                       ? valueBehindGates(graph, norm[lead + j])
                                       : kInvalidNodeRef;
                    if (statePort[j] >= nodeCount || initial[j] >= nodeCount) {
                        refuse("loop-collect-slots");
                        return;
                    }
                }
                const uint32_t resultPos = loop.bodyResultNode < plan.topoIndexByRef.size()
                                               ? plan.topoIndexByRef[loop.bodyResultNode]
                                               : UINT32_MAX;
                const bool resultMade =
                    loop.bodyResultNode < nodeCount && !carried[loop.bodyResultNode].empty() &&
                    carried[loop.bodyResultNode].front() == loop.bodyResultNode &&
                    arrivesFull[loop.bodyResultNode] == 0;
                std::optional<runtime::FillPayload> fill;
                if (loop.bodyResultNode < nodeCount &&
                    graph.view().kindOf(loop.bodyResultNode) == camel::graph::NodeKind::Oper &&
                    nodeOperatorOf(graph, loop.bodyResultNode) == NodeOperator::Fill) {
                    fill = runtime::fillPayloadOf(graph, loop.bodyResultNode);
                }
                if (loop.stateSlot <= 0 || loop.bodyResultSlot <= 0) {
                    refuse("loop-collect-slots");
                    return;
                }
                if (resultPos <= testPos || resultPos >= loop.position || !resultMade ||
                    !fill.has_value() || fill->fillKind != runtime::GCFillKind::Tuple ||
                    fill->size() != stateCount + loop.collectionCount ||
                    !usesOf[loop.bodyResultNode].empty()) {
                    refuse("loop-collect-result");
                    return;
                }
                bool memberOrderOk = true;
                for (size_t j = 0; j < fill->size(); ++j) {
                    if (fill->slotOf(j) != j) {
                        memberOrderOk = false;
                    }
                }
                if (!memberOrderOk) {
                    refuse("loop-collect-result");
                    return;
                }
                // Which state values the count owns: one the count does not own is a plain value
                // and has no row. A state tuple is a value of its own (the plan counts tuples), so
                // a loop with k values keeps rows for the tuple even when all its values are plain.
                std::vector<uint8_t> counted(stateCount, 0);
                std::vector<gc_data_idx_t> statePortSlot(stateCount, 0);
                for (size_t j = 0; j < stateCount; ++j) {
                    counted[j]       = valueIsCounted(graph.view(), statePort[j]) ? 1 : 0;
                    statePortSlot[j] = statePort[j] < plan.dataIndexByRef.size()
                                           ? plan.dataIndexByRef[statePort[j]]
                                           : 0;
                    if (counted[j] &&
                        (statePortSlot[j] <= 0 || statePortSlot[j] == loop.stateSlot)) {
                        refuse("loop-collect-slots");
                        return;
                    }
                }
                const bool stateCounted       = stateTupled || counted[0] != 0;
                const gc_data_idx_t stateSlot = loop.stateSlot;
                // Where the j-th state value goes: the state slot holds one value, or a tuple
                // whose member j holds it.
                const auto stateWhere = [&](size_t j) -> ExecPlan::SlotRef {
                    return stateTupled ? holderRef(Holder::Aggregate, static_cast<uint32_t>(j))
                                       : slotRef(stateSlot);
                };
                // The entry: the first state into the state slot (a tuple made there with the k
                // first values in its members) and a fresh array into each collection slot, at the
                // repetition's entry so every round starts from what they leave.
                if (stateTupled) {
                    makesAt[loop.begin].push_back(
                        Row{.kind = Kind::Make, .to = slotRef(stateSlot), .scope = entryScope});
                }
                // A first value two state members share -- the head's state and a `var` the body
                // writes, both starting from the same value -- is made once and reaches the earlier
                // member by copy and the last by move.
                std::vector<uint8_t> initLeft(nodeCount, 0);
                std::vector<uint8_t> initTaken(nodeCount, 0);
                for (size_t j = 0; j < stateCount; ++j) {
                    if (counted[j]) {
                        ++initLeft[initial[j]];
                    }
                }
                for (size_t j = 0; j < stateCount; ++j) {
                    if (!counted[j]) {
                        // A state the count does not own is a plain value: no row for it.
                        continue;
                    }
                    const gc_node_ref_t init       = initial[j];
                    const ExecPlan::SlotRef target = stateWhere(j);
                    const bool lastUse             = --initLeft[init] == 0;
                    if (graph.view().constantOf(init).has_value()) {
                        copiesAt[loop.begin].push_back(
                            Row{.kind  = Kind::Copy,
                                .from  = holderRef(Holder::Constant, static_cast<uint32_t>(init)),
                                .to    = target,
                                .scope = entryScope});
                        continue;
                    }
                    const uint32_t initPos =
                        init < plan.topoIndexByRef.size() ? plan.topoIndexByRef[init] : UINT32_MAX;
                    const gc_data_idx_t initSlot =
                        init < plan.dataIndexByRef.size() ? plan.dataIndexByRef[init] : 0;
                    const bool initIncoming = arrivesFull[init] != 0;
                    const bool initMade =
                        !carried[init].empty() && carried[init].front() == init && !initIncoming;
                    const bool outerHeldInit = !usesOf[init].empty();
                    const bool initIsSpace   = loop.iterableSlot > 0 && init == iterableNode;
                    if (initSlot <= 0 || init == plan.tailValueRef ||
                        (!initIncoming && !initMade) || initPos == UINT32_MAX ||
                        initPos >= loop.begin || (initIsSpace && (outerHeldInit || initIncoming)) ||
                        (initMade && !outerHeldInit && initPos < ownStart) ||
                        (stateTupled && initSlot == stateSlot)) {
                        refuse("loop-collect-entry");
                        return;
                    }
                    const bool sameSlot  = !stateTupled && initSlot == stateSlot;
                    const bool firstInit = initTaken[init] == 0;
                    initTaken[init]      = 1;
                    if (outerHeldInit) {
                        // The body reads the first value, or the first value is the frame's own
                        // (a formal, a declared `with` port or a capture) and the walk places it
                        // and gives it back where its last use stands: it keeps its slot for the
                        // rounds and the state takes a copy of it.
                        copiesAt[loop.begin].push_back(
                            Row{.kind = Kind::Copy,
                                .from = holderRef(Holder::Capture, static_cast<uint32_t>(initSlot)),
                                .to   = target,
                                .scope = entryScope});
                    } else if (initIncoming) {
                        // The first value arrives full with the frame and the repetition is its
                        // only use: the entry hands its reference to the state, so the slot it
                        // arrived in is empty from there on, and the walk keeps no place for the
                        // reads, moves or drops of a value the entry consumed.
                        if (!sameSlot) {
                            if (lastUse) {
                                movesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Move,
                                        .from  = slotRef(initSlot),
                                        .to    = target,
                                        .scope = entryScope});
                            } else {
                                copiesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(initSlot),
                                        .to    = target,
                                        .scope = entryScope});
                            }
                        }
                        if (firstInit) {
                            loopPortMark[init] = 1;
                            loopOwnedValues.push_back(init);
                        }
                    } else {
                        // The entry hands the value its uses have over to the state, so the slot
                        // the value was made in is empty from there on and has nothing to give
                        // back on the path that leaves.
                        if (firstInit) {
                            makesAt[initPos].push_back(
                                Row{.kind = Kind::Make, .to = slotRef(initSlot)});
                        }
                        if (!sameSlot) {
                            if (lastUse) {
                                movesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Move,
                                        .from  = slotRef(initSlot),
                                        .to    = target,
                                        .scope = entryScope});
                            } else {
                                copiesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(initSlot),
                                        .to    = target,
                                        .scope = entryScope});
                            }
                        }
                        if (firstInit) {
                            loopPortMark[init] = 1;
                            loopOwnedValues.push_back(init);
                        }
                    }
                }
                for (size_t c = 0; c < loop.collectionCount; ++c) {
                    makesAt[loop.begin].push_back(
                        Row{.kind  = Kind::Make,
                            .to    = slotRef(loop.collectionSlotList[c]),
                            .scope = entryScope});
                }
                if (loop.hasCond) {
                    // The condition's ports: the k state values, after the k first values in the
                    // table. The round's head unpacks the state tuple into them, or moves the one
                    // state value into its port; the condition reads them and copies where it
                    // installs, and the test hands each of them on to the body's port. The state
                    // the filter reads is the condition's copy of it: the test puts the state back
                    // in the state slot and the condition's port is empty from there on.
                    std::vector<gc_node_ref_t> condPort(stateCount, kInvalidNodeRef);
                    std::vector<gc_data_idx_t> condSlot(stateCount, 0);
                    for (size_t j = 0; j < stateCount; ++j) {
                        condSlot[j] = loop.slots[stateCount + j];
                        for (uint32_t pos = loop.begin; pos < loop.testAt; ++pos) {
                            const gc_node_ref_t at = plan.topo[pos];
                            if (at < nodeCount && at < plan.dataIndexByRef.size() &&
                                plan.dataIndexByRef[at] == condSlot[j] &&
                                graph.view().kindOf(at) == camel::graph::NodeKind::Port) {
                                condPort[j] = at;
                                break;
                            }
                        }
                        if (condPort[j] == kInvalidNodeRef || condSlot[j] <= 0 ||
                            condSlot[j] == stateSlot || condSlot[j] == statePortSlot[j]) {
                            refuse("loop-collect-slots");
                            return;
                        }
                    }
                    if (stateCounted) {
                        if (stateTupled) {
                            const uint32_t portsAt =
                                static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                            uint32_t portCount = 0;
                            for (size_t j = 0; j < stateCount; ++j) {
                                if (counted[j]) {
                                    plan.slotRowUnpackPorts.push_back(slotRef(condSlot[j]));
                                    ++portCount;
                                }
                            }
                            unpacksAt[loop.begin].push_back(
                                Row{.kind         = Kind::Unpack,
                                    .from         = slotRef(stateSlot),
                                    .portsOffset  = portsAt,
                                    .portCount    = portCount,
                                    .unpackCopies = false,
                                    .scope        = roundScope});
                        } else {
                            movesAt[loop.begin].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(stateSlot),
                                    .to    = slotRef(condSlot[0]),
                                    .scope = roundScope});
                        }
                        for (size_t j = 0; j < stateCount; ++j) {
                            if (!counted[j]) {
                                continue;
                            }
                            {
                                std::vector<Use> condUses;
                                bool condUsesOk = true;
                                scanStatePort(
                                    condPort[j],
                                    loop.begin + 1,
                                    loop.testAt,
                                    condUses,
                                    condUsesOk);
                                if (!condUsesOk) {
                                    // The condition's uses of the port are what the round's rows
                                    // read: a use the walk cannot follow leaves a read with no
                                    // row.
                                    refuse("loop-collect-state-use");
                                    return;
                                }
                                for (const Use &use : condUses) {
                                    usesOf[condPort[j]].push_back(use);
                                }
                            }
                            for (const Use &use : usesOf[condPort[j]]) {
                                if (use.release || use.position <= loop.begin ||
                                    use.position >= loop.testAt) {
                                    continue;
                                }
                                if (use.install) {
                                    copiesAt[use.position].push_back(
                                        Row{.kind  = Kind::Copy,
                                            .from  = slotRef(condSlot[j]),
                                            .to    = use.target,
                                            .scope = roundScope});
                                } else {
                                    readsAt[use.position].push_back(
                                        Row{.kind  = Kind::Read,
                                            .from  = slotRef(condSlot[j]),
                                            .scope = roundScope});
                                }
                            }
                            loopPortMark[condPort[j]] = 1;
                            loopOwnedValues.push_back(condPort[j]);
                        }
                        if (loop.hasFilter) {
                            // The state leaves the condition's port for the state slot, and the
                            // condition's port is empty from there on. The filter's copy of it is
                            // taken from the same port. A state tuple stays open instead: its
                            // condition's ports carry the values to the filter's copies and the
                            // filter's end hands each of them to the body's port.
                            if (stateCount == 1) {
                                for (size_t j = 0; j < stateCount; ++j) {
                                    if (!counted[j]) {
                                        continue;
                                    }
                                    copiesAt[loop.testAt].push_back(
                                        Row{.kind  = Kind::Copy,
                                            .from  = slotRef(condSlot[j]),
                                            .to    = stateWhere(j),
                                            .scope = roundScope});
                                    dropsAt[loop.testAt].push_back(
                                        Row{.kind  = Kind::Drop,
                                            .from  = slotRef(condSlot[j]),
                                            .scope = roundScope});
                                }
                            }
                        } else {
                            for (size_t j = 0; j < stateCount; ++j) {
                                if (!counted[j]) {
                                    continue;
                                }
                                movesAt[loop.testAt].push_back(
                                    Row{.kind  = Kind::Move,
                                        .from  = slotRef(condSlot[j]),
                                        .to    = slotRef(statePortSlot[j]),
                                        .scope = roundScope});
                            }
                        }
                    }
                }
                if (stateCounted && loop.hasFilter) {
                    // The state the filter reads: every round copies it out of where the round
                    // holds it (the condition's port when there is one, the state slot otherwise;
                    // a tuple state with no condition is unloaded into the filter's ports) into
                    // the filter's own state ports, one per value. The filter's nodes read
                    // and copy the copies and give them back before the filter's last node has
                    // run, so a round the filter refuses leaves the state and the collections as
                    // they were and the next round starts from them. The kept round hands the
                    // state on to the body's ports where the filter's value comes out.
                    const std::vector<gc_node_ref_t> filterPorts =
                        loopFilterPorts(graph, plan, loop);
                    // A state of several values with no condition is the tuple the round holds
                    // whole: the filter's ports each take a reference of their own out of it (the
                    // tuple stays full for the body), and one unpack gives them all. With a
                    // condition its ports hold the round's state and a single value has the state
                    // slot for itself, so each filter port copies its value from there.
                    const bool unloadState = !loop.hasCond && stateCount > 1;
                    std::vector<gc_data_idx_t> filterStateSlots(stateCount, 0);
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (!counted[j]) {
                            continue;
                        }
                        const gc_node_ref_t filterState =
                            filterPorts.size() > 1 + j ? filterPorts[1 + j] : kInvalidNodeRef;
                        if (filterState == kInvalidNodeRef ||
                            !valueIsCounted(graph.view(), filterState)) {
                            // The filter's state port is where the round reads the state: with no
                            // port of the count the filter's reads have no row to stand on.
                            refuse("loop-collect-filterports");
                            return;
                        }
                        const gc_data_idx_t filterStateSlot =
                            filterState < plan.dataIndexByRef.size()
                                ? plan.dataIndexByRef[filterState]
                                : 0;
                        if (filterStateSlot <= 0 || filterStateSlot == stateSlot ||
                            (stateCount > 1 && filterStateSlot == statePortSlot[j])) {
                            refuse("loop-collect-filterports");
                            return;
                        }
                        filterStateSlots[j] = filterStateSlot;
                        if (!unloadState) {
                            const gc_data_idx_t filterSource =
                                loop.hasCond ? loop.slots[stateCount + j] : stateSlot;
                            copiesAt[testPos].push_back(
                                Row{.kind  = Kind::Copy,
                                    .from  = slotRef(filterSource),
                                    .to    = slotRef(filterStateSlot),
                                    .scope = roundScope});
                        }
                        std::vector<Use> filterUses;
                        bool filterUsesOk = true;
                        scanStatePort(
                            filterState,
                            testPos + 1,
                            loop.condEnd,
                            filterUses,
                            filterUsesOk);
                        if (!filterUsesOk) {
                            refuse("loop-collect-filter-use");
                            return;
                        }
                        scanArmInstalls(filterState, testPos + 1, loop.condEnd, filterUses);
                        for (const Use &use : filterUses) {
                            usesOf[filterState].push_back(use);
                        }
                        portPlaces.push_back(
                            PortPlace{
                                .value     = filterState,
                                .slot      = filterStateSlot,
                                .from      = testPos + 1,
                                .to        = loop.condEnd - 1,
                                .dropAt    = loop.condEnd - 1,
                                .dropScope = roundScope,
                                .usedScope = roundScope,
                            });
                        loopPortMark[filterState] = 1;
                        loopOwnedValues.push_back(filterState);
                    }
                    if (unloadState) {
                        const uint32_t portsAt =
                            static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                        uint32_t portCount = 0;
                        for (size_t j = 0; j < stateCount; ++j) {
                            if (filterStateSlots[j] != 0) {
                                plan.slotRowUnpackPorts.push_back(slotRef(filterStateSlots[j]));
                                ++portCount;
                            }
                        }
                        unpacksAt[testPos].push_back(
                            Row{.kind         = Kind::Unpack,
                                .from         = slotRef(stateSlot),
                                .portsOffset  = portsAt,
                                .portCount    = portCount,
                                .unpackCopies = true,
                                .scope        = roundScope});
                    }
                    if (stateCount > 1) {
                        if (loop.hasCond) {
                            for (size_t j = 0; j < stateCount; ++j) {
                                if (!counted[j]) {
                                    continue;
                                }
                                movesAt[loop.condEnd].push_back(
                                    Row{.kind  = Kind::Move,
                                        .from  = slotRef(loop.slots[stateCount + j]),
                                        .to    = slotRef(statePortSlot[j]),
                                        .scope = roundScope});
                            }
                        } else {
                            const uint32_t portsAt =
                                static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                            uint32_t portCount = 0;
                            for (size_t j = 0; j < stateCount; ++j) {
                                if (counted[j]) {
                                    plan.slotRowUnpackPorts.push_back(slotRef(statePortSlot[j]));
                                    ++portCount;
                                }
                            }
                            unpacksAt[loop.condEnd].push_back(
                                Row{.kind         = Kind::Unpack,
                                    .from         = slotRef(stateSlot),
                                    .portsOffset  = portsAt,
                                    .portCount    = portCount,
                                    .unpackCopies = false,
                                    .scope        = roundScope});
                        }
                    } else if (stateSlot != statePortSlot[0]) {
                        movesAt[loop.condEnd].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(stateSlot),
                                .to    = slotRef(statePortSlot[0]),
                                .scope = roundScope});
                    }
                } else if (!loop.hasCond && stateCounted) {
                    if (stateTupled) {
                        // The round's head: the state tuple is unpacked into the body's state
                        // ports, each value taking the port the body reads.
                        const uint32_t portsAt =
                            static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                        uint32_t portCount = 0;
                        for (size_t j = 0; j < stateCount; ++j) {
                            if (counted[j]) {
                                plan.slotRowUnpackPorts.push_back(slotRef(statePortSlot[j]));
                                ++portCount;
                            }
                        }
                        unpacksAt[testPos].push_back(
                            Row{.kind         = Kind::Unpack,
                                .from         = slotRef(stateSlot),
                                .portsOffset  = portsAt,
                                .portCount    = portCount,
                                .unpackCopies = false,
                                .scope        = roundScope});
                    } else if (stateSlot != statePortSlot[0]) {
                        movesAt[testPos].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(stateSlot),
                                .to    = slotRef(statePortSlot[0]),
                                .scope = roundScope});
                    }
                }
                {
                    // The body's state ports: the walk places each port's uses under the round's
                    // scope with the branch rules of §4; a port nothing reads comes back at the
                    // test (at the body's start when the test stands before a filter). Its uses
                    // are the body's own operands and the branch arms that hand the state on as
                    // their result; a call or a `with` argument that passes the state on is not
                    // answered here.
                    const uint32_t bodyFrom = loop.hasFilter ? loop.condEnd + 1 : loop.testAt + 1;
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (!counted[j]) {
                            continue;
                        }
                        std::vector<Use> bodyUses;
                        bool bodyUsesOk = true;
                        scanStatePort(statePort[j], bodyFrom, loop.position, bodyUses, bodyUsesOk);
                        if (!bodyUsesOk) {
                            refuse("loop-collect-state-use");
                            return;
                        }
                        scanArmInstalls(statePort[j], bodyFrom, loop.position, bodyUses);
                        for (const Use &use : bodyUses) {
                            usesOf[statePort[j]].push_back(use);
                        }
                        portPlaces.push_back(
                            PortPlace{
                                .value     = statePort[j],
                                .slot      = statePortSlot[j],
                                .from      = bodyFrom,
                                .to        = loop.position,
                                .dropAt    = loop.hasFilter ? loop.condEnd : loop.testAt,
                                .dropScope = roundScope,
                                .usedScope = roundScope,
                            });
                    }
                }
                // The round's end: the body's result is the tuple (next states..., v_0 .. v_{s-1});
                // one unpack hands the next states back to the state ports and installs each v
                // into its array's elements, and the next state then moves into the state slot --
                // for a state tuple the tuple is made again there and the next values move into
                // its members.
                makesAt[resultPos].push_back(
                    Row{.kind  = Kind::Make,
                        .to    = slotRef(loop.bodyResultSlot),
                        .scope = roundScope});
                {
                    const uint32_t portsAt = static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                    uint32_t portCount     = 0;
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (counted[j]) {
                            plan.slotRowUnpackPorts.push_back(slotRef(statePortSlot[j]));
                            ++portCount;
                        }
                    }
                    for (size_t c = 0; c < loop.collectionCount; ++c) {
                        plan.slotRowUnpackPorts.push_back(holderRef(
                            Holder::Element,
                            static_cast<uint32_t>(loop.collectionSlotList[c])));
                        ++portCount;
                    }
                    unpacksAt[loop.position].push_back(
                        Row{.kind         = Kind::Unpack,
                            .from         = slotRef(loop.bodyResultSlot),
                            .portsOffset  = portsAt,
                            .portCount    = portCount,
                            .unpackCopies = false,
                            .scope        = roundScope});
                    if (stateCounted) {
                        if (stateTupled) {
                            makesAt[loop.position].push_back(
                                Row{.kind  = Kind::Make,
                                    .to    = slotRef(stateSlot),
                                    .scope = roundScope});
                            for (size_t j = 0; j < stateCount; ++j) {
                                if (counted[j]) {
                                    movesAt[loop.position].push_back(
                                        Row{.kind  = Kind::Move,
                                            .from  = slotRef(statePortSlot[j]),
                                            .to    = stateWhere(j),
                                            .scope = roundScope});
                                }
                            }
                        } else if (stateSlot != statePortSlot[0]) {
                            movesAt[loop.position].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(statePortSlot[0]),
                                    .to    = slotRef(stateSlot),
                                    .scope = roundScope});
                        }
                    }
                }
                // The path that leaves: the state leaves its slot for the state ports (a state
                // tuple is unpacked into them), the state slot makes the repetition's value out of
                // the state and the arrays, and the state and each array move into its member.
                if (stateCounted) {
                    if (stateTupled) {
                        const uint32_t portsAt =
                            static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                        uint32_t portCount = 0;
                        for (size_t j = 0; j < stateCount; ++j) {
                            if (counted[j]) {
                                plan.slotRowUnpackPorts.push_back(slotRef(statePortSlot[j]));
                                ++portCount;
                            }
                        }
                        unpacksAt[testPos].push_back(
                            Row{.kind         = Kind::Unpack,
                                .from         = slotRef(stateSlot),
                                .portsOffset  = portsAt,
                                .portCount    = portCount,
                                .unpackCopies = false,
                                .scope        = exitScope});
                    } else {
                        movesAt[testPos].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(stateSlot),
                                .to    = slotRef(statePortSlot[0]),
                                .scope = exitScope});
                    }
                }
                makesAt[testPos].push_back(
                    Row{.kind = Kind::Make, .to = slotRef(stateSlot), .scope = exitScope});
                if (stateCounted) {
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (counted[j]) {
                            movesAt[loop.position].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(statePortSlot[j]),
                                    .to    = holderRef(Holder::Aggregate, static_cast<uint32_t>(j)),
                                    .scope = exitScope});
                        }
                    }
                }
                for (size_t c = 0; c < loop.collectionCount; ++c) {
                    movesAt[loop.position].push_back(
                        Row{.kind = Kind::Move,
                            .from = slotRef(loop.collectionSlotList[c]),
                            .to =
                                holderRef(Holder::Aggregate, static_cast<uint32_t>(stateCount + c)),
                            .scope = exitScope});
                }
                if (usesOf[loopNode].empty()) {
                    settleUnusedValue(loop, loopNode, exitScope, true);
                } else {
                    arrivesFull[loopNode] = 1;
                }
                for (size_t j = 0; j < stateCount; ++j) {
                    if (counted[j]) {
                        loopPortMark[statePort[j]] = 1;
                        loopOwnedValues.push_back(statePort[j]);
                    }
                }
                loopPortMark[loop.bodyResultNode] = 1;
                loopOwnedValues.push_back(loop.bodyResultNode);
            } else if (loop.stateComponents) {
                // A repetition whose state is its body's own components (the plan's
                // `stateComponents`): no value tuple stands between the rounds. Each state
                // component lives in the body node's slot through the round; the entry puts the
                // first value there, the round's head moves it to the body's port, the body's node
                // writes the next value into the same slot, and the path that leaves makes the
                // repetition's value -- the tuple of the components -- in the state slot with the
                // components in its members.
                const auto refuse = [&](const char *why) {
                    plan.slotRowRefusal = why;
                    plan.slotRows.clear();
                };
                const size_t stateCount = loop.stateCount;
                const bool lead         = loop.iterates;
                if (loop.hasFilter) {
                    refuse("loop-components-filter");
                    return;
                }
                if (stateCount < 2 || loop.stateSlots == nullptr ||
                    loop.bodyResultNode >= nodeCount || loop.stateSlot <= 0) {
                    refuse("loop-components-shape");
                    return;
                }
                // A repetition that collects as its components keeps the last round's entry of
                // every collection alone (`LoopLayout::lastOnlyCollections`): the entry is a state
                // component itself or the tuple of the first components, both elided with the
                // body's result, and the tape's one cell is written where the loop leaves from
                // the state it keeps. Anything else a collection keeps is not this rule.
                const size_t collectCount = loop.collectionCount;
                if (collectCount != 0) {
                    if (collectCount > sizeof(loop.lastOnlyEntryKind) ||
                        collectCount > loop.collectionSlotList.size()) {
                        refuse("loop-components-collect");
                        return;
                    }
                    for (size_t c = 0; c < collectCount; ++c) {
                        const uint8_t kind = loop.lastOnlyEntryKind[c];
                        if ((kind != 1 && kind != 2) || loop.collectionSlotList[c] <= 0 ||
                            loop.collectionSlotList[c] == loop.stateSlot) {
                            refuse("loop-components-collect");
                            return;
                        }
                        for (size_t d = 0; d < c; ++d) {
                            if (loop.collectionSlotList[d] == loop.collectionSlotList[c]) {
                                refuse("loop-components-collect");
                                return;
                            }
                        }
                    }
                }
                if (ports.size() != stateCount + (lead ? 1u : 0u)) {
                    refuse("loop-components-ports");
                    return;
                }
                const gc_node_ref_t fillNode = loop.elidedFillNode != kInvalidNodeRef
                                                   ? loop.elidedFillNode
                                                   : loop.bodyResultNode;
                std::optional<runtime::FillPayload> fill;
                if (fillNode < nodeCount &&
                    graph.view().kindOf(fillNode) == camel::graph::NodeKind::Oper &&
                    nodeOperatorOf(graph, fillNode) == NodeOperator::Fill) {
                    fill = runtime::fillPayloadOf(graph, fillNode);
                }
                if (!fill.has_value() || fill->fillKind != runtime::GCFillKind::Tuple ||
                    fill->size() != stateCount + collectCount ||
                    fillNode >= plan.topoIndexByRef.size()) {
                    refuse("loop-components-fill");
                    return;
                }
                const uint32_t fillPos = plan.topoIndexByRef[fillNode];
                const auto members     = graph.normInputsOf(fillNode);
                std::vector<uint8_t> counted(stateCount, 0);
                std::vector<gc_node_ref_t> statePort(stateCount, kInvalidNodeRef);
                std::vector<gc_node_ref_t> initial(stateCount, kInvalidNodeRef);
                std::vector<gc_data_idx_t> statePortSlot(stateCount, 0);
                std::vector<gc_data_idx_t> homeSlot(stateCount, 0);
                std::vector<gc_node_ref_t> component(stateCount, kInvalidNodeRef);
                std::vector<uint32_t> componentPos(stateCount, UINT32_MAX);
                for (size_t j = 0; j < stateCount; ++j) {
                    statePort[j]        = ports[(lead ? 1u : 0u) + j];
                    homeSlot[j]         = loop.stateSlots[j];
                    const size_t normAt = (lead ? 1u : 0u) + j;
                    initial[j]       = norm.size() > normAt ? valueBehindGates(graph, norm[normAt])
                                                            : kInvalidNodeRef;
                    statePortSlot[j] = statePort[j] < plan.dataIndexByRef.size()
                                           ? plan.dataIndexByRef[statePort[j]]
                                           : 0;
                    counted[j]       = valueIsCounted(graph.view(), statePort[j]) ? 1 : 0;
                    for (size_t other = 0; other < j; ++other) {
                        if (counted[j] && homeSlot[j] == homeSlot[other]) {
                            refuse("loop-components-slots");
                            return;
                        }
                    }
                    if (homeSlot[j] == 0 || homeSlot[j] == loop.stateSlot ||
                        (counted[j] && (homeSlot[j] < 0 || statePortSlot[j] <= 0 ||
                                        statePortSlot[j] == homeSlot[j]))) {
                        refuse("loop-components-slots");
                        return;
                    }
                }
                // The component of member j is the body node the elided FILL would install there;
                // the body makes it where it runs, in the slot the state keeps between rounds.
                std::vector<gc_node_ref_t> entryOf(collectCount, kInvalidNodeRef);
                for (size_t k = 0; k < fill->size() && k + 1 < members.size(); ++k) {
                    const size_t j           = fill->slotOf(k);
                    const gc_node_ref_t node = valueBehindGates(graph, members[k + 1]);
                    if (j < stateCount) {
                        if (node >= nodeCount || node >= plan.topoIndexByRef.size() ||
                            node >= plan.dataIndexByRef.size() ||
                            graph.view().kindOf(node) == camel::graph::NodeKind::Port ||
                            graph.view().kindOf(node) == camel::graph::NodeKind::Gate ||
                            plan.dataIndexByRef[node] != homeSlot[j]) {
                            refuse("loop-components-fill");
                            return;
                        }
                        component[j]    = node;
                        componentPos[j] = plan.topoIndexByRef[node];
                    } else if (j < stateCount + collectCount) {
                        entryOf[j - stateCount] = node;
                    } else {
                        refuse("loop-components-fill");
                        return;
                    }
                }
                // A collection member is the body's last round entry: the state component itself
                // (kind 1) or the tuple of the first state components the head declares (kind 2),
                // the tuple elided too (`plan.elidedAt`). Both are names of a component the state
                // keeps, so nothing is installed into a collection slot by a row: the entry makes
                // the empty array and the exit moves it to the value tuple's member.
                for (size_t c = 0; c < collectCount; ++c) {
                    const gc_node_ref_t entry = entryOf[c];
                    const size_t field        = loop.lastOnlyEntryField[c];
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (loop.collectionSlotList[c] == homeSlot[j]) {
                            refuse("loop-components-collect");
                            return;
                        }
                    }
                    if (loop.lastOnlyEntryKind[c] == 1) {
                        if (field >= stateCount || component[field] != entry) {
                            refuse("loop-components-fill");
                            return;
                        }
                    } else {
                        if (field == 0 || field > stateCount || entry >= nodeCount ||
                            entry >= plan.topoIndexByRef.size()) {
                            refuse("loop-components-fill");
                            return;
                        }
                        const uint32_t at = plan.topoIndexByRef[entry];
                        if (at >= plan.elidedAt.size() || plan.elidedAt[at] == 0) {
                            refuse("loop-components-fill");
                            return;
                        }
                    }
                }
                for (size_t j = 0; j < stateCount; ++j) {
                    if (component[j] >= nodeCount) {
                        refuse("loop-components-fill");
                        return;
                    }
                    if (!counted[j]) {
                        continue;
                    }
                    // The body node is the state: the elided FILL's member use is the only use
                    // that vanishes with it; any other use in the round reads or copies the
                    // state, which the body's slot keeps until the round ends, and the node makes
                    // it (a constant or a forwarded value has no row here).
                    for (const Use &use : usesOf[component[j]]) {
                        // The elided constructions do not run: the body's result FILL and, for a
                        // collecting repetition, the last-only entry FILL each install the state
                        // component into a member the loop never makes as a value.
                        if (use.position == fillPos ||
                            (use.position >= ownStart && use.position <= loop.position &&
                             use.position < plan.elidedAt.size() &&
                             plan.elidedAt[use.position] != 0)) {
                            continue;
                        }
                        if (use.release || use.position <= componentPos[j] ||
                            use.position > loop.position) {
                            refuse("loop-components-use");
                            return;
                        }
                        if (use.install) {
                            copiesAt[use.position].push_back(
                                Row{.kind  = Kind::Copy,
                                    .from  = slotRef(homeSlot[j]),
                                    .to    = use.target,
                                    .scope = roundScope});
                        } else {
                            readsAt[use.position].push_back(
                                Row{.kind  = Kind::Read,
                                    .from  = slotRef(homeSlot[j]),
                                    .scope = roundScope});
                        }
                    }
                    // The state's next value is a branch's value: the arms install it into the
                    // branch's slot (the slot the state keeps) where the arms meet, on the
                    // path that takes them, so the node makes nothing here.
                    bool branchValue = false;
                    for (const ExecBranch &branch : plan.branches) {
                        if (branch.value == component[j] &&
                            branch.value < plan.dataIndexByRef.size() &&
                            plan.dataIndexByRef[branch.value] == homeSlot[j]) {
                            branchValue = true;
                            break;
                        }
                    }
                    if (!branchValue && (graph.view().constantOf(component[j]).has_value() ||
                                         carried[component[j]].empty() ||
                                         carried[component[j]].front() != component[j] ||
                                         arrivesFull[component[j]] != 0)) {
                        refuse("loop-components-constant");
                        return;
                    }
                }
                // The entry: the first state into each component's slot, before the test.
                std::vector<uint8_t> initLeft(nodeCount, 0);
                std::vector<uint8_t> initTaken(nodeCount, 0);
                std::vector<uint8_t> initHadUses(nodeCount, 0);
                for (size_t j = 0; j < stateCount; ++j) {
                    if (counted[j] && initial[j] < nodeCount) {
                        ++initLeft[initial[j]];
                        if (!usesOf[initial[j]].empty()) {
                            initHadUses[initial[j]] = 1;
                        }
                    }
                }
                for (size_t j = 0; j < stateCount; ++j) {
                    if (!counted[j]) {
                        continue;
                    }
                    const gc_node_ref_t init = initial[j];
                    if (init >= nodeCount) {
                        refuse("loop-components-init");
                        return;
                    }
                    const ExecPlan::SlotRef target = slotRef(homeSlot[j]);
                    if (graph.view().constantOf(init).has_value()) {
                        copiesAt[loop.begin].push_back(
                            Row{.kind  = Kind::Copy,
                                .from  = holderRef(Holder::Constant, static_cast<uint32_t>(init)),
                                .to    = target,
                                .scope = entryScope});
                        continue;
                    }
                    const gc_data_idx_t initSlot =
                        init < plan.dataIndexByRef.size() ? plan.dataIndexByRef[init] : 0;
                    const uint32_t initPos =
                        init < plan.topoIndexByRef.size() ? plan.topoIndexByRef[init] : UINT32_MAX;
                    const bool initMade = !carried[init].empty() && carried[init].front() == init &&
                                          arrivesFull[init] == 0;
                    // A use the entry adds below is not a use the frame's walk was told of.
                    const bool outerHeldInit = initHadUses[init] != 0;
                    const bool initIsSpace   = loop.iterableSlot > 0 && init == iterableNode;
                    // A first value the frame already holds when the repetition begins (a formal,
                    // a capture, the value of a repetition before it, a port of a repetition this
                    // one stands inside): its slot is full at the entry, so no node makes it. Each
                    // component takes it at the entry as a use of the value: the walk places copies
                    // for every take but the last and a move for the last, and a use before the
                    // repetition copies instead of emptying the slot. When the value's own slot is
                    // one component's home, the state stays there and the other components copy
                    // it; a value the body reads cannot be that home, because the component
                    // replaces what the home holds each round.
                    const bool enclosingPort =
                        graph.view().kindOf(init) == camel::graph::NodeKind::Port && [&]() {
                            for (const ExecLoop &around : plan.loops) {
                                if (&around == &loop || around.begin >= loop.begin ||
                                    around.position <= loop.position) {
                                    continue;
                                }
                                for (const gc_node_ref_t port :
                                     graph.view().regionParameters(around.bodyRegion)) {
                                    if (port == init) {
                                        return true;
                                    }
                                }
                            }
                            return false;
                        }();
                    const bool heldAtEntry = arrivesFull[init] != 0 || enclosingPort;
                    if (initSlot <= 0 || !valueIsCounted(graph.view(), init) ||
                        init == plan.tailValueRef || (outerHeldInit && initIsSpace) ||
                        (!heldAtEntry && (!initMade || initPos >= loop.begin ||
                                          (!outerHeldInit && initPos < ownStart)))) {
                        refuse("loop-components-init");
                        return;
                    }
                    if (heldAtEntry) {
                        if (initIsSpace) {
                            // The repetition's own rows read the space: the state cannot take
                            // the frame's reference to it as well.
                            refuse("loop-components-init");
                            return;
                        }
                        bool initIsHome = false;
                        for (size_t other = 0; other < stateCount; ++other) {
                            if (counted[other] && initial[other] == init &&
                                homeSlot[other] == initSlot) {
                                initIsHome = true;
                            }
                        }
                        if (initIsHome && outerHeldInit) {
                            refuse("loop-components-init");
                            return;
                        }
                        if (initIsHome) {
                            // The state stays in the slot the frame already filled: the other
                            // components copy it and the walk places nothing for the value.
                            if (initSlot != homeSlot[j]) {
                                copiesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(initSlot),
                                        .to    = target,
                                        .scope = entryScope});
                            }
                            loopPortMark[init] = 1;
                            loopOwnedValues.push_back(init);
                        } else {
                            usesOf[init].push_back(
                                Use{.position = loop.begin,
                                    .install  = true,
                                    .target   = target,
                                    .scope    = entryScope});
                        }
                    } else if (outerHeldInit) {
                        copiesAt[loop.begin].push_back(
                            Row{.kind = Kind::Copy,
                                .from = holderRef(Holder::Capture, static_cast<uint32_t>(initSlot)),
                                .to   = target,
                                .scope = entryScope});
                    } else {
                        const bool firstInit = initTaken[init] == 0;
                        const bool lastUse   = --initLeft[init] == 0;
                        initTaken[init]      = 1;
                        if (firstInit) {
                            makesAt[initPos].push_back(
                                Row{.kind = Kind::Make, .to = slotRef(initSlot)});
                        }
                        if (initSlot != homeSlot[j]) {
                            if (lastUse) {
                                movesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Move,
                                        .from  = slotRef(initSlot),
                                        .to    = target,
                                        .scope = entryScope});
                            } else {
                                copiesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(initSlot),
                                        .to    = target,
                                        .scope = entryScope});
                            }
                        }
                        if (firstInit) {
                            loopPortMark[init] = 1;
                            loopOwnedValues.push_back(init);
                        }
                    }
                }
                // Each collection slot is a fresh, empty array the exit hands to the value's
                // member; the tape's one cell is the runtime's (the last round's entry from the
                // state, the entry FILL elided with the body's result), not a row's.
                for (size_t c = 0; c < collectCount; ++c) {
                    makesAt[loop.begin].push_back(
                        Row{.kind  = Kind::Make,
                            .to    = slotRef(loop.collectionSlotList[c]),
                            .scope = entryScope});
                }
                // A condition: the state moves to the condition's ports at the head of the
                // round and from them to the body's ports at the test. The path that takes no
                // round never moves it, so the slot the state keeps still holds the value the
                // exit hands on. The condition reads its ports and copies where it installs;
                // those ports are the repetition's own.
                std::vector<gc_node_ref_t> condPort(stateCount, kInvalidNodeRef);
                std::vector<gc_data_idx_t> condSlot(stateCount, 0);
                if (loop.hasCond) {
                    for (size_t j = 0; j < stateCount; ++j) {
                        condSlot[j] = loop.slots[stateCount + j];
                        if (condSlot[j] <= 0 || condSlot[j] == loop.stateSlot ||
                            condSlot[j] == homeSlot[j] || condSlot[j] == statePortSlot[j]) {
                            refuse("loop-components-slots");
                            return;
                        }
                        for (size_t other = 0; other < j; ++other) {
                            if (condSlot[j] == condSlot[other]) {
                                refuse("loop-components-slots");
                                return;
                            }
                        }
                        for (uint32_t at = loop.begin; at < loop.testAt && at < plan.topo.size();
                             ++at) {
                            const gc_node_ref_t node = plan.topo[at];
                            if (node < nodeCount &&
                                graph.view().kindOf(node) == camel::graph::NodeKind::Port &&
                                node < plan.dataIndexByRef.size() &&
                                plan.dataIndexByRef[node] == condSlot[j]) {
                                condPort[j] = node;
                            }
                        }
                        if (condPort[j] == kInvalidNodeRef) {
                            refuse("loop-components-slots");
                            return;
                        }
                    }
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (!counted[j]) {
                            continue;
                        }
                        movesAt[loop.begin].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(homeSlot[j]),
                                .to    = slotRef(condSlot[j]),
                                .scope = roundScope});
                        std::vector<Use> condUses;
                        bool condUsesOk = true;
                        scanStatePort(
                            condPort[j],
                            loop.begin + 1,
                            loop.testAt,
                            condUses,
                            condUsesOk);
                        if (!condUsesOk) {
                            refuse("loop-components-use");
                            return;
                        }
                        for (const Use &use : condUses) {
                            if (use.release || use.position <= loop.begin ||
                                use.position >= loop.testAt) {
                                continue;
                            }
                            if (use.install) {
                                copiesAt[use.position].push_back(
                                    Row{.kind  = Kind::Copy,
                                        .from  = slotRef(condSlot[j]),
                                        .to    = use.target,
                                        .scope = roundScope});
                            } else {
                                readsAt[use.position].push_back(
                                    Row{.kind  = Kind::Read,
                                        .from  = slotRef(condSlot[j]),
                                        .scope = roundScope});
                            }
                        }
                        loopPortMark[condPort[j]] = 1;
                        loopOwnedValues.push_back(condPort[j]);
                    }
                }
                // Each round: the component moves to the body's state port at the head, the
                // body node writes the next component into the slot the state keeps, and the
                // state ports' uses follow the round's branch rules.
                const uint32_t bodyFrom = loop.testAt + 1;
                for (size_t j = 0; j < stateCount; ++j) {
                    if (counted[j] && loop.hasCond) {
                        movesAt[loop.testAt].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(condSlot[j]),
                                .to    = slotRef(statePortSlot[j]),
                                .scope = roundScope});
                    }
                    if (counted[j] && !loop.hasCond && homeSlot[j] != statePortSlot[j]) {
                        movesAt[testPos].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(homeSlot[j]),
                                .to    = slotRef(statePortSlot[j]),
                                .scope = roundScope});
                    }
                    const gc_node_ref_t port = statePort[j];
                    if (counted[j]) {
                        std::vector<Use> bodyUses;
                        bool bodyUsesOk = true;
                        scanStatePort(port, bodyFrom, loop.position, bodyUses, bodyUsesOk);
                        if (!bodyUsesOk) {
                            refuse("loop-components-use");
                            return;
                        }
                        scanArmInstalls(port, bodyFrom, loop.position, bodyUses);
                        for (const Use &use : bodyUses) {
                            usesOf[port].push_back(use);
                        }
                        portPlaces.push_back(
                            PortPlace{
                                .value     = port,
                                .slot      = statePortSlot[j],
                                .from      = bodyFrom,
                                .to        = loop.position,
                                .dropAt    = testPos,
                                .dropScope = roundScope,
                                .usedScope = roundScope});
                    }
                    loopPortMark[port] = 1;
                    loopOwnedValues.push_back(port);
                }
                for (size_t j = 0; j < stateCount; ++j) {
                    bool branchValue = false;
                    for (const ExecBranch &branch : plan.branches) {
                        if (branch.value == component[j] &&
                            branch.value < plan.dataIndexByRef.size() &&
                            plan.dataIndexByRef[branch.value] == homeSlot[j]) {
                            branchValue = true;
                            break;
                        }
                    }
                    if (counted[j] && !branchValue) {
                        makesAt[componentPos[j]].push_back(
                            Row{.kind  = Kind::Make,
                                .to    = slotRef(homeSlot[j]),
                                .scope = roundScope});
                    }
                    loopPortMark[component[j]] = 1;
                    loopOwnedValues.push_back(component[j]);
                }
                loopPortMark[loop.bodyResultNode] = 1;
                loopOwnedValues.push_back(loop.bodyResultNode);
                if (fillNode != loop.bodyResultNode) {
                    loopPortMark[fillNode] = 1;
                    loopOwnedValues.push_back(fillNode);
                }
                // The constructions the plan elides (the body's result and, for a collection
                // kept last-only, the tuple of state components it installs there) are not run
                // and make nothing: no rows for their slots, and the uses they would make of the
                // state components do not happen.
                for (size_t at = 0; at < plan.elidedAt.size() && at < plan.topo.size(); ++at) {
                    if (at < ownStart || at > loop.position || plan.elidedAt[at] == 0) {
                        continue;
                    }
                    const gc_node_ref_t node = plan.topo[at];
                    if (node < nodeCount && loopPortMark[node] == 0) {
                        loopPortMark[node] = 1;
                        loopOwnedValues.push_back(node);
                    }
                }
                // The path that leaves the repetition: the tuple of the state components in the
                // state slot, the counted components moved into its members.
                makesAt[testPos].push_back(
                    Row{.kind = Kind::Make, .to = slotRef(loop.stateSlot), .scope = exitScope});
                for (size_t j = 0; j < stateCount; ++j) {
                    if (counted[j]) {
                        movesAt[loop.position].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(homeSlot[j]),
                                .to    = holderRef(Holder::Aggregate, static_cast<uint32_t>(j)),
                                .scope = exitScope});
                    }
                }
                for (size_t c = 0; c < collectCount; ++c) {
                    movesAt[loop.position].push_back(
                        Row{.kind = Kind::Move,
                            .from = slotRef(loop.collectionSlotList[c]),
                            .to =
                                holderRef(Holder::Aggregate, static_cast<uint32_t>(stateCount + c)),
                            .scope = exitScope});
                }
                if (usesOf[loopNode].empty()) {
                    settleUnusedValue(loop, loopNode, exitScope, false);
                } else {
                    arrivesFull[loopNode] = 1;
                }
            } else if (loop.stateCount > 1) {
                // A repetition of several state values and no collection: the state is one tuple
                // in the state slot between the rounds. The entry makes the tuple there with the
                // k first values in its members; the round's head unpacks it into the state
                // values' ports, the body's result -- the tuple of the next state values -- is
                // made where its node runs, and the round's end moves it into the state slot; the
                // state slot is the repetition's value when it leaves. The entry stands before
                // the test so a round starts from the state it gives back. A state value the
                // count does not own is a plain word: the runtime takes its share from the tuple
                // itself and the rows have no action for it.
                const auto refuse = [&](const char *why) {
                    plan.slotRowRefusal = why;
                    plan.slotRows.clear();
                };
                const size_t stateCount        = loop.stateCount;
                const gc_data_idx_t stateSlot  = loop.stateSlot;
                const gc_node_ref_t resultNode = loop.bodyResultNode;
                const gc_node_ref_t fillNode =
                    resultNode < nodeCount ? valueBehindGates(graph, resultNode) : kInvalidNodeRef;
                const gc_data_idx_t fillSlot =
                    fillNode < plan.dataIndexByRef.size() ? plan.dataIndexByRef[fillNode] : 0;
                const size_t slotTotal = loop.slotsOffset < plan.loopSlots.size()
                                             ? plan.loopSlots.size() - loop.slotsOffset
                                             : 0;
                if (loop.hasCond || loop.hasFilter || ports.size() != 1u + stateCount ||
                    norm.size() < 1u + stateCount || stateSlot <= 0 || loop.bodyResultSlot <= 0 ||
                    loop.slots == nullptr || loop.bodyPortsOffset + 1 + stateCount > slotTotal ||
                    resultNode >= nodeCount || fillNode >= nodeCount ||
                    fillSlot != loop.bodyResultSlot) {
                    refuse("loop-plain-state-slots");
                    return;
                }
                const uint32_t resultPos = fillNode < plan.topoIndexByRef.size()
                                               ? plan.topoIndexByRef[fillNode]
                                               : UINT32_MAX;
                if (resultPos <= testPos || resultPos >= loop.position) {
                    refuse("loop-plain-state-result");
                    return;
                }
                std::vector<gc_node_ref_t> bodyPort(stateCount, kInvalidNodeRef);
                std::vector<gc_data_idx_t> bodyPortSlot(stateCount, 0);
                std::vector<uint8_t> counted(stateCount, 0);
                for (size_t j = 0; j < stateCount; ++j) {
                    bodyPort[j]     = ports[1 + j];
                    bodyPortSlot[j] = loop.slots[loop.bodyPortsOffset + 1 + j];
                    if (bodyPort[j] >= nodeCount || bodyPortSlot[j] <= 0 ||
                        bodyPortSlot[j] == stateSlot || bodyPortSlot[j] == fillSlot ||
                        (j != 0 && bodyPortSlot[j] == bodyPortSlot[j - 1])) {
                        refuse("loop-plain-state-slots");
                        return;
                    }
                    const gc_data_idx_t portSlot = bodyPort[j] < plan.dataIndexByRef.size()
                                                       ? plan.dataIndexByRef[bodyPort[j]]
                                                       : 0;
                    counted[j] = valueIsCounted(graph.view(), bodyPort[j]) ? 1 : 0;
                    if (counted[j] && portSlot != bodyPortSlot[j]) {
                        refuse("loop-plain-state-slots");
                        return;
                    }
                }
                // The entry: one tuple in the state slot, its k members the first state values.
                // A first value two members share reaches the earlier member by copy and the last
                // by move: the walk places an install of the value at the entry for each member,
                // and the last install at the entry moves what the earlier ones copy.
                makesAt[loop.begin].push_back(
                    Row{.kind = Kind::Make, .to = slotRef(stateSlot), .scope = entryScope});
                bool entryOk = true;
                for (size_t j = 0; j < stateCount && entryOk; ++j) {
                    if (!counted[j]) {
                        continue; // a state the count does not own is a plain value: no row for it
                    }
                    const gc_node_ref_t initial = norm[1 + j] < nodeCount
                                                      ? valueBehindGates(graph, norm[1 + j])
                                                      : kInvalidNodeRef;
                    const ExecPlan::SlotRef target =
                        holderRef(Holder::Aggregate, static_cast<uint32_t>(j));
                    if (initial >= nodeCount) {
                        entryOk = false;
                        break;
                    }
                    if (graph.view().constantOf(initial).has_value()) {
                        copiesAt[loop.begin].push_back(
                            Row{.kind = Kind::Copy,
                                .from = holderRef(Holder::Constant, static_cast<uint32_t>(initial)),
                                .to   = target,
                                .scope = entryScope});
                        continue;
                    }
                    const gc_data_idx_t initSlot =
                        initial < plan.dataIndexByRef.size() ? plan.dataIndexByRef[initial] : 0;
                    const uint32_t initPos  = initial < plan.topoIndexByRef.size()
                                                  ? plan.topoIndexByRef[initial]
                                                  : UINT32_MAX;
                    const bool initIncoming = arrivesFull[initial] != 0;
                    const bool initMade     = !carried[initial].empty() &&
                                              carried[initial].front() == initial && !initIncoming;
                    bool enclosingPort      = false;
                    if (graph.view().kindOf(initial) == camel::graph::NodeKind::Port) {
                        for (const ExecLoop &around : plan.loops) {
                            if (&around == &loop || around.begin >= loop.begin ||
                                around.position <= loop.position) {
                                continue;
                            }
                            for (const gc_node_ref_t port :
                                 graph.view().regionParameters(around.bodyRegion)) {
                                if (port == initial) {
                                    enclosingPort = true;
                                }
                            }
                        }
                    }
                    const bool initIsSpace = loop.iterableSlot > 0 && initial == iterableNode;
                    if (initSlot <= 0 || !valueIsCounted(graph.view(), initial) ||
                        initial == plan.tailValueRef || initIsSpace || initSlot == stateSlot ||
                        initSlot == fillSlot || (!initIncoming && !enclosingPort && !initMade) ||
                        (!initIncoming && !enclosingPort &&
                         (initPos == UINT32_MAX || initPos >= loop.begin))) {
                        entryOk = false;
                        break;
                    }
                    usesOf[initial].push_back(
                        Use{.position = loop.begin,
                            .install  = true,
                            .target   = target,
                            .scope    = entryScope});
                }
                if (!entryOk) {
                    refuse("loop-plain-state-init");
                    return;
                }
                // The round's head: the state tuple unpacked into the state values' ports -- the
                // ones the count owns. A port the body does not read comes back at the test, where
                // the unpack handed it over.
                {
                    const uint32_t portsAt = static_cast<uint32_t>(plan.slotRowUnpackPorts.size());
                    uint32_t portCount     = 0;
                    for (size_t j = 0; j < stateCount; ++j) {
                        if (counted[j]) {
                            plan.slotRowUnpackPorts.push_back(slotRef(bodyPortSlot[j]));
                            ++portCount;
                        }
                    }
                    unpacksAt[testPos].push_back(
                        Row{.kind         = Kind::Unpack,
                            .from         = slotRef(stateSlot),
                            .portsOffset  = portsAt,
                            .portCount    = portCount,
                            .unpackCopies = false,
                            .scope        = roundScope});
                }
                // The body's state ports: the walk places each port's uses under the round's
                // scope with the branch rules of §4; a port nothing reads comes back at the test.
                const uint32_t bodyFrom = loop.testAt + 1;
                for (size_t j = 0; j < stateCount; ++j) {
                    if (!counted[j]) {
                        continue;
                    }
                    std::vector<Use> bodyUses;
                    bool bodyUsesOk = true;
                    scanStatePort(bodyPort[j], bodyFrom, loop.position, bodyUses, bodyUsesOk);
                    if (!bodyUsesOk) {
                        refuse("loop-plain-state-use");
                        return;
                    }
                    scanArmInstalls(bodyPort[j], bodyFrom, loop.position, bodyUses);
                    for (const Use &use : bodyUses) {
                        usesOf[bodyPort[j]].push_back(use);
                    }
                    portPlaces.push_back(
                        PortPlace{
                            .value     = bodyPort[j],
                            .slot      = bodyPortSlot[j],
                            .from      = bodyFrom,
                            .to        = loop.position,
                            .dropAt    = loop.testAt,
                            .dropScope = roundScope,
                            .usedScope = roundScope,
                        });
                    loopPortMark[bodyPort[j]] = 1;
                    loopOwnedValues.push_back(bodyPort[j]);
                }
                // The round's end: the body's result tuple made where its node runs, and moved
                // into the state slot when that is another slot.
                makesAt[resultPos].push_back(
                    Row{.kind  = Kind::Make,
                        .to    = slotRef(loop.bodyResultSlot),
                        .scope = roundScope});
                if (loop.bodyResultSlot != stateSlot) {
                    movesAt[loop.position].push_back(
                        Row{.kind  = Kind::Move,
                            .from  = slotRef(loop.bodyResultSlot),
                            .to    = slotRef(stateSlot),
                            .scope = roundScope});
                }
                // The repetition's value is the last state tuple, full in the state slot when it
                // leaves: an unused value comes back on the exit path, a used one is placed by the
                // walk below from the state slot.
                bool valueUsed = !usesOf[loopNode].empty();
                for (const ExecLoop &around : plan.loops) {
                    if (&around != &loop && around.bodyResultNode == loopNode) {
                        valueUsed = true;
                    }
                }
                if (!valueUsed) {
                    settleUnusedValue(loop, loopNode, exitScope, false);
                } else {
                    arrivesFull[loopNode] = 1;
                }
                loopPortMark[fillNode] = 1;
                loopOwnedValues.push_back(fillNode);
                if (resultNode != fillNode) {
                    loopPortMark[resultNode] = 1;
                    loopOwnedValues.push_back(resultNode);
                }
            } else if (loop.stateCount == 1) {
                // A one-value repetition. A state the count does not own is a plain value and
                // needs no row. One the count owns lives in the state slot: the entry puts the
                // first state there before the test, the round's head moves it to the body's
                // state port and the round's end moves the body's result back; the state slot is
                // the repetition's value when it leaves. The entry stands before the test so a
                // round starts from the state it gives back.
                if (ports.size() != 2) {
                    plan.slotRowRefusal = "loop-plain-state-ports";
                    plan.slotRows.clear();
                    return;
                }
                const gc_node_ref_t statePort = ports[1];
                if (valueIsCounted(graph.view(), statePort)) {
                    if (loop.stateSlot <= 0 || loop.bodyResultSlot <= 0 ||
                        loop.bodyResultNode >= nodeCount) {
                        plan.slotRowRefusal = "loop-plain-state-slots";
                        plan.slotRows.clear();
                        return;
                    }
                    const gc_data_idx_t statePortSlot =
                        statePort < plan.dataIndexByRef.size() ? plan.dataIndexByRef[statePort] : 0;
                    const gc_data_idx_t stateSlot = loop.stateSlot;
                    const gc_node_ref_t initial =
                        norm.size() >= 2 ? valueBehindGates(graph, norm[1]) : kInvalidNodeRef;
                    if (statePortSlot <= 0 || initial >= nodeCount ||
                        !valueIsCounted(graph.view(), loop.bodyResultNode)) {
                        plan.slotRowRefusal = "loop-plain-state-values";
                        plan.slotRows.clear();
                        return;
                    }
                    const uint32_t initPos   = initial < plan.topoIndexByRef.size()
                                                   ? plan.topoIndexByRef[initial]
                                                   : 0xFFFFFFFFu;
                    const uint32_t resultPos = loop.bodyResultNode < plan.topoIndexByRef.size()
                                                   ? plan.topoIndexByRef[loop.bodyResultNode]
                                                   : 0xFFFFFFFFu;
                    // A body's result that is a repetition's value: that repetition's own rows
                    // leave the value in its state slot at its position.
                    const bool resultIsLoop =
                        graph.view().kindOf(loop.bodyResultNode) == camel::graph::NodeKind::Loop;
                    const bool resultMade =
                        !resultIsLoop && !carried[loop.bodyResultNode].empty() &&
                        carried[loop.bodyResultNode].front() == loop.bodyResultNode &&
                        arrivesFull[loop.bodyResultNode] == 0;
                    bool resultUsesOk = true;
                    for (const Use &use : usesOf[loop.bodyResultNode]) {
                        if (use.position != loop.position) {
                            resultUsesOk = false;
                        }
                    }
                    // A round's result that is a branch's own value: the arms install what they
                    // give into the branch's slot where they meet -- that slot is the body's result
                    // slot -- and no node makes a value there.
                    bool resultBranch = false;
                    for (const ExecBranch &branch : plan.branches) {
                        if (branch.value == loop.bodyResultNode && branch.merge > testPos &&
                            branch.merge < loop.position) {
                            resultBranch = true;
                            break;
                        }
                    }
                    if (resultBranch && loop.bodyResultSlot == stateSlot &&
                        statePortSlot == stateSlot) {
                        resultBranch =
                            false; // the arm handing the state on would move a slot onto itself
                    }
                    if (resultPos <= testPos || resultPos >= loop.position ||
                        (!resultMade && !resultBranch && !resultIsLoop)) {
                        plan.slotRowRefusal = "loop-plain-state-result";
                        plan.slotRows.clear();
                        return;
                    }
                    if (!resultUsesOk) {
                        plan.slotRowRefusal = "loop-plain-state-resultuse";
                        plan.slotRows.clear();
                        return;
                    }
                    if (graph.view().constantOf(initial).has_value()) {
                        // The first state is a constant: the entry copies it out of the constant
                        // holder, which keeps its own reference.
                        copiesAt[loop.begin].push_back(
                            Row{.kind = Kind::Copy,
                                .from = holderRef(Holder::Constant, static_cast<uint32_t>(initial)),
                                .to   = slotRef(stateSlot),
                                .scope = entryScope});
                    } else {
                        // The first state is a value the count owns: it is made where its node runs
                        // and moved into the state slot at the repetition's entry. A first value
                        // the body reads keeps its slot for the rounds: the walk places it and the
                        // state takes a copy of it.
                        const gc_data_idx_t initSlot =
                            initial < plan.dataIndexByRef.size() ? plan.dataIndexByRef[initial] : 0;
                        const bool initMade      = !carried[initial].empty() &&
                                                   carried[initial].front() == initial &&
                                                   arrivesFull[initial] == 0;
                        const bool outerHeldInit = !usesOf[initial].empty();
                        const bool initIsSpace   = loop.iterableSlot > 0 && initial == iterableNode;
                        // A first value the frame already holds when the repetition begins (a
                        // formal, a capture, the value of a repetition before it, a port of a
                        // repetition this one stands inside): its slot is full at the entry, so
                        // no node makes it. The state takes it at the entry as a use of the value
                        // itself: the walk places the move when nothing else reads it and a copy
                        // when something does, and a use before the repetition copies instead of
                        // emptying the slot.
                        const bool enclosingPort =
                            graph.view().kindOf(initial) == camel::graph::NodeKind::Port && [&]() {
                                for (const ExecLoop &around : plan.loops) {
                                    if (&around == &loop || around.begin >= loop.begin ||
                                        around.position <= loop.position) {
                                        continue;
                                    }
                                    for (const gc_node_ref_t port :
                                         graph.view().regionParameters(around.bodyRegion)) {
                                        if (port == initial) {
                                            return true;
                                        }
                                    }
                                }
                                return false;
                            }();
                        const bool heldAtEntry = arrivesFull[initial] != 0 || enclosingPort;
                        if (initSlot <= 0 || !valueIsCounted(graph.view(), initial) ||
                            initial == plan.tailValueRef || (outerHeldInit && initIsSpace) ||
                            (!heldAtEntry && !initMade)) {
                            plan.slotRowRefusal = "loop-plain-state-init";
                            plan.slotRows.clear();
                            return;
                        }
                        if (!heldAtEntry && (initPos == 0xFFFFFFFFu || initPos >= loop.begin ||
                                             (!outerHeldInit && initPos < ownStart))) {
                            plan.slotRowRefusal = "loop-plain-state-initpos";
                            plan.slotRows.clear();
                            return;
                        }
                        if (heldAtEntry) {
                            if (initIsSpace) {
                                // The repetition's own rows read the space: the state cannot
                                // take the frame's reference to it as well.
                                plan.slotRowRefusal = "loop-plain-state-init";
                                plan.slotRows.clear();
                                return;
                            }
                            if (initSlot != stateSlot) {
                                usesOf[initial].push_back(
                                    Use{.position = loop.begin,
                                        .install  = true,
                                        .target   = slotRef(stateSlot),
                                        .scope    = entryScope});
                            } else if (outerHeldInit) {
                                plan.slotRowRefusal = "loop-plain-state-init";
                                plan.slotRows.clear();
                                return;
                            } else {
                                // The state sits in the slot the frame already filled: the walk
                                // places nothing for the value and the exit gives it back.
                                loopPortMark[initial] = 1;
                                loopOwnedValues.push_back(initial);
                            }
                        } else if (outerHeldInit) {
                            copiesAt[loop.begin].push_back(
                                Row{.kind = Kind::Copy,
                                    .from =
                                        holderRef(Holder::Capture, static_cast<uint32_t>(initSlot)),
                                    .to    = slotRef(stateSlot),
                                    .scope = entryScope});
                        } else {
                            // The value is made where its node runs; the entry's move hands it to
                            // the state slot, so the slot it was made in has nothing to give back.
                            makesAt[initPos].push_back(
                                Row{.kind = Kind::Make, .to = slotRef(initSlot)});
                            if (initSlot != stateSlot) {
                                movesAt[loop.begin].push_back(
                                    Row{.kind  = Kind::Move,
                                        .from  = slotRef(initSlot),
                                        .to    = slotRef(stateSlot),
                                        .scope = entryScope});
                            }
                            loopPortMark[initial] = 1;
                            loopOwnedValues.push_back(initial);
                        }
                    }
                    if (loop.hasFilter) {
                        // A round with a filter reads the state in the filter's own state port
                        // before the body runs: the round's head copies the state slot into that
                        // port under the round's scope, the filter's nodes read it there, and the
                        // copy comes back when the filter's last node has run -- on the path that
                        // enters the body and on the path the filter refuses alike, so a refused
                        // round leaves the state slot as it found it. The body's state port is
                        // bound at the body's start instead.
                        const std::vector<gc_node_ref_t> filterPorts =
                            loopFilterPorts(graph, plan, loop);
                        const gc_node_ref_t filterState =
                            filterPorts.size() >= 2 ? filterPorts[1] : kInvalidNodeRef;
                        if (filterState != kInvalidNodeRef &&
                            valueIsCounted(graph.view(), filterState)) {
                            const gc_data_idx_t filterStateSlot =
                                filterState < plan.dataIndexByRef.size()
                                    ? plan.dataIndexByRef[filterState]
                                    : 0;
                            if (filterStateSlot <= 0) {
                                plan.slotRowRefusal = "loop-plain-filterports";
                                plan.slotRows.clear();
                                return;
                            }
                            copiesAt[testPos].push_back(
                                Row{.kind  = Kind::Copy,
                                    .from  = slotRef(stateSlot),
                                    .to    = slotRef(filterStateSlot),
                                    .scope = roundScope});
                            std::vector<Use> filterUses;
                            bool filterUsesOk = true;
                            scanStatePort(
                                filterState,
                                testPos + 1,
                                loop.condEnd,
                                filterUses,
                                filterUsesOk);
                            if (!filterUsesOk) {
                                plan.slotRowRefusal = "loop-plain-filter-use";
                                plan.slotRows.clear();
                                return;
                            }
                            scanArmInstalls(filterState, testPos + 1, loop.condEnd, filterUses);
                            for (const Use &use : filterUses) {
                                usesOf[filterState].push_back(use);
                            }
                            portPlaces.push_back(
                                PortPlace{
                                    .value     = filterState,
                                    .slot      = filterStateSlot,
                                    .from      = testPos + 1,
                                    .to        = loop.condEnd - 1,
                                    .dropAt    = loop.condEnd - 1,
                                    .dropScope = roundScope,
                                    .usedScope = roundScope,
                                });
                            loopPortMark[filterState] = 1;
                            loopOwnedValues.push_back(filterState);
                        }
                        if (stateSlot != statePortSlot) {
                            movesAt[loop.condEnd].push_back(
                                Row{.kind  = Kind::Move,
                                    .from  = slotRef(stateSlot),
                                    .to    = slotRef(statePortSlot),
                                    .scope = roundScope});
                        }
                    } else if (stateSlot != statePortSlot) {
                        movesAt[testPos].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(stateSlot),
                                .to    = slotRef(statePortSlot),
                                .scope = roundScope});
                    }
                    // The body's state port: the walk places its uses under the round's scope with
                    // the branch rules of §4; a port nothing reads comes back at the test (at the
                    // body's start when the test stands before a filter). Its uses are the body's
                    // own operands and the branch arms that hand the state on as their result; a
                    // call or a `with` argument that passes the state on is not answered here.
                    const uint32_t bodyFrom = loop.hasFilter ? loop.condEnd + 1 : loop.testAt + 1;
                    std::vector<Use> bodyUses;
                    bool bodyUsesOk = true;
                    scanStatePort(statePort, bodyFrom, loop.position, bodyUses, bodyUsesOk);
                    if (!bodyUsesOk) {
                        plan.slotRowRefusal = "loop-plain-state-use";
                        plan.slotRows.clear();
                        return;
                    }
                    scanArmInstalls(statePort, bodyFrom, loop.position, bodyUses);
                    for (const Use &use : bodyUses) {
                        usesOf[statePort].push_back(use);
                    }
                    portPlaces.push_back(
                        PortPlace{
                            .value     = statePort,
                            .slot      = statePortSlot,
                            .from      = bodyFrom,
                            .to        = loop.position,
                            .dropAt    = loop.hasFilter ? loop.condEnd : loop.testAt,
                            .dropScope = roundScope,
                            .usedScope = roundScope,
                        });
                    if (resultMade) {
                        makesAt[resultPos].push_back(
                            Row{.kind  = Kind::Make,
                                .to    = slotRef(loop.bodyResultSlot),
                                .scope = roundScope});
                    }
                    if (loop.bodyResultSlot != stateSlot) {
                        movesAt[loop.position].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(loop.bodyResultSlot),
                                .to    = slotRef(stateSlot),
                                .scope = roundScope});
                    }
                    // The repetition's value is the last state, full in the state slot when it
                    // leaves: an unused value comes back on the exit path, a used one is placed
                    // by the walk below from the state slot. A value the body of a repetition
                    // around this one gives on as its state is used there: that repetition moves
                    // it out of this slot where it stands.
                    bool valueUsed = !usesOf[loopNode].empty();
                    for (const ExecLoop &around : plan.loops) {
                        if (&around != &loop && around.bodyResultNode == loopNode) {
                            valueUsed = true;
                        }
                    }
                    if (!valueUsed) {
                        settleUnusedValue(loop, loopNode, exitScope, false);
                    } else {
                        arrivesFull[loopNode] = 1;
                    }
                    loopPortMark[statePort] = 1;
                    loopOwnedValues.push_back(statePort);
                    loopPortMark[loop.bodyResultNode] = 1;
                    loopOwnedValues.push_back(loop.bodyResultNode);
                }
            }
            // The round's elements: for a space written as several sequences one of which is a
            // stream, the first port is the round's number (then an EACH's index) and the ports
            // after them are the stream components the run pulls; the counted components are read
            // by the body at the round's number and hand over no port. Any other iterating
            // repetition hands its single element over first (then an EACH's index).
            const bool tupleStreams =
                loop.iterates && loop.cursorSlot != UINT32_MAX &&
                graph.view().typeOf(iterableNode) != nullptr &&
                graph.view().typeOf(iterableNode)->code() == camel::core::type::TypeCode::Tuple;
            size_t elementBase  = 0;
            size_t elementCount = loop.iterates ? 1u : 0u;
            if (tupleStreams) {
                elementBase  = loop.join != ExecLoop::Join::Loop ? 2u : 1u;
                elementCount = loop.cursorCount;
            }
            // The element is made into its port at the test -- at the body's start when a filter
            // stands before the body -- and the walk places its uses under the round's scope with
            // the branch rules of §4; its last use empties it. An EACH's round ends by installing
            // the element into the value's array, so its last use is the round's end. The filter's
            // element port is a port of its own: it is made at the test as well, its uses are the
            // filter's own nodes, and its last use empties it before the body starts.
            const uint32_t elementFrom = loop.hasFilter ? loop.condEnd : testPos;
            bool countedElement        = false;
            for (size_t e = 0; e < elementCount && elementBase + e < ports.size(); ++e) {
                const gc_node_ref_t element = ports[elementBase + e];
                const gc_data_idx_t elementSlot =
                    element < plan.dataIndexByRef.size() ? plan.dataIndexByRef[element] : 0;
                if (elementSlot <= 0 || !valueIsCounted(graph.view(), element)) {
                    continue;
                }
                countedElement = true;
                for (const Use &use : usesOf[element]) {
                    const bool roundEnd = (loop.join != ExecLoop::Join::Loop ||
                                           (loop.collectionCount != 0 && loop.stateCount == 0)) &&
                                          use.position == loop.position && use.install;
                    if (use.release || use.position <= elementFrom ||
                        use.position > loop.position ||
                        (use.position == loop.position && !roundEnd)) {
                        plan.slotRowRefusal = "loop-plain-bodyuse";
                        plan.slotRows.clear();
                        return;
                    }
                }
                makesAt[elementFrom].push_back(
                    Row{.kind = Kind::Make, .to = slotRef(elementSlot), .scope = roundScope});
                portPlaces.push_back(
                    PortPlace{
                        .value     = element,
                        .slot      = elementSlot,
                        .from      = elementFrom + 1,
                        .to        = loop.position,
                        .dropAt    = elementFrom,
                        .dropScope = roundScope,
                        .usedScope = roundScope,
                    });
                loopPortMark[element] = 1;
                loopOwnedValues.push_back(element);
            }
            if (!countedElement && !tupleStreams) {
                continue;
            }
            if (loop.hasFilter) {
                const std::vector<gc_node_ref_t> filterPorts = loopFilterPorts(graph, plan, loop);
                const gc_node_ref_t filterElement =
                    filterPorts.empty() ? kInvalidNodeRef : filterPorts.front();
                if (filterElement != kInvalidNodeRef &&
                    valueIsCounted(graph.view(), filterElement)) {
                    const gc_data_idx_t filterElementSlot =
                        filterElement < plan.dataIndexByRef.size()
                            ? plan.dataIndexByRef[filterElement]
                            : 0;
                    if (filterElementSlot <= 0) {
                        plan.slotRowRefusal = "loop-plain-filterports";
                        plan.slotRows.clear();
                        return;
                    }
                    makesAt[testPos].push_back(
                        Row{.kind  = Kind::Make,
                            .to    = slotRef(filterElementSlot),
                            .scope = roundScope});
                    std::vector<Use> filterElementUses;
                    bool filterElementUsesOk = true;
                    scanStatePort(
                        filterElement,
                        testPos + 1,
                        loop.condEnd,
                        filterElementUses,
                        filterElementUsesOk);
                    if (!filterElementUsesOk) {
                        plan.slotRowRefusal = "loop-plain-filter-use";
                        plan.slotRows.clear();
                        return;
                    }
                    scanArmInstalls(filterElement, testPos + 1, loop.condEnd, filterElementUses);
                    for (const Use &use : filterElementUses) {
                        usesOf[filterElement].push_back(use);
                    }
                    portPlaces.push_back(
                        PortPlace{
                            .value     = filterElement,
                            .slot      = filterElementSlot,
                            .from      = testPos + 1,
                            .to        = loop.condEnd - 1,
                            .dropAt    = loop.condEnd - 1,
                            .dropScope = roundScope,
                            .usedScope = roundScope,
                        });
                    loopPortMark[filterElement] = 1;
                    loopOwnedValues.push_back(filterElement);
                }
            }
            for (const gc_node_ref_t port : condPorts) {
                // The condition's ports are made at the repetition's head, where the round binds
                // them, and every use in the condition reads them; the last one empties them
                // before the test, so the round leaves the port as it found it.
                const gc_data_idx_t slot =
                    port < plan.dataIndexByRef.size() ? plan.dataIndexByRef[port] : 0;
                if (slot <= 0 || !valueIsCounted(graph.view(), port)) {
                    continue;
                }
                makesAt[loop.begin].push_back(
                    Row{.kind = Kind::Make, .to = slotRef(slot), .scope = roundScope});
                portPlaces.push_back(
                    PortPlace{
                        .value     = port,
                        .slot      = slot,
                        .from      = loop.begin + 1,
                        .to        = loop.condEnd - 1,
                        .dropAt    = loop.begin,
                        .dropScope = roundScope,
                        .usedScope = roundScope,
                    });
            }
        }
    }
    // What each counted value's slot is and where it is made. A value the frame begins with full
    // (a formal, a capture) arrives full at its port; a capture port the order does not hold is
    // still full at entry.
    std::vector<gc_data_idx_t> slotOf(nodeCount, 0);
    std::vector<uint32_t> producePos(nodeCount, UINT32_MAX);
    for (size_t position = 0; position < count; ++position) {
        const gc_node_ref_t at = plan.topo[position];
        if (at >= nodeCount) {
            continue;
        }
        if (loopPortMark[at]) {
            continue; // the repetition's rows make the element into its port themselves
        }
        if (terminalFillAt[at] != UINT32_MAX) {
            // A join's terminal gate: the join fills its slot with the terminal the segment that
            // hands it out ended with, after that segment's last node and before the segment that
            // reads it runs. The gate makes nothing at its own position.
            if (valueIsCounted(graph.view(), at) && at < plan.dataIndexByRef.size() &&
                plan.dataIndexByRef[at] != 0) {
                slotOf[at]     = plan.dataIndexByRef[at];
                producePos[at] = terminalFillAt[at];
                makesAt[terminalFillAt[at]].push_back(
                    Row{.kind = Kind::Make, .to = slotRef(plan.dataIndexByRef[at])});
            }
            continue;
        }
        if (graph.view().isBranchValue(at)) {
            continue; // the arms fill the branch's slot at the merge (below)
        }
        const bool made = !carried[at].empty() && carried[at].front() == at && arrivesFull[at] == 0;
        const bool incoming = arrivesFull[at] != 0;
        if ((!made && !incoming) || !valueIsCounted(graph.view(), at)) {
            continue;
        }
        const gc_data_idx_t slot = at < plan.dataIndexByRef.size() ? plan.dataIndexByRef[at] : 0;
        if (slot == 0) {
            continue; // refused above
        }
        slotOf[at]     = slot;
        producePos[at] = static_cast<uint32_t>(position);
        if (made) {
            makesAt[position].push_back(Row{.kind = Kind::Make, .to = slotRef(slot)});
        }
    }
    // The values the repetition's rows wrote keep no place in `slotOf`: the walk above does not
    // write their reads, moves, copies or drops again.
    for (const gc_node_ref_t value : loopOwnedValues) {
        slotOf[value] = 0;
    }

    // A slot the frame begins with full and the order does not hold has its place at the entry: a
    // reference nothing reads comes back there.
    for (gc_node_ref_t value = 0; value < nodeCount; ++value) {
        if (arrivesFull[value] != 0 && valueIsCounted(graph.view(), value) &&
            producePos[value] == UINT32_MAX && loopPortMark[value] == 0 &&
            value < plan.dataIndexByRef.size() && plan.dataIndexByRef[value] != 0) {
            slotOf[value]     = plan.dataIndexByRef[value];
            producePos[value] = 0;
        }
    }
    // A branch's value is full at the merge: each arm installs its result there on its own path.
    // It makes nothing at either of its two positions. A repetition's space takes the value over
    // (the repetition's own rows read it and give it back), so that branch's value is not the
    // walk's to place.
    for (const ExecBranch &branch : plan.branches) {
        const gc_node_ref_t pick = branch.value;
        if (pick < nodeCount && !loopPortMark[pick] && loopIterableOf[pick] == 0 &&
            valueIsCounted(graph.view(), pick) && pick < plan.dataIndexByRef.size() &&
            plan.dataIndexByRef[pick] != 0) {
            slotOf[pick]     = plan.dataIndexByRef[pick];
            producePos[pick] = branch.merge;
        }
    }

    // One decision per counted value, placed on the paths the order takes. A straight range runs
    // its rows in position order; a branch is walked as its head, its arms and its merge, so a
    // value a branch holds is either kept full on every path (its installs in the arms are copies)
    // or emptied on every path: moved or dropped at its last use in the arm that uses it, and
    // dropped at the head of an arm that does not.
    // The branches that hand the graph its value: the branch whose own value is the graph's, and
    // the branch an arm of one of those hands on. A branch nested inside an arm of a branch the
    // graph returns through is the same answer as its arm; it is not a second value the caller
    // takes.
    std::vector<uint8_t> answerBranch(plan.branches.size(), 0);
    for (size_t b = 0; b < plan.branches.size(); ++b) {
        if (plan.branches[b].value == plan.tailValueRef) {
            answerBranch[b] = 1;
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t b = 0; b < plan.branches.size(); ++b) {
            if (answerBranch[b] != 0) {
                continue;
            }
            for (size_t outer = 0; outer < plan.branches.size() && answerBranch[b] == 0; ++outer) {
                if (answerBranch[outer] == 0) {
                    continue;
                }
                for (const gc_node_ref_t result :
                     graph.view().armResultsOf(plan.branches[outer].pick)) {
                    if (valueBehindGates(graph, result) == plan.branches[b].value) {
                        answerBranch[b] = 1;
                        changed         = true;
                        break;
                    }
                }
            }
        }
    }
    const auto returnedValue = [&](gc_node_ref_t value) -> bool {
        if (value != kInvalidNodeRef && value == plan.tailValueRef) {
            return true;
        }
        for (const gc_node_ref_t call : plan.tailCalls) {
            if (call != value) {
                continue;
            }
            // A call that is an arm's result hands its reference to the branch's slot at the merge;
            // when that slot is the graph's value (the branch is the graph's answer, or the answer
            // of an arm such a branch hands on), the branch is what the graph returns, and the
            // call's reference is not a second answer to the caller.
            bool armResult = false;
            for (size_t b = 0; b < plan.branches.size() && !armResult; ++b) {
                if (answerBranch[b] == 0) {
                    continue;
                }
                for (const gc_node_ref_t result :
                     graph.view().armResultsOf(plan.branches[b].pick)) {
                    if (result == call || valueBehindGates(graph, result) == call) {
                        armResult = true;
                        break;
                    }
                }
            }
            if (!armResult) {
                return true;
            }
        }
        return false;
    };
    // The scope a use's row runs under: a use inside a repetition's body runs under the body's
    // scope, the one the value keeps full across the rounds.
    const auto useScope = [](const Use &use) -> uint32_t {
        return use.bodyScope != 0 ? use.bodyScope : use.scope;
    };
    const auto emitNonLast = [&](gc_data_idx_t slot, const Use &use) {
        if (use.release) {
            return; // a place the reference comes back at is not a use to install or to read
        }
        if (!use.install) {
            readsAt[use.position].push_back(
                Row{.kind = Kind::Read, .from = slotRef(slot), .scope = useScope(use)});
            return;
        }
        if (use.spread) {
            // A spread that is not the run's last use keeps the run: its members are copied.
            spreadsAt[use.position].push_back(
                Row{.kind         = Kind::Spread,
                    .from         = slotRef(slot),
                    .to           = use.target,
                    .unpackCopies = true,
                    .scope        = useScope(use)});
            return;
        }
        copiesAt[use.position].push_back(
            Row{.kind  = Kind::Copy,
                .from  = slotRef(slot),
                .to    = use.target,
                .scope = useScope(use)});
    };
    // The last uses at one position: every install copies except the one that hands the reference
    // over (the last install, when nothing at the position reads); a read leaves the slot to come
    // back after the node, unless an install already emptied it.
    const auto lastUsesAt = [&](const std::vector<Use> &list,
                                gc_data_idx_t slot,
                                uint32_t position,
                                uint32_t rowScope) {
        // A use inside a repetition's body is no last use to empty the slot at: the value stays
        // full through the rounds, every use here reads or copies, and the path that leaves the
        // repetition gives the reference back.
        bool bodyHere = false;
        for (const Use &use : list) {
            if (use.position != position || use.release || use.bodyScope == 0) {
                continue;
            }
            bodyHere = true;
            if (use.install) {
                if (use.spread) {
                    // A run an enclosing frame hands the round: the members are copied out and the
                    // run the frame holds stays full for the rounds after.
                    spreadsAt[position].push_back(
                        Row{.kind         = Kind::Spread,
                            .from         = slotRef(slot),
                            .to           = use.target,
                            .unpackCopies = true,
                            .scope        = use.bodyScope});
                    continue;
                }
                copiesAt[position].push_back(
                    Row{.kind  = Kind::Copy,
                        .from  = slotRef(slot),
                        .to    = use.target,
                        .scope = use.bodyScope});
            } else {
                readsAt[position].push_back(
                    Row{.kind = Kind::Read, .from = slotRef(slot), .scope = use.bodyScope});
            }
        }
        if (bodyHere) {
            for (const Use &use : list) {
                if (use.position == position && use.bodyScope != 0) {
                    // The path that leaves the repetition is one path: every arm whose last use
                    // reaches it gives the value back at the same place, so the frame gives it
                    // back once.
                    bool recorded = false;
                    for (const Row &row : dropsAt[use.bodyDropAt]) {
                        if (row.kind == Kind::Drop && row.from.kind == Holder::FrameSlot &&
                            row.from.index == slot && row.scope == use.bodyDropScope) {
                            recorded = true;
                            break;
                        }
                    }
                    if (!recorded) {
                        dropsAt[use.bodyDropAt].push_back(
                            Row{.kind  = Kind::Drop,
                                .from  = slotRef(slot),
                                .scope = use.bodyDropScope});
                    }
                    break;
                }
            }
            return;
        }
        size_t readsHere    = 0;
        size_t installsHere = 0;
        for (const Use &use : list) {
            if (use.position != position || use.release) {
                continue;
            }
            if (use.install) {
                ++installsHere;
            } else {
                ++readsHere;
            }
        }
        const bool moveHere = installsHere >= 1 && readsHere == 0;
        size_t installsSeen = 0;
        for (const Use &use : list) {
            if (use.position != position || use.release) {
                continue;
            }
            if (!use.install) {
                readsAt[position].push_back(
                    Row{.kind = Kind::Read, .from = slotRef(slot), .scope = rowScope});
                continue;
            }
            if (moveHere && ++installsSeen == installsHere) {
                if (use.spread) {
                    // The round's run spread into the collection: the run's slot empties (or stays,
                    // and its members are copied, when the run is not the round's own).
                    spreadsAt[position].push_back(
                        Row{.kind         = Kind::Spread,
                            .from         = slotRef(slot),
                            .to           = use.target,
                            .unpackCopies = use.spreadCopies,
                            .scope        = rowScope});
                    continue;
                }
                movesAt[position].push_back(
                    Row{.kind  = Kind::Move,
                        .from  = slotRef(slot),
                        .to    = use.target,
                        .scope = rowScope});
            } else if (use.spread) {
                // A spread that is not the run's last use keeps the run: its members are copied.
                spreadsAt[position].push_back(
                    Row{.kind         = Kind::Spread,
                        .from         = slotRef(slot),
                        .to           = use.target,
                        .unpackCopies = true,
                        .scope        = rowScope});
            } else {
                copiesAt[position].push_back(
                    Row{.kind  = Kind::Copy,
                        .from  = slotRef(slot),
                        .to    = use.target,
                        .scope = rowScope});
            }
        }
        if (!moveHere) {
            dropsAt[position].push_back(
                Row{.kind = Kind::Drop, .from = slotRef(slot), .scope = rowScope});
        }
    };
    const auto place = [&](auto &&self,
                           gc_node_ref_t value,
                           gc_data_idx_t slot,
                           uint32_t from,
                           uint32_t to,
                           bool keep,
                           uint32_t scope) -> void {
        if (!plan.slotRowRefusal.empty()) {
            return;
        }
        if (from > to) {
            return;
        }
        const std::vector<Use> &list = usesOf[value];
        struct Item {
            uint32_t first     = 0;
            uint32_t last      = 0;
            bool branch        = false;
            size_t branchIndex = 0;
        };
        std::vector<Item> items;
        for (uint32_t p = from; p <= to;) {
            const ExecBranch *block = plan.branchAtStep(p);
            if (block != nullptr && block->head == p && block->merge <= to) {
                items.push_back(Item{p, block->merge, true, plan.branchAt[p]});
                p = block->merge + 1;
            } else {
                items.push_back(Item{p, p, false, 0});
                ++p;
            }
        }
        const auto itemHasUses = [&](const Item &item) {
            for (const Use &use : list) {
                if (use.position >= item.first && use.position <= item.last) {
                    return true;
                }
            }
            return false;
        };
        if (keep) {
            for (const Item &item : items) {
                if (!itemHasUses(item)) {
                    continue;
                }
                if (!item.branch) {
                    for (const Use &use : list) {
                        if (use.position == item.first) {
                            emitNonLast(slot, use);
                        }
                    }
                    continue;
                }
                const ExecBranch &branch = plan.branches[item.branchIndex];
                for (const Use &use : list) {
                    if (use.position == branch.head) {
                        emitNonLast(slot, use);
                    }
                }
                for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                    const uint32_t armScopeId = 1u + branch.armBegin + arm;
                    const uint32_t entry      = plan.branchArmEntries[branch.armBegin + arm];
                    const uint32_t tail       = plan.branchArmTails[branch.armBegin + arm];
                    if (entry < branch.merge) {
                        self(
                            self,
                            value,
                            slot,
                            entry,
                            std::min(tail, branch.merge - 1),
                            true,
                            armScopeId);
                    }
                    for (const Use &use : list) {
                        if (use.position == branch.merge && use.scope == armScopeId) {
                            emitNonLast(slot, use);
                        }
                    }
                }
            }
            return;
        }
        int lastItem = -1;
        for (int item = static_cast<int>(items.size()) - 1; item >= 0; --item) {
            if (itemHasUses(items[static_cast<size_t>(item)])) {
                lastItem = item;
                break;
            }
        }
        if (lastItem < 0) {
            return;
        }
        if (lastItem > 0) {
            self(
                self,
                value,
                slot,
                from,
                items[static_cast<size_t>(lastItem - 1)].last,
                true,
                scope);
        }
        const Item &last = items[static_cast<size_t>(lastItem)];
        if (!last.branch) {
            // A use recorded with a scope of its own runs on that scope's path, and so do the
            // rows of the last use at that position: a repetition's round installs its result at
            // the round's end, under the round's scope, and the position is not on the path that
            // takes no round.
            uint32_t scopeAtLast = 0;
            bool scopeSeen       = false;
            for (const Use &use : list) {
                if (use.position == last.first && useScope(use) != 0) {
                    if (scopeSeen && useScope(use) != scopeAtLast) {
                        // Two scopes at one position are two paths that run different rows
                        // there: one segment cannot hold both, and taking the last would run
                        // one path's rows on the other.
                        plan.slotRowRefusal = "rows-position-scope";
                        plan.slotRows.clear();
                        return;
                    }
                    scopeAtLast = useScope(use);
                    scopeSeen   = true;
                }
            }
            lastUsesAt(list, slot, last.first, scopeAtLast);
            return;
        }
        const ExecBranch &branch = plan.branches[last.branchIndex];
        bool anyArmUses          = false;
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t armScopeId = 1u + branch.armBegin + arm;
            const uint32_t entry      = plan.branchArmEntries[branch.armBegin + arm];
            const uint32_t tail       = plan.branchArmTails[branch.armBegin + arm];
            for (const Use &use : list) {
                if (use.position > branch.head && use.position < branch.merge &&
                    use.position >= entry && use.position <= tail) {
                    anyArmUses = true;
                }
                if (use.position == branch.merge && use.scope == armScopeId &&
                    (use.install || use.release)) {
                    anyArmUses = true;
                }
            }
        }
        bool headUsed = false;
        for (const Use &use : list) {
            if (use.position == branch.head) {
                headUsed = true;
                break;
            }
        }
        if (anyArmUses) {
            for (const Use &use : list) {
                if (use.position == branch.head) {
                    emitNonLast(slot, use);
                }
            }
        } else if (headUsed) {
            lastUsesAt(list, slot, branch.head, 0);
        }
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t armScopeId = 1u + branch.armBegin + arm;
            const uint32_t entry      = plan.branchArmEntries[branch.armBegin + arm];
            const uint32_t tail       = plan.branchArmTails[branch.armBegin + arm];
            const uint32_t armFrom    = entry < branch.merge ? entry : branch.merge;
            const uint32_t armTo      = tail < branch.merge ? tail : branch.merge - 1;
            bool hasUses              = false;
            bool mergeInstall         = false;
            bool mergeRelease         = false;
            for (const Use &use : list) {
                if (use.position > branch.head && use.position < branch.merge &&
                    use.position >= entry && use.position <= tail) {
                    hasUses = true;
                }
                if (use.position == branch.merge && use.scope == armScopeId && use.install) {
                    mergeInstall = true;
                    hasUses      = true;
                }
                if (use.position == branch.merge && use.scope == armScopeId && use.release) {
                    mergeRelease = true;
                    hasUses      = true;
                }
            }
            if (mergeInstall) {
                // The arm's uses are not the value's last: it stays full through the arm, and the
                // arm hands the reference on to the branch's slot where the arms meet.
                if (armFrom <= armTo) {
                    self(self, value, slot, armFrom, armTo, true, armScopeId);
                }
                size_t installsHere = 0;
                for (const Use &use : list) {
                    if (use.position == branch.merge && use.scope == armScopeId && use.install) {
                        ++installsHere;
                    }
                }
                size_t seen = 0;
                for (const Use &use : list) {
                    if (use.position != branch.merge || use.scope != armScopeId || !use.install) {
                        continue;
                    }
                    if (++seen == installsHere) {
                        movesAt[branch.merge].push_back(
                            Row{.kind  = Kind::Move,
                                .from  = slotRef(slot),
                                .to    = use.target,
                                .scope = armScopeId});
                    } else {
                        copiesAt[branch.merge].push_back(
                            Row{.kind  = Kind::Copy,
                                .from  = slotRef(slot),
                                .to    = use.target,
                                .scope = armScopeId});
                    }
                }
            } else if (mergeRelease) {
                // The group's chains hold the value untouched; it comes back where the arm
                // reaches the merge.
                if (armFrom <= armTo) {
                    self(self, value, slot, armFrom, armTo, true, armScopeId);
                }
                dropsAt[branch.merge].push_back(
                    Row{.kind = Kind::Drop, .from = slotRef(slot), .scope = armScopeId});
            } else if (hasUses) {
                if (armFrom <= armTo) {
                    self(self, value, slot, armFrom, armTo, false, armScopeId);
                }
            } else {
                // The value is full where the arms begin only when it was full at the head and the
                // head's rows did not give it back: a value whose last use is the head's own rows
                // (the selector read) is emptied once at the head, on every path, and no arm has it
                // to drop again.
                const bool headTakes = headUsed && !anyArmUses;
                // The value is full where the arms begin when it is made at or before the head:
                // one a later node makes -- a repetition's value, made on the path that leaves
                // where the repetition stands -- is not there for an arm to drop. A value the
                // frame begins with full has its place at the entry (position 0) or at its own
                // node before the head.
                const bool fullAtHead = !headTakes && producePos[value] != UINT32_MAX &&
                                        producePos[value] <= branch.head;
                // A value the round of a repetition keeps full across its rounds is not the arm's
                // to give back: the path that leaves the repetition returns it, so the arm that
                // does not use it reads nothing and drops nothing. Only a repetition the branch
                // stands inside of keeps a value for it: a value read inside a repetition the
                // branch is not inside of has given its reference back before the arms meet.
                bool keptAcrossRounds = false;
                for (const Use &use : list) {
                    if (use.bodyScope == 0) {
                        continue;
                    }
                    for (size_t other = 0; other < plan.loops.size(); ++other) {
                        const ExecLoop &around = plan.loops[other];
                        if (use.bodyDropAt == around.position && around.begin <= branch.head &&
                            branch.merge <= around.position) {
                            keptAcrossRounds = true;
                            break;
                        }
                    }
                    if (keptAcrossRounds) {
                        break;
                    }
                }
                if (fullAtHead && !keptAcrossRounds) {
                    // The arm neither uses the value nor is it needed after the branch: it comes
                    // back where the arm head is.
                    dropsAt[branch.head].push_back(
                        Row{.kind = Kind::Drop, .from = slotRef(slot), .scope = armScopeId});
                }
            }
        }
    };

    // The values the repetitions keep full around their rounds -- the element and the state ports
    // -- are placed by this walk with the branch rules of §4: full when the body starts, every use
    // on the round's paths, the last one handing the value on or emptying it, and a port nothing
    // reads coming back at the test.
    for (const PortPlace &port : portPlaces) {
        for (Use &use : usesOf[port.value]) {
            if (use.scope == 0) {
                use.scope = port.usedScope;
            }
        }
        // A port of a repetition read inside a repetition nested in its body: the nested
        // repetition keeps the port full through its rounds, and the reference comes back when
        // the last nested one leaves. The walk records no uses for a repetition's port (it is
        // the repetition's own value, not the graph's), so the marking the body-use pass gives
        // the graph's held values is given here. A use the port's own repetition has after the
        // nested ones keeps the walk's last use and gets no mark.
        {
            const uint32_t arms = static_cast<uint32_t>(plan.branchArmEntries.size());
            size_t owner        = plan.loops.size();
            for (size_t li = 0; li < plan.loops.size(); ++li) {
                const ExecLoop &loop = plan.loops[li];
                if (!loop.guard && loop.position == port.to && loop.begin <= port.from) {
                    owner = li;
                    break;
                }
            }
            const auto nestedIn = [&](const ExecLoop &inner, const ExecLoop &outer) {
                return !inner.guard && inner.begin > outer.begin && inner.position < outer.position;
            };
            if (owner < plan.loops.size()) {
                const ExecLoop &holding = plan.loops[owner];
                size_t lastNested       = plan.loops.size();
                uint32_t lastNestedAt   = 0;
                for (size_t inner = 0; inner < plan.loops.size(); ++inner) {
                    const ExecLoop &around = plan.loops[inner];
                    if (!nestedIn(around, holding)) {
                        continue;
                    }
                    bool read = false;
                    for (const Use &use : usesOf[port.value]) {
                        if (!use.release && use.position > around.begin &&
                            use.position <= around.position) {
                            read = true;
                            break;
                        }
                    }
                    if (read &&
                        (lastNested == plan.loops.size() || around.position > lastNestedAt)) {
                        lastNested   = inner;
                        lastNestedAt = around.position;
                    }
                }
                for (const Use &use : usesOf[port.value]) {
                    if (!use.release && use.position > lastNestedAt && use.position <= port.to) {
                        lastNested = plan.loops.size(); // read after the nested repetitions
                        break;
                    }
                }
                if (lastNested < plan.loops.size()) {
                    const uint32_t leaving =
                        1u + arms + 3u * static_cast<uint32_t>(lastNested) + 2u;
                    for (Use &use : usesOf[port.value]) {
                        if (use.release || use.bodyScope != 0 || use.position <= port.from ||
                            use.position > lastNestedAt) {
                            continue;
                        }
                        size_t deepest = plan.loops.size();
                        for (size_t inner = 0; inner < plan.loops.size(); ++inner) {
                            const ExecLoop &around = plan.loops[inner];
                            if (!nestedIn(around, holding) || around.begin >= use.position ||
                                around.position < use.position) {
                                continue;
                            }
                            if (deepest == plan.loops.size() ||
                                around.begin > plan.loops[deepest].begin) {
                                deepest = inner;
                            }
                        }
                        if (deepest == plan.loops.size()) {
                            continue;
                        }
                        use.bodyScope     = 1u + arms + 3u * static_cast<uint32_t>(deepest) + 1u;
                        use.bodyDropAt    = lastNestedAt;
                        use.bodyDropScope = leaving;
                    }
                }
            }
        }
        arrivesFull[port.value] = 1;
        // The port is full from where the repetition's own rows make it (its test), so an arm
        // inside the body that does not use it has it to give back at the arm's head.
        producePos[port.value] = port.dropAt;
        if (usesOf[port.value].empty()) {
            // The port's value is the space of a repetition in the body: that repetition reads it
            // at its test and gives it back on the path that leaves it, so the port's rows make
            // the value and put no drop of their own.
            if (loopIterableOf[port.value] == 0) {
                dropsAt[port.dropAt].push_back(
                    Row{.kind = Kind::Drop, .from = slotRef(port.slot), .scope = port.dropScope});
            }
            continue;
        }
        place(place, port.value, port.slot, port.from, port.to, false, 0);
    }

    for (gc_node_ref_t value = 0; value < nodeCount; ++value) {
        const gc_data_idx_t slot = slotOf[value];
        if (slot == 0) {
            continue;
        }
        const std::vector<Use> &list = usesOf[value];
        if (returnedValue(value)) {
            // The caller takes this reference over: every earlier use copies, and the result
            // leaves the frame at the graph's end.
            for (const Use &use : list) {
                emitNonLast(slot, use);
            }
            movesAt[count].push_back(
                Row{.kind = Kind::Move, .from = slotRef(slot), .to = holderRef(Holder::Return, 0)});
            continue;
        }
        bool releasedAtEnd = false;
        for (const Use &use : list) {
            if (use.release && use.position == count) {
                releasedAtEnd = true;
                break;
            }
        }
        if (releasedAtEnd) {
            // The chains' uses copy and the reference comes back when the frame ends.
            for (const Use &use : list) {
                emitNonLast(slot, use);
            }
            dropsAt[count].push_back(Row{.kind = Kind::Drop, .from = slotRef(slot)});
            continue;
        }
        if (list.empty()) {
            // Born with a reference nothing reads: it comes back where it was made (for a formal,
            // where its port is in the order; for a branch's value, where the arms meet). A branch
            // whose arms do not all install a counted result holds its slot on the installing
            // arms' paths only, so each of those arms gives the reference back where the arms meet.
            bool armScopedDrop = false;
            for (size_t b = 0; b < plan.branches.size(); ++b) {
                const ExecBranch &branch = plan.branches[b];
                if (branch.value != value) {
                    continue;
                }
                const auto armResults = graph.view().armResultsOf(branch.pick);
                for (uint32_t arm = 0; arm < branch.armCount && arm < armResults.size(); ++arm) {
                    if (!valueIsCounted(graph.view(), armResults[arm])) {
                        continue;
                    }
                    dropsAt[branch.merge].push_back(
                        Row{.kind = Kind::Drop, .from = slotRef(slot), .scope = armScope(b, arm)});
                    armScopedDrop = true;
                }
                break;
            }
            if (!armScopedDrop && producePos[value] != UINT32_MAX) {
                dropsAt[producePos[value]].push_back(
                    Row{.kind = Kind::Drop, .from = slotRef(slot)});
            }
            continue;
        }
        if (count > 0) {
            place(place, value, slot, 0, static_cast<uint32_t>(count) - 1, false, 0);
        }
        if (!plan.slotRowRefusal.empty()) {
            return;
        }
    }
    // A counted constant the graph returns: the constant pool keeps its own reference and the
    // caller takes a reference of its own, which only a copy can give.
    if (plan.tailValueRef != kInvalidNodeRef && plan.tailValueRef < nodeCount &&
        graph.view().kindOf(plan.tailValueRef) == camel::graph::NodeKind::Data &&
        valueIsCounted(graph.view(), plan.tailValueRef)) {
        copiesAt[count].push_back(
            Row{.kind = Kind::Copy,
                .from = holderRef(Holder::Constant, static_cast<uint32_t>(plan.tailValueRef)),
                .to   = holderRef(Holder::Return, 0)});
    }

    if (!plan.slotRowRefusal.empty()) {
        return;
    }
    // The rows laid out as the executor reads them: one segment per (position, scope), the scope
    // being the innermost one the path at the position is on. The walk below is the check's walk
    // (slot_check.cpp) without a state: the positions, the paths and the moments are the same, so
    // a segment holds exactly the rows the check runs with the scopes of that path. Entering a
    // repetition is a moment before its first position (only the entry rows are in it), and a
    // branch's head keeps its own rows apart from the arms' rows at the head. A position whose rows
    // are only scope zero's is one segment, with scope zero; the executor and the check ask for the
    // path's scope and fall back to that segment.
    //
    // What an executor does with the table (docs/internals/slot-ownership.cn.md section 5, the
    // action contract; `exec_plan.h` `SlotRowKind` / `SlotHolderKind` are the same words):
    //
    // - The actions are Copy, Move, Drop, Unpack and Spread. `Make` and `Read` are the check's view
    //   of the node, not actions: the node makes its own value in its slot (`Make`) and its operand
    //   reads take nothing (`Read`) -- an operator's result owns its own reference. The rows of a
    //   segment are in the order the executor runs them: reads, copies, unpacks, spreads, moves,
    //   makes, drops.
    // - A container's counted member is installed by a Copy / Move / Unpack whose target is
    //   `Aggregate(j)` (a member of the value the node at the position makes, or of the loop's
    //   value tuple at its entry/exit) or `Element(slot)` (an element of the array in that frame
    //   slot; in the port order of an Unpack, an append otherwise). The shell is there before the
    //   position's rows run: a node's opcode makes its own value (FILL / Bind / construction make
    //   the shell and install the members the count does not own), and the loop's runtime makes its
    //   tuple and fresh arrays at the moment the entry rows name. Copy keeps the source's reference
    //   and the container takes one of its own; Move empties the source slot and the container
    //   takes that reference. Dropping the last reference of a container drops its members.
    // - At a call position the rows whose target is `CalleeFormal(i)` run before the call: in the
    //   caller's frame, from a caller slot / Constant / Capture into the callee frame's
    //   `calleePortSlots[i]` of the callee's plan (of the function value's plan for an indirect
    //   call): the i-th port a call hands over, every argument the call site writes in the order
    //   the ports stand (the ordinary arguments, the declared `with` arguments, then a capture; a
    //   value the count does not own has no row of its own but keeps its place). `slotFormalSlots`
    //   is the check's list of the callee slots that arrive owning a counted reference; it is not
    //   this index. Every other row of the call position runs after the call returns, in the
    //   caller's frame, on the result the call left in the call's slot. The callee's end rows
    //   (position `topo.size()`) move the result to `Return(0)`: the caller's result slot, passed
    //   in by the executor.
    // - `Capture(k)` reads the k-th capture of the function value's static area (source only).
    //
    // The check below walks these segments and nothing else: one segment per position and
    // innermost scope, so the table the executor runs and the table the check proves are the same
    // rows.
    struct Ctx {
        std::vector<uint32_t> chain; // the scopes of the path, outermost first
        bool only = false; // the entry moment / an arm's rows at the head: chain.back() alone
    };
    std::vector<std::vector<Ctx>> ctxAt(count + 1);
    const uint32_t armTotal = static_cast<uint32_t>(plan.branchArmEntries.size());
    const auto walkCtx =
        [&](auto &&self, uint32_t from, uint32_t to, std::vector<uint32_t> chain, int32_t skipLoop)
        -> void {
        for (uint32_t position = from; position <= to;) {
            if (position < plan.step.size() && plan.step[position] == ExecStep::Leave) {
                ctxAt[position].push_back(Ctx{chain, false});
                return;
            }
            int32_t loopHere = -1;
            for (size_t li = 0; li < plan.loops.size(); ++li) {
                const ExecLoop &loop = plan.loops[li];
                if (static_cast<int32_t>(li) == skipLoop || loop.guard) {
                    continue;
                }
                if (loop.begin == position && loop.begin <= loop.testAt &&
                    loop.testAt < loop.position) {
                    loopHere = static_cast<int32_t>(li);
                    break;
                }
            }
            if (loopHere >= 0 && plan.loops[loopHere].position <= to) {
                const ExecLoop &loop = plan.loops[loopHere];
                const uint32_t entry = 1u + armTotal + 3u * static_cast<uint32_t>(loopHere);
                // The entry moment: before the repetition's first position.
                {
                    std::vector<uint32_t> c = chain;
                    c.push_back(entry);
                    ctxAt[position].push_back(Ctx{c, true});
                }
                // The round path: the first position through the repetition's own position.
                {
                    std::vector<uint32_t> c = chain;
                    c.push_back(entry + 1u);
                    self(self, loop.begin, loop.position, c, loopHere);
                }
                // The exit path: the condition's positions, the test, the repetition's own
                // position.
                {
                    std::vector<uint32_t> c = chain;
                    c.push_back(entry + 2u);
                    if (loop.testAt > loop.begin) {
                        self(self, loop.begin, loop.testAt - 1, c, loopHere);
                    }
                    ctxAt[loop.testAt].push_back(Ctx{c, false});
                    ctxAt[loop.position].push_back(Ctx{c, false});
                }
                position = loop.position + 1;
                continue;
            }
            const ExecBranch *branch = plan.branchAtStep(position);
            if (branch != nullptr && branch->head == position) {
                // The head's own rows, then each arm: its rows at the head, its range, the merge.
                ctxAt[position].push_back(Ctx{chain, false});
                for (uint32_t arm = 0; arm < branch->armCount; ++arm) {
                    const uint32_t scope    = 1u + branch->armBegin + arm;
                    const uint32_t entry    = plan.branchArmEntries[branch->armBegin + arm];
                    const uint32_t tail     = plan.branchArmTails[branch->armBegin + arm];
                    std::vector<uint32_t> c = chain;
                    c.push_back(scope);
                    ctxAt[position].push_back(Ctx{c, true});
                    if (entry < branch->merge) {
                        self(self, entry, std::min<uint32_t>(tail, branch->merge - 1), c, skipLoop);
                    }
                    ctxAt[branch->merge].push_back(Ctx{c, false});
                }
                position = branch->merge + 1;
                continue;
            }
            ctxAt[position].push_back(Ctx{chain, false});
            ++position;
        }
    };
    walkCtx(walkCtx, 0, static_cast<uint32_t>(count), std::vector<uint32_t>{}, -1);
    // A segment's rows are the position's rows in the order every segment keeps (reads, copies,
    // unpacks, moves, makes, drops): scope zero always, a scope the path is on always, and a scope
    // the paths to the segment share; only the moment's own scope for the entry and for an arm at
    // the branch's head.
    const auto rowsFor = [&](uint32_t position, const Ctx &ctx, std::vector<Row> &out) {
        const auto take = [&](const std::vector<Row> &list) {
            for (const Row &row : list) {
                if (ctx.only) {
                    if (row.scope != ctx.chain.back()) {
                        continue;
                    }
                } else if (
                    row.scope != 0 &&
                    std::find(ctx.chain.begin(), ctx.chain.end(), row.scope) == ctx.chain.end()) {
                    continue;
                }
                out.push_back(row);
            }
        };
        take(readsAt[position]);
        take(copiesAt[position]);
        take(unpacksAt[position]);
        take(spreadsAt[position]);
        take(movesAt[position]);
        take(makesAt[position]);
        take(dropsAt[position]);
    };
    const auto sameRows = [](const std::vector<Row> &a, const std::vector<Row> &b) {
        if (a.size() != b.size()) {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i) {
            const Row &x = a[i];
            const Row &y = b[i];
            if (x.kind != y.kind || x.from.kind != y.from.kind || x.from.index != y.from.index ||
                x.to.kind != y.to.kind || x.to.index != y.to.index ||
                x.portsOffset != y.portsOffset || x.portCount != y.portCount ||
                x.unpackCopies != y.unpackCopies || x.scope != y.scope) {
                return false;
            }
        }
        return true;
    };
    for (uint32_t position = 0; position <= static_cast<uint32_t>(count); ++position) {
        // The segments of one position, by scope: one segment per (position, innermost scope). The
        // same pair can be reached on two paths -- an arm inside a repetition's condition is under
        // the round when the condition holds and under the exit when it does not -- and the table
        // cannot tell the two paths apart, so the segment holds the rows both run: scope zero and
        // the scope itself, and an enclosing scope only when every path reaching the segment is on
        // it. A repetition's round rows at a condition's arm run on the round alone and are left
        // out of the segment; the condition's own rows and the arm's are the same on both paths.
        std::vector<uint32_t> scopes;
        std::vector<std::vector<Ctx>> byScope;
        for (const Ctx &ctx : ctxAt[position]) {
            const uint32_t scope = ctx.chain.empty() ? 0u : ctx.chain.back();
            size_t found         = scopes.size();
            for (size_t i = 0; i < scopes.size(); ++i) {
                if (scopes[i] == scope) {
                    found = i;
                    break;
                }
            }
            if (found == scopes.size()) {
                scopes.push_back(scope);
                byScope.emplace_back();
            }
            byScope[found].push_back(ctx);
        }
        std::vector<std::pair<uint32_t, std::vector<Row>>> segments;
        for (size_t i = 0; i < scopes.size(); ++i) {
            const std::vector<Ctx> &contexts = byScope[i];
            std::vector<Row> rows;
            rowsFor(position, contexts.front(), rows);
            bool same = true;
            for (size_t k = 1; k < contexts.size() && same; ++k) {
                std::vector<Row> other;
                rowsFor(position, contexts[k], other);
                same = sameRows(rows, other);
            }
            if (!same) {
                // Every path runs a row whose scope is zero or the segment's own; a scope every
                // path shares runs as well. What is left over is a row of a structure the paths
                // disagree on, which no one segment can hold.
                std::vector<uint32_t> common = contexts.front().chain;
                for (size_t k = 1; k < contexts.size(); ++k) {
                    const std::vector<uint32_t> &other = contexts[k].chain;
                    common.erase(
                        std::remove_if(
                            common.begin(),
                            common.end(),
                            [&](uint32_t id) {
                                return std::find(other.begin(), other.end(), id) == other.end();
                            }),
                        common.end());
                }
                Ctx shared{.chain = std::move(common), .only = false};
                rows.clear();
                rowsFor(position, shared, rows);
            }
            segments.emplace_back(scopes[i], std::move(rows));
        }
        // A position whose rows are only scope zero's is one segment: those rows run on every path
        // and belong to no structure, so the paths do not give them separate copies. The executor
        // and the check ask for the path's scope and fall back to the scope-zero segment.
        bool onlyCommon = !segments.empty();
        for (const auto &segment : segments) {
            if (segment.first != 0) {
                onlyCommon = false;
            }
            for (const Row &row : segment.second) {
                if (row.scope != 0) {
                    onlyCommon = false;
                }
            }
            if (!sameRows(segment.second, segments.front().second)) {
                onlyCommon = false;
            }
        }
        if (onlyCommon) {
            std::vector<std::pair<uint32_t, std::vector<Row>>> one;
            one.emplace_back(0u, segments.front().second);
            segments = std::move(one);
        }
        std::sort(segments.begin(), segments.end(), [](const auto &a, const auto &b) {
            return a.first < b.first;
        });
        for (auto &segment : segments) {
            if (segment.second.empty()) {
                continue;
            }
            plan.slotRowSegments.push_back(
                ExecPlan::SlotRowSegment{
                    .position = position,
                    .scope    = segment.first,
                    .begin    = static_cast<uint32_t>(plan.slotRows.size()),
                    .end = static_cast<uint32_t>(plan.slotRows.size() + segment.second.size())});
            plan.slotRows.insert(plan.slotRows.end(), segment.second.begin(), segment.second.end());
        }
    }
}

} // namespace camel::runtime
