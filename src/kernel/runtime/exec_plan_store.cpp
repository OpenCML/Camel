// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A plan, asked from the fact store -- read where the store lives, not where the kind is
 * registered.
 *
 * `std.execPlan` is the fact of the module that reads a plan, so the module registers the kind and
 * computes it (src/stdlib/std/exec/exec_plan.cpp, `buildExecPlan`); the store that keeps the answer
 * and the graph that asks for it are the kernel's. What crosses between them is one value: the id
 * the module installed (camel/runtime/exec_plan_store.h). Everything else a reader needs -- the
 * kind's lookup, the graph's fact store, the version's record of a borrowed plan -- was already
 * here, which is why these definitions are here and not in the module.
 *
 * A graph asking for its plan therefore names no module: `GCGraph::execPlan` (graph.cpp) and the
 * call sites in camel/execute ask `execPlanOf` and `execPlanAtVersion`, the kernel answers, and the
 * module is named only in the error a tree without it gets.
 */

#include "camel/runtime/exec_plan_store.h"
#include "camel/core/context/frame.h"
#include "camel/core/context/unreturned_copies.h"
#include "camel/core/frame_layout.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/counters.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/program.h"
#include "camel/runtime/storage_reuse.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace camel::runtime {
namespace {

/// Where `std::exec` leaves the id of the kind. A function-local static, so the first installation
/// and the first read may come in either order: the slot has no initialization of its own to lose a
/// race with the module's static initializers.
std::atomic<facts::KindId> &installedExecPlanKind() {
    static std::atomic<facts::KindId> kind{facts::kNoKind};
    return kind;
}

/// Where a test leaves the observer of a plan's publication (exec_plan.h,
/// `setExecPlanPublishObserverForTest`). A function-local static like the one above: the setter
/// may run before any plan is filled, and a path with no test in it reads one null.
std::atomic<ExecPlanPublishObserver> &execPlanPublishObserverCell() {
    static std::atomic<ExecPlanPublishObserver> observer{nullptr};
    return observer;
}

} // namespace

void setExecPlanKind(facts::KindId kind) {
    installedExecPlanKind().store(kind, std::memory_order_release);
}

void setExecPlanPublishObserverForTest(ExecPlanPublishObserver observer) {
    execPlanPublishObserverCell().store(observer, std::memory_order_release);
}

facts::KindId execPlanKind() {
    // One load on the path a back end takes on every call: the installation is a store made while
    // the program loads, so nothing here looks the key up or caches a lookup.
    return installedExecPlanKind().load(std::memory_order_acquire);
}

std::shared_ptr<const ExecPlan> execPlanOf(const GCGraph &graph) {
    if constexpr (camel::profile::kProfile) {
        ++camel::profile::counters::thread().planFactsAsked;
    }
    const facts::KindId kind = execPlanKind();
    if (kind == facts::kNoKind) {
        throw std::logic_error(
            "no such fact kind 'std.execPlan': the module that registers the execution plan "
            "(std::exec) is not loaded, so there is no plan to read and none is computed here");
    }
    facts::Store *store = facts::storeHolding(graph);
    if (store == nullptr) [[unlikely]] {
        throw std::logic_error(
            "no fact store holds graph '" + graph.name() +
            "': nothing recorded its execution plan, and none is computed here");
    }
    const facts::Anchor anchor{&graph, facts::kWholeGraph};
    std::shared_ptr<const void> plan =
        store->obtainValue(kind, std::span<const facts::Anchor>(&anchor, 1));
    if (!plan) [[unlikely]] {
        throw std::logic_error("Graph '" + graph.name() + "' has no execution plan.");
    }
    return std::static_pointer_cast<const ExecPlan>(plan);
}

