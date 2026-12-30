// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/foreign.h"

#include "camel/core/mm/deferred.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/slot_contract.h"
#include "camel/core/rtdata/view.h"

#include "camel/core/mm.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <new>
#include <ostream>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::core::rtdata {

namespace {

struct ForeignResourceCounters {
    std::atomic<uint64_t> createdControlBlocks{0};
    std::atomic<uint64_t> createdCountedBlocks{0};
    std::atomic<uint64_t> disposedResources{0};
    std::atomic<uint64_t> finalizedWrappers{0};
    std::atomic<uint64_t> releasedControlBlocks{0};
    std::atomic<uint64_t> liveControlBlocks{0};
    std::atomic<uint64_t> createdRootedHandles{0};
    std::atomic<uint64_t> createdPinnedHandles{0};
    std::atomic<uint64_t> activeRootedHandles{0};
    std::atomic<uint64_t> activePinnedHandles{0};
    std::atomic<uint64_t> nextDebugId{1};
};

ForeignResourceCounters &counters() {
    static ForeignResourceCounters value;
    return value;
}

// Every control block that exists, so that the resources still held when a run ends can be
// released (disposeAllForeignResources). Never destroyed: blocks are released by finalizers
// that may run while statics are torn down.
struct LiveControlBlocks {
    std::mutex mutex;
    std::unordered_set<ForeignResourceControlBlock *> blocks;
};

LiveControlBlocks &liveControlBlocks() {
    static auto *value = new LiveControlBlocks();
    return *value;
}

struct LiveRefBoxes {
    std::mutex mutex;
    std::unordered_set<Object *> boxes;
};

LiveRefBoxes &liveRefBoxes() {
    static auto *value = new LiveRefBoxes();
    return *value;
}

uint64_t loadCounter(const std::atomic<uint64_t> &value) {
    return value.load(std::memory_order_acquire);
}

/// The boxes that a count reclaims which this thread made. An executor reads the program-wide
/// counter before and after the operator it runs to learn how many boxes that node execution made;
/// on a scheduler that runs nodes on several threads (std::prl) the program-wide difference around
/// one call also holds a neighbour's box, so the site brackets with this one instead. Maintained
/// only while --gc-check asked for the counted blocks, which is the only time anything reads it.
thread_local uint64_t countedBlocksOnThisThread = 0;

/// How many boxes the anchor was told about on this thread (see
/// countedCreationsReportedOnThisThread).
thread_local uint64_t reportedCreationsOnThisThread = 0;

/// One payload whose wrapper the collector finalized. The wrapper's memory is freed right after
/// the collection, so the descriptor and resource move here and the deleter runs after the
/// allocator lock is dropped, on the thread that reached the safepoint.
struct DeferredForeignRelease {
    ForeignResourceDescriptor descriptor;
    void *resource = nullptr;
};

void releaseDeferredForeign(void *context) noexcept {
    auto *release = static_cast<DeferredForeignRelease *>(context);
    bool disposed = false;
    if (release->resource != nullptr) {
        if (release->descriptor.finalizable && release->descriptor.deleter) {
            try {
                release->descriptor.deleter(release->resource);
            } catch (...) {
                // Finalization must not escape a noexcept disposal path.
            }
        }
        disposed = true;
    }
    if (disposed) {
        counters().disposedResources.fetch_add(1, std::memory_order_acq_rel);
    }
    delete release;
}

} // namespace

ForeignResourceControlBlock::ForeignResourceControlBlock(
    ForeignResourceDescriptor descriptor, void *resource)
    : descriptor_(std::move(descriptor)), resource_(resource),
      debugId_(counters().nextDebugId.fetch_add(1, std::memory_order_acq_rel)) {
    counters().createdControlBlocks.fetch_add(1, std::memory_order_acq_rel);
    // The type's own module said a count reclaims this kind of block (`ForeignResourceDescriptor::
    // counted`): no name is compared here, so a module that declares it is counted the day it
    // declares, and a module that does not is never counted because of how it is wrapped.
    if (descriptor_.counted) {
        counters().createdCountedBlocks.fetch_add(1, std::memory_order_acq_rel);
        // The per-thread half of the same count (countedBlocksMadeOnThisThread): maintained only
        // while --gc-check asked for the counted blocks, because only the anchor reads it.
        if (camel::core::mm::allocatorChecks().printForeignResources) {
            ++countedBlocksOnThisThread;
        }
    }
    counters().liveControlBlocks.fetch_add(1, std::memory_order_acq_rel);
    auto &live = liveControlBlocks();
    std::lock_guard<std::mutex> lock(live.mutex);
    live.blocks.insert(this);
}

