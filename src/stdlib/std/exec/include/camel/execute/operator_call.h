// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one place a node's rows are run, and the one place an operator is called.
 *
 * Four back ends call operators -- std::nvm, std::fvm, std::jit, and the taskflow scheduler -- and
 * the count's rows are applied here, once, rather than at each place a call can happen. A list that
 * has to be remembered at each call site is how a row goes missing: the SCHD instruction in
 * gotovm.cpp, fastvm.cpp's interpreter exit and the Oper branch of
 * TaskflowExecSchedPass::executePreparedNode each had their own, and a call that forgets it applies
 * no rows. Here the list is one call, so no back end has a place left to forget it and no back end
 * has a place left to add a second one.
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
#include "camel/core/operator_table.h"
#include "camel/core/rtdata.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/profile/build_mode.h"
#include "camel/profile/counters.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/utils/assert.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

namespace camel::execute {

/// Counts of the two ways this file reaches a plan, so a reading can show the steady path stopped
/// asking. What asks for them is a pass parameter (`std::fvm counts=true`), not an environment
/// variable: a run's behaviour is decided by the program, the command line and the build options
/// (design principles 9.3), so a normal run prints nothing new and nothing outside the command line
/// turns the print on.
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
            "COUNTS execPlanOf=%llu cacheHits=%llu ownerSwitches=%llu\n",
            static_cast<unsigned long long>(total.execPlanOf),
            static_cast<unsigned long long>(total.execPlanCacheHits),
            static_cast<unsigned long long>(total.planOwnerSwitches));
    }
}

