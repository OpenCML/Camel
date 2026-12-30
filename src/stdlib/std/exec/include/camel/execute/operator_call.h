// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one place a node's rows are run, and the one place an operator is called.
 *
 * The plan's slot-row table gives every position the rows the node there owes: what it makes,
 * what it copies, moves or unpacks, and what it gives back. The back ends run nodes -- std::nvm,
 * std::fvm, std::jit and the prl scheduler -- and each reaches the table here, once per position,
 * with the scope the position is on. No back end keeps a list of its own, so no back end has a
 * place left to forget a row or to run one twice. The macro evaluator is the fifth caller of the
 * same entries: it runs an operator through `callOperator`, every other node through `runNode`,
 * and a call it makes into another activation through the same call boundary as a back end
 * (`prepareCallFrame`, `applySlotRowsAtEnd` and `finishCallResult`).
 *
 * `runNode` runs a non-operator node and then the rows its position owes; `callOperator` is the
 * same call for an operator. A call's formal rows run before the call and install the counted
 * arguments into the callee's frame (`applySlotRowsBeforeCall`); the rest of the call position's
 * rows run when the call returns. A graph's end rows take its result to `Return(0)`: the word and
 * the reference its slot held leave that slot together, the caller's result slot takes the word as
 * it stands and its write settles the old value there (`applySlotRowsAtEnd`), and a result the
 * caller drops gives its one reference back at the call's return (`finishCallResult`).
 *
 * What a back end keeps for itself stays inside the callable it passes: its fault wrapping, its
 * effect site, its profiler, its optimization, and the --gc-check anchor. Those are decisions about
 * the call. The count is not one: the plan decided it, and the callable has nothing to say about
 * it.
 */

#pragma once

#include "camel/core/build_mode.h"
#include "camel/core/context/frame.h"
#include "camel/core/rtdata.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/execute/fault_inputs.h"
#include "camel/execute/slot_presence.h"
#include "camel/profile/counters.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/formal_slot.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"

#include <cstdio>
#include <cstdlib>
#include <format>
#include <memory>
#include <span>
#include <utility>

/*
 * Who holds a value, and who gives it back (design: value representation, section 1.4).
 *
 * A value made by a node is born with one reference, and that reference belongs to the node that
 * made it. What an operator receives as an argument is borrowed: the frame's slot is the holder and
 * the operator neither retains it nor gives it back. What an operator answers is owned: the value
 * it returns carries the reference the frame's slot receives, so answering an argument unchanged,
 * or answering a value a container holds, takes a reference of its own. A container's constructor
 * and its write interfaces retain what they store; an operator that uses those interfaces does not
 * count the fields itself.
 *
 * An in-place update receives the argument it updates already transferred: the caller gives its
 * reference over and the operator writes into the value only while its count is one, copying
 * otherwise. Where the plan marked the update `Input` the count is one by proof, and a Debug build
 * asserts it.
 *
 * A call hands an argument over at the caller's last use of it and retains it otherwise; the callee
 * holds its parameters and gives them back after its last use. A loop's state is handed from round
 * to round. A frame's slots hold what the plan produced; the plan's last-use row gives that slot's
 * reference back and empties the slot, and a frame that leaves early gives back the slots it still
 * holds. A reference a container holds is the container's, not the plan's: constructing or writing
 * the container is the retain, and the container's release is the give-back.
 *
 * Constants are borrowed from the graph's constant pool, which holds one reference to each; module
 * top-level values are held by the module and given back when the `Context` is destroyed. A host
 * or Python holder retains its own reference (marked shared first); a DLPack capsule holds its data
 * block the same way.
 */