const ExecPlan &execPlanAtVersion(const FrameLayout &layout, bool *asked) {
    if (asked != nullptr) {
        *asked = false;
    }
    // Two loads on the steady path: the record's borrow, already filled, and the environment-table
    // generation it was read under. A by-name call's target is a table entry a commit replaces;
    // when the generation moves, the plan this version borrowed names a callee the tables no
    // longer bind to, so the fact is asked for again and the new share replaces the borrow. The
    // old share is kept in `execPlanRetired` rather than released under a reader that may have
    // loaded it a moment earlier.
    const std::uint64_t epoch = environmentTableEpoch();
    const void *borrowed      = layout.execPlan.load(std::memory_order_acquire);
    const bool current =
        borrowed != nullptr && layout.execPlanEpoch.load(std::memory_order_acquire) == epoch;
    if (!current) [[unlikely]] {
        static std::mutex filling;
        std::lock_guard<std::mutex> guard(filling);
        borrowed = layout.execPlan.load(std::memory_order_acquire);
        if (borrowed == nullptr || layout.execPlanEpoch.load(std::memory_order_acquire) != epoch) {
            GCGraph *graph = layout.graph;
            if (graph == nullptr) [[unlikely]] {
                throw std::logic_error(
                    "a frame asked for its version's plan before the version named its graph");
            }
            std::shared_ptr<const ExecPlan> owner = execPlanOf(*graph);
            // The share is taken under this lock and nobody reads it outside it: a call site asks
            // this record whether its plan is there by reading `execPlan` below, which is published
            // after this line with a release store and is only ever read. That is why the share
            // needs no atomic of its own -- a `shared_ptr` copied here while another thread read it
            // would be a race, and `std::prl` runs these calls on several threads. A previous share
            // is moved to `execPlanRetired` before the borrow moves, so that a reader which loaded
            // the old borrow keeps a live plan until this version dies.
            if (layout.execPlanOwner) {
                layout.execPlanRetired.push_back(std::move(layout.execPlanOwner));
            }
            layout.execPlanOwner = owner;
            borrowed             = owner.get();
            layout.execPlanEpoch.store(epoch, std::memory_order_relaxed);
            if (const ExecPlanPublishObserver observer =
                    execPlanPublishObserverCell().load(std::memory_order_acquire);
                observer != nullptr) {
                observer();
            }
            layout.execPlan.store(borrowed, std::memory_order_release);
            if (asked != nullptr) {
                *asked = true;
            }
        }
    }
    // The cast the record's `const void` borrow is for: `execPlanAtVersion` is the only code that
    // fills the field, it fills it with an `ExecPlan`, and it is the reason frame_layout.h can name
    // the plan only as `const void` (that header cannot include this one).
    return *static_cast<const ExecPlan *>(borrowed);
}

std::optional<StorageReuse> ExecPlan::storageReuseOf(gc_node_ref_t ref) const {
    const size_t index = ref < topoIndexByRef.size() ? topoIndexByRef[ref] : kNotInPlan;
    if (index == kNotInPlan || index >= storageReuseAt.size()) {
        return std::nullopt;
    }
    return storageReuseAt[index];
}

size_t ExecPlan::storageReuseCount(StorageReuse decision) const {
    return static_cast<size_t>(std::count(storageReuseAt.begin(), storageReuseAt.end(), decision));
}

