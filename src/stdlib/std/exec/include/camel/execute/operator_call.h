// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one place a node's rows are run, and the one place an operator is called.
 *
 * Four back ends call operators -- std::nvm, std::fvm, std::jit, and the prl scheduler -- and
 * the count's rows are applied here, once, rather than at each place a call can happen. A list that
 * has to be remembered at each call site is how a row goes missing: the SCHD instruction in
 * gotovm.cpp, fastvm.cpp's interpreter exit and the Oper branch of
 * PrlSchedPass::executePreparedNode each had their own, and a call that forgets it applies
 * no rows. Here the list is one call, so no back end has a place left to forget it and no back end
 * has a place left to add a second one. The macro evaluator is the fifth caller of the same two
 * entries: it runs an operator through `callOperator`, every other node through `runNode`, and a
 * call it makes into another activation through the same call boundary as a back end
 * (`prepareCallFrame`, `finishCallResult` and a frame end that gives its held counts back).
 *
 * `runNode` is that same call for every other node kind: a value's rows are laid out at the
 * position of the node that runs when they are due, and only the operator kind reaches its position
 * through an operator call. A CALL, a construction, a COPY and the rest make and read values too --
 * a `state::Ref` made by a call is born with its count at the call -- so a back end that runs one
 * of those nodes runs its position's rows here, in the place it runs the node.
 *
 * What a back end keeps for itself stays inside the callable it passes: its fault wrapping, its
 * effect site, its profiler, its optimization, and the --gc-check anchor. Those are decisions about
 * the call. The count is not one: the plan decided it, and the callable has nothing to say about
 * it.
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/rtdata.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/execute/fault_inputs.h"
#include "camel/profile/build_mode.h"
#include "camel/profile/counters.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/formal_slot.h"
#include "camel/utils/assert.h"
#include "camel/utils/brpred.h"