void ForeignResourceControlBlock::retainHolder() noexcept {
    holderCount_.fetch_add(1, std::memory_order_acq_rel);
}

// The plan's count reached zero: no holder is left, so the resource goes now -- and only the
// resource. The object itself stays until the collector finds it dead (or the exit sweep runs),
// because the object is the value the program holds.
bool ForeignResourceControlBlock::releaseCountNow() noexcept {
    if (holderCount_.fetch_sub(1, std::memory_order_acq_rel) != 1) {
        return false;
    }
    countedOut_.store(true, std::memory_order_release);
    dispose();
    counters().releasedControlBlocks.fetch_add(1, std::memory_order_acq_rel);
    counters().liveControlBlocks.fetch_sub(1, std::memory_order_acq_rel);
    return true;
}

bool ForeignResourceControlBlock::detach(
    ForeignResourceDescriptor &descriptor, void *&resource) noexcept {
    {
        auto &live = liveControlBlocks();
        std::lock_guard<std::mutex> lock(live.mutex);
        live.blocks.erase(this);
    }
    const bool countedOut = countedOut_.load(std::memory_order_acquire);
    if (!countedOut) {
        counters().releasedControlBlocks.fetch_add(1, std::memory_order_acq_rel);
        counters().liveControlBlocks.fetch_sub(1, std::memory_order_acq_rel);
    }
    if (!takeFinishedAtExit()) {
        counters().finalizedWrappers.fetch_add(1, std::memory_order_acq_rel);
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!disposed_.exchange(true, std::memory_order_acq_rel)) {
        resource   = resource_;
        resource_  = nullptr;
        descriptor = std::move(descriptor_);
        return true;
    }
    return false;
}

void ForeignResourceControlBlock::dispose() noexcept {
    bool expected = false;
    if (!disposed_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }

    void *resource = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        resource  = resource_;
        resource_ = nullptr;
    }

    if (resource && descriptor_.finalizable && descriptor_.deleter) {
        try {
            descriptor_.deleter(resource);
        } catch (...) {
            // Finalization must not escape a noexcept disposal path. Descriptors should report
            // cleanup failures before handing ownership to the control block.
        }
    }
    counters().disposedResources.fetch_add(1, std::memory_order_acq_rel);
}

void *ForeignResourceControlBlock::resource() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (disposed_.load(std::memory_order_acquire) || !resource_) {
        throw std::runtime_error("foreign resource has been disposed");
    }
    return resource_;
}

const void *ForeignResourceControlBlock::resource() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (disposed_.load(std::memory_order_acquire) || !resource_) {
        throw std::runtime_error("foreign resource has been disposed");
    }
    return resource_;
}



void ForeignResourceControlBlock::trace(
    const Object::RefRelocator &relocate, const camel::core::type::Type *typeInfo) {
    if (!descriptor_.containsCamelReferences || !descriptor_.trace || disposed()) {
        return;
    }
    descriptor_.trace(resource(), relocate, typeInfo);
}

ForeignResourceObject *ForeignResourceObject::createAt(
    const std::source_location &site, camel::core::mm::IAllocator &allocator,
    ForeignResourceDescriptor descriptor, void *resource) {
    ForeignResourceDescriptor cleanup = descriptor;
    bool constructed                  = false;
    try {
        auto *wrapper = camel::rt::makeSizedAt<ForeignResourceObject>(
            site,
            sizeof(ForeignResourceObject),
            alignof(ForeignResourceObject),
            [&descriptor, resource, &constructed](
                void *memory,
                camel::core::rtdata::MemorySource source) -> ForeignResourceObject * {
                auto *object =
                    new (memory) ForeignResourceObject(std::move(descriptor), resource, source);
                constructed  = true;
                return object;
            },
            allocator);
        // The collector does not look at dead young objects one by one; it must be told which
        // of them have something to release.
        allocator.noteFinalizable(wrapper);
        return wrapper;
    } catch (...) {
        if (!constructed && resource != nullptr && cleanup.finalizable && cleanup.deleter) {
            try {
                cleanup.deleter(resource);
            } catch (...) {
            }
        }
        throw;
    }
}

