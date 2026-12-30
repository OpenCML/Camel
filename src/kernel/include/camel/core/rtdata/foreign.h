// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "base.h"
#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/rt/make.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

// Foreign resources are represented by ordinary GC-managed wrapper objects. The wrapper
// participates in tracing and relocation; the native resource behind the control block follows
// explicit dispose/finalize and reference-counted ownership rules.

namespace camel::core::rtdata {

struct ForeignResourceStats {
    uint64_t createdControlBlocks = 0;
    /// The blocks whose kind is the core's reference handle (`RefType::resourceHandleName()`): the
    /// boxes a count reclaims. `createdControlBlocks` counts every foreign block, a python object
    /// and a file handle included, so it cannot be compared against a plan's count of values.
    uint64_t createdCountedBlocks  = 0;
    uint64_t disposedResources     = 0;
    uint64_t finalizedWrappers     = 0;
    uint64_t releasedControlBlocks = 0;
    uint64_t liveControlBlocks     = 0;
    uint64_t createdRootedHandles  = 0;
    uint64_t createdPinnedHandles  = 0;
    uint64_t activeRootedHandles   = 0;
    uint64_t activePinnedHandles   = 0;
};

struct ForeignResourceDescriptor {
    using Deleter = std::function<void(void *)>;
    using Cloner  = std::function<void *(void *)>;
    using Tracer =
        std::function<void(void *, const Object::RefRelocator &, const camel::core::type::Type *)>;

    std::string kind;
    Deleter deleter;
    Cloner clone;
    Tracer trace;

    bool containsCamelReferences = false;
    bool finalizable             = true;
    bool movable                 = true;
    bool pinned                  = false;
    /// The module that owns the type declares that a count reclaims its resources:
    /// `retainCountNow`/`giveBackCountNow` (below) apply to a block only when its descriptor says
    /// so, and the anchor counts only these blocks. Declared by the type's owner and by nothing
    /// else -- the kind string is a name for diagnostics and is not an identity the count reads
    /// (recognizing a handle by comparing `kind` would make a module's own name a fact of the
    /// runtime).
    bool counted = false;
};

class ForeignResourceControlBlock final {
  public:
    ForeignResourceControlBlock(ForeignResourceDescriptor descriptor, void *resource);

    ForeignResourceControlBlock(const ForeignResourceControlBlock &)            = delete;
    ForeignResourceControlBlock &operator=(const ForeignResourceControlBlock &) = delete;
    ~ForeignResourceControlBlock()                                              = default;

    /// The plan's count: another holder of the value. Only a descriptor that declares `counted`
    /// uses it; a `Ref` box is its own kind now.
    void retainHolder() noexcept;
    /// Gives one holder back; zero disposes the resource. The value itself stays until the
    /// collector finds it dead (or the exit sweep runs), because the object is the value.
    bool releaseCountNow() noexcept;
    void dispose() noexcept;

    /// Detaches the payload when the collector finalizes the object: the object's memory is
    /// about to be freed, so a deferred release owns the descriptor and the resource from here.
    bool detach(ForeignResourceDescriptor &descriptor, void *&resource) noexcept;

    void *resource();
    const void *resource() const;
    bool disposed() const noexcept { return disposed_.load(std::memory_order_acquire); }
    uint64_t debugId() const noexcept { return debugId_; }
    bool countedOut() const noexcept { return countedOut_.load(std::memory_order_acquire); }
    /// The count released this block's resource and the wrapper that names it has not been
    /// finalized yet: the lifetime is over, only the collector's notification is missing. The
    /// exit sweep marks it (see finishReleasedLifetimesAtExit) and the wrapper's finalizer
    /// consumes the mark instead of counting the same lifetime a second time.
    bool markFinishedAtExit() noexcept {
        bool expected = false;
        return finishedAtExit_.compare_exchange_strong(expected, true, std::memory_order_acq_rel);
    }
    bool takeFinishedAtExit() noexcept {
        bool expected = true;
        return finishedAtExit_.compare_exchange_strong(expected, false, std::memory_order_acq_rel);
    }
    std::string_view kind() const noexcept { return descriptor_.kind; }
    const ForeignResourceDescriptor &descriptor() const noexcept { return descriptor_; }