/// Where one operator call stands in the plan it runs in: `node` is the operator node the plan laid
/// the rows out for, and `frame` is the frame the call reads and writes.
///
/// The site holds no owner of the plan: the frame's own record holds it. A plan is a fact of a
/// graph version and the store that answers it collects its entries while the program runs, so a
/// plain reference taken before the call can outlive the entry it came from -- the call runs
/// arbitrary code (nested calls, a fault, the graph space reclaiming a version) and the rows are
/// applied after it returns. What keeps the answer to "which slot" alive is the share the version's
/// record keeps
/// (`FrameLayout::execPlanOwner`, filled once by `execPlanAtVersion`): the record is made with the
/// graph, freed in `~GCGraph` and a collection never moves it, so a site that borrows from it needs
/// no count of its own -- three words, a trivial destructor, no atomic on the hot path.
struct OperatorCallSite {
    const camel::runtime::ExecPlan &plan;
    camel::core::context::Frame &frame;
    camel::runtime::gc_node_ref_t node;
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

/// The site of a bytecode call: bytecode holds the instruction's destination slot where the node
/// form holds the node, and the plan's own table is the translation (`refNodeOfSlot`) -- one a back
/// end must not write for itself, or two of them would disagree about which position an instruction
/// is. A slot no operator makes answers `kInvalidNodeRef`, which is a position with no rows.
inline OperatorCallSite
siteOfSlot(camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t result) {
    const camel::runtime::ExecPlan &plan = planOf(frame);
    return OperatorCallSite{plan, frame, plan.refNodeOfSlot(result)};
}

/// The same site, for a caller that already holds the plan of the frame's version (`planOf`) and
/// does not want to ask the record again for it.
inline OperatorCallSite siteOfSlot(
    camel::core::context::Frame &frame, camel::runtime::gc_data_idx_t result,
    const camel::runtime::ExecPlan &plan) {
    return OperatorCallSite{plan, frame, plan.refNodeOfSlot(result)};
}

inline OperatorCallSite siteOfNode(
    camel::runtime::GCGraph *graph, camel::core::context::Frame &frame,
    camel::runtime::gc_node_ref_t node) {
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
    return OperatorCallSite{plan, frame, node};
}

/// The failure an input of the node carries, with the slot the node's own value is written in, or
/// nothing when no input carries one.
///
/// A failure is a value, and it stands in the slot of the value it is the failure of: `T!` is
/// `Tuple(2){value, null}` for a value and `Tuple(2){zero, Error*}` for a failure
/// (camel/core/rtdata/tagged.h). So the question "did this node's input fail" is asked of the slot
/// the input's producer wrote, and the type that says a slot may hold the failed form is the
/// producer's own declared type -- a slot of a type that has no failed form cannot hold one, and
/// is not read here.
///
/// A node whose input carries a failure does not run: it hands the failure on, into its own slot,
/// and its rows run as they would after any other value. That is what makes a failed call stop the
/// work that depended on it without the failure travelling as an exception through the stack.
///
/// The one exception is declared, not named: an operator written to see a failed input and decide
/// for it (`!!`, `case error`; `OperatorTable::declareHandlesFaults`) runs, because reading the
/// error arm is its work. The declaration is read only when a failure is found, so the path where
/// nothing failed holds no lock and no lookup.
inline std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>>
faultAmongInputs(const OperatorCallSite &site) {
    const camel::runtime::GCGraph *graph = site.plan.graph;
    if (graph == nullptr || site.node == camel::runtime::kInvalidNodeRef ||
        site.node >= site.plan.dataIndexByRef.size()) {
        return std::nullopt;
    }
    const auto failedInput = [&](std::span<const camel::runtime::gc_node_ref_t> inputs)
        -> std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>> {
        for (const camel::runtime::gc_node_ref_t input : inputs) {
            const camel::runtime::GCNode *producer = graph->node(input);
            if (producer == nullptr || input >= site.plan.dataIndexByRef.size()) {
                continue;
            }
            const camel::core::type::Type *type = producer->dataType();
            if (type == nullptr || type->code() != camel::core::type::TypeCode::Tuple ||
                !camel::core::type::tt::as_ptr<camel::core::type::TupleType>(type)->isFallible()) {
                continue;
            }
            const camel::runtime::gc_data_idx_t inputSlot = site.plan.dataIndexByRef[input];
            const slot_t value                            = site.frame.get<slot_t>(inputSlot);
            if (value != NullSlot && camel::core::rtdata::isErrorValue(value)) {
                // The first failed input in the order the node reads them is the one it hands on.
                return std::make_pair(site.plan.dataIndexByRef[site.node], value);
            }
        }
        return std::nullopt;
    };
    std::optional<std::pair<camel::runtime::gc_data_idx_t, slot_t>> found =
        failedInput(graph->normInputsOf(site.node));
    if (!found) {
        found = failedInput(graph->withInputsOf(site.node));
    }
    if (!found) {
        return std::nullopt;
    }
    const camel::runtime::GCNode *node = graph->node(site.node);
    if (node != nullptr && node->kind == camel::runtime::GCNodeKind::Oper) {
        const auto *body = graph->nodeBodyAs<camel::runtime::GCOperBody>(site.node);
        if (body != nullptr && camel::core::OperatorTable::instance().handlesFaults(body->oper)) {
            return std::nullopt;
        }
    }
    return found;
}

/// Runs `call`, then the rows the plan has at the call's position, and answers what the operator
/// produced. A back end that runs bytecode has not published the value into its slot yet (it does
/// so after this returns), so the value the callable answers is handed to the rows rather than read
/// back out of the frame. The rows run only when the call returns: a fault leaves the count where
/// the call left it, which is what every back end did before there was one place.
///
/// A node one of whose inputs carries a failure does not call at all: the failure is written into
/// the node's slot and its rows run for it (faultAmongInputs above), so the value that reaches the
/// work after it is the failure and not the work's answer.
///
/// Every node kind a back end runs as a node reaches its position through here except two: an
/// operator, which is `callOperator` above (the same function, named for the kind), and a LOOP
/// node, whose position is run once per round and whose rows are its exit's --
/// `applyRefEntriesForLoopExit`, reached from `loopEnd` by every back end.
template <typename Run> slot_t runNode(const OperatorCallSite &site, Run &&run) {
    if (const auto failed = faultAmongInputs(site); failed.has_value()) {
        site.frame.set(failed->first, failed->second);
        camel::runtime::applyRefEntriesForNode(site.plan, &site.frame, site.node, failed->second);
        return failed->second;
    }
    const slot_t produced = std::forward<Run>(run)();
    camel::runtime::applyRefEntriesForNode(site.plan, &site.frame, site.node, produced);
    return produced;
}

/// Runs `call`, then the rows the plan has at the call's position, and answers what the operator
/// produced. The operator kind's name for `runNode`: it is the kind that reaches its position by
/// calling an operator.
template <typename Call> slot_t callOperator(const OperatorCallSite &site, Call &&call) {
    return runNode(site, std::forward<Call>(call));
}

} // namespace camel::execute