ForeignResourceObject *ForeignResourceObject::create(
    camel::core::mm::IAllocator &allocator, ForeignResourceDescriptor descriptor, void *resource,
    const std::source_location &site) {
    return createAt(site, allocator, std::move(descriptor), resource);
}

void ForeignResourceObject::dispose() noexcept { control_.dispose(); }

namespace {

/// The control block of a value a slot may hold a reference to, or null. A counted value is a
/// handle whose module declared the count (`ForeignResourceDescriptor::counted`): the `state`
/// module's `Ref` declares it, and a python object or a file handle -- wrapped the same way, made
/// by a descriptor that does not declare it -- answers null here and keeps the lifetime it has
/// today. The declaration is the whole answer: the kind string is a name for diagnostics and
/// nothing in the count reads it.
ForeignResourceControlBlock *countedBlockOf(Object *value) noexcept {
    if (value == nullptr) {
        return nullptr;
    }
    auto *wrapper = dynamic_cast<ForeignResourceObject *>(value);
    if (wrapper == nullptr) {
        return nullptr;
    }
    ForeignResourceControlBlock *control = wrapper->control();
    if (control == nullptr || control->disposed() || !control->descriptor().counted) {
        return nullptr;
    }
    return control;
}

} // namespace

bool retainCountNow(Object *value) noexcept {
    if (value != nullptr && value->kind() == ValueKind::Ref) {
        value->retainCount();
        return true;
    }
    ForeignResourceControlBlock *control = countedBlockOf(value);
    if (control == nullptr) {
        return false;
    }
    control->retainHolder();
    return true;
}

bool giveBackCountNow(Object *value) noexcept {
    if (value != nullptr && value->kind() == ValueKind::Ref) {
        if (!value->dropCount()) {
            return false;
        }
        // In the marking modes the collector owns the box's lifetime: a give-back ends the plan's
        // hold, not the frame's, so releasing here would free a box a frame still points at. Count
        // mode has no tracing and is the mode that frees on zero.
        if (releaseValuesAtZero()) {
            value->release();
        }
        return true;
    }
    ForeignResourceControlBlock *control = countedBlockOf(value);
    if (control == nullptr) {
        return false;
    }
    return control->releaseCountNow();
}

bool retainTracedCount(Object *value) noexcept {
    if (value == nullptr) {
        return false;
    }
    if (value->kind() == ValueKind::Foreign) {
        // A handle whose module declares a count keeps it in its control block, beside the wrapper
        // value; a handle that declares none keeps it in the wrapper's own header, as every other
        // traced value does. Count mode is the mode that frees at zero, and there the wrapper's
        // holder count is what keeps a handle -- and the resource it owns -- alive for the slot
        // that names it; a marking collector still traces the wrapper, so that mode leaves its
        // lifetime to the collector and answers false.
        ForeignResourceControlBlock *control = countedBlockOf(value);
        if (control != nullptr) {
            control->retainHolder();
            return true;
        }
        if (!releaseValuesAtZero()) {
            return false;
        }
        value->retainCount();
        return true;
    }
    // Every traced value -- a Ref box, an array, a tuple, a string, an object of a declared type --
    // is counted with the holder count in its header (design: value representation, section 1.4).
    value->retainCount();
    return true;
}

bool giveBackTracedCount(Object *value) noexcept {
    if (value == nullptr) {
        return false;
    }
    if (value->kind() == ValueKind::Foreign) {
        ForeignResourceControlBlock *control = countedBlockOf(value);
        if (control != nullptr) {
            return control->releaseCountNow();
        }
        // A handle that declares no count gives back one reference of its wrapper's holder count in
        // Count mode, and the last holder frees both wrapper and resource; a marking collector owns
        // its lifetime, so the calls answer false there.
        if (!releaseValuesAtZero() || !value->dropCount()) {
            return false;
        }
        value->release();
        return true;
    }
    if (!value->dropCount()) {
        return false;
    }
    // In the marking modes the collector owns the value's lifetime: a give-back ends the plan's
    // hold, not the frame's, so releasing here would free a value a frame still points at. Count
    // mode has no tracing and is the mode that frees on zero.
    if (releaseValuesAtZero()) {
        value->release();
    }
    return true;
}