    void trace(const Object::RefRelocator &relocate, const camel::core::type::Type *typeInfo);

  private:
    ForeignResourceDescriptor descriptor_;
    void *resource_   = nullptr;
    uint64_t debugId_ = 0;
    /// The plan's holders: what the +1 and the -1 entries count. It starts at one, because making
    /// the value made a holder.
    std::atomic<size_t> holderCount_{1};
    std::atomic<bool> countedOut_{false};
    std::atomic<bool> finishedAtExit_{false};
    std::atomic<bool> disposed_{false};
    mutable std::mutex mutex_;
};

class ForeignResourceObject final : public Object {
  public:
    ForeignResourceObject(const ForeignResourceObject &)            = delete;
    ForeignResourceObject &operator=(const ForeignResourceObject &) = delete;

    static ForeignResourceObject *createAt(
        const std::source_location &site, camel::core::mm::IAllocator &allocator,
        ForeignResourceDescriptor descriptor, void *resource);
    static ForeignResourceObject *create(
        camel::core::mm::IAllocator &allocator, ForeignResourceDescriptor descriptor,
        void *resource, const std::source_location &site = std::source_location::current());

    ForeignResourceControlBlock *control() noexcept { return &control_; }
    const ForeignResourceControlBlock *control() const noexcept { return &control_; }

    bool disposed() const noexcept { return control_.disposed(); }
    void dispose() noexcept;
    void *resource();
    const void *resource() const;
    std::string_view kind() const noexcept;
    uint64_t debugId() const noexcept;

    template <typename T> T *resourceAs() { return static_cast<T *>(resource()); }
    template <typename T> const T *resourceAs() const { return static_cast<const T *>(resource()); }

    bool equals(const Object *other, const camel::core::type::Type *type, bool deep) const override;
    Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const override;
    void print(std::ostream &os, const camel::core::type::Type *type) const override;

    void finalize() noexcept override;
    void releaseExternal() noexcept override;
    void updateRefs(const RefRelocator &relocate, const camel::core::type::Type *type) override;

  private:
    ForeignResourceObject(
        ForeignResourceDescriptor descriptor, void *resource,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted)
        : Object(
              camel::core::rtdata::ValueKind::Foreign,
              static_cast<uint32_t>(sizeof(ForeignResourceObject)), source),
          control_(std::move(descriptor), resource) {}

