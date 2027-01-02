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
    // Two loads on the steady path: the environment-table generation and the version's plan
    // record, which holds the plan and the generation it was read under. A by-name call's target
    // is a table entry a commit replaces; when the generation moves, the record's plan was read
    // under an earlier generation, so the fact is asked for again and a new record replaces the
    // version's. The record a reader loaded is its answer for the whole ask: the plan and the
    // generation come from one publication and cannot be combined across two.
    const std::uint64_t epoch         = environmentTableEpoch();
    const FrameExecPlanRecord *record = layout.execPlan.load(std::memory_order_acquire);
    if (record == nullptr || record->epoch != epoch) [[unlikely]] {
        std::lock_guard<std::mutex> guard(layout.execPlanFillMutex);
        record = layout.execPlan.load(std::memory_order_acquire);
        if (record == nullptr || record->epoch != epoch) {
            GCGraph *graph = layout.graph;
            if (graph == nullptr) [[unlikely]] {
                throw std::logic_error(
                    "a frame asked for its version's plan before the version named its graph");
            }
            std::shared_ptr<const ExecPlan> owner = execPlanOf(*graph);
            // The record carries the fact store's share and the generation the plan was read
            // under, and the release store below publishes both. A previous record stays in
            // `execPlanRecords` until the version dies, so a reader that loaded it just before
            // this publication keeps a live plan. The fill lock is the version's own, the way the
            // state's fill lock is (`frame_layout.h`): one version's fill never waits on another's.
            auto next                            = std::make_unique<FrameExecPlanRecord>();
            next->owner                          = std::move(owner);
            next->epoch                          = epoch;
            const FrameExecPlanRecord *published = next.get();
            layout.execPlanRecords.push_back(std::move(next));
            if (const ExecPlanPublishObserver observer =
                    execPlanPublishObserverCell().load(std::memory_order_acquire);
                observer != nullptr) {
                observer();
            }
            layout.execPlan.store(published, std::memory_order_release);
            record = published;
            if (asked != nullptr) {
                *asked = true;
            }
        }
    }
    // The cast the record's `const void` share is for: `execPlanAtVersion` is the only code that
    // fills it, it fills it with an `ExecPlan`, and it is the reason frame_layout.h can name the
    // plan only as `const void` (that header cannot include this one).
    return *static_cast<const ExecPlan *>(record->owner.get());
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