namespace {
thread_local bool returnedValueFrameHoldsCounts = false;
}

ReturnedValueFrameScope::ReturnedValueFrameScope(bool holdsCounts) noexcept
    : previous_(returnedValueFrameHoldsCounts) {
    returnedValueFrameHoldsCounts = holdsCounts;
}

ReturnedValueFrameScope::~ReturnedValueFrameScope() { returnedValueFrameHoldsCounts = previous_; }

bool retainReturnedValue(slot_t slot) noexcept {
    if (slot == NullSlot || slot == DeadSlot) {
        return false;
    }
    const SlotContent content = contentOfSlot(slot);
    if (content.form != SlotContent::Form::Object ||
        isViewPointer(reinterpret_cast<void *>(static_cast<uintptr_t>(slot)))) {
        return false;
    }
    auto *object = fromSlot<Object *>(slot);
    if (object == nullptr) {
        return false;
    }
    if (releaseValuesAtZero() || returnedValueFrameHoldsCounts) {
        return retainTracedCount(object);
    }
    return retainCountNow(object);
}

bool releaseReturnedValue(slot_t slot) noexcept {
    if (slot == NullSlot || slot == DeadSlot) {
        return false;
    }
    const SlotContent content = contentOfSlot(slot);
    if (content.form != SlotContent::Form::Object ||
        isViewPointer(reinterpret_cast<void *>(static_cast<uintptr_t>(slot)))) {
        return false;
    }
    auto *object = fromSlot<Object *>(slot);
    if (object == nullptr) {
        return false;
    }
    if (releaseValuesAtZero() || returnedValueFrameHoldsCounts) {
        return giveBackTracedCount(object);
    }
    return giveBackCountNow(object);
}

namespace {

// The anchor's own counters. Atomic: a scheduler that runs nodes on several threads asks from all
// of them, and the anchor is read once, when the run ends.
struct AnchorCounters {
    std::atomic<uint64_t> checks{0};
    std::atomic<uint64_t> found{0};
    std::atomic<uint64_t> missing{0};
    std::atomic<uint64_t> rows{0};
    std::atomic<uint64_t> rowsSeen{0};
};

AnchorCounters &anchorCounters() {
    static AnchorCounters value;
    return value;
}

} // namespace

void recordCountedCreation(bool namedByThePlan, uint64_t boxes) noexcept {
    if (boxes == 0) {
        return;
    }
    AnchorCounters &anchor = anchorCounters();
    reportedCreationsOnThisThread += boxes;
    anchor.checks.fetch_add(boxes, std::memory_order_relaxed);
    if (namedByThePlan) {
        anchor.found.fetch_add(boxes, std::memory_order_relaxed);
    } else {
        anchor.missing.fetch_add(boxes, std::memory_order_relaxed);
    }
}

void noteRefBoxCreated(Object *box) noexcept {
    counters().createdControlBlocks.fetch_add(1, std::memory_order_acq_rel);
    counters().createdCountedBlocks.fetch_add(1, std::memory_order_acq_rel);
    counters().liveControlBlocks.fetch_add(1, std::memory_order_acq_rel);
    if (camel::core::mm::allocatorChecks().printForeignResources) {
        ++countedBlocksOnThisThread;
    }
    auto &live = liveRefBoxes();
    std::lock_guard<std::mutex> lock(live.mutex);
    live.boxes.insert(box);
}

void noteRefBoxFinished(Object *box) noexcept {
    bool erased = false;
    {
        auto &live = liveRefBoxes();
        std::lock_guard<std::mutex> lock(live.mutex);
        erased = live.boxes.erase(box) != 0;
    }
    if (erased) {
        counters().releasedControlBlocks.fetch_add(1, std::memory_order_acq_rel);
        counters().finalizedWrappers.fetch_add(1, std::memory_order_acq_rel);
        counters().liveControlBlocks.fetch_sub(1, std::memory_order_acq_rel);
    }
}

uint64_t countedBlocksMade() noexcept { return loadCounter(counters().createdCountedBlocks); }

uint64_t countedBlocksMadeOnThisThread() noexcept { return countedBlocksOnThisThread; }

uint64_t countedCreationsReportedOnThisThread() noexcept { return reportedCreationsOnThisThread; }