namespace camel::execute {

/// Counts of the two ways this file reaches a plan, so a reading can show the steady path stopped
/// asking. What asks for them is a pass parameter (`std::fvm counts=true`), not an environment
/// variable: a run's behaviour is decided by the program, the command line and the build options
/// (design principles 10.3), so a normal run prints nothing new and nothing outside the command
/// line turns the print on.
///
/// The counting is compiled in only by the profile build (`camel/core/build_mode.h`): every
/// addition stands in `if constexpr (camel::profile::kProfile)`, and a Release build discards the
/// branch and, with it, every reference to the per-thread records -- so a normal build carries no
/// counter and no instruction for one. Asking a build that has none for the counts says so, on the
/// line the numbers would have been printed on, instead of printing zeros.
///
/// Each thread adds to its own record and the print sums the records once, after the last call
/// returned: nothing here writes a cache line another thread reads, which is what the counts used
/// to cost when each was one atomic. `std::prl -t 8` against a loop with one branch a round
/// (`monte_carlo`) ran at 1.01x the single-threaded interval while those atomics were written on
/// every call, and at 6.1x once the writes were gone.
namespace exec_counts {
inline bool &asked() {
    static bool flag = false;
    return flag;
}
} // namespace exec_counts

/// Turns the counts on for this run (`std::fvm counts=true`), when this build has them.
inline void askExecPlanCounts(bool asked) {
    if constexpr (camel::profile::kProfile) {
        exec_counts::asked() = asked;
        return;
    }
    if (asked) {
        std::fprintf(
            stderr,
            "COUNTS not recorded: the operator-call counts (planOf, cache hits, owner switches) "
            "are kept only by a profile build (`npm run profile`), and this build is not one.\n");
    }
}

/// Prints the counts when the run asked for them. A build without them prints nothing here: the
/// ask already answered, on the same line, when the pass parameter was read.
inline void printExecPlanCountsIfWanted() {
    if constexpr (camel::profile::kProfile) {
        if (!exec_counts::asked()) {
            return;
        }
        const camel::profile::counters::ThreadCounts total = camel::profile::counters::totals();
        std::fprintf(
            stderr,
            "COUNTS execPlanOf=%llu cacheHits=%llu ownerSwitches=%llu planFacts=%llu "
            "jitInlineRc=%llu\n",
            static_cast<unsigned long long>(total.execPlanOf),
            static_cast<unsigned long long>(total.execPlanCacheHits),
            static_cast<unsigned long long>(total.planOwnerSwitches),
            static_cast<unsigned long long>(total.planFactsAsked),
            static_cast<unsigned long long>(total.jitInlineRc));
    }
}

/// Where one operator call stands in the plan it runs in: `position` is the topo position whose
/// rows the plan laid out for the call, `node` is the node at that position (the node the failure
/// question is asked of), `frame` is the frame the call reads and writes, and `scope` is the
/// innermost scope the path stands on at the position (zero outside every arm and repetition;
/// `plan.slotRowSegment` reads the rows of that path by it).
///
/// The site holds no owner of the plan: the version's record holds it. A plan is a fact of a
/// graph version and the store that answers it collects its entries while the program runs, so a
/// plain reference taken before the call can outlive the entry it came from -- the call runs
/// arbitrary code (nested calls, a fault, the graph space reclaiming a version) and the rows are
/// applied after it returns. What keeps the answer to "which slot" alive is the share the record
/// `execPlanAtVersion` publishes keeps (`FrameLayout::execPlan`, camel/core/frame_layout.h): the
/// layout is made with the graph, freed in `~GCGraph` and a collection never moves it, so a site
/// that borrows from it needs no count of its own -- four words, a trivial destructor, no atomic
/// on the hot path.
struct OperatorCallSite {
    const camel::runtime::ExecPlan &plan;
    camel::core::context::Frame &frame;
    camel::runtime::gc_node_ref_t node;
    uint32_t position;
    uint32_t scope = 0;
    // Which rows of the position run here. A node's instruction runs its segment; a merge's
    // instruction runs the segment's scope-zero rows, the rows each arm adds at the merge having
    // run on the arm's own instruction (`OperatorCallSite::rowMode`). `hasRows` is the compiler's
    // answer for the instruction: a position with no rows at all skips the table.
    uint8_t rowMode = 0;
    bool hasRows    = true;
};
constexpr uint8_t kSiteRowsWhole  = 0;
constexpr uint8_t kSiteRowsCommon = 1;

/// The plan of the frame's version, borrowed from the frame's own record: two loads on the steady
/// path (the generation and the version's record pointer, once the first ask of the version
/// published one), and no thread-local slot to read, so an operator call costs no
/// `__tls_get_addr` and no atomic count. The record is the version's, so a call into another
/// version reaches that version's own plan rather than one cached under a graph address that may
/// since have been reused.
inline const camel::runtime::ExecPlan &planOf(camel::core::context::Frame &frame) {
    const camel::runtime::FrameLayout *layout = frame.frameLayout();
    GUARD(layout != nullptr, "an operator ran in a frame that has no runtime graph");
    // A plan is published once per environment-table generation: an ask that fills while the
    // version already has a record is a plan the version had, and the count below says how many
    // such asks there were. On a graph whose names never move it stays 0.
    //
    // The question is asked of the record pointer, not of the share: the filling thread makes the
    // plan record (the share and its generation) under `execPlanAtVersion`'s lock and publishes it
    // with one release store; after that the pointer is only ever read, so a reader outside the
    // lock can ask it -- and a run on several threads (std::prl) does exactly that. Non-null means
    // this version already had a plan before this ask; the ask fills one only when the generation
    // moved.
    const bool heldOwner = layout->execPlan.load(std::memory_order_acquire) != nullptr;
    bool asked           = false;
    const auto &plan     = camel::runtime::execPlanAtVersion(*layout, &asked);
    if constexpr (camel::profile::kProfile) {
        camel::profile::counters::ThreadCounts &counts = camel::profile::counters::thread();
        if (asked) {
            ++counts.execPlanOf;
            if (heldOwner) {
                ++counts.planOwnerSwitches;
            }
        } else {
            ++counts.execPlanCacheHits;
        }
    }
    return plan;
}

/// The plan of the graph version `graph` is, borrowed from that version's own record: the answer
/// `graph->execPlan()` gives, without asking the fact store for it again. A back end that is about
/// to run another graph (the callee's entry rows, the tier question about a graph it is entering)
/// reads the callee's plan here. The record holds the fact store's share, and the record lives
/// with the version, which its frames keep alive, so the borrow needs no count of its own.
inline const camel::runtime::ExecPlan &planOf(const camel::runtime::GCGraph &graph) {
    const camel::runtime::FrameLayout *layout = graph.frameLayout();
    GUARD(layout != nullptr, "a graph was asked for its plan but has no version record");
    return camel::runtime::execPlanAtVersion(*layout);
}

/// The site of a node at a plan position: the position a node instruction just ran and the node
/// the plan holds there, with the scope the path is in. `rowMode` says which rows of the position
/// the instruction runs (a node's whole segment, or a merge's scope-zero rows), and `hasRows` is
/// the compiler's answer whether the position has any rows at all. A bytecode back end names the
/// position and scope its own row site carries (`Bytecode`'s row site); it never looks a position
/// up from a slot, so no two back ends disagree about where an instruction ran.
inline OperatorCallSite siteOfPosition(
    const camel::runtime::ExecPlan &plan, camel::core::context::Frame &frame,
    camel::runtime::gc_node_ref_t node, uint32_t position, uint32_t scope = 0,
    uint8_t rowMode = kSiteRowsWhole, bool hasRows = true) {
    return OperatorCallSite{plan, frame, node, position, scope, rowMode, hasRows};
}

/// The failure `node`'s inputs carry that the node does not see at its position, with the slot its
/// own value goes in (fault_inputs.h, `faultAmongInputs`): the question is asked of the slot each
/// input's producer wrote, so a node with such an input does not run, and the failure is what
/// reaches the work after it. A failed input at a position the node reads as `T!` (a call's
/// callee's parameter, an operator's chosen signature) is the node's own to read and is not
/// answered here.
inline std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>>
faultOfInputs(const OperatorCallSite &site) {
    return faultAmongInputs(site.plan, site.frame, site.node);
}

/// Whether the rows at `position` give the reference of the value the position's node made back at
/// that position -- a value nothing reads and the program does not keep, whose slot the position's
/// segment empties (a Drop, or a Move that hands it on at its own position). A back end that
/// publishes the node's value only after `runNode`/`callOperator` returns must not store it then:
/// the slot the rows emptied is the slot it would fill again (and in Count mode the value is
/// gone). The node VM's operator path is the one that stores after the rows; its call and
/// construction paths store before the rows run.
inline bool positionReleasesProducedValue(
    const camel::runtime::ExecPlan &plan, uint32_t position,
    const camel::core::context::Frame * /*frame*/ = nullptr, uint32_t /*scope*/ = 0) {
    if (position == camel::runtime::ExecPlan::kNotInPlan || position >= plan.topo.size()) {
        return false;
    }
    const camel::runtime::gc_node_ref_t node = plan.topo[position];
    if (node >= plan.dataIndexByRef.size()) {
        return false;
    }
    const camel::runtime::gc_data_idx_t slot = plan.dataIndexByRef[node];
    if (slot == 0) {
        return false;
    }
    for (const camel::runtime::ExecPlan::SlotRowSegment &segment :
         plan.slotRowSegmentsAt(position)) {
        for (uint32_t r = segment.begin; r < segment.end; ++r) {
            const camel::runtime::ExecPlan::SlotRow &row = plan.slotRows[r];
            if ((row.kind == camel::runtime::ExecPlan::SlotRowKind::Drop ||
                 row.kind == camel::runtime::ExecPlan::SlotRowKind::Move) &&
                row.from.kind == camel::runtime::ExecPlan::SlotHolderKind::FrameSlot &&
                row.from.index == static_cast<uint32_t>(slot)) {
                return true;
            }
        }
    }
    return false;
}

/// Whether the rows at `position` install the value the position makes into the node's own slot:
/// a branch merge whose arm installs the branch value (`Move`/`Copy` from the arm result's slot
/// or a constant to the merge's slot, on the arm's scope). The rows hand the value's reference to
/// that slot; the merge's instruction must leave the slot empty for them, and a value it copied
/// there would be a second holder the rows would settle a second time. A plain branch value has
/// no install row, and the merge writes its word itself.
inline bool positionInstallsProducedValue(
    const camel::runtime::ExecPlan &plan, uint32_t position,
    const camel::core::context::Frame * /*frame*/ = nullptr, uint32_t /*scope*/ = 0) {
    if (position == camel::runtime::ExecPlan::kNotInPlan || position >= plan.topo.size() ||
        position >= plan.step.size() ||
        plan.step[position] != camel::runtime::ExecStep::BranchMerge) {
        return false;
    }
    const camel::runtime::gc_node_ref_t node = plan.topo[position];
    if (node >= plan.dataIndexByRef.size()) {
        return false;
    }
    const camel::runtime::gc_data_idx_t slot = plan.dataIndexByRef[node];
    if (slot == 0) {
        return false;
    }
    for (const camel::runtime::ExecPlan::SlotRowSegment &segment :
         plan.slotRowSegmentsAt(position)) {
        for (uint32_t r = segment.begin; r < segment.end; ++r) {
            const camel::runtime::ExecPlan::SlotRow &row = plan.slotRows[r];
            if ((row.kind == camel::runtime::ExecPlan::SlotRowKind::Copy ||
                 row.kind == camel::runtime::ExecPlan::SlotRowKind::Move) &&
                row.to.kind == camel::runtime::ExecPlan::SlotHolderKind::FrameSlot &&
                row.to.index == static_cast<uint32_t>(slot)) {
                return true;
            }
        }
    }
    return false;
}

/// Runs `run`, then the rows the plan has at the call's position in the scope the path is on,
/// and answers what the operator produced. The rows read the node's slot, so the value must be
/// there before they run: a callable that answers the value without storing it gets it stored
/// here, in the node's own slot, when the position's value is the node's own. A position whose
/// value is not the node's own (a GATE's forwarded value, a branch's value at its head, a PORT's)
/// leaves its slot to the node or the region that fills it.
///
/// A node one of whose inputs carries a failure it does not see at its position does not call at
/// all: the failure is written into the node's slot and its rows run for it (faultOfInputs above),
/// so the value that reaches the work after it is the failure and not the work's answer.
///
/// Every node kind a back end runs as a node reaches its position through here except two: an
/// operator, which is `callOperator` above (the same function, named for the kind), and a LOOP or
/// EACH node, whose position is run once per round and whose rows are its entry's, its rounds' and
/// its exit's -- the loop driver runs those segments.
///
/// The boundary belongs in the node's own loop: a loop that runs a node runs the rows that node
/// owes in the same body, not through a copy shared by every node kind. Keep it in the caller,
/// since a loop large enough to be split out would otherwise hand every node's row work to a call
/// of its own.
template <typename Run>
CAMEL_ALWAYS_INLINE slot_t runNode(const OperatorCallSite &site, Run &&run, bool parallelChains) {
    (void)parallelChains;
    const auto applyRows = [&]() {
        if (!site.hasRows) {
            return;
        }
        if (site.rowMode == kSiteRowsCommon) {
            camel::runtime::applySlotRowsCommonAtPosition(
                site.plan,
                &site.frame,
                site.position,
                site.scope);
            return;
        }
        camel::runtime::applySlotRowsAtPosition(site.plan, &site.frame, site.position, site.scope);
    };
    if (const auto failed = faultOfInputs(site); failed.has_value()) {
        site.frame.set(failed->first, failed->second);
        applyRows();
        return failed->second;
    }
    camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);
    camel::core::rtdata::ReturnedValueFrameScope counts(site.frame.holdsCounts());
    const slot_t produced = std::forward<Run>(run)();
    if (site.position < site.plan.topo.size() && site.position < site.plan.step.size() &&
        site.plan.graph != nullptr && site.node < site.plan.dataIndexByRef.size()) {
        const camel::runtime::GCNode *record = site.plan.graph->node(site.node);
        if (record != nullptr &&
            camel::runtime::positionValueAt(record->kind, site.plan.step[site.position]) ==
                camel::runtime::PositionValue::Own) {
            const camel::runtime::gc_data_idx_t slot = site.plan.dataIndexByRef[site.node];
            // The rows at this position install the value into the node's slot themselves (a
            // branch merge's arm install): the slot stays empty for them, and the value is not
            // stored here as well.
            if (slot != 0 && !positionInstallsProducedValue(site.plan, site.position) &&
                site.frame.get<slot_t>(slot) != produced) {
                site.frame.set(slot, produced);
            }
        }
    }
    applyRows();
    return produced;
}