#include <cstdio>
#include <cstdlib>
#include <format>
#include <memory>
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
 * reference back and empties the slot, and a frame that leaves early -- a fault, an abandoned
 * activation -- gives back the slots it still holds (`Frame::releaseHeldCounts`, read from the
 * layout's counted slot codes) and empties them as it does. A reference a container holds is the
 * container's, not the plan's: constructing or writing the container is the retain, and the
 * container's release is the give-back (the old `packed` row is gone).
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
/// The counting is compiled in only by the profile build (`camel/profile/build_mode.h`): every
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
/// question is asked of), and `frame` is the frame the call reads and writes.
///
/// The site holds no owner of the plan: the frame's own record holds it. A plan is a fact of a
/// graph version and the store that answers it collects its entries while the program runs, so a
/// plain reference taken before the call can outlive the entry it came from -- the call runs
/// arbitrary code (nested calls, a fault, the graph space reclaiming a version) and the rows are
/// applied after it returns. What keeps the answer to "which slot" alive is the share the version's
/// record keeps
/// (`FrameLayout::execPlanOwner`, filled once by `execPlanAtVersion`): the record is made with the
/// graph, freed in `~GCGraph` and a collection never moves it, so a site that borrows from it needs
/// no count of its own -- four words, a trivial destructor, no atomic on the hot path.
struct OperatorCallSite {
    const camel::runtime::ExecPlan &plan;
    camel::core::context::Frame &frame;
    camel::runtime::gc_node_ref_t node;
    uint32_t position;
};

/// The plan of the frame's version, borrowed from the frame's own record: two loads on the steady
/// path (the record's borrow pointer, once the first ask of the version filled it), and no
/// thread-local slot to read, so an operator call costs no `__tls_get_addr` and no atomic count.
/// The record is the version's, so a call into another version reaches that version's own plan
/// rather than one cached under a graph address that may since have been reused.
inline const camel::runtime::ExecPlan &planOf(camel::core::context::Frame &frame) {
    const camel::runtime::FrameLayout *layout = frame.frameLayout();
    GUARD(layout != nullptr, "an operator ran in a frame that has no runtime graph");
    // A record hands its share out on its first ask; a second fill of the same record would mean
    // the record was reused for another version, and the count below is what makes such a run say
    // so instead of leaving a number nobody reads. With the share on the version's record it stays
    // 0.
    //
    // The question is asked of the borrow, not of the share: `execPlanOwner` is a `shared_ptr` the
    // filling thread assigns under `execPlanAtVersion`'s lock, so a reader outside that lock would
    // be reading an object another thread writes -- and a run on several threads (std::prl) does
    // exactly that. `execPlan` is published once with a release store after the share is taken and
    // is only ever read, so it answers the same question with no lock: non-null means this record
    // already had its share before this ask.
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

/// The site of a bytecode call: bytecode holds the instruction's destination slot where the node
/// form holds the position, and the plan's own table is the translation (`refPositionOfSlot`) --
/// one a back end must not write for itself, or two of them would disagree about which position an
/// instruction is. A slot no operator makes answers `kNotInPlan`, a position with no rows.
inline OperatorCallSite siteOfPosition(
    const camel::runtime::ExecPlan &plan, camel::core::context::Frame &frame,
    camel::runtime::gc_node_ref_t node, uint32_t position) {
    return OperatorCallSite{plan, frame, node, position};
}

/// The site of a bytecode call at the position the plan's slot table gives for `result`. A slot no
/// operator makes has no position and no node.
inline OperatorCallSite
siteOfSlot(camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t result) {
    const camel::runtime::ExecPlan &plan = planOf(frame);
    const uint32_t position              = plan.refPositionOfSlot(result);
    const camel::runtime::gc_node_ref_t node =
        position < plan.topo.size() ? plan.topo[position] : camel::runtime::kInvalidNodeRef;
    return siteOfPosition(plan, frame, node, position);
}

/// The same site, for a caller that already holds the plan of the frame's version (`planOf`) and
/// does not want to ask the record again for it.
inline OperatorCallSite siteOfSlot(
    camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t result,
    const camel::runtime::ExecPlan &plan) {
    const uint32_t position = plan.refPositionOfSlot(result);
    const camel::runtime::gc_node_ref_t node =
        position < plan.topo.size() ? plan.topo[position] : camel::runtime::kInvalidNodeRef;
    return siteOfPosition(plan, frame, node, position);
}

/// The site the frame's plan gives a node the back end has just reached, at the position the back
/// end ran it at. The position is the one the rows are read by; the node is what the failure
/// question and the count's type fallback are asked of.
inline OperatorCallSite siteOfNode(
    camel::runtime::GCGraph *graph, camel::core::context::Frame &frame,
    camel::runtime::gc_node_ref_t node, uint32_t position) {
    GUARD(graph != nullptr, "an operator ran in a frame that has no runtime graph");
    const camel::runtime::FrameLayout *layout = frame.frameLayout();
    GUARD(layout != nullptr, "an operator ran in a frame that has no runtime graph");
    bool asked       = false;
    const auto &plan = camel::runtime::execPlanAtVersion(*layout, &asked);
    if constexpr (camel::profile::kProfile) {
        camel::profile::counters::ThreadCounts &counts = camel::profile::counters::thread();
        if (asked) {
            ++counts.execPlanOf;
        } else {
            ++counts.execPlanCacheHits;
        }
    }
    return siteOfPosition(plan, frame, node, position);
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

/// Whether the rows at `position` return the reference of the value the position just made -- a
/// value nothing reads and the program does not keep, whose give-back is due at its own producing
/// position. A back end that publishes the value after `runNode`/`callOperator` returns must not
/// store it then: the count's last reference was already given back (and in Count mode the value is
/// gone). The node VM's operator path is the one that stores after the rows; its call and
/// construction paths store before the rows run and clear the slot there.
///
/// Only a value the count owns has rows (`isCountedType`); a value whose type the count does not
/// own has none, and the value is still live in its slot. The frame's slot type is the authority,
/// the same question `applyRefEntriesAtPosition` asks; the node's type is the fallback only when
/// the frame or the slot is unavailable.
inline bool positionReleasesProducedValue(
    const camel::runtime::ExecPlan &plan, uint32_t position,
    const camel::core::context::Frame *frame = nullptr) {
    if (position == camel::runtime::ExecPlan::kNotInPlan || position >= plan.topo.size()) {
        return false;
    }
    for (const camel::runtime::ExecPlan::RefAction &action : plan.refActionsAt(position)) {
        if (action.kind != camel::runtime::ExecPlan::RefEntryKind::GiveBack ||
            !action.usesProduced || !action.releasesSlot) {
            continue;
        }
        const camel::runtime::gc_node_ref_t node = plan.topo[position];
        if (frame != nullptr && node < plan.dataIndexByRef.size()) {
            const camel::runtime::gc_data_idx_t slot = plan.dataIndexByRef[node];
            if (slot != 0) {
                const auto *slotType = frame->typeAt<camel::core::type::Type>(slot);
                if (slotType != nullptr) {
                    return camel::runtime::isCountedType(slotType);
                }
            }
        }
        if (plan.graph != nullptr) {
            if (const camel::runtime::GCNode *graphNode = plan.graph->node(node);
                graphNode != nullptr) {
                return camel::runtime::isCountedType(graphNode->dataType());
            }
        }
        return true;
    }
    return false;
}

/// Runs `call`, then the rows the plan has at the call's position, and answers what the operator
/// produced. A back end that runs bytecode has not published the value into its slot yet (it does
/// so after this returns), so the value the callable answers is handed to the rows rather than read
/// back out of the frame. The rows run only when the call returns: a fault leaves the count where
/// the call left it, which is what every back end did before there was one place.
///
/// A node one of whose inputs carries a failure it does not see at its position does not call at
/// all: the failure is written into the node's slot and its rows run for it (faultOfInputs above),
/// so the value that reaches the work after it is the failure and not the work's answer.
///
/// Every node kind a back end runs as a node reaches its position through here except two: an
/// operator, which is `callOperator` above (the same function, named for the kind), and a LOOP
/// node, whose position is run once per round and whose rows are its exit's --
/// `applyRefEntriesForLoopExit`, reached from `loopEnd` by every back end.
///
/// `parallelChains` is the executor's answer to the fork-shared question
/// (`applyRefEntriesAtPosition`): true only where this run's fork groups' chains are running on
/// other threads. It is handed to the rows' walk as it is; a back end whose chains stay on one
/// thread passes false.
///
/// The boundary belongs in the node's own loop: a loop that runs a node runs the rows that node
/// owes in the same body, not through a copy shared by every node kind. Keep it in the caller,
/// since a loop large enough to be split out would otherwise hand every node's row work to a call
/// of its own.
template <typename Run>
CAMEL_ALWAYS_INLINE slot_t runNode(const OperatorCallSite &site, Run &&run, bool parallelChains) {
    if (const auto failed = faultOfInputs(site); failed.has_value()) {
        site.frame.set(failed->first, failed->second);
        camel::runtime::applyRefEntriesAtPosition(
            site.plan,
            &site.frame,
            site.position,
            failed->second,
            parallelChains);
        return failed->second;
    }
    camel::core::rtdata::ReturnedValueFrameScope counts(site.frame.holdsCounts());
    const slot_t produced = std::forward<Run>(run)();
    const camel::core::rtdata::Object *transferred = nullptr;
    if (site.position < site.plan.refTransfersOperandAt.size() &&
        site.plan.refTransfersOperandAt[site.position] != 0 &&
        camel::core::rtdata::contentOfSlot(produced).form ==
            camel::core::rtdata::SlotContent::Form::Object) {
        transferred = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(produced);
    }
    camel::runtime::applyRefEntriesAtPosition(
        site.plan,
        &site.frame,
        site.position,
        produced,
        parallelChains,
        transferred);
    return produced;
}

/// The same call for a back end that runs the position's count rows itself: an input failure is
/// still written into the node's slot and answered, and the rows are left to the caller either
/// way. The JIT's inline count path uses this so a row is applied once -- by the compiled code
/// when it can be expanded, and by `runNode` above for every other call.
template <typename Run> slot_t runNodeWithoutRows(const OperatorCallSite &site, Run &&run) {
    if (const auto failed = faultOfInputs(site); failed.has_value()) {
        site.frame.set(failed->first, failed->second);
        return failed->second;
    }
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

/// The call boundary, shared by the four back ends and the macro evaluator: the caller's pre-call
/// rows (the copies it retains for a constant, a capture or a per-round argument, and the handoffs
/// that move references into the callee's formals), then the callee's incoming rows (the copies a
/// formal with several uses prefetches, and the give-back of a formal that is never read). The
/// caller must have bound the arguments into the callee's frame before the second half; the
/// caller's own references are still in its slots for the first. This is the only place a call
/// enters a frame with the count, so no back end can drop the handoff or the formal's own rows.
inline void prepareCallFrame(
    const camel::runtime::ExecPlan &callerPlan, camel::core::context::Frame *caller,
    uint32_t callPosition, const camel::runtime::ExecPlan &calleePlan,
    camel::core::context::Frame *callee, bool parallelChains) noexcept {
    camel::runtime::applyRefEntriesBeforeCall(callerPlan, caller, callPosition, parallelChains);
    camel::runtime::applyRefIncomingFormals(calleePlan, callee);
}

inline void prepareCallFrame(
    const OperatorCallSite &site, const camel::runtime::ExecPlan &calleePlan,
    camel::core::context::Frame *callee, bool parallelChains) noexcept {
    prepareCallFrame(site.plan, &site.frame, site.position, calleePlan, callee, parallelChains);
}

/// The rows a tail call runs at its source position before the frame is handed to the target: the
/// pre-call rows and the source's post-call rows, without the call's own result (which the target
/// produces). The target's incoming formals run after the arguments are bound.
inline void applyTailCallRows(
    const camel::runtime::ExecPlan &plan, camel::core::context::Frame *source,
    uint32_t callPosition, bool parallelChains) noexcept {
    camel::runtime::applyRefEntriesAtCallForTail(plan, source, callPosition, parallelChains);
}

inline void applyCalleeIncoming(
    const camel::runtime::ExecPlan &calleePlan, camel::core::context::Frame *callee) noexcept {
    camel::runtime::applyRefIncomingFormals(calleePlan, callee);
}

/// The call boundary for a bytecode call, which names its position by the destination slot rather
/// than by a node reference (`siteOfSlot` is the one translation). A call whose result is void has
/// no slot to name and no position rows to apply.
///
/// `callerRows` and `calleeFormals` are the plan's answers for this call: a back end that compiled
/// "no rows at the position" or "no incoming formals" as flags passes false and the boundary skips
/// the half that would have run none. The caller's plan is one the back end already read for the
/// call, so the lookup is not asked again here.
inline void prepareCallFrameForSlotWithPlan(
    camel::core::context::Frame &caller, camel::runtime::gc_data_idx_t result,
    const camel::runtime::ExecPlan &callerPlan, const camel::runtime::ExecPlan &calleePlan,
    camel::core::context::Frame *callee, bool parallelChains, bool callerRows,
    bool calleeFormals) noexcept {
    if (callerRows && result != 0) {
        const OperatorCallSite site = siteOfSlot(caller, result, callerPlan);
        camel::runtime::applyRefEntriesBeforeCall(
            site.plan,
            &site.frame,
            site.position,
            parallelChains);
    }
    if (calleeFormals) {
        camel::runtime::applyRefIncomingFormals(calleePlan, callee);
    }
}

inline void prepareCallFrameForSlot(
    camel::core::context::Frame &caller, camel::runtime::gc_data_idx_t result,
    const camel::runtime::ExecPlan &calleePlan, camel::core::context::Frame *callee,
    bool parallelChains) noexcept {
    prepareCallFrameForSlotWithPlan(
        caller,
        result,
        planOf(caller),
        calleePlan,
        callee,
        parallelChains,
        true,
        true);
}

inline void applyTailCallRowsForSlotWithPlan(
    const camel::runtime::ExecPlan &callerPlan, camel::core::context::Frame &caller,
    camel::runtime::gc_data_idx_t result, bool parallelChains) noexcept {
    if (result == 0) {
        return;
    }
    const OperatorCallSite site = siteOfSlot(caller, result, callerPlan);
    applyTailCallRows(site.plan, &site.frame, site.position, parallelChains);
}

inline void applyTailCallRowsForSlot(
    camel::core::context::Frame &caller, camel::runtime::gc_data_idx_t result,
    bool parallelChains) noexcept {
    if (result == 0) {
        return;
    }
    applyTailCallRowsForSlotWithPlan(planOf(caller), caller, result, parallelChains);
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
        frame.set(
            port->dataIndex,
            camel::runtime::formalSlotValue(port->dataType()->code(), closure->get<slot_t>(i)));
    }
}

} // namespace camel::execute