/// The slots a frame still holds when it leaves: every counted slot that holds a value gives that
/// reference back and empties the slot. The rows leave every slot empty on the path that reaches
/// the frame's end, so the sweep finds nothing there; it is the release of an activation that left
/// early -- a fault, or a frame handed on to another graph -- and of a frame the pool reuses. No
/// position, path or plan is asked: a full counted slot is one holder of one reference the frame
/// owns (a slot is one holder; a container's members hold their own references), so the sweep is
/// one give-back per full counted slot.
void Frame::releaseHeldCounts(bool normalEnd) noexcept {
    (void)normalEnd;
    if (!holdsCounts() || layout_ == nullptr || dynamicAreaType_ == nullptr) {
        return;
    }
    const size_t slots = dynamicAreaType_->size();
    // An indirect tail call retains the counted closure captures while it stages the arguments,
    // so the values are still counted when the source frame goes; the target frame takes its own
    // references for the capture ports with its other formals. That staged hold comes back here,
    // apart from the slot's own reference, which the sweep below returns.
    if (ownsClosureCaptures()) {
        clearClosureCapturesOwnedInFrame();
        if (camel::runtime::GCGraph *closureGraph = graph(); closureGraph != nullptr) {
            for (const camel::runtime::gc_node_ref_t nodeRef : closureGraph->closureNodes()) {
                const camel::runtime::GCNode *record = closureGraph->node(nodeRef);
                if (record == nullptr || !camel::runtime::isCountedType(record->dataType())) {
                    continue;
                }
                const camel::runtime::gc_data_idx_t slot = record->dataIndex;
                if (slot <= 0 || static_cast<size_t>(slot) >= slots) {
                    continue;
                }
                const slot_t value = dynamicArea_[static_cast<size_t>(slot)];
                if (value == ::NullSlot || value == ::DeadSlot ||
                    value == camel::core::mm::kDebugUninitializedSlot) {
                    continue;
                }
                auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
                if (object != nullptr) {
                    camel::core::rtdata::giveBackTracedCount(object);
                }
            }
        }
    }
    for (size_t index = 0; index < slots; ++index) {
        const slot_t value = dynamicArea_[index];
        if (value == ::NullSlot || value == ::DeadSlot ||
            value == camel::core::mm::kDebugUninitializedSlot) {
            dynamicArea_[index] = ::NullSlot;
            continue;
        }
        if (!camel::runtime::isCountedType(dynamicAreaType_->typeAt(index))) {
            continue;
        }
        dynamicArea_[index] = ::NullSlot;
        auto *object        = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
        if (object != nullptr) {
            camel::core::rtdata::giveBackTracedCount(object);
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

/// A new value comes to a slot that held an old one: the slot is one holder, so the reference it
/// owns for the old value comes back here before the new value is stored. The rows empty a slot
/// before the next write on every path that runs them; this give-back is for a write that lands on
/// a slot a blocked node left full (its rows did not run) -- the old value would otherwise stay
/// counted by the slot for good. A view is not a counted value, and a slot of no counted type
/// holds no reference of the frame's to give back.
void Frame::releaseReplacedCountedValue(size_t index, slot_t oldValue) noexcept {
    if (!holdsCounts() || dynamicAreaType_ == nullptr) {
        return;
    }
    if (oldValue == ::NullSlot || oldValue == ::DeadSlot ||
        oldValue == camel::core::mm::kDebugUninitializedSlot) {
        return;
    }
    if (!camel::runtime::isCountedType(dynamicAreaType_->typeAt(index))) {
        return;
    }
    const bool isView = camel::core::rtdata::isViewPointer(
        reinterpret_cast<void *>(static_cast<uintptr_t>(oldValue)));
    if (isView) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(oldValue);
    if (object == nullptr) {
        return;
    }
    camel::core::rtdata::giveBackTracedCount(object);
}

/// Moves one slot's value to another without counting it: the word and the unreturned copies
/// travel, the target slot's old value is settled the way a write settles it, and the source slot
/// is emptied without a settle. The reference the source slot held is the target's now, so the move
/// is neither a retain nor a give-back.
void Frame::moveSlot(data_idx_t from, data_idx_t to) noexcept {
    if (from == to || !hasDynamicSlot(from) || !hasDynamicSlot(to)) {
        return;
    }
    const size_t fromIndex = static_cast<size_t>(from);
    const size_t toIndex   = static_cast<size_t>(to);
    const slot_t value     = dynamicArea_[fromIndex];
    const uint32_t copies  = camel::core::context::takeUnreturnedCopies(*this, from);
    (void)camel::core::context::takeUnreturnedCopies(*this, to);
    // The target's old value settles whatever it holds: a move lands on a slot the rows left
    // empty, and a slot that already holds a value has one holder's reference to give back.
    releaseReplacedCountedValue(toIndex, dynamicArea_[toIndex]);
    dynamicArea_[toIndex] = value;
    if (copies != 0) {
        camel::core::context::retainUnreturnedCopies(*this, to, copies);
    }
    dynamicArea_[fromIndex] = ::NullSlot;
}

/// The same move across frames: the source slot's word and unreturned copies land in this frame's
/// slot, this frame's slot settles its own old value, and the source slot is emptied without a
/// settle.
void Frame::moveSlotFrom(Frame &source, data_idx_t from, data_idx_t to) noexcept {
    if (&source == this) {
        moveSlot(from, to);
        return;
    }
    if (!source.hasDynamicSlot(from) || !hasDynamicSlot(to)) {
        return;
    }
    const size_t fromIndex = static_cast<size_t>(from);
    const size_t toIndex   = static_cast<size_t>(to);
    const slot_t value     = source.dynamicArea_[fromIndex];
    const uint32_t copies  = camel::core::context::takeUnreturnedCopies(source, from);
    (void)camel::core::context::takeUnreturnedCopies(*this, to);
    releaseReplacedCountedValue(toIndex, dynamicArea_[toIndex]);
    dynamicArea_[toIndex] = value;
    if (copies != 0) {
        camel::core::context::retainUnreturnedCopies(*this, to, copies);
    }
    source.dynamicArea_[fromIndex] = ::NullSlot;
}

/// A graph's Return row answers its result with the word its slot holds: the slot is emptied
/// without a settle, so the reference the frame owned for it travels with the word to the caller's
/// result slot, whose write settles the old value there. The frame's release finds the slot empty
/// and gives no reference back. Defined beside the moves for the same layer reason.
slot_t Frame::takeSlot(data_idx_t from) noexcept {
    if (!hasDynamicSlot(from)) {
        return ::NullSlot;
    }
    const size_t index  = static_cast<size_t>(from);
    const slot_t value  = dynamicArea_[index];
    dynamicArea_[index] = ::NullSlot;
    return value;
}

/// A loop the frame has not entered has no `loopBegin` to write its round slot and no `loopEnd` to
/// write -1 when it stops: the slot would hold whatever the frame memory held before. A loop's
/// round count is read from its round slot when the loop ends, so an unentered loop must read as
/// stopped from the start. A frame is acquired before the walk that runs it publishes the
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