/// The same call for a back end that runs the position's rows itself: an input failure is still
/// written into the node's slot and answered, and the rows are left to the caller either way. The
/// JIT's inline count path uses this so a row is applied once -- by the compiled code when it can
/// be expanded, and by `runNode` above for every other call.
template <typename Run> slot_t runNodeWithoutRows(const OperatorCallSite &site, Run &&run) {
    if (const auto failed = faultOfInputs(site); failed.has_value()) {
        site.frame.set(failed->first, failed->second);
        return failed->second;
    }
    camel::runtime::refuseEmptyInputs(site.plan, &site.frame, site.position);
    camel::core::rtdata::ReturnedValueFrameScope counts(site.frame.holdsCounts());
    return std::forward<Run>(run)();
}

/// Runs `call`, then the rows the plan has at the call's position, and answers what the operator
/// produced. The operator kind's name for `runNode`: it is the kind that reaches its position by
/// calling an operator.
template <typename Call>
slot_t callOperator(const OperatorCallSite &site, Call &&call, bool parallelChains) {
    return runNode(site, std::forward<Call>(call), parallelChains);
}

/// The call boundary, shared by the four back ends and the macro evaluator: the call position's
/// rows whose target is a callee formal, which install every argument into the callee's frame
/// (`applySlotRowsBeforeCall`). The caller's own references are still in its slots when these
/// run: a Move empties the caller's slot, a Copy keeps it, and a plain argument's Word narrows to
/// the formal's declaration and leaves the caller's word in place. The caller fills no formal
/// ahead of these rows: a formal has one write, its row, and the caller's word arriving before
/// the row would be a second one. This is the only place a call enters a frame with the count, so
/// no back end can drop the handoff.
inline void prepareCallFrame(
    const camel::runtime::ExecPlan &callerPlan, camel::core::context::Frame *caller,
    uint32_t callPosition, const camel::runtime::ExecPlan &calleePlan,
    camel::core::context::Frame *callee, bool parallelChains, uint32_t scope = 0) noexcept {
    (void)parallelChains;
    camel::runtime::applySlotRowsBeforeCall(
        callerPlan,
        caller,
        callPosition,
        scope,
        calleePlan,
        callee);
}