CountedCreationAnchor countedCreationAnchor() noexcept {
    const AnchorCounters &anchor = anchorCounters();
    CountedCreationAnchor value;
    // The creation side is read from the allocator, not accumulated here: what was made is the
    // number the hook is measured against, so it may not come from the hook (see foreign.h).
    value.creations = countedBlocksMade();
    value.checks    = anchor.checks.load(std::memory_order_relaxed);
    value.found     = anchor.found.load(std::memory_order_relaxed);
    value.missing   = anchor.missing.load(std::memory_order_relaxed);
    value.rows      = anchor.rows.load(std::memory_order_relaxed);
    value.rowsSeen  = anchor.rowsSeen.load(std::memory_order_relaxed);
    return value;
}

void resetCountedCreationAnchorForTests() noexcept {
    AnchorCounters &anchor = anchorCounters();
    anchor.checks.store(0, std::memory_order_relaxed);
    anchor.found.store(0, std::memory_order_relaxed);
    anchor.missing.store(0, std::memory_order_relaxed);
    anchor.rows.store(0, std::memory_order_relaxed);
    anchor.rowsSeen.store(0, std::memory_order_relaxed);
    countedBlocksOnThisThread     = 0;
    reportedCreationsOnThisThread = 0;
}

void *ForeignResourceObject::resource() { return control_.resource(); }

const void *ForeignResourceObject::resource() const { return control_.resource(); }

std::string_view ForeignResourceObject::kind() const noexcept { return control_.kind(); }

uint64_t ForeignResourceObject::debugId() const noexcept { return control_.debugId(); }

bool ForeignResourceObject::equals(
    const Object *other, const camel::core::type::Type *type, bool deep) const {
    (void)type;
    (void)deep;
    if (this == other) {
        return true;
    }
    auto *rhs = dynamic_cast<const ForeignResourceObject *>(other);
    if (rhs == nullptr) {
        return false;
    }
    return &control_ == &rhs->control_;
}

Object *ForeignResourceObject::clone(
    camel::core::mm::IAllocator &allocator, const camel::core::type::Type *, bool) const {
    const ForeignResourceDescriptor &descriptor = control_.descriptor();
    if (!descriptor.clone) {
        // A handle without a cloning rule names the same resource: one object, one value count.
        auto *self = const_cast<ForeignResourceObject *>(this);
        self->retainCount();
        return self;
    }
    return create(allocator, descriptor, descriptor.clone(const_cast<void *>(control_.resource())));
}

void ForeignResourceObject::print(std::ostream &os, const camel::core::type::Type *type) const {
    (void)type;
    os << "<foreign " << (kind().empty() ? "resource" : kind()) << "#" << debugId()
       << (disposed() ? " disposed" : " live") << ">";
}


void ForeignResourceObject::finalize() noexcept {
    // Called by the collector, inside the collection and with the allocator locked. Running the
    // deleter here would run foreign code under that lock: a deleter that allocates would deadlock
    // on it, and the Python one takes the GIL, which every Python operator holds while it
    // allocates (the opposite order). The payload moves to a deferred record; the allocator runs
    // it once the collection is over and the lock is dropped.
    ForeignResourceDescriptor descriptor;
    void *resource      = nullptr;
    const bool detached = control_.detach(descriptor, resource);
    if (!detached || resource == nullptr) {
        return;
    }
    auto *release = new (std::nothrow) DeferredForeignRelease{std::move(descriptor), resource};
    if (release == nullptr) {
        if (descriptor.finalizable && descriptor.deleter) {
            try {
                descriptor.deleter(resource);
            } catch (...) {
            }
        }
        return;
    }
    mm::deferRelease(&releaseDeferredForeign, release);
}

void ForeignResourceObject::releaseExternal() noexcept {
    // A release that reaches zero is not inside a collection: it may run the deleter here, with no
    // allocator lock held. The finalizer that follows detaches the lifetime and records it once.
    control_.dispose();
}

void ForeignResourceObject::updateRefs(
    const RefRelocator &relocate, const camel::core::type::Type *type) {
    control_.trace(relocate, type);
}