    ForeignResourceControlBlock control_;
};

/// ---- The count a counted value is held by ------------------------------------------------
//
// Design principles 3.5: an immutable value is freed by counting alone, the count is the number of
// its holders, and the count comes from one last-use analysis on the execution plan that every back
// end follows. These two functions are the whole runtime surface for that count -- the compiler
// emits the duplicate and the drop and the runtime provides nothing else -- and where they are
// called is the plan's business (camel::runtime::ExecPlan::refGiveBacksAt names the positions and
// the references).
//
// Every traced value is counted: the holder count is in its header (design: value representation,
// section 1.4), so a `Ref` box, an array, a tuple and every other value whose type declares
// `TypeFlag::GC_Traced` take and give back the count the same way. A value of the `Foreign` kind
// keeps its count in one of two places: a handle whose module declares a count
// (`ForeignResourceDescriptor::counted`) is counted in its control block beside the wrapper, and a
// handle that declares none is counted in the wrapper's own header in Count mode, where the last
// holder frees the wrapper and its resource; in the marking modes the collector still traces the
// wrapper, so the calls answer false for it there.
//
// Two pairs answer the count. `retainCountNow`/`giveBackCountNow` are the frame that does not hold
// counts yet: they count a `Ref` box and a counted `Foreign` handle, and answer false for every
// other value, which the plan gives no rows to.
// `retainTracedCount`/`giveBackTracedCount` are the frame that holds counts: they count every
// traced value the plan names, with the holder count in its header. Each pair takes one reference
// for a new holder or gives one back and answers true when the count reached zero (or the foreign
// control block released its holder), so the caller knows the value was released at that moment. In
// the marking modes the collector still owns the lifetime and no release happens at zero; Count
// mode is the mode that frees there.
//
// The plan asks by the type (`valueIsCounted` in `exec_plan.cpp`) and the run repeats the question
// on the frame's slot type (`applyRefEntriesAtPosition`): one question, two moments, so a row the
// plan laid as live and a row the run applies cannot drift apart. Which pair a frame uses is the
// frame's own mode (`Frame::holdsCounts`), asked at the one call site; the plan's rows are the
// same for both.
//
// Who calls them: one entry point shared by all four back ends,
// `camel::runtime::applyRefEntriesAtPosition`, which reads the plan's rows for the position the
// back end has just run at (`camel/runtime/exec_plan.h`); its own caller is
// `camel::execute::callOperator` (`camel/execute/operator_call.h`), the one place a back end calls
// an operator. Nothing else calls them except `Frame::releaseHeldCounts`, which returns the slots
// a leaving frame still holds, `retainReturnedValue` (below), which an operator whose answer is a
// value an operand holds calls once for that answer, and the JIT's inline count path, which calls
// one of them only for a row that cannot take the inline step (a shared or zero count, a foreign
// value, or the last reference). A count applied in more than one place is a count whose balance
// no single table can be read against.
bool retainCountNow(Object *value) noexcept;
bool giveBackCountNow(Object *value) noexcept;
bool retainTracedCount(Object *value) noexcept;
bool giveBackTracedCount(Object *value) noexcept;

/// Takes one reference for an operator whose answer is a value it did not make: `:op/idx_arr`,
/// `:enum/field`, `array:elements`, the tagged reads, `last_arr` and their kind answer a slot an
/// operand holds and retain it here. The plan reads every operator result as owned, so the operator
/// returns that value with a reference of its own. The mode decides the pair: a frame that holds
/// counts counts every traced value, a marking frame counts only the values its rows count.
bool retainReturnedValue(slot_t value) noexcept;

/// Drops the reference `retainReturnedValue` took, with the same pair it used. An operator that
/// keeps a reference of its own to the answer drops this temporary one once its own is in place.
bool releaseReturnedValue(slot_t value) noexcept;

/// Whether the operator call now running belongs to a frame that holds counts. `runNode` and
/// `runNodeWithoutRows` set it for the operator call, so `retainReturnedValue` counts a returned
/// operand with the pair the frame's rows use: a frame that holds counts counts every traced
/// value, even in a marking collector, and the rows that run at the result then give it back.
class ReturnedValueFrameScope {
  public:
    explicit ReturnedValueFrameScope(bool holdsCounts) noexcept;
    ~ReturnedValueFrameScope();
    ReturnedValueFrameScope(const ReturnedValueFrameScope &)            = delete;
    ReturnedValueFrameScope &operator=(const ReturnedValueFrameScope &) = delete;