inline void prepareCallFrame(
    const OperatorCallSite &site, const camel::runtime::ExecPlan &calleePlan,
    camel::core::context::Frame *callee, bool parallelChains) noexcept {
    prepareCallFrame(
        site.plan,
        &site.frame,
        site.position,
        calleePlan,
        callee,
        parallelChains,
        site.scope);
}

/// The call boundary when the call instruction carries its position: the rows at that position
/// whose target is a callee formal install the arguments into `callee`'s frame. A bytecode back
/// end reads the position and scope off the instruction, so a call inside an arm or a round
/// reaches the rows on the path it is on.
inline void prepareCallFrameAtPosition(
    const camel::runtime::ExecPlan &callerPlan, camel::core::context::Frame *caller,
    uint32_t callPosition, uint32_t scope, const camel::runtime::ExecPlan &calleePlan,
    camel::core::context::Frame *callee) noexcept {
    camel::runtime::applySlotRowsBeforeCall(
        callerPlan,
        caller,
        callPosition,
        scope,
        calleePlan,
        callee);
}

/// Takes the reference the target frame of a tail call owns for one of its counted formals,
/// before the frame the call leaves gives its slots back: `value` is the word the call staged
/// for the callee's port `slot`, and when the plan's formals include it (`slotFormalSlots`) the
/// target's reference is taken here, while the source frame still holds its own. The count of a
/// value passed to a tail target never passes through zero on the way: the target's reference
/// comes first, the source's give-back after. The target frame's release returns the formal's
/// reference like any other full counted slot. Ordinary, `with` and capture ports are all held
/// this way; a slot that is not a counted formal takes nothing here.
inline void holdIncomingFormal(
    const camel::runtime::ExecPlan &calleePlan, camel::runtime::gc_data_idx_t slot,
    slot_t value) noexcept {
    if (slot == 0 || value == NullSlot || value == DeadSlot) {
        return;
    }
    bool countedFormal = false;
    for (const camel::runtime::gc_data_idx_t formal : calleePlan.slotFormalSlots) {
        if (formal == slot) {
            countedFormal = true;
            break;
        }
    }
    if (!countedFormal) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object != nullptr) {
        camel::core::rtdata::retainTracedCount(object);
    }
}