size_t disposeAllForeignResources() noexcept {
    std::vector<Object *> refBoxes;
    {
        auto &live = liveRefBoxes();
        std::lock_guard<std::mutex> lock(live.mutex);
        refBoxes.assign(live.boxes.begin(), live.boxes.end());
    }
    size_t disposedRefBoxes = 0;
    for (Object *box : refBoxes) {
        static_cast<RefBox *>(box)->releaseForExit();
        ++disposedRefBoxes;
    }
    std::vector<ForeignResourceControlBlock *> held;
    {
        auto &live = liveControlBlocks();
        std::lock_guard<std::mutex> lock(live.mutex);
        held.reserve(live.blocks.size());
        for (ForeignResourceControlBlock *block : live.blocks) {
            if (!block->disposed()) {
                held.push_back(block);
            }
        }
    }
    // Newest first: a resource acquired later may depend on one acquired earlier.
    std::sort(held.begin(), held.end(), [](const auto *a, const auto *b) {
        return a->debugId() > b->debugId();
    });
    for (ForeignResourceControlBlock *block : held) {
        block->dispose();
    }
    return held.size() + disposedRefBoxes;
}

size_t finishReleasedLifetimesAtExit() noexcept {
    // The registry holds the blocks the program made and that no finalizer has freed. The ones the
    // count released are finished lifetimes: their resource is already gone, and all a collection
    // would still do is notify the wrapper, which the program's end makes certain anyway. Counting
    // them here is what makes the reading a fact of the run: the same program answers the same
    // number whatever its schedule collected (design principles 3.3 -- the lifetime is a count).
    //
    // A collection at the end was the alternative, and it is wrong for this reading: it would also
    // finalize the wrappers that are still live, so the resources the exit sweep releases would be
    // released by a collection instead and `disposed` would always be zero.
    size_t finished = 0;
    auto &live      = liveControlBlocks();
    std::lock_guard<std::mutex> lock(live.mutex);
    for (ForeignResourceControlBlock *block : live.blocks) {
        if (!block->countedOut() || !block->markFinishedAtExit()) {
            continue;
        }
        ++finished;
    }
    counters().finalizedWrappers.fetch_add(finished, std::memory_order_acq_rel);
    return finished;
}

ForeignResourceStats foreignResourceStats() {
    auto &c = counters();
    return ForeignResourceStats{
        .createdControlBlocks  = loadCounter(c.createdControlBlocks),
        .createdCountedBlocks  = loadCounter(c.createdCountedBlocks),
        .disposedResources     = loadCounter(c.disposedResources),
        .finalizedWrappers     = loadCounter(c.finalizedWrappers),
        .releasedControlBlocks = loadCounter(c.releasedControlBlocks),
        .liveControlBlocks     = loadCounter(c.liveControlBlocks),
        .createdRootedHandles  = loadCounter(c.createdRootedHandles),
        .createdPinnedHandles  = loadCounter(c.createdPinnedHandles),
        .activeRootedHandles   = loadCounter(c.activeRootedHandles),
        .activePinnedHandles   = loadCounter(c.activePinnedHandles),
    };
}

void resetForeignResourceStatsForTests() {
    auto &c = counters();
    c.createdControlBlocks.store(0, std::memory_order_release);
    c.createdCountedBlocks.store(0, std::memory_order_release);
    c.disposedResources.store(0, std::memory_order_release);
    c.finalizedWrappers.store(0, std::memory_order_release);
    c.releasedControlBlocks.store(0, std::memory_order_release);
    c.liveControlBlocks.store(0, std::memory_order_release);
    c.createdRootedHandles.store(0, std::memory_order_release);
    c.createdPinnedHandles.store(0, std::memory_order_release);
    c.activeRootedHandles.store(0, std::memory_order_release);
    c.activePinnedHandles.store(0, std::memory_order_release);
    c.nextDebugId.store(1, std::memory_order_release);
}

void noteForeignRootedHandleCreated() noexcept {
    counters().createdRootedHandles.fetch_add(1, std::memory_order_acq_rel);
    counters().activeRootedHandles.fetch_add(1, std::memory_order_acq_rel);
}

void noteForeignRootedHandleDestroyed() noexcept {
    counters().activeRootedHandles.fetch_sub(1, std::memory_order_acq_rel);
}

void noteForeignPinnedHandleCreated() noexcept {
    counters().createdPinnedHandles.fetch_add(1, std::memory_order_acq_rel);
    counters().activePinnedHandles.fetch_add(1, std::memory_order_acq_rel);
}

void noteForeignPinnedHandleDestroyed() noexcept {
    counters().activePinnedHandles.fetch_sub(1, std::memory_order_acq_rel);
}

} // namespace camel::core::rtdata