std::string ExecPlan::operatorUriFor(gc_node_ref_t ref) const {
    const GCNode *face = graph != nullptr ? graph->node(ref) : nullptr;
    const bool unnamed = face != nullptr &&
                         graph->view().kindOf(ref) == camel::graph::NodeKind::Oper &&
                         face->hasPayload() &&
                         (graph->nodeBodyAs<GCOperBody>(ref)->oper == camel::core::kNoOper ||
                          graph->nodeBodyAs<GCOperBody>(ref)->oper >=
                              camel::core::OperatorTable::instance().size() ||
                          graph->nodeBodyAs<GCOperBody>(ref)->uri().data() == nullptr);
    if (face == nullptr || graph->view().kindOf(ref) != camel::graph::NodeKind::Oper ||
        !face->hasPayload() || unnamed) {
        // The plan names the operator of an OPER node, and a node that has none has no URI to
        // give: answering an empty one, or reading a payload that is not there, would run
        // something nobody wrote. It is a fault of whatever built the graph, said with the graph
        // and the node so that it can be found.
        throw std::runtime_error(
            std::format(
                "execution plan: node {} of graph '{}' is asked for the operator it names, and it "
                "is {}",
                ref,
                graph != nullptr ? graph->name() : std::string("?"),
                face == nullptr                  ? std::string("not a node of the graph")
                : face->kind != GCNodeKind::Oper ? std::format(
                                                       "a node of kind {}, not an operator",
                                                       static_cast<int>(face->kind))
                : unnamed                        ? std::format(
                                                       "an operator node that names no operator (operator id {})",
                                                       graph->nodeBodyAs<GCOperBody>(ref)->oper)
                          : std::string("an operator node with no payload")));
    }
    const auto *body                                = graph->nodeBodyAs<GCOperBody>(ref);
    const std::string_view declared                 = body->uri();
    const auto &table                               = camel::core::OperatorTable::instance();
    const std::optional<StorageReuse> decidedInPlan = storageReuseOf(ref);
#ifndef NDEBUG
    if (!decidedInPlan.has_value()) {
        // A node the plan has no entry for is a graph the plan does not cover; a debug build says
        // so instead of running a form nobody decided. The line carries what separates the two
        // shapes of that fault: how many plans this process built and for which graph. Zero builds
        // means the plan was never made for the graph being run; a build for another graph means
        // the run is reading a plan keyed on the wrong graph object.
        const PlanBuildReport built = planBuildReport();
        throw std::runtime_error(
            std::format(
                "execution plan: graph '{}' node {} has no entry in this plan (the plan holds {} "
                "node(s); {} plan(s) built in this process, the last for graph '{}'). A back end "
                "was about to run a node the plan never saw, and with no entry it would run the "
                "form the node names and be read as a copying decision.",
                graph->name(),
                ref,
                topo.size(),
                built.count,
                built.graph));
    }
#endif
    const StorageReuse decided = decidedInPlan.value_or(StorageReuse::None);
    // The two forms an update has, and the two swaps:
    //
    //   * an *in-place* form runs itself, which asks the array at run time
    //     (Array::writableInPlace). The plan answers Copy only where it proved the storage must
    //     not be reused, and then the plain (copying) form runs instead.
    //   * the *copying* form of the same operator runs the in-place form only where the plan
    //     handed it the value it was given -- the decision is a proof that the value has no other
    //     reader ( `planStorageReuse`). With no decision (StorageReuse::None) it runs
    //     the URI it names and allocates, which is the safe answer and what the reading calls
    //     `copied`: swapping on "not Copy" would make every undecided append and sort write in
    //     place, and the reading would still say `copied` -- the two would disagree about the same
    //     node, which is how a measured reading and a run can stop describing one table.
    if (const auto plain = table.plainForm(declared); plain.has_value()) {
        return decided == StorageReuse::Copy ? std::string(*plain) : std::string(declared);
    }
    if (const auto form = table.inPlaceForm(declared); form.has_value()) {
        return decided == StorageReuse::Input || decided == StorageReuse::ByArrayCount
                   ? *form
                   : std::string(declared);
    }
    return std::string(declared);
}

namespace {

/// How many plans this process built, and the graph the last one was built for. A debug build
/// prints it beside "this node has no entry in the plan", so the two shapes of that fault can be
/// told apart without a second reading: zero builds means the plan being run was never made for
/// the graph being run, and a build for another graph means the run is reading a plan keyed on
/// the wrong graph object. Nothing in a release build reads it, and no plan holds it.
std::atomic<uint64_t> gPlansBuilt{0};
std::mutex gPlanBuildMutex;
std::string gLastPlanGraph;

} // namespace

std::string recordPlanBuilt(const GCGraph &graph) {
    const std::lock_guard<std::mutex> guard(gPlanBuildMutex);
    gPlansBuilt.fetch_add(1, std::memory_order_relaxed);
    gLastPlanGraph = graph.name();
    return gLastPlanGraph;
}

PlanBuildReport planBuildReport() {
    const std::lock_guard<std::mutex> guard(gPlanBuildMutex);
    PlanBuildReport report;
    report.count = gPlansBuilt.load(std::memory_order_relaxed);
    report.graph = gLastPlanGraph.empty() ? std::string("(none)") : gLastPlanGraph;
    return report;
}

} // namespace camel::runtime