  private:
    bool previous_;
};

/// ---- The anchor: a box that was made has to be a value the plan counts -----------------------
//
// The balance the plan prints is an identity between columns one walk produced, so a reference
// missed on both sides at once leaves it balanced. The anchor asks the question the walk cannot:
// at the moment a box is made, does the plan name the node that is running as one that makes a
// value? An executor answers it with the pair below, once per node whose execution made boxes --
// `execPlan().refProducedAt` is the plan's answer, and it is read by the executor because that is
// the only place that has both the plan and the node.
//
// A row of the plan can be made many times (a node in a loop makes a box per round), so the counts
// are not expected to line up one to one. What must hold is `missing == 0`: every creation is
// explained. The third reading is the other direction -- a row that no creation ever exercised,
// which would be a producing value the table promises and the program never makes.
//
// The two sides are measured independently on purpose. `checks` is what the hook asked about, and
// `creations` is what the allocator made; a hook that quietly stopped being called, or that a back
// end never reached, reads as `checks < creations` instead of agreeing with itself.
struct CountedCreationAnchor {
    /// The boxes that were made, counted by the allocator that made them (`createdCountedBlocks`),
    /// and not by the hook that asks about them: the anchor is worth something only while its two
    /// sides are measured independently, so this number is read from the allocator every time the
    /// anchor is reported (`countedCreationAnchor`, `countedBlocksMade`).
    uint64_t creations = 0;
    /// The boxes the anchor asked about: one question per box made, asked by the executor at the
    /// site that made it. `checks < creations` is a site the hook never reached, and
    /// `checks > creations` is one it reached twice.
    uint64_t checks  = 0;
    uint64_t found   = 0;
    uint64_t missing = 0;
    /// How many of the plan's producing rows were exercised at least once, summed over the graphs
    /// that ran, and how many rows the plans had. `unseen` is the second minus the first.
    uint64_t rowsSeen = 0;
    uint64_t rows     = 0;
};
/// The answer for `boxes` boxes that one node execution made, reported once per creation: whether
/// the plan names the node that is running as one that produces a value. Reports only -- the caller
/// has already run the node, and nothing here can refuse, undo or reorder anything.
void recordCountedCreation(bool namedByThePlan, uint64_t boxes = 1) noexcept;
/// The boxes a count reclaims that exist so far. The creation side of the anchor: an executor site
/// reads it before and after the operator it runs and hands the difference to the anchor.
uint64_t countedBlocksMade() noexcept;
/// A `Ref` box is a counted box like a counted foreign control block: the lifetime counters and
/// the exit sweep read it beside them.
void noteRefBoxCreated(Object *box) noexcept;
void noteRefBoxFinished(Object *box) noexcept;
/// The same for the boxes this thread made. What an executor site brackets an operator call with
/// on a scheduler that runs nodes on several threads, where the program-wide difference would also
/// hold a neighbour's box and read a node as having made more than it did.
uint64_t countedBlocksMadeOnThisThread() noexcept;
/// How many boxes the anchor has already been told about on this thread. A site subtracts the
/// growth of this from the growth of the count above: an operator that runs a graph (map, foreach,
/// a loop body) is bracketed too, and its callee's boxes are reported by the callee's own sites,
/// which are inside that bracket.
uint64_t countedCreationsReportedOnThisThread() noexcept;
CountedCreationAnchor countedCreationAnchor() noexcept;
void resetCountedCreationAnchorForTests() noexcept;

ForeignResourceStats foreignResourceStats();
/// Releases every external resource that is still held, newest first, and returns how many were
/// released. For the end of a run (design principles 3.6: before a program ends, however it
/// ends, its external resources are released): the collector releases a resource when it finds
/// its wrapper dead, which for the wrappers alive at the end would be never. The wrappers stay
/// valid objects; using one afterwards is the "disposed" error. Must not run while the program
/// is still running.
/// DESIGN-QUESTION(attempt-finalizers): a resource dropped inside a fault-isolation boundary is
/// released by the next collection that finds its wrapper dead, at the latest by this call.
size_t disposeAllForeignResources() noexcept;
/// Counts the lifetimes whose resource the count already released and whose wrapper no collection
/// has finalized, so that what was released and what was finalized agree when the program stops and
/// do not depend on which collection happened to follow the last death. For the end of a run, after
/// the program has stopped and before the counters are read; the blocks stay for the wrappers'
/// finalizers, which free them and find the lifetime already counted.
size_t finishReleasedLifetimesAtExit() noexcept;
void resetForeignResourceStatsForTests();
/// Releases the resources of the wrappers the collector found dead. The collector only
/// queues them (ForeignResourceObject::finalize runs inside the collection, with the allocator
/// locked); the allocator runs the queue at the end of the safepoint, after it has unlocked, on
/// the thread that reached the safepoint (mm/deferred.h; data blocks use the same
/// queue). A deleter therefore runs with no runtime lock held: it may take locks of its own
/// (the Python GIL) without ordering them against the allocator's.

void noteForeignRootedHandleCreated() noexcept;
void noteForeignRootedHandleDestroyed() noexcept;
void noteForeignPinnedHandleCreated() noexcept;
void noteForeignPinnedHandleDestroyed() noexcept;

} // namespace camel::core::rtdata