/// `holdIncomingFormal` for the ports a call stages in order (`values[i]` lands in
/// `dstSlots[i]`), the shape a direct tail call reads its arguments into.
inline void holdIncomingFormals(
    const camel::runtime::ExecPlan &calleePlan,
    std::span<const camel::runtime::gc_data_idx_t> dstSlots,
    std::span<const slot_t> values) noexcept {
    const size_t count = dstSlots.size() < values.size() ? dstSlots.size() : values.size();
    for (size_t i = 0; i < count; ++i) {
        holdIncomingFormal(calleePlan, dstSlots[i], values[i]);
    }
}

/// Writes the captures an entry function value carries into the root frame of the graph it
/// names. The value is its graph, its captured values and its environment table; the graph's
/// closure nodes name where the body reads the captured values, and only the holder of the value
/// has them. Every back end that can be the entry -- `std::nvm`, `std::fvm`, `std::jit` (the fast
/// VM with the JIT enabled) and `std::prl` -- fills the frame here, so the capture rule is one:
/// slot by slot from the value's tuple, narrowed to the declared type of the closure port.
///
/// The caller holds the value rooted and reads it through that root at the moment of the call:
/// the function value lives on the heap and may move at any safepoint before this runs, and the
/// root frame and the closure ports are the graph's, which do not move. A run that has only a
/// program's root and no function value has no captures to bind and passes no value.
inline void bindEntryFunctionCaptures(
    const Function *function, const camel::runtime::GCGraph &graph,
    camel::core::context::Frame &frame) {
    if (function == nullptr) {
        return;
    }
    const auto closureNodes = graph.closureNodes();
    if (closureNodes.empty()) {
        return;
    }
    const Tuple *closure = function->tuple();
    GUARD(
        closure != nullptr,
        std::format("entry function '{}' has no closure tuple.", graph.name()));
    GUARD(
        closure->size() == closureNodes.size(),
        std::format(
            "entry function closure-arity mismatch for graph '{}': expected {}, got {}.",
            graph.name(),
            closureNodes.size(),
            closure->size()));
    for (size_t i = 0; i < closureNodes.size(); ++i) {
        const auto *port = graph.node(closureNodes[i]);
        GUARD(port != nullptr, "entry function closure port is null.");
        const slot_t value =
            camel::runtime::formalSlotValue(port->dataType()->code(), closure->get<slot_t>(i));
        // A frame's formal slots arrive owning a reference: the capture is copied in from the
        // function value's closure tuple, which keeps its own reference to the value.
        if (camel::runtime::isCountedType(port->dataType()) && value != NullSlot &&
            value != DeadSlot) {
            const auto content = camel::core::rtdata::contentOfSlot(value);
            const bool isView  = camel::core::rtdata::isViewPointer(
                reinterpret_cast<void *>(static_cast<uintptr_t>(value)));
            if (content.form == camel::core::rtdata::SlotContent::Form::Object && !isView) {
                auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
                if (object != nullptr) {
                    if (frame.holdsCounts()) {
                        camel::core::rtdata::retainTracedCount(object);
                    } else {
                        camel::core::rtdata::retainCountNow(object);
                    }
                }
            }
        }
        frame.set(port->dataIndex, value);
    }
}

} // namespace camel::execute