namespace camel::core::context {

/// The slots a frame still holds when it leaves before the plan's last-use rows ran. The plan names
/// them (`frameHeldSlots`), says whether each slot's own reference is the producing reference
/// (`frameHeldBase`) or a copy another owner holds, and how many prefetched copies the
/// frame's leave-unreturned-copy tail still counts for that slot. The number of references to give
/// back is `base + copies`: a frame that reached its own normal end and keeps the value leaves one
/// transferred reference and gives back the rest (`base + copies - 1`); a fault or an abandoned
/// activation gives all of them back and empties the slot. A slot a final give-back already emptied
/// has no value to give back, so its count is cleared and it is skipped. The plan is attached to
/// every frame that can be running, by its acquisition or by the walk that entered it; only a frame
/// whose layout cannot run (no graph, or a graph with several writings) has none, and that frame
/// holds nothing this step knows about. Defining this here rather than in frame.cpp keeps the
/// plan's types out of the core layer.
void Frame::releaseHeldCounts(bool normalEnd) noexcept {
    if (!holdsCounts() || layout_ == nullptr || dynamicAreaType_ == nullptr ||
        layout_->execPlan.load(std::memory_order_acquire) == nullptr) {
        return;
    }
    const camel::runtime::ExecPlan &plan = camel::runtime::execPlanAtVersion(*layout_);
    const auto heldSlots                 = plan.frameHeldSlots();
    const auto heldKept                  = plan.frameHeldKept();
    const auto heldBase                  = plan.frameHeldBase();
    const size_t slots                   = dynamicAreaType_->size();
    for (size_t held = 0; held < heldSlots.size(); ++held) {
        const camel::runtime::gc_data_idx_t slot = heldSlots[held];
        if (slot <= 0 || static_cast<size_t>(slot) >= slots) {
            continue;
        }
        const uint32_t copies =
            camel::core::context::takeUnreturnedCopies(*this, static_cast<data_idx_t>(slot));
        const size_t slotIndex  = static_cast<size_t>(slot);
        const slot_t value      = dynamicArea_[slotIndex];
        if (value == ::NullSlot || value == ::DeadSlot ||
            value == camel::core::mm::kDebugUninitializedSlot) {
            dynamicArea_[slotIndex] = ::NullSlot;
            continue;
        }
        auto *object         = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
        const bool borrowed  = slotIsBorrowed(slot);
        const bool loopOwned = loopOwnsBase(object);
        const uint32_t base =
            held < heldBase.size() && heldBase[held] != 0 && !borrowed && !loopOwned ? 1u : 0u;
        const uint32_t total    = base + copies;
        const bool keepOnNormal = normalEnd && held < heldKept.size() && heldKept[held] != 0;
        if (keepOnNormal) {
            // The caller takes the one reference the slot holds over; the rest of what the frame
            // still counted comes back. A producing value's base is that one reference; a further
            // holder's own reference is among its copies. When the loop-owned base is the one
            // transferred, the loop's registration ends here and the frame-end release skips it.
            const bool baseKeptHere      = held < heldBase.size() && heldBase[held] != 0;
            const bool transferOwnedBase = loopOwned && baseKeptHere;
            if (transferOwnedBase) {
                removeLoopOwnedBase(object);
            }
            const uint32_t giveBacks = transferOwnedBase ? total : (total > 0 ? total - 1 : 0);
            if (object != nullptr) {
                for (uint32_t i = 0; i < giveBacks; ++i) {
                    camel::core::rtdata::giveBackTracedCount(object);
                }
            }
            continue;
        }
        dynamicArea_[slotIndex] = ::NullSlot;
        if (object != nullptr) {
            for (uint32_t i = 0; i < total; ++i) {
                camel::core::rtdata::giveBackTracedCount(object);
            }
        }
    }
    // A loop that delivers its rounds keeps its final state base until the frame that ran its
    // rounds ends; the held slots above did not release it while registered. Give back what is
    // still registered now, once per current state, whether the loop reached its end or a fault
    // abandoned it.
    if (uint32_t *count = loopOwnedCountBase(); count != nullptr && *count != 0) {
        for (uint32_t i = 0; i < *count; ++i) {
            auto *object = loopOwnedBasesBase()[i];
            if (object == nullptr) {
                continue;
            }
            camel::core::rtdata::giveBackTracedCount(object);
            // Two loops may name the same state object; it has one base, so it comes back once.
            for (uint32_t j = i + 1; j < *count; ++j) {
                if (loopOwnedBasesBase()[j] == object) {
                    loopOwnedBasesBase()[j] = nullptr;
                }
            }
            loopOwnedBasesBase()[i] = nullptr;
        }
        *count = 0;
    }
    // An indirect tail call releases the caller's function value before the target frame runs.
    // The target frame took one reference for each counted capture in its closure ports before
    // that release; these are not the plan's held slots, so they come back here. A capture the
    // graph returns has already taken its own reference at the return.
    if (ownsClosureCaptures()) {
        clearClosureCapturesOwnedInFrame();
        camel::runtime::GCGraph *closureGraph = graph();
        if (closureGraph != nullptr && !plan.refBorrowedAt.empty()) {
            for (const camel::runtime::gc_node_ref_t nodeRef : closureGraph->closureNodes()) {
                if (nodeRef >= plan.refBorrowedAt.size() || plan.refBorrowedAt[nodeRef] == 0) {
                    continue;
                }
                const camel::runtime::GCNode *record = closureGraph->node(nodeRef);
                if (record == nullptr) {
                    continue;
                }
                const camel::runtime::gc_data_idx_t slot = record->dataIndex;
                if (slot <= 0 || static_cast<size_t>(slot) >= slots) {
                    continue;
                }
                const size_t slotIndex = static_cast<size_t>(slot);
                const slot_t value     = dynamicArea_[slotIndex];
                if (value == ::NullSlot || value == ::DeadSlot ||
                    value == camel::core::mm::kDebugUninitializedSlot) {
                    dynamicArea_[slotIndex] = ::NullSlot;
                    continue;
                }
                dynamicArea_[slotIndex] = ::NullSlot;
                auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
                if (object != nullptr) {
                    camel::core::rtdata::giveBackTracedCount(object);
                }
            }
        }
    }
    // An activation that ends anywhere but its own end holds nothing the program keeps, and what
    // is left in its other slots is a reference it never counted: a merge's slot holds the value
    // an arm answered, handed on by the PICK without a reference of its own, and the rows that
    // would have carried it on past the cut `!normalEnd` names did not run. The frame is still an
    // active root while it waits for the walk to end or for the pool to hand it to a callee, so a
    // slot left standing would keep a value reachable whose reference the release above just put
    // back -- `--gc-check counts` reported exactly those boxes as premature. The slots the normal
    // end keeps are the ones the caller takes over, and those stay.
    if (!normalEnd && dynamicAreaType_->refCount() != 0) {
        const size_t *traced = dynamicAreaType_->refs();
        for (size_t i = 0; i < dynamicAreaType_->refCount(); ++i) {
            dynamicArea_[traced[i]] = ::NullSlot;
        }
    }
}

/// The frames an activation unwinds, from the top down: those at and above `first`
/// (`FramePool::foreachUnwinding`). Defined here rather than in frame.h so that the walk over the
/// pool and the list it fills stay out of the native frame of every activation that can be in the
/// middle of a fault: `NodeVMSchedPass::call` and the fast VM's entry both call it from a catch,
/// and a recursive interpreter's native stack holds one such frame per level, which a raised
/// recursion limit (`--max-recursion-depth`, `--native-stack-guard off`) sizes tightly.
void FramePool::releaseFrom(Frame *first) {
    if (first == nullptr) {
        return;
    }
    const auto *from = reinterpret_cast<const std::byte *>(first);
    if (from < base_ || from > top_) {
        return;
    }
    std::vector<Frame *> active;
    forEachActiveFrame([&](Frame *one) { active.push_back(one); });
    for (auto it = active.rbegin(); it != active.rend(); ++it) {
        Frame *one = *it;
        if (!isActive(one)) {
            continue;
        }
        const auto *at = reinterpret_cast<const std::byte *>(one);
        if (at < from) {
            break;
        }
        one->releaseHeldCounts();
        release(one);
    }
}

/// A new value comes to a slot that held an old one. The frame's count for the old value -- the
/// producing reference it took (the slot the plan names with `frameHeldBase`, unless the value is
/// borrowed or the loop owns its base) and the copies its Retain rows took and its give-back rows
/// have not returned -- is the old value's, not the new one's, and comes back here. A slot's old
/// value that is replaced after its last-use rows ran has nothing left to give back (its base row
/// emptied the slot, or its tail is empty); what this answers is the value a loop's round rewrites
/// before those rows ran: an EACH's round result and a loop's state component. Without it each
/// round's Retain copies stayed on the slot and the frame's end gave them all to the value the slot
/// held at the end, the last round's, while the earlier rounds' values kept a reference each.
void Frame::settleReplacedCountedValue(size_t index, slot_t oldValue, slot_t newValue) noexcept {
    if (!holdsCounts() || layout_ == nullptr || dynamicAreaType_ == nullptr ||
        layout_->execPlan.load(std::memory_order_acquire) == nullptr) {
        return;
    }
    // A row's final give-back empties the slot; emptying is not a new value replacing the old, and
    // the row has already returned what it returned. Only a real value coming to the slot counts.
    if (newValue == ::NullSlot || newValue == ::DeadSlot ||
        newValue == camel::core::mm::kDebugUninitializedSlot || oldValue == newValue ||
        oldValue == ::NullSlot || oldValue == ::DeadSlot ||
        oldValue == camel::core::mm::kDebugUninitializedSlot) {
        return;
    }
    if (!camel::runtime::isCountedType(dynamicAreaType_->typeAt(index))) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(oldValue);
    if (object == nullptr) {
        return;
    }
    const camel::runtime::ExecPlan &plan     = camel::runtime::execPlanAtVersion(*layout_);
    const auto heldSlots                     = plan.frameHeldSlots();
    const auto heldBase                      = plan.frameHeldBase();
    const camel::runtime::gc_data_idx_t slot = static_cast<camel::runtime::gc_data_idx_t>(index);
    uint32_t base                            = 0;
    for (size_t held = 0; held < heldSlots.size() && held < heldBase.size(); ++held) {
        if (heldSlots[held] == slot) {
            base = heldBase[held] != 0 && !slotIsBorrowed(slot) && !loopOwnsBase(object) ? 1u : 0u;
            break;
        }
    }
    const uint32_t copies =
        camel::core::context::takeUnreturnedCopies(*this, static_cast<data_idx_t>(slot));
    for (uint32_t i = 0, total = base + copies; i < total; ++i) {
        camel::core::rtdata::giveBackTracedCount(object);
    }
}

/// A loop the frame has not entered has no `loopBegin` to write its round slot and no `loopEnd` to
/// write -1 when it stops: the slot would hold whatever the frame memory held before. The open-loop
/// cleanup reads every loop's round slot when an activation leaves, so an unentered loop must read
/// as stopped from the start. A frame is acquired before the walk that runs it publishes the
/// version's plan, so the plan is attached here when the layout can run: the acquisition path must
/// not wait for the walk to do it. The plan's compute is a fact of the graph (its own state and the
/// program's callees; it reads no frame and asks for no other plan), the store keeps it once for
/// the graph, and a layout that cannot run -- no graph, or a graph with several writings -- gets no
/// plan here, as before. Any other refusal of the store is the walk's to report and is reported
/// where the walk is: it rises out of the acquisition nothing here swallows, and the pass that
/// acquired the frame for the walk is the one that reports it. Defined here rather than in
/// frame.cpp because the plan's types live in the runtime layer.
void Frame::initializeLoopRounds() {
    clearClosureCapturesOwnedInFrame();
    if (layout_ == nullptr) {
        return;
    }
    if (layout_->execPlan.load(std::memory_order_acquire) == nullptr) {
        camel::runtime::GCGraph *graph = layout_->graph;
        if (graph == nullptr || !graph->executable() ||
            camel::runtime::execPlanKind() == camel::facts::kNoKind) {
            return;
        }
        (void)camel::runtime::execPlanAtVersion(*layout_);
    }
    const camel::runtime::ExecPlan &plan = camel::runtime::execPlanAtVersion(*layout_);
    for (const camel::runtime::ExecLoop &loop : plan.loops) {
        if (loop.roundSlot != 0) {
            set(loop.roundSlot, camel::core::rtdata::toSlot(int64_t{-1}));
        }
    }
}

} // namespace camel::core::context